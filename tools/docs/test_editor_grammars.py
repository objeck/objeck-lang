#!/usr/bin/env python3
"""The editor grammars know the contextual words of docs/design/AGENT_SYNTAX.md, and only where they are words
(python tools/docs/test_editor_grammars.py).

'prompt' is a keyword directly before a string and nowhere else, so the grammars must colour 'prompt "..."' and
its holes and must leave a variable, a parameter or a method called 'prompt' alone. 'agent' is a keyword at the
start of a declaration, and 'backend', 'budget', 'steps' and the other setting names are words inside one. The rules' regular
expressions are run here as Python regular expressions, which agree with the editors' engines for these patterns.
Checked: tools/lsp/clients/vscode/syntaxes/objeck.tmLanguage.json (also the source of the site highlighter's word
lists) and tools/lsp/clients/sublime/objeck.sublime-syntax; that the copies in docs/syntax are the same files; that
no plain word list of another editor holds a contextual word; and the Vim and Neovim files, run in vim.
"""
import io
import json
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
VSCODE = os.path.join(ROOT, "tools", "lsp", "clients", "vscode", "syntaxes", "objeck.tmLanguage.json")
SUBLIME = os.path.join(ROOT, "tools", "lsp", "clients", "sublime", "objeck.sublime-syntax")

failures = []


def check(name, cond):
    print("  [%s] %s" % ("PASS" if cond else "FAIL", name))
    if not cond:
        failures.append(name)


def sublime_rules(text, context):
    """The 'match' patterns of one context of the Sublime syntax, as Python regular expressions."""
    body = re.search(r"^  %s:\n((?:    .*\n|\n)*)" % re.escape(context), text, re.M)
    if not body:
        return []
    rules = []
    for raw in re.findall(r"^    - match: (.*)$", body.group(1), re.M):
        raw = raw.strip()
        if raw.startswith("'") and raw.endswith("'"):
            raw = raw[1:-1].replace("''", "'")
        raw = raw.replace("[[:alpha:]_]", "[A-Za-z_]").replace("[[:alnum:]_]", "[A-Za-z0-9_]")
        raw = raw.replace("{{identifier}}", r"\b[A-Za-z_][A-Za-z0-9_]*\b")
        rules.append(re.compile(raw))
    return rules


def prompt_checks(label, begin, hole):
    check("%s: 'prompt' before a string starts a prompt literal" % label, begin.search('p := prompt "Summarise {text}."') is not None)
    check("%s: with no space before the quote" % label, begin.search('F(prompt"x")') is not None)
    check("%s: a variable called prompt is left alone" % label, begin.search('prompt := "x";') is None and begin.search("prompt->Size()") is None)
    check("%s: a longer name is left alone" % label, begin.search('my_prompt "x"') is None and begin.search('prompts "x"') is None)
    typed = hole.search("in {count : Int} bullets")
    check("%s: a typed hole" % label, typed is not None and "count" in typed.groups() and "Int" in typed.groups())
    field = hole.search("read {@note}.")
    check("%s: a hole that names an instance variable" % label, field is not None and "@note" in field.groups())
    check("%s: a doubled brace is not a hole" % label, hole.search('{{"n": 1}}') is None)
    check("%s: an interpolation is not a hole" % label, hole.search("{$name}") is None)
    check("%s: two words are not a hole" % label, hole.search("{user name}") is None)


def model_checks(label, head, sample, observe, infer, using):
    found = head.search("model Rain(p : Float) ~ Bool {")
    check("%s: a model declaration" % label, found is not None and found.group(1) == "model" and found.group(2) == "Rain")
    check("%s: a model without parameters, indented" % label, head.search("  model Coin ~ Bool {") is not None)
    check("%s: a variable called model is left alone" % label, head.search("    model := 3;") is None and head.search("model->Run();") is None)
    check("%s: 'model' in the middle of a line is left alone" % label, head.search("x := model Rain(1) {") is None)
    check("%s: 'sample' before a distribution" % label, sample.search("rain := sample Bernoulli(p);") is not None)
    check("%s: 'sample' before a qualified distribution" % label, sample.search("x := sample System.AI.Normal(0.0, 1.0);") is not None)
    check("%s: a variable called sample is left alone" % label, sample.search("sample := 3;") is None and sample.search("sample->Size();") is None and sample.search("x := sample + 1;") is None)
    check("%s: 'observe' before a condition" % label, observe.search("    observe rain | sprinkler;") is not None)
    check("%s: 'observe' before a value" % label, observe.search("\tobserve 3.5 ~ Normal(x, 1.0);") is not None)
    check("%s: a variable called observe is left alone" % label, observe.search("    observe := 3;") is None and observe.search("    observe->Add(1);") is None)
    check("%s: 'infer' before a model" % label, infer.search("posterior := infer Rain(0.2) using enumerate();") is not None)
    check("%s: a variable called infer is left alone" % label, infer.search("infer := 3;") is None and infer.search("infer->Run();") is None)
    found = using.search("infer Rain(0.2) using importance(10000, 42);")
    check("%s: 'using' and its method" % label, found is not None and found.group(1) == "using" and found.group(2) == "importance")
    check("%s: the plain 'using' statement is left alone" % label, using.search("using(w := Open()) {") is None)


def agent_checks(label, head, settings, limits, budget):
    found = head.search("agent Helper(script : Vector<AgentReply>) {")
    check("%s: an agent declaration" % label, found is not None and found.group(1) == "agent" and found.group(2) == "Helper")
    check("%s: an agent declaration without parameters, indented" % label, head.search("  agent Plain {") is not None)
    check("%s: a variable called agent is left alone" % label, head.search("    agent := 3;") is None and head.search('agent->Run("x");') is None)
    check("%s: a call of a function called agent is left alone" % label, head.search("    agent(budget, tools)->PrintLine();") is None)
    check("%s: 'agent' in the middle of a line is left alone" % label, head.search("x := agent Helper {") is None)
    check("%s: a setting name before ':'" % label, settings.search("  backend : ScriptedBackend->New(script);") is not None and
          settings.search("  tools : Tools;") is not None)
    check("%s: a setting name that is assigned is a variable" % label, settings.search("  tools := 3;") is None)
    check("%s: a limit name before ':'" % label, limits.search("budget { steps : 8; }") is not None and limits.search("tool_calls : 20;") is not None)
    check("%s: 'budget' before '{'" % label, budget.search("  budget { steps : 8; }") is not None and budget.search("  budget := 3;") is None)


CONTEXTUAL = ("prompt", "agent", "model", "infer", "sample", "observe", "json", "match", "is", "using", "assert")

# where each editor keeps a plain word list (a regular expression whose group 1 is one listed word)
PLAIN_LISTS = {
    "docs/syntax/geany/filetypes.Objeck.conf": r"^(?:primary|secondary)=[^\n]*",
    "docs/syntax/notepadxx/objeck.xml": r'<Keywords name="Keywords\d">([^<]*)</Keywords>',
    "docs/syntax/lite-xl/language_objeck.lua": r'\["(\w+)"\]\s*=\s*"(?:keyword|keyword2)"',
    "docs/syntax/objeck.plist": r"<string>(\w+)</string>",
    "docs/syntax/objeck-syntax.php": r"'KEYWORDS' => array\([^\n]*",
    "docs/syntax/kate/objeck.xml": r"<item>(\w+)</item>",
    "docs/syntax/jedit/objeck.xml": r"<KEYWORD\d>(\w+)</KEYWORD\d>",
    "docs/syntax/objeck.lang": r"<keyword>(\w+)</keyword>",
    "docs/syntax/textadept/objeck.lua": r"(?s:word_match\{(.*?)\})",
    "docs/syntax/emacs/objeck-mode.el": r'\(\w+-keywords \'\(([^)]*)\)',
    "tools/lsp/clients/emacs/objeck-mode.el": r'\(\(?\w+ \'\(([^)]*)\)',
}


def plain_list_checks():
    """No editor puts a contextual word in a plain word list, and the reserved words record and readonly are in each."""
    for rel, pattern in sorted(PLAIN_LISTS.items()):
        with io.open(os.path.join(ROOT, rel), encoding="utf-8") as f:
            text = f.read()
        words = set()
        for found in re.finditer(pattern, text, re.M):
            words.update(re.findall(r"[A-Za-z_]\w*", found.group(found.lastindex or 0)))
        check("%s: no contextual word in a plain word list" % rel, not (words & set(CONTEXTUAL)))
        check("%s: the reserved words record and readonly are listed" % rel, {"record", "readonly"} <= words)


def mirror_checks():
    """The copies shipped in docs/syntax are the reference grammars."""
    for copy, original in (("docs/syntax/vscode/syntaxes/objeck.tmLanguage.json", "tools/lsp/clients/vscode/syntaxes/objeck.tmLanguage.json"),
                           ("docs/syntax/sublime/objeck.sublime-syntax", "tools/lsp/clients/sublime/objeck.sublime-syntax")):
        with io.open(os.path.join(ROOT, copy), encoding="utf-8") as a, io.open(os.path.join(ROOT, original), encoding="utf-8") as b:
            mine, theirs = a.read(), b.read()
            check("%s is the reference grammar" % copy, mine == theirs or mine.replace("\t", "  ") == theirs.replace("\t", "  "))


VIM_SAMPLE = """class Weather : json { }
class Foo {
  model Coin(p : Float) ~ Bool {
    b := sample Bernoulli(p);
    observe (b + 1.0) ~ Normal(m, s);
    observe b;
    sample := 1;
    observe := 2;
    observe->Add(1);
  }
  agent Helper(script : Vector<AgentReply>) {
    backend : ScriptedBackend->New(script);
    tools := 3;
    budget { steps : 8; }
    instructions : prompt "Hi {name} {count : Int} {{lit}} {$x}";
  }
  function : Main() ~ Nil {
    x := infer Coin(0.5) using enumerate();
    model := 3;
    infer->Size();
    my_model Name;
    agent_count := 4;
    prompt := "x";
    prompt->Size();
    steps : 3;
    agent := 3;
  }
}
"""

VIM_DUMP = r"""set nocompatible
syntax on
execute 'source ' . $SYNFILE
let out = []
for l in range(1, line('$'))
  let s = getline(l)
  let runs = []
  let prev = ''
  let cur = ''
  for c in range(1, len(s))
    let n = synIDattr(synID(l, c, 1), 'name')
    if n !=# prev
      if prev !=# '' | call add(runs, prev . '[' . cur . ']') | endif
      let prev = n
      let cur = ''
    endif
    let cur .= s[c-1]
  endfor
  if prev !=# '' | call add(runs, prev . '[' . cur . ']') | endif
  call add(out, join(runs, ' '))
endfor
call writefile(out, $OUTF)
qa!
"""


def vim_checks():
    """The Vim and Neovim syntax files, run in Vim itself (skipped when no vim is installed)."""
    import shutil
    import subprocess
    import tempfile
    vim = shutil.which("vim")
    if not vim:
        print("  [SKIP] Vim syntax files: no vim on PATH")
        return
    files = (("docs/syntax/vim/objeck.vim", "objeckControl", "objeckDecl"),
             ("tools/lsp/clients/vim/syntax/objeck.vim", "objeckControl", "objeckDecl"),
             ("tools/lsp/clients/neovim/objeck.vim", "objeckKeyword", "objeckDeclaration"))
    with tempfile.TemporaryDirectory() as tmp:
        for name, text in (("sample.obs", VIM_SAMPLE), ("dump.vim", VIM_DUMP)):
            with io.open(os.path.join(tmp, name), "w", encoding="utf-8", newline="\n") as f:
                f.write(text)
        for rel, control, decl in files:
            out = os.path.join(tmp, "out.txt")
            env = dict(os.environ, SYNFILE=os.path.join(ROOT, rel).replace("\\", "/"), OUTF=out.replace("\\", "/"))
            if os.path.exists(out):
                os.remove(out)
            subprocess.run([vim, "-es", "-u", "NONE", "-N", "-S", os.path.join(tmp, "dump.vim").replace("\\", "/"), os.path.join(tmp, "sample.obs").replace("\\", "/")],
                           env=env, timeout=60, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            if not os.path.exists(out):
                check("%s: runs in vim" % rel, False)
                continue
            with io.open(out, encoding="utf-8") as f:
                lines = f.read().split("\n")
            check("%s: class Name : json" % rel, "%s[json]" % decl in lines[0])
            check("%s: a model declaration" % rel, lines[2].startswith("%s[model]" % decl))
            check("%s: sample, observe" % rel, "%s[sample]" % control in lines[3] and "%s[observe]" % control in lines[4] and "%s[observe]" % control in lines[5])
            check("%s: a variable called sample or observe is left alone" % rel, all("[sample]" not in lines[i] and "[observe]" not in lines[i] for i in (6, 7, 8)))
            check("%s: an agent declaration" % rel, lines[10].startswith("%s[agent]" % decl))
            check("%s: agent setting and limit names inside the braces" % rel, "objeckAgentSetting[backend]" in lines[11] and "objeckAgentSetting[budget]" in lines[13] and "objeckAgentLimit[steps]" in lines[13])
            check("%s: an assigned setting name is left alone" % rel, "[tools]" not in lines[12])
            check("%s: a prompt literal and its holes" % rel, "%s[prompt]" % control in lines[14] and "objeckPromptHole[{name}]" in lines[14] and "objeckPromptHole[{count : Int}]" in lines[14] and "objeckPromptBrace[{{]" in lines[14])
            check("%s: infer and its method" % rel, "%s[infer]" % control in lines[17] and "objeckInferMethod[enumerate]" in lines[17])
            check("%s: model, infer, prompt, agent as names are left alone" % rel,
                  all(("[model]" not in lines[i] and "[infer]" not in lines[i] and "[prompt]" not in lines[i] and "[agent]" not in lines[i] and "[steps]" not in lines[i]) for i in range(18, 26)))


def main():
    with io.open(VSCODE, encoding="utf-8") as f:
        grammar = json.load(f)
    repo = grammar["repository"]
    order = [p["include"] for p in grammar["patterns"]]

    check("VS Code: prompt literals are tried before plain strings",
          "#prompt-literals" in order and order.index("#prompt-literals") < order.index("#strings"))
    literal = repo.get("prompt-literals", {})
    holes = [re.compile(p["match"]) for p in literal.get("patterns", []) if "captures" in p]
    if literal.get("begin") and holes:
        prompt_checks("VS Code", re.compile(literal["begin"]), holes[0])
    else:
        check("VS Code: the prompt literal rule exists", False)

    # the site highlighter takes its keywords from this grammar's plain word lists: a contextual word must not be in one
    words = set()
    for rule in repo.values():
        for pattern in rule.get("patterns", []):
            listed = re.match(r"\\b\(([\w|]+)\)\\b$", pattern.get("match", ""))
            if listed:
                words.update(listed.group(1).split("|"))
    check("VS Code: 'prompt' and 'agent' are in no plain keyword list", "prompt" not in words and "agent" not in words)

    declaration = repo.get("agent-declarations", {})
    braces = [re.compile(p["match"]) for p in repo.get("agent-braces", {}).get("patterns", []) if "match" in p]
    if declaration.get("begin") and len(braces) == 3:
        agent_checks("VS Code", re.compile(declaration["begin"]), braces[0], braces[2], braces[1])
        check("VS Code: agent declarations are tried before the general rules",
              "#agent-declarations" in order and order.index("#agent-declarations") < order.index("#entities"))
    else:
        check("VS Code: the agent declaration rules exist", False)

    model_rules = repo.get("model-declarations", {}).get("patterns", [])
    wanted = [r"^\s*(model)", r"(sample)", r"(observe)", r"(infer)", r"(using)"]
    found_rules = [next((re.compile(r["match"]) for r in model_rules if "match" in r and w in r["match"]), None) for w in wanted]
    if all(found_rules):
        model_checks("VS Code", *found_rules)
        check("VS Code: model declarations are tried before the general rules",
              "#model-declarations" in order and order.index("#model-declarations") < order.index("#entities"))
        check("VS Code: 'model', 'sample', 'observe' and 'infer' are in no plain keyword list",
              not ({"model", "sample", "observe", "infer"} & set(words)))
    else:
        check("VS Code: the model rules exist", False)

    with io.open(SUBLIME, encoding="utf-8") as f:
        sublime = f.read()
    main_rules = sublime_rules(sublime, "main")
    heads = [r for r in main_rules if "(agent)" in r.pattern]
    body = sublime_rules(sublime, "agent_body")
    named = [r for r in body if "backend|instructions" in r.pattern]
    limited = [r for r in body if "steps|tokens" in r.pattern]
    budgeted = [r for r in body if "(budget)" in r.pattern]
    if heads and named and limited and budgeted:
        agent_checks("Sublime", heads[0], named[0], limited[0], budgeted[0])
    else:
        check("Sublime: the agent declaration rules exist", False)
    pieces = [next((r for r in main_rules if w in r.pattern), None) for w in (r"^\s*(model)", r"\b(sample)", r"^\s*(observe)", r"\b(infer)", r"\b(using)\s+(importance")]
    if all(pieces):
        model_checks("Sublime", *pieces)
    else:
        check("Sublime: the model rules exist", False)
    begins = [r for r in main_rules if r.pattern.startswith(r"\b(prompt)")]
    string_rules = sublime_rules(sublime, "prompt_string")
    holes = [r for r in string_rules if "String|Int|Float|Bool|Char|Byte" in r.pattern]
    if begins and holes:
        prompt_checks("Sublime", begins[0], holes[0])
        plain = [i for i, r in enumerate(main_rules) if r.pattern == '"']
        check("Sublime: prompt literals are tried before plain strings", bool(plain) and main_rules.index(begins[0]) < plain[0])
    else:
        check("Sublime: the prompt literal rule exists", False)

    plain_list_checks()
    mirror_checks()
    vim_checks()

    if failures:
        print("FAIL: %d check(s) failed" % len(failures))
        return 1
    print("PASS: editor grammars")
    return 0


if __name__ == "__main__":
    sys.exit(main())
