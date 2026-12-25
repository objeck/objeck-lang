#!/usr/bin/env python3
"""
Classes, interfaces and generic classes that cross library boundaries.

Usage: check_lib_cross_library.py <bin_dir>

<bin_dir> must contain obc and obr (with .exe on Windows); the libraries are
read from the sibling lib/ directory, as check_lib_generic_chain.py does.

Three libraries, as a provider layer is split: FeatA has the base classes
(Status, Reply, a generic 'Result<T> from Status', the interface Embedder, the
virtual class Model and a Registry of embedders), FeatB derives from them and
FeatC is a factory that returns FeatB's classes as FeatA's types. The program
uses FeatA and FeatC only. What it holds:

  a. a virtual method that is not public ('method : virtual : Exchange'),
     declared in FeatA, is overridden in FeatB and in the program and is
     called through the base; a program cannot call it, and that is refused
  b. a generic class over a plain base, with a nested generic as T
     ('Result<Vector<String>>', 'Result<Map<String, Vector<IntRef>>>'), is
     made in one library and read in another, passes as its base, and is
     assigned to a variable of its base ("Generic size mismatch" before);
     assigned to a variable of an unrelated class it is still refused
  c. FeatA's interface, implemented in FeatB and in the program, comes back
     through Vector<Embedder> and Map<String, Embedder>
  d. a method declared to return FeatA.Model returns a FeatB class the program
     never names; TypeOf and a downcast to that class work from the program
     (the downcast was "Invalid cast between classes": a library class's
     children were looked for in its own library only)

Each program runs three ways: the default, the JIT on every call and the
interpreter alone.
"""

import os
import subprocess
import sys
import tempfile

EXE = ".exe" if os.name == "nt" else ""
TIMEOUT = 180

LIB_A = r'''use Collection;

bundle FeatA {
  class Status {
    @ok : Bool;
    @error : String;

    New(ok : Bool, error : String) {
      @ok := ok;
      @error := error;
    }

    method : public : IsOk() ~ Bool {
      return @ok;
    }

    method : public : GetError() ~ String {
      return @error;
    }
  }

  class Reply from Status {
    @text : String;

    New(text : String) {
      Parent(true, "");
      @text := text;
    }

    method : public : GetText() ~ String {
      return @text;
    }
  }

  class Result<T> from Status {
    @value : T;

    New(value : T) {
      Parent(true, "");
      @value := value;
    }

    New(value : T, error : String) {
      Parent(false, error);
      @value := value;
    }

    method : public : GetValue() ~ T {
      return @value;
    }

    method : public : Or(fallback : T) ~ T {
      if(@ok) {
        return @value;
      };
      return fallback;
    }
  }

  interface Embedder {
    method : virtual : public : Name() ~ String;
    method : virtual : public : Embed(texts : Vector<String>) ~ Result<Vector<FloatRef>>;
  }

  class Model {
    @calls : Int;
    @prefix : String;

    New(prefix : String) {
      @calls := 0;
      @prefix := prefix;
    }

    # not public: the exchange a provider supplies
    method : virtual : Exchange(prompt : String) ~ Reply;

    # not public, with type arguments in its signature
    method : virtual : Describe(parts : Vector<String>) ~ Result<Vector<String>>;

    method : public : Generate(prompt : String) ~ Reply {
      @calls += 1;
      reply := Exchange("{$@prefix}{$prompt}");
      if(reply = Nil) {
        return Reply->New("<nil>");
      };
      return reply;
    }

    method : public : Explain(a : String, b : String) ~ Result<Vector<String>> {
      parts := Vector->New()<String>;
      parts->AddBack(a);
      parts->AddBack(b);
      return Describe(parts);
    }

    method : public : GetCalls() ~ Int {
      return @calls;
    }
  }

  class Registry {
    @by_name : Map<String, Embedder>;
    @order : Vector<Embedder>;

    New() {
      @by_name := Map->New()<String, Embedder>;
      @order := Vector->New()<Embedder>;
    }

    method : public : Add(embedder : Embedder) ~ Registry {
      @by_name->Insert(embedder->Name(), embedder);
      @order->AddBack(embedder);
      return @self;
    }

    method : public : Find(name : String) ~ Embedder {
      return @by_name->Find(name);
    }

    method : public : All() ~ Vector<Embedder> {
      return @order;
    }

    method : public : ByName() ~ Map<String, Embedder> {
      return @by_name;
    }

    method : public : EmbedAll(texts : Vector<String>) ~ Vector<Result<Vector<FloatRef>>> {
      made := Vector->New()<Result<Vector<FloatRef>>>;
      each(i : @order) {
        made->AddBack(@order->Get(i)->Embed(texts));
      };
      return made;
    }

    function : Sum(result : Result<Vector<FloatRef>>) ~ Float {
      sum := 0.0;
      values := result->GetValue();
      each(i : values) {
        sum += values->Get(i)->Get();
      };
      return sum;
    }
  }
}
'''

LIB_B = r'''use Collection;
use FeatA;

bundle FeatB {
  class EchoModel from Model {
    New() {
      Parent("echo:");
    }

    method : private : Exchange(prompt : String) ~ Reply {
      return Reply->New(prompt->ToUpper());
    }

    method : private : Describe(parts : Vector<String>) ~ Result<Vector<String>> {
      out := Vector->New()<String>;
      each(i : parts) {
        out->AddBack("echo-{$parts->Get(i)}");
      };
      return Result->New(out)<Vector<String>>;
    }
  }

  class FailModel from Model {
    New() {
      Parent("fail:");
    }

    method : private : Exchange(prompt : String) ~ Reply {
      return Nil;
    }

    method : private : Describe(parts : Vector<String>) ~ Result<Vector<String>> {
      return Result->New(Nil, "no description")<Vector<String>>;
    }
  }

  class SizeEmbedder implements Embedder {
    New() {
    }

    method : public : Name() ~ String {
      return "size";
    }

    method : public : Embed(texts : Vector<String>) ~ Result<Vector<FloatRef>> {
      out := Vector->New()<FloatRef>;
      each(i : texts) {
        out->AddBack(FloatRef->New(texts->Get(i)->Size()->As(Float)));
      };
      return Result->New(out)<Vector<FloatRef>>;
    }
  }
}
'''

LIB_C = r'''use Collection;
use FeatA, FeatB;

bundle FeatC {
  class Models {
    function : Open(name : String) ~ Model {
      if(name->Equals("echo")) {
        return EchoModel->New();
      };
      if(name->Equals("fail")) {
        return FailModel->New();
      };
      return Nil;
    }

    function : OpenEmbedder(name : String) ~ Embedder {
      if(name->Equals("size")) {
        return SizeEmbedder->New();
      };
      return Nil;
    }

    function : OpenAll() ~ Vector<Model> {
      all := Vector->New()<Model>;
      all->AddBack(EchoModel->New());
      all->AddBack(FailModel->New());
      return all;
    }

    function : Count(n : Int) ~ Result<Map<String, Vector<IntRef>>> {
      counts := Map->New()<String, Vector<IntRef>>;
      up := Vector->New()<IntRef>;
      each(i : n) {
        up->AddBack(IntRef->New(i + 1));
      };
      counts->Insert("up", up);
      return Result->New(counts)<Map<String, Vector<IntRef>>>;
    }
  }
}
'''

USER = r'''use Collection;
use FeatA, FeatC;

class LocalModel from Model {
  New() {
    Parent("local:");
  }

  method : private : Exchange(prompt : String) ~ Reply {
    return Reply->New("[{$prompt}]");
  }

  method : private : Describe(parts : Vector<String>) ~ Result<Vector<String>> {
    return Result->New(parts)<Vector<String>>;
  }
}

class ConstEmbedder implements Embedder {
  New() {
  }

  method : public : Name() ~ String {
    return "const";
  }

  method : public : Embed(texts : Vector<String>) ~ Result<Vector<FloatRef>> {
    out := Vector->New()<FloatRef>;
    each(i : texts) {
      out->AddBack(FloatRef->New(0.5));
    };
    return Result->New(out)<Vector<FloatRef>>;
  }
}

class FeatUser {
  function : Check(status : Status) ~ String {
    if(status->IsOk()) {
      return "ok";
    };
    return "error={$status->GetError()}";
  }

  function : Main(args : String[]) ~ Nil {
    # (a) a non-public virtual overridden in a second library, called through the base
    # (d) a base-typed return whose class lives in a library this program does not use
    model := Models->Open("echo");
    text := model->Generate("hi")->GetText();
    "a1 {$text}"->PrintLine();
    text := model->Generate("again")->GetText();
    "a2 {$text} {$model->GetCalls()}"->PrintLine();
    failing := Models->Open("fail");
    text := failing->Generate("hi")->GetText();
    "a3 {$text}"->PrintLine();
    local : Model := LocalModel->New();
    text := local->Generate("hi")->GetText();
    "a4 {$text}"->PrintLine();
    all := Models->OpenAll();
    all->AddBack(local);
    line := "a5";
    each(i : all) {
      text := all->Get(i)->Generate("x")->GetText();
      line += " ";
      line += text;
    };
    line->PrintLine();
    if(Models->Open("none") = Nil) {
      "d1 nil"->PrintLine();
    };

    # (b) a generic class over a plain base, a nested generic as T
    explained := model->Explain("p", "q");
    state := Check(explained);
    "b1 {$state} {$explained->GetValue()->Size()} {$explained->GetValue()->Get(1)}"->PrintLine();
    refused := failing->Explain("p", "q");
    fallback := Vector->New()<String>;
    fallback->AddBack("fallback");
    state := Check(refused);
    "b2 {$state} {$refused->Or(fallback)->Get(0)}"->PrintLine();
    mine := local->Explain("m", "n");
    "b3 {$mine->GetValue()->Get(0)}{$mine->GetValue()->Get(1)}"->PrintLine();
    counted := Models->Count(3);
    state := Check(counted);
    up := counted->GetValue()->Find("up");
    "b4 {$state} {$up->Get(2)->Get()}"->PrintLine();
    made := Result->New(IntRef->New(7))<IntRef>;
    as_status : Status := made;
    state := Check(as_status);
    "b5 {$made->GetValue()->Get()} {$state}"->PrintLine();
    typed : Result<Vector<String>> := model->Explain("t", "u");
    "b6 {$typed->GetValue()->Get(0)}"->PrintLine();
    kept := Vector->New()<Result<Vector<String>>>;
    kept->AddBack(explained);
    kept->AddBack(refused);
    "b7 {$kept->Get(0)->IsOk()} {$kept->Get(1)->GetError()}"->PrintLine();

    # (c) one library's interface implemented in another, back through collections
    registry := Registry->New()->Add(Models->OpenEmbedder("size"))->Add(ConstEmbedder->New());
    texts := Vector->New()<String>;
    texts->AddBack("ab");
    texts->AddBack("cde");
    embedders := registry->All();
    each(i : embedders) {
      embedder := embedders->Get(i);
      values := embedder->Embed(texts)->GetValue();
      "c1 {$embedder->Name()} {$values->Get(0)->Get()} {$values->Get(1)->Get()}"->PrintLine();
    };
    found := registry->Find("size");
    "c2 {$found->Embed(texts)->GetValue()->Size()}"->PrintLine();
    by_name := registry->ByName();
    keys := by_name->GetKeys()<String>;
    found := by_name->Find("const");
    "c3 {$keys->Size()} {$found->Name()}"->PrintLine();
    results := registry->EmbedAll(texts);
    "c4 {$Registry->Sum(results->Get(0))} {$Registry->Sum(results->Get(1))}"->PrintLine();
  }
}
'''

TYPEOF_USER = r'''use Collection;
use FeatA, FeatC;

class TypeOfUser {
  function : Main(args : String[]) ~ Nil {
    model := Models->Open("echo");
    if(model->TypeOf(FeatB.EchoModel)) {
      "is echo"->PrintLine();
    };
    echo := model->As(FeatB.EchoModel);
    echo->Generate("cast")->GetText()->PrintLine();
    second := Models->Open("fail");
    if(<>second->TypeOf(FeatB.EchoModel)) {
      "not echo"->PrintLine();
    };
  }
}
'''

PRIVATE_CALL = r'''use Collection;
use FeatA, FeatC;

class Probe1 {
  function : Main(args : String[]) ~ Nil {
    model := Models->Open("echo");
    reply := model->Exchange("x");
    reply->GetText()->PrintLine();
  }
}
'''

BAD_ASSIGN = r'''use Collection;
use FeatA, FeatC;

class BadAssign {
  function : Main(args : String[]) ~ Nil {
    reply : Reply := Models->Count(3);
    reply->GetText()->PrintLine();
  }
}
'''

LIBRARIES = [("feat_a", LIB_A, "collect"), ("feat_b", LIB_B, "collect,feat_a"),
             ("feat_c", LIB_C, "collect,feat_a,feat_b")]

ALL_LIBS = "collect,feat_a,feat_b,feat_c"

PROGRAMS = [("feat_user", USER, ALL_LIBS, ["a1 ECHO:HI",
                                       "a2 ECHO:AGAIN 2",
                                       "a3 <nil>",
                                       "a4 [local:hi]",
                                       "a5 ECHO:X <nil> [local:x]",
                                       "d1 nil",
                                       "b1 ok 2 echo-q",
                                       "b2 error=no description fallback",
                                       "b3 mn",
                                       "b4 ok 3",
                                       "b5 7 ok",
                                       "b6 echo-t",
                                       "b7 true no description",
                                       "c1 size 2.000000 3.000000",
                                       "c1 const 0.500000 0.500000",
                                       "c2 2",
                                       "c3 2 const",
                                       "c4 5.000000 1.000000"]),
            ("typeof_user", TYPEOF_USER, ALL_LIBS, ["is echo", "ECHO:CAST", "not echo"])]

REFUSED = [("private_call", PRIVATE_CALL, ALL_LIBS, "Cannot reference a private method from this context"),
           ("bad_assign", BAD_ASSIGN, ALL_LIBS, "Invalid cast between classes: 'FeatA.Reply' and 'FeatA.Result'")]

PASS = "PASS: virtual, generic and interface types hold across three libraries (three modes)"


MODES = [("default", []), ("--jit=1", ["--jit=1"]), ("--jit=off", ["--jit=off"])]


def fail(msg):
    print("FAIL: %s" % msg)
    sys.exit(1)


def describe(code):
    if code < 0:
        return "died on signal %d" % -code
    return "exit %d" % code


def run(argv, cwd, env, what, expect_ok=True):
    try:
        proc = subprocess.run(argv, cwd=cwd, env=env, timeout=TIMEOUT,
                              stdin=subprocess.DEVNULL,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    except subprocess.TimeoutExpired:
        fail("%s timed out after %ds" % (what, TIMEOUT))
    out = proc.stdout.decode("utf-8", "replace").strip()
    if expect_ok and proc.returncode != 0:
        fail("%s %s\n%s" % (what, describe(proc.returncode), out))
    if not expect_ok and proc.returncode <= 0:
        fail("%s should have failed to compile, got %s\n%s" % (what, describe(proc.returncode), out))
    return out


def main():
    if len(sys.argv) != 2:
        print(__doc__.strip())
        return 2

    bin_dir = os.path.abspath(sys.argv[1])
    obc = os.path.join(bin_dir, "obc" + EXE)
    obr = os.path.join(bin_dir, "obr" + EXE)
    lib_dir = os.path.join(os.path.dirname(bin_dir), "lib")
    for path in (obc, obr):
        if not os.path.isfile(path):
            fail("no %s" % path)
    if not os.path.isdir(lib_dir):
        fail("no library directory at %s" % lib_dir)

    with tempfile.TemporaryDirectory() as work:
        # obc resolves -lib against OBJECK_LIB_PATH, so the generated libraries
        # go into a private copy of lib/ rather than the real deploy tree.
        private_lib = os.path.join(work, "lib")
        os.mkdir(private_lib)
        for name in os.listdir(lib_dir):
            if name.endswith(".obl") or name == "configobjk.ini":
                with open(os.path.join(lib_dir, name), "rb") as src:
                    with open(os.path.join(private_lib, name), "wb") as dst:
                        dst.write(src.read())

        env = dict(os.environ)
        env["OBJECK_LIB_PATH"] = private_lib
        env.pop("OBJECK_JIT_THRESHOLD", None)
        env.pop("OBJECK_JIT_DISABLE", None)

        for name, text, libs in LIBRARIES:
            path = os.path.join(work, name + ".obs")
            with open(path, "w", newline="\n") as handle:
                handle.write(text)
            lib_obl = os.path.join(private_lib, name + ".obl")
            run([obc, "-src", path, "-tar", "lib", "-lib", libs, "-dest", lib_obl], work, env, "library build (%s)" % name)
            if not os.path.isfile(lib_obl) or os.path.getsize(lib_obl) == 0:
                fail("library build (%s) produced no %s.obl" % (name, name))

        for name, text, libs, expected in PROGRAMS:
            path = os.path.join(work, name + ".obs")
            with open(path, "w", newline="\n") as handle:
                handle.write(text)
            prog_obe = os.path.join(work, name + ".obe")
            run([obc, "-src", path, "-lib", libs, "-dest", prog_obe], work, env, "program build (%s)" % name)
            if not os.path.isfile(prog_obe) or os.path.getsize(prog_obe) == 0:
                fail("program build (%s) produced no %s.obe" % (name, name))
            for mode, flags in MODES:
                out = run([obr] + flags + [prog_obe], work, env, "program run (%s, %s)" % (name, mode))
                lines = [l.strip() for l in out.splitlines() if l.strip()]
                if lines != expected:
                    fail("wrong output (%s, %s)\n  expected: %s\n  got:      %s" % (name, mode, expected, lines))

        for name, text, libs, message in REFUSED:
            path = os.path.join(work, name + ".obs")
            with open(path, "w", newline="\n") as handle:
                handle.write(text)
            out = run([obc, "-src", path, "-lib", libs, "-dest", os.path.join(work, name + ".obe")], work, env,
                      "program build (%s)" % name, expect_ok=False)
            if message not in out:
                fail("%s: expected '%s'\n%s" % (name, message, out))

    print(PASS)
    return 0


if __name__ == "__main__":
    sys.exit(main())
