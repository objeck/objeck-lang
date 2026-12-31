# Objeck Language Features

Guide to Objeck's language features with examples. Each section is implemented in the
current master unless it says otherwise; the design notes it links to give the rationale,
the alternatives rejected and the known gaps. The language features added in v2026.10.1
(named arguments, `ref` parameters, array literals with expressions, jagged arrays,
method-level generics, `System.Error` with `try`/`on`/`finally`) each ship with a
`programs/regression/<feature>*.obs` test and `bad_<feature>_*.obs` negative tests; to
check one, compile and run it with `obc -src <file> -dest t.obe && obr t.obe`, and again
with `obr --jit=off t.obe`.

## Table of Contents
- [Object-Oriented Programming](#oop)
- [Functional Programming](#functional)
- [Probabilistic Models](#models)
- [Integer Arithmetic](#integers)
- [Strings & Formatting](#strings)
- [Platform Support](#platform)

---

<a name="oop"></a>

## Object-Oriented Programming

### Inheritance
```ruby
class Triangle from Shape {
  New() {
    Parent();
  }
}
```

### Interfaces
```ruby
class Triangle from Shape implements Color {
  New() {
    Parent();
  }

  method : public : GetRgb() ~ Int {
    return 0xadd8e6;
  }
}

interface Color {
  method : virtual : public : GetRgb() ~ Int;
}
```

### Field Accessors

`@x : get : T` writes the getter and `@x : get set : T` the getter and the setter;
`get` and `set` are contextual words (a type named `get` is still a type), and a comma
list shares the modifier. The getter is `Get` plus the field in PascalCase (the 2,000
hand-written accessors in the libraries and examples follow this: `input_tokens` is
`GetInputTokens`, `capacity` is `GetCapacity`); a `Bool` is `Is` plus the name, a
leading `is_` or `has_` is the prefix itself (`is_error` is `IsError`, `has_uses` is
`HasUses`); the setter is `Set` plus the name without `is_`/`has_`. A method of the
same name written by hand wins. Instance fields of a class only.

```ruby
# before
@input_tokens : Int;
method : public : GetInputTokens() ~ Int { return @input_tokens; }
@model : String;
method : public : GetModel() ~ String { return @model; }
method : public : SetModel(value : String) ~ Nil { @model := value; }
# after
@input_tokens : get : Int;
@model : get set : String;
```
Test: `field_accessors`. A doc comment before the field is the doc comment of its
accessors: code_doc lists them (`GetInputTokens`, `SetModel`, ...) and
`doc_coverage.py` counts them.

### Constructor Field Promotion

In a constructor, a parameter written `@name` where the class has **already declared**
the field `@name` fills that field: the parameter is `name` (and the argument's name
for a named call), and the body starts with `@name := name` (after a leading
`Parent(..)`). Defaults and named arguments work as for any parameter. A `@name`
parameter with no field of that name is unchanged (the older style in
`programs/tests/prgm10.obs`). Before this, `New(@a : Int) {}` made a parameter that
shadowed the field, and the field stayed 0.

```ruby
# before
class Point {
  @x : Int;
  @y : Int;
  New(x : Int, y : Int) { @x := x; @y := y; }
}
# after
class Point {
  @x : Int;
  @y : Int;
  New(@x : Int, @y : Int) {}
}
```
Test: `ctor_field_promotion`.


### Default and Named Arguments
Trailing parameters can have default values. An argument can be passed by name,
`name: value`, after any positional ones. Named arguments may come in any order,
and they may skip any parameter that has a default, not just the trailing ones:
```ruby
function : Train(data : Int[], epochs : Int := 10, rate : Float := 0.01, verbose : Bool := false) ~ Nil { ... }

Train(data);                        # every default
Train(data, verbose: true);         # skip epochs and rate
Train(data, rate: 0.1, epochs: 50); # any order
Point->New(y: 2, x: 1);             # constructors too
```
Arguments are evaluated in the order written. Named arguments work for the
functions, methods and constructors of the program being compiled, and for those
of libraries, which record their parameter names:
```ruby
"abc"->Pad(num: 2, char: '*', is_left: true);  # "**abc"
Int->Clamp(value: v, min: 0, max: 10);
```
Virtual methods, function values and calls on a primitive value (`v->Clamp(...)`)
do not take them: a call that tries is a compile error, never a silent positional
call. A library's parameter names are part of its API. See
[NAMED_ARGUMENTS_DESIGN.md](NAMED_ARGUMENTS_DESIGN.md).

### Reference Parameters
A `ref` parameter lets a function change its caller's variable. The call site
says `ref` too, so a reader sees which arguments a call may change:
```ruby
function : Swap(ref a : Int, ref b : Int) ~ Nil { t := a; a := b; b := t; }
function : Divmod(a : Int, b : Int, ref remainder : Int) ~ Int { remainder := a % b; return a / b; }

Swap(ref x, ref y);
q := Divmod(17, 5, ref r);   # q is 3, r is 2
```
The value is copied in and copied back after the statement, as Swift's `inout`
is. A local, a parameter or a field can be passed. A call with `ref` arguments is
a statement of its own or the right side of an assignment. See
[REFERENCE_PARAMETERS_DESIGN.md](REFERENCE_PARAMETERS_DESIGN.md).

### Array Literals
An array literal can hold expressions as well as constants; it is built when it is
evaluated, the elements in the order written. Objects of several classes make a
`Base[]`, and primitives among objects are boxed:
```ruby
x := 3;
squares := [x, x * x, Square(x + 1)];  # Int[]
row := ["id", x, 2.5, true];           # Base[]: String, IntRef, FloatRef, BoolRef
PrintEach([name, title->ToUpper()]);   # the variadic idiom: an array at the call site
```

#### Collection literals

An array literal takes the type of its target when the target is a `Vector`,
`CompareVector`, `IntVector` or `FloatVector` (a declaration or assignment target
or a `return`): it is the array those classes' constructors already accept, so the
`->New(..)<T>` and an `AddBack` per element are not written.

```ruby
# before
v := Vector->New()<IntRef>;
v->AddBack(IntRef->New(1));
v->AddBack(IntRef->New(2));
# after
v : Vector<IntRef> := [IntRef->New(1), IntRef->New(2)];
nums : IntVector := [4, 5, 6];
```

It is exactly `Vector->New([..])<IntRef>`; elements of the wrong type give that
call's error. For a `Vector` or `CompareVector` of a holder, the numbers of the literal
are boxed as that holder, by the rule that boxes an argument:
`v : Vector<IntRef> := [1, n, n + 1];` is `[IntRef->New(1), IntRef->New(n), ...]`, a
`Float` for an `IntRef` is truncated as `r : IntRef := 2.75;` is, and a `Bool` is boxed
only as a `BoolRef` (`[1, true]` for a `Vector<IntRef>` is an error at the literal).
For a `Vector` of function values, an element that names a function is a method
reference: `steps : Vector<Func2Ref<String, String>> := [Text->Upper, Text->Twice];`. The literal is not typed by a call argument (overloads are chosen
before a target is known): assign it to a typed variable first. A map has its own
literal, `{key: value, ...}` (see Map literals). Test: `collection_literals`.

### Jagged Arrays
`T[][]` is an array of `T[]` rows of any length, at any depth:
```ruby
rows := Int[]->New[3];               # three rows, each Nil until set
rows[0] := [1, 2, 3];
rows[1] := Int->New[5];
rows[2] := [x, y];
total := rows[0][1] + rows[2][0];     # rows[i] is an Int[]; rows[i][j] an Int
triangle := [[1], [1, 1], [1, 2, 1]]; # a ragged literal is an Int[][]

function : Sum(rows : Int[][]) ~ Int { ... }
```
See [JAGGED_ARRAYS_DESIGN.md](JAGGED_ARRAYS_DESIGN.md).

### The binding type test

`if(value is Type name) { ... }` runs the block when the value is a `Type` (or a
subclass, or a class that implements it), with `name` bound to the value as that type:
```ruby
# before
if(part->TypeOf(TextPart)) {
  text_part := part->As(TextPart);
  json->Insert("text", text_part->GetText());
}
else if(part->TypeOf(ImagePart)) {
  image_part := part->As(ImagePart);
  json->Insert("pixels", image_part->Pixels());
};

# after
if(part is TextPart p) {
  json->Insert("text", p->GetText());
}
else if(part is ImagePart p) {
  json->Insert("pixels", p->Pixels());
};
```
The name belongs to the block (each branch can reuse it; it is not visible in `else` or
after the `if`) and is declared as `name : Type` is. The test is the whole condition of
the `if`. A value that is more than a variable (`items->Get(i) is TextPart t`) is
evaluated once. Nil is of no type: the test is false, where a bare `Nil->TypeOf(T)` is a
runtime error. It compiles to `if(value <> Nil & value->TypeOf(Type)) { name :=
value->As(Type); ... }`. `is` is a keyword only in this position. Tests:
`type_test_binding`, `bad_type_test_*`.
### JSON literals

`json{ ... }` builds a `Data.JSON.JsonElement` where it is written (link the `json`
library):
```ruby
# before
request := JsonElement->New(JsonElement->JsonType->OBJECT);
request->Insert("model", model);
request->Insert("max_tokens", max_tokens);
messages := JsonElement->New(JsonElement->JsonType->ARRAY);
user := JsonElement->New(JsonElement->JsonType->OBJECT);
user->Insert("role", "user");
user->Insert("content", prompt);
messages->Add(user);
request->Insert("messages", messages);
request->Insert("stop", JsonElement->New(JsonElement->JsonType->NULL));

# after
request := json{
  "model": model,
  "max_tokens": max_tokens,
  "messages": [{"role": "user", "content": prompt}],
  "stop": Nil
};
request->ToString()->PrintLine();
# {"max_tokens":256,"messages":[{"content":"Hi","role":"user"}],"model":"m-1","stop":null}
```
A member's name is any String expression. A value is any expression `JsonElement` has an
`Insert` for (a String, Int, Float, Bool or JsonElement), a nested `{ }` or `[ ]`, or
`Nil` for null; names and values are evaluated once, in the order written. Anything else
is a compile error at the value: `The value of a JSON member is a String, Int, Float,
Bool, Nil, JsonElement, or a nested { } or [ ]; this one is Collection.Vector`. A holder
(`IntRef`, `FloatRef`, `BoolRef`) is unboxed, as it is for any `Insert`. The literal is an
object at the top; an array is written inside one or built with `JsonElement->New`. It
compiles to the `New`, `Insert` and `Add` calls shown above. `json` is a keyword only
before `{`. Tests: `json_literal`, `bad_json_literal_*`.
### Map literals

`{key: value, ...}` builds a map where it is written. Its type comes from its target: a
declared variable or field, an assignment, or a `return`:
```ruby
# before
status := Map->New()<IntRef, String>;
status->Insert(200, "OK");
status->Insert(404, "Not Found");
status->Insert(500, "Server Error");

# after
status : Map<IntRef, String> := {200: "OK", 404: "Not Found", 500: "Server Error"};
status->Find(404)->PrintLine();   # Not Found

function : Limits() ~ Hash<String, FloatRef> {
  return {"low": 0.25, "high": 4.0};
}
@cache := {};                      # the empty map, of the field's type
```
The targets are `Map`, `Hash`, `OrderedHash`, `MultiMap`, `MultiHash`, `BiMap` and
`IntMap`. Each entry is an `Insert(key, value)` in the order written, so keys and values
are checked and boxed as `Insert` does; an entry of the wrong type is an error at the
entry (`An entry of this map literal is String: IntRef; this one is String: String`),
and the same constant key twice is an error for a map that keeps one value per key. With
no typed target (an inferred `m := {...}`, an argument, inside `?` or after `??`) the
literal has no type and the compiler says to declare one. A constructor call that is an
entry's value takes its type arguments from the map's value type:
`groups : Map<String, Vector<IntRef>> := {"evens": Vector->New(), "odds": Vector->New()};`. Tests: `map_literal`, `bad_map_literal_*`.
### match, and select as a value

`match` picks an arm by the value of its subject. Used as a value, each arm is an
expression; used as a statement, each arm is a block. Patterns are what `select` labels
are (integers, characters, strings, enum items), `|` joins several, and `other` takes
the rest:
```ruby
enum Color { Red, Green, Blue }

# before
function : Name(c : Color) ~ String {
  select(c) {
    label Color->Red: { return "red"; }
    label Color->Green: { return "green"; }
    label Color->Blue: { return "blue"; }
  };
  return "";
}

# after
function : Name(c : Color) ~ String {
  return match c { Color->Red => "red", Color->Green => "green", Color->Blue => "blue" };
}

match c {                               # the statement form
  Color->Red | Color->Green => { "warm"->PrintLine(); }
  Color->Blue => { "cool"->PrintLine(); }
};
```
On an enum, every pattern must be an item of that enum, and without `other` the patterns
must name every item. Leaving `Green` and `Blue` out of the first example is a compile
error at the `match`:
```
This 'match' does not cover every item of 'Color', missing: Green, Blue
	Add an arm for each missing item, or an 'other' arm.
```
so adding an item to an enum points at every `match` that has to change. A value form on
an Int, Char or String needs `other`; its arms agree in type as the branches of `?` do
(an Int arm and a Float arm are an error, not a conversion). `select` is a value too,
with its own spelling: `select(n) { label 0: "none"  label 1: "one"  label 2, 3: "few"
other: "many" }`.

The subject is evaluated once and only the arm taken is evaluated, where the expression
stands: inside `&`, `?` or a loop condition a `match` runs only when it is reached. It
compiles to the `select` statement it stands for (a dense table stays a jump table).
`match` is a keyword only before its subject, which starts with a name on the same line
(`match kind {`, `match item->GetKind() {`), a number, character, string or `-`, each with the
`{` of the arms before the statement ends (`match 1 {`, `match "ab"->Size() {`, `match -1 {`), or a
parenthesis whose `)` is followed by the `{` (`match (a + b) {`); elsewhere it is an ordinary
name, so `match(x);` and `if(match(x)) {` call a method named `match`, `match - 1` subtracts
from a variable of that name (also as the end of a statement written without its `;`, with an
`if` or a loop on the next line), and a `match` that ends a line is that variable, whatever
starts the next line. A subject that starts
with a parenthesis and goes on after it is written inside one pair (`match ((a) + b) {`). A method whose last
statement is a `match` statement still needs `other` or a `return` after it, as after a
`select`. Tests: `match_value`, `match_statement`, `select_value`, `bad_match_*`.

### Type Inference
```ruby
value := "Hello World!";
value->Size()->PrintLine();
```

### Variable Scope
A local belongs to the block it is declared in, from its declaration to the end of
that block. Within one block a name is declared once; the parameters of a method and
the locals of its body are one block. A nested block (the body of an `if`, a loop, a
`select` label, a lambda) may declare a name that an enclosing block already has: the
block's own variable hides the outer one until the block ends, and the outer one is
unchanged. A loop variable is a declaration in the loop's block:
```ruby
k := items->Size() - 1;      # an Int
each(k : names) {            # the loop's own k, 0 to names->Size() - 1
  names[k]->PrintLine();
};
k->PrintLine();              # still items->Size() - 1

n : Int := 3;
if(n = 3) {
  n : String := "three";     # hides the Int for this block
  n->Size()->PrintLine();    # 5
};
n->PrintLine();              # 3
```
`x := value` declares `x` only when no enclosing block has one; otherwise it assigns to
the nearest. To hide an outer name, declare the inner one with its type. Declaring a
name twice in one block is the error `Variable already defined in this scope`. Tests:
`block_local_shadowing`, `bad_local_redeclared_in_block`, `bad_local_redeclares_parameter`.

### A variable with the name of a class

A parameter, a local or a loop variable may have the name of a class or an enum. Each place a name can
stand has one meaning:

| Written | `Name` is |
|---|---|
| `Name->Method(..)` | the variable, if one is in scope, whatever its type; otherwise the class |
| `Name->New(..)`, `Name->New[n]` | the class |
| `Name->ITEM` (no parentheses: an enum item or a constant) | the enum or the class |
| `Name->F` or `Name->F(Int) ~ Int`, a function reference | the class |
| `Name` as a type: a declaration, `->As(Name)`, `->TypeOf(Name)`, `is Name` | the class or enum |
| `Bundle.Name->...` | the class: a variable has no bundle |
| `Method(..)`, with nothing before it, inside `Name` | no name at all: a call in the current class |

The first row is the same in a lambda (a captured variable or a field), in `"{$Name->Method()}"`, for a
`ref` parameter and along a chain. If the variable's type has no such method, that is a compile error, and it
says that the name is the variable; the class is not tried:
```ruby
class Named {
  New() { }
  function : public : Stat() ~ String { return "static"; }
}

function : Use(Named : Int) ~ Nil {
  Named->ToString()->PrintLine();   # the Int's
  Named->New();                     # a new object of the class
  Named->Stat();                    # error: 'Named' is the variable (Int) here, not the class 'Named'
}
```
`New(..)` on a variable whose name is not a class is an error too: an object is made from a class. Such a
variable can be used only before `->`. Read or assigned by itself, or before `->As(..)` and `->TypeOf(..)`, it is
the error `Variable 'Named' already used to define a class`; only `"{$Named}"` and a lambda that captured it
read the variable's value. Tests: `variable_named_like_class_test`, `bad_variable_named_like_class_int`,
`bad_variable_named_like_class_string`, `bad_variable_named_like_class_lambda`, `bad_new_on_variable`.

### Nil-guard and bail

`x := E ?? return V;` (also `?? break;` and `?? continue;`) leaves when `E` is `Nil`, and
otherwise binds `x` to the value. The block form `x := E ?? { ...; return V };`, and `x ?? { ...; return };`
for a variable you already have, run a block that must end in `return`, `break`, `continue`
or `Runtime->Exit(..)` (a block that can fall through would leave `x` Nil, so it is an error).
It is only a spelling of `x := E;` followed by `if(x = Nil) { ... }`; the value form
`a ?? b` is unchanged. The guard belongs to an assignment or declaration statement, not to an
argument. The target may be an array element, `cells[i] := E ?? return;`: the guard tests that
element, and `E` and `i` are evaluated once.

```ruby
# before
x := Find(v, i);
if(x = Nil) { return -1; };
return x->Get();
# after
x := Find(v, i) ?? return -1;
return x->Get();
```
Test: `nil_guard`, `nil_guard_element`, `bad_nil_guard_*`.


### Nil Safety
`value->TypeOf(Type)` is false when the value is `Nil` (Nil is of no type), and
`Nil->As(Type)` is `Nil`.

`TypeOf` yields a `Bool`, and calls can follow it: `value->TypeOf(Type)->ToString()`
is `"true"` or `"false"`. It asks about an object; on a number or an enum value it is
a compile error. A cast or a check in parentheses means what it means without them,
and is held to the same rules: `(text->As(Float))->ToString()` is refused as
`text->As(Float)` is.

A class cast that no object can satisfy is a compile error. Any other is checked when
it runs, wherever it stands: on a variable, in the middle of a chain, on an element, on
what a function value returns, on the value of a `?:` or a `??`. An object of another
class raises a `CastError` ("Invalid object cast: 'Thing' to 'Kid'") at the cast, before
the next call; `Nil` passes, and stays `Nil`:
```ruby
order->GetItem()->GetOwner()->As(Player)->Score()   # raises unless the owner is a Player or Nil
```
A conversion that is not written, `player : Player := order->GetOwner()`, is checked the
same way. `try` and `?->` recover from the error like any other.
Test: `chain_cast_checked_test`, `chain_cast_uncaught`, `cast_in_parentheses_checked`.

`?->` calls a method only when the receiver is non-`Nil`, yielding `Nil` instead
of faulting. `??` supplies a value when the left side is `Nil`.

```ruby
# without them
city := Nil;
if(person <> Nil) {
  address := person->GetAddress();
  if(address <> Nil) {
    city := address->GetCity();
  };
};

# with them
city := person?->GetAddress()?->GetCity();

# '??' supplies a default; the right side is evaluated only when needed
name := lookup ?? "(unknown)";
port := config_port ?? ExpensiveDefault();
```

A single `?->` guards the **whole rest of the chain**, so you do not need one at
every step:

```ruby
# both calls are guarded by the one '?->'
text := maybe?->Trim()->ToUpper();
```

A chain that ends in a value type needs `??` to supply the result, since an
`Int` cannot itself be `Nil`:

```ruby
size := maybe?->ToUpper()->Size() ?? -1;
```

For a guarded value -- `Bool`, `Byte`, `Char`, `Int`, `Float`, an enum or a
`consts` value, or such an element of a call's result (`p?->Items()[0]`) -- the
default replaces only a failure: `size` above is `-1` when `maybe` is `Nil` and
`0` when it is `""`, and `p?->Ratio() ?? -1.0` is `0.0` when `Ratio()` returns
`0.0`. For a guarded object, `??` takes the default when the chain failed or
yielded `Nil`.

A default is held to the same types as an assignment. For an array that means
the same element class and number of dimensions: a `Dog[]` is no default for an
`Animal[]`, since a `Cat` written through the result would land in the `Dog[]`.

The receiver of `?->` is something that can be `Nil`. An enum or a `consts` value is
a number, so `tone?->ToString()` is a compile error; write `tone->ToString()`.

Both build on the `Try()`/`Otherwise()` intrinsics, so `a?->b()` is exactly
`a->Try()->b()` and `a ?? b` is `a->Otherwise(b)`. One consequence worth
knowing: `Try()` guards against most runtime errors in the chain, not only a
`Nil` dereference — `a?->Get(999)` yields `Nil` on an out-of-range index rather
than faulting. An invalid object cast is recovered too, in
interpreted and in JIT-compiled code alike — the same program behaves the same
way whether or not the failing method happened to be compiled. A call-stack
overflow (more than `--call-depth` frames, default 16384) is recovered too, as a
`RuntimeError` with the message `call stack bounds have been exceeded`, in interpreted
and in JIT-compiled code: compiled call sites also check the native-stack floor
(v2026.10.2; `core_call_depth_max.obs`).

A guarded call works as a statement too: `t?->Close();` runs `Close()` unless
`t` is `Nil`, and recovers a runtime error inside it. A method that returns
nothing yields `Nil` through the guard.

### Reading a recovered error
After a `?->` recovers, the error it took is recorded for the thread:
```ruby
value := table->Get(key)?->Parse() ?? 0;
if(Runtime->HasError()) {
  kind := Runtime->GetErrorKind();   # NIL_DEREFERENCE, INDEX_OUT_OF_BOUNDS,
                                     # DIVIDE_BY_ZERO, INVALID_CAST, OTHER,
                                     # RAISED (Runtime->Raise)
  "skipped {$key}: {$(Runtime->GetError())}"->ErrorLine();
  Runtime->ClearError();
};
```
A Nil receiver is not an error: `x?->M()` with `x` Nil calls nothing. See
[RECOVERED_ERRORS_DESIGN.md](RECOVERED_ERRORS_DESIGN.md).

### Errors: raise, try, on, finally
An error is an object: `System.Error`, or a subclass of your own.
`Runtime->Raise` raises one; a `try` block catches errors by type, and `finally`
runs on every way out:
```ruby
class ParseError from Error {
  New(message : String) { Parent(message); }
}

try {
  rows := Load(path);
  model := Fit(rows);
}
on(e : ParseError) {
  "bad row: {$(e->GetMessage())}"->ErrorLine();
}
on(e : DivideByZeroError) {
  model := Nil;
}
finally {
  log->Close();
};
```
- `on` clauses are tested in order; an error none of them names is raised again
  after `finally`, so a typed `try` never swallows what it did not ask for.
  `on(e : Error)` takes anything.
- The runtime's own errors are `NilError`, `IndexError`, `DivideByZeroError`,
  `CastError` and `RuntimeError` (a failed `Runtime->Assert`, a failing library
  call).
- `Runtime->Raise(e)` in a handler passes the error on. An error raised in a
  handler still runs `finally` first.
- `return`, `break` and `continue` may leave a `try` body or a handler, through
  `finally`; they may not leave `finally` itself.
- `try`, `on` and `finally` are contextual: they can still be used as names.
- `?->` still recovers from any error below a guarded call, and
  `Runtime->GetLastError()` returns the one it took.
- An error nothing catches ends the program with `Unhandled <class>: <message>`.

A method with a `try` block runs interpreted (the JIT compiles its callees), as
one with a `?->` does. `System.Error` carries a message only: `GetMessage()` and
`ToString()`; the recovered kind is read with `Runtime->GetErrorKind()`. See [ERROR_HANDLING_DESIGN.md](ERROR_HANDLING_DESIGN.md).

### Tail calls
A method's call to itself on `@self` in tail position (`Down(); }` or
`return Down();`) is compiled as a jump at `-opt s1` and above, so unbounded
tail recursion runs in constant stack. The transform is skipped for `Main`,
constructors, virtual methods, methods containing `&`/`|`, and methods with a
`Try()` region of their own. A call on another instance of the class is a
real call, and so is any call at `-opt s0`.

### Anonymous Classes
```ruby
interface Greetings {
  method : virtual : public : SayHi() ~ Nil;
}

class Hello {
  function : Main(args : String[]) ~ Nil {
    hey := Base->New() implements Greetings {
      New() {}

      method : public : SayHi() ~ Nil {
        "Hey..."->PrintLine();
      }
    };
  }
}
```

### Reflection
```ruby
klass := "Hello World!"->GetClass();
klass->GetName()->PrintLine();
klass->GetMethodNumber()->PrintLine();
```

### Dependency Injection
```ruby
value := Class->Instance("System.String")->As(String);
value += "510";
value->PrintLine();
```

### Generics
```ruby
map := Collection.Map->New()<IntRef, String>;
map->Insert(415, "San Francisco");
map->Insert(510, "Oakland");
map->Insert(408, "Sunnyvale");
map->ToString()->PrintLine();
```

#### Type-argument inference
A constructor call may leave its type arguments out when the compiler can read them.
It looks in two places, in this order:

1. **The declared type the object is stored into or returned as**, when that is the
   class being constructed: a declared local, a field, an element of an array, the
   method's return type, or the value type of the map whose literal has the call as an
   entry's value (`{"odds": Vector->New()}` for a `Map<String, Vector<IntRef>>`).
2. **The constructor's arguments**, when the constructors that take that many arguments
   agree on what each type parameter is. A primitive argument is held by its class, as
   it is when the type argument is written (`7` for an `IntRef`).

```ruby
class Scores {
  @names : Vector<String>;
  @by_name : Map<String, IntRef>;

  New() {
    @names := Vector->New();                  # Vector<String>, from the field
    @by_name := Map->New();                   # Map<String, IntRef>
  }

  method : public : Best() ~ Pair<String, IntRef> {
    best := Pair->New("", -1);                # Pair<String, IntRef>, from the arguments
    each(name in @names) {
      score := @by_name->Find(name);
      if(score > best->GetSecond()) {
        best := Pair->New(name, score);
      };
    };
    return best;
  }

  method : public : Above(limit : Int) ~ Vector<String> {
    above : Vector<String> := Vector->New();  # from the declared local
    ...
    return above;
  }
}
```

Before, each of those calls repeated a type the line already stated:

```ruby
@names := Vector->New()<String>;
@by_name := Map->New()<String, IntRef>;
best := Pair->New("", IntRef->New(-1))<String, IntRef>;
above := Vector->New()<String>;
```

Both versions are in `programs/regression/generic_inference_before_after.obs`, which
runs them side by side and prints:

```
best and count above 80: sol 96 2
PASS: type-argument inference before and after
```

The compiler only fills in what would have been written, so every check that follows is
the one an explicit call gets: overload resolution, the type parameter's bounds and the
match between the object and where it is stored. Written type arguments mean what they
always did (`Cell->New("text")<Base>` is a `Cell<Base>`), and a declared target is used
before the arguments (`wide : Pair<String, Base> := Pair->New("key", "value");`).

A call is refused, never guessed, when:

| call | reported as |
|---|---|
| `items := Vector->New();` (no declared type, no arguments) | `Generic type mismatch for class 'Collection.Vector': expected 1 type parameter(s), got 0` |
| `anything : Base := Vector->New();` (the target is another class) | the same |
| `Both->New("a", 7)` with `New(first : T, second : T)` | `Cannot infer the type arguments of 'Both': type parameter 'T' is both 'System.String' and 'System.IntRef'` |
| `Slot->New(Nil)` | `Cannot infer the type arguments of 'Slot': no argument gives type parameter 'T' a class` |
| `Tagged->New(words)` with `New(value : T)` and `New(values : Vector<T>)` | `Cannot infer the type arguments of 'Tagged': its constructors make type parameter 'T' both 'Collection.Vector<System.String>' and 'System.String'` |

Each message ends `Write them: Class->New(..)<..>`. No common parent class is looked for,
and one constructor is not preferred over another. A constructor call passed as an
argument (`Take(Vector->New())`) is not inferred from the parameter; write the type
arguments or use a declared local.

#### Type-parameter bounds
A type parameter can require an interface bound (`T : Bound`); a concrete argument
must implement it. Multiple bounds combine with `&`, and a bound may be generic
(F-bounded, e.g. self-comparable):
```ruby
# single bound
class SortedBox<T : Compare> { ... }

# compound bound: T must satisfy BOTH interfaces
class Entry<T : Compare & Stringify> { ... }

# F-bounded: T must be comparable to itself
class Sorter<T : Compare<T>> { ... }
```

#### Variance (`out` / `in`)
Declaration-site variance relaxes the default invariance. A covariant parameter
(`out T`) lets `Producer<Dog>` be used where `Producer<Animal>` is expected; a
contravariant parameter (`in T`) lets `Consumer<Animal>` be used where
`Consumer<Dog>` is expected. Omitting the modifier keeps the safe, invariant
default.
```ruby
class Animal {}
class Dog from Animal { New() { Parent(); } }

class Producer<out T> { @v : T; New() {}  method : public : Get() ~ T { return @v; } }

class Test {
  function : Use(p : Producer<Animal>) ~ Nil {}
  function : Main(args : String[]) ~ Nil {
    pd := Producer->New()<Dog>;
    Use(pd);   # accepted: Producer<Dog> is a Producer<Animal>
  }
}
```

### Generic Methods
A function or method can declare its own type parameters, inferred from the
arguments at each call:
```ruby
function : Max<T : Compare>(values : Vector<T>) ~ T { ... }
function : Swap<T>(a : T[], i : Int, j : Int) ~ Nil { ... }

best := Max(scores);   # scores is a Vector<IntRef>, so best is an IntRef
Swap(names, 0, 2);     # T is String
```
A type parameter takes an object (box primitives as `IntRef`, ...). Library
methods take type parameters too: `Vector`, `List` and `CompareList` have
`Map<R>((H) ~ R)`, so a map can change the element type:
```ruby
lengths := words->Map(\(String) ~ IntRef : (s) => IntRef->New(s->Size()));  # Vector<IntRef>
upper := words->Map(\(s) => s->ToUpper());                                   # R from the body
```
An inferred lambda for a type parameter must return an object. See
[METHOD_GENERICS_DESIGN.md](METHOD_GENERICS_DESIGN.md).

### Type Boxing
A generic class holds objects, so a number in a collection is held by its *holder*
class: `IntRef` for an `Int`, `FloatRef` for a `Float`, `BoolRef` for a `Bool`,
`CharRef` for a `Char`, `ByteRef` for a `Byte`. The compiler moves a value in and out
of its holder for you:

```ruby
list := Collection.List->New()<IntRef>;
list->AddBack(17);
list->AddFront(4);
(list->Back() + list->Front())->PrintLine();
```

```ruby
@counts : Map<String, IntRef>;
@recent : Vector<IntRef>;
@weights : Vector<FloatRef>;

count := 1;
if(@counts->Has(word)) {
  count := @counts->Find(word) + 1;       # unboxed for the '+'
};
@counts->Insert(word, count);             # boxed: IntRef->New(count)
@recent->AddBack(count);
@weights->AddBack(weight);

total := 0.0;
each(i : @recent) {
  total += @recent->Get(i) * @weights->Get(i);   # an IntRef and a FloatRef: Int made Float
};
bins[@recent->Get(i)] += 1;               # an index
return @counts->Find(word);               # returned as an Int
```

Written out by hand, as it had to be where the compiler did not do it:

```ruby
count := @counts->Find(word)->Get() + 1;
@counts->Insert(word, IntRef->New(count));
@recent->AddBack(IntRef->New(count));
@weights->AddBack(FloatRef->New(weight));
total += @recent->Get(i)->Get()->As(Float) * @weights->Get(i)->Get();
bins[@recent->Get(i)->Get()] += 1;
return @counts->Find(word)->Get();
```

Both versions are in `programs/regression/boxing_before_after.obs`, which runs them
side by side and prints:

```
red 3, weighted 15.750000, seen once 3
PASS: boxing before and after
```

The rules:

1. **Boxing.** A primitive where a holder is wanted is `Holder->New(value)`. It is
   allowed exactly when the primitive could be assigned to the holder's own primitive:
   `Byte`, `Char`, `Int` and `Float` convert among themselves, and a `Bool` is only a
   `Bool`. So `r : FloatRef := 3;` holds 3.0, `r : IntRef := 2.75;` holds 2 (as
   `i : Int := 2.75;` does), and `r : BoolRef := 1;` is an error.
2. **Unboxing.** A holder where a primitive is wanted is `holder->Get()`, followed by
   the same conversion: an `IntRef` for a `Float` is the `Int` made a `Float`, a
   `FloatRef` for an `Int` is truncated, and a `BoolRef` is never a number. It applies to
   an assignment, a `return`, an argument (of a method, a function or a function value),
   an operand of a calculation, an array index, a `select` and a condition
   (`if(flags->Get(i))`). Boxing also applies to the numbers of a collection literal for a
   `Vector` of a holder (`v : Vector<IntRef> := [1, 2, 3];`).
3. **The value unboxed is the one the expression ends in**: for
   `order->Lines()->Get(0)` it is what `Get(0)` returned.
4. **Overloads.** A parameter is matched best by an argument of its type, then by one
   that converts to it (`Int` for `Float`), then by one that is boxed or unboxed to it
   (`Int` and `IntRef`), then by one that is converted and boxed or unboxed (`Int` and
   `FloatRef`). The method that is called fits every argument at least as well as each
   other method does; the order the methods are declared in does not matter.

   ```ruby
   function : Show(v : IntRef) ~ Nil { ... }
   function : Show(v : Float) ~ Nil { ... }

   Show(3.5);              # Show(Float): its own type
   Show(3);                # Show(Float): an Int converts before it is boxed
   Show(IntRef->New(3));   # Show(IntRef)
   ```

   When no method is the best the call is refused; write the conversion to choose:

   ```ruby
   function : Pick(a : IntRef, b : Int) ~ String { ... }
   function : Pick(a : Int, b : IntRef) ~ String { ... }

   Pick(1, 2);               # error: Ambiguous function/method call: 'Pick(..)' boxes or
                             #        unboxes an argument to fit, and more than one method
                             #        fits as well
   Pick(IntRef->New(1), 2);  # the first
   ```
5. **A holder is still an object where an object is wanted.** `r : IntRef :=
   list->Get(0);` stores the holder itself, `r = Nil` compares it with `Nil`, and
   `each(value in ints)` gives the holders. A holder that is `Nil` has no value:
   unboxing it is the run-time error calling `Get()` on it is
   (`counts->Find("missing")` for a key that is not there).

### Static Import
```ruby
use function Int;

class Test {
  function : Main(args : String[]) ~ Nil {
    Abs(-256)->Sqrt()->PrintLine();
  }
}
```

### Serialization
```ruby
serializer := System.IO.Serializer->New();
serializer->Write(map);
serializer->Write("Fin.");
bytes := serializer->Serialize();
bytes->Size()->PrintLine();
```

---

<a name="functional"></a>

## Functional Programming

### Closures and Lambda Expressions

A lambda is written one of two ways, and which you need depends on whether it
takes parameters.

**No parameters — the shorthand `\() => body`.** When the surrounding context
expects a `FuncRef<R>` — an assignment target, a `return`, a method argument, or a
collection element — the return type is inferred and the lambda **auto-wraps**
into a `FuncRef<R>` (no explicit `FuncRef->New(...)<R>` or `~ R :` annotation).
Call a `FuncRef` **directly** with `v()` — no `->Get()`/`->Call()` step — and
chain on the result (`v()->Get()`).

**With parameters — the annotated form `\(types) ~ R : (names) => body`**, which
targets a function type rather than a `FuncRef<R>`. `FuncRef<R>` wraps a `() ~ R`
and has no parameter slots, so a lambda taking an argument cannot be a `FuncRef`.
See *Lambdas with parameters* below.

```ruby
# bare lambda; return type inferred from the FuncRef<IntRef> target, called directly
f : FuncRef<IntRef> := \() => IntRef->New(5);
f()->Get()->PrintLine();          # 5

# block body: an arbitrary statement list (inferred locals, loops) with a return
sum := \() => {
  acc := IntRef->New(0);
  for(k := 0; k < 5; k += 1;) { acc->Set(acc->Get() + k); };
  return acc;
};
sum()->Get()->PrintLine();        # 0+1+2+3+4 = 10

# auto-wraps when stored in a generic collection, then called directly
funcs := Vector->New()<FuncRef<IntRef>>;
each(i : 5) { funcs->AddBack(\() => IntRef->New(i * 7)); };
each(i : funcs) {
  f := funcs->Get(i);
  f()->Get()->PrintLine();
};
```

A bare lambda also auto-wraps when returned or passed as an argument:

```ruby
function : Mk(n : Int) ~ FuncRef<IntRef> {
  x := IntRef->New(n);
  return \() => x;                # auto-wraps to FuncRef<IntRef>
}
```

The verbose form with an explicit annotation is still supported and equivalent:
`FuncRef->New(\() ~ IntRef : () => x)<IntRef>`.

#### Method references without ceremony

Where a function value is wanted, a static function can be named by itself:
`Class->Function`. The compiler reads the signature from the function and builds
the `FuncRef`, `Func2Ref`, `Func3Ref` or `Func4Ref` the long form would have built;
the compiled program is byte-for-byte the same.

```ruby

A function value is called, assigned, passed and returned. No operator takes one: `f = g`
and `f + g` are compile errors, and so are a function value as a condition and on either side
of `??` (it is never `Nil`). It can be stored where its type fits: the number of parameters is
the same, a primitive, an enum or an array is the same type (nothing is converted on the
way, so `() ~ Int` is no `() ~ Float`), and for objects a function may return a subclass of
what is wanted or take a parent class of it.

What a call of one returns is used as any other result: `f()[1]`, `f()->As(Kid)->Play()`,
`f() ?? "none"`. A call written on a receiver, `x->f(3)`, is always a method of `x`; it never
means a variable `f`.
Test: `function_result_test`, `value_conversion_test`, `bad_function_types`, `bad_function_value_operators`, `bad_function_variable_as_method`.

# before
registry->Add(AgentTool->New("get_weather", "Get the weather", schema,
  Func2Ref->New(AgentTour->Weather(JsonElement) ~ String)<JsonElement, String>));
# after
registry->Add(AgentTool->New("get_weather", "Get the weather", schema, AgentTour->Weather));
```

It works as a declaration or assignment target, a `return`, a call argument, a
collection element (`fs->AddBack(Text->Upper)`) and an element of a collection literal
for a `Vector` of function values (`[Text->Upper, Text->Twice]`). Rules: the name must be a single, non-virtual static function
(an overloaded name is an error that asks for the full form); the arguments and the
return must be plain classes (a function over `Int`, an array or a generic class
needs the full form, as the long form itself does); at most three arguments. An enum
item or a constant named the same way keeps its meaning. Test: `method_ref_sugar`.

#### Lambdas with parameters

The shorthand is zero-parameter only. A lambda that takes arguments uses the
annotated form — parameter **types**, the return type, then parameter **names** —
and targets a function type:

```ruby
f : (Int) ~ Int := \(Int) ~ Int : (x) => x + 1;
f(41)->PrintLine();                                  # 42
```

The two parenthesised groups are types and then names, in that order. Writing
`\(x : Int) => ...` does not compile: the shorthand has no parameter list, and the
error points at the parameter name rather than saying so.

A parameterised lambda captures exactly as a zero-parameter one does, so a
function can return one and the captures travel with it — independently per
lambda, with no shared state:

```ruby
function : MakeAdder(n : Int) ~ (Int) ~ Int {
  return \(Int) ~ Int : (x) => x + n;
}

add3 := MakeAdder(3);
add100 := MakeAdder(100);
add3(10)->PrintLine();      # 13
add100(10)->PrintLine();    # 110
add3(10)->PrintLine();      # 13 — unaffected by the second
```

This is what makes currying, partial application and function composition
expressible; see **First-Class Functions** below for composition.

#### What a lambda can capture

A lambda can use the locals and parameters of the method that creates it:
values, strings, arrays, objects, function references and other `FuncRef`s.
Inside the body you can call methods on a captured object (including virtual
methods) and call a captured function or `FuncRef` directly.

```ruby
c := Counter->New();
inc : FuncRef<IntRef> := \() => c->Inc();     # instance method on a captured object
r : FuncRef<IntRef> := \() => IntRef->New(3);
next : FuncRef<IntRef> := \() => IntRef->New(r()->Get() + 1);   # captured FuncRef called
```

Captures are **by copy**, taken when the lambda is created:

- A later assignment to the captured local is not seen: with `n := 1;`, then a
  lambda that reads `n`, then `n := 2;`, the lambda still sees `1`. A loop
  variable captured in each iteration keeps that iteration's value.
- An object is copied as a reference, so the lambda and the enclosing method
  share it: `c->Inc()` inside the lambda is visible as `c->Get()` outside.
  Rebinding the local (`c := Counter->New();`) does not change which object
  the lambda uses.

**Fields and `@self` (a lambda in an instance method).** A lambda written in an
instance method captures the instance it was created in, so its body may read and
write the instance's fields and name the instance:

```ruby
# before: copy the field into a local (a later write is not seen), call through a local
method : Incrementer() ~ FuncRef<IntRef> {
  me := @self;                       # was not allowed in a lambda
  ...
}
# after
method : Incrementer() ~ FuncRef<IntRef> {
  return \() => { @count += 1; return IntRef->New(@count); };
}
method : Caller() ~ FuncRef<IntRef> {
  return \() => @self->Bump();       # an instance method, through the instance
}
```

Unlike a captured local, a field is **not** copied: it is read and written through
the captured instance, so a write in the lambda is a write to the field, the method
sees it, and the lambda sees the method's later writes. The lambda keeps the
instance alive. Limits: only a lambda directly in an instance method (not one
inside another lambda, and not one in a function); an instance method of the class
is called with `@self->Name(..)`, never as a bare `Name(..)` (still rejected, with
a message that says so); `@field` inside a `"{$ ...}"` interpolation in a lambda is
still rejected. Test: `lambda_self_fields`.

### First-Class Functions

A named function is passed as `Name(types) ~ Return`, and a function type is
written the same way. Compose two by returning a **parameterised lambda**, which
closes over them:

```ruby
function : Compose(f : (Int) ~ Int, g : (Int) ~ Int) ~ (Int) ~ Int {
  return \(Int) ~ Int : (x) => f(g(x));
}

function : F(a : Int) ~ Int { return a + 14; }
function : G(a : Int) ~ Int { return a + 15; }

function : Main(args : String[]) ~ Nil {
  compose := Compose(F(Int) ~ Int, G(Int) ~ Int);
  compose(13)->PrintLine();                 # 42
}
```

Each call to `Compose` produces an independent function, so several may be live
at once.

> **Do not route the captures through static fields.** It is the obvious way to
> write this without a lambda, because a plain function reference has nowhere to
> put `f` and `g` — and it is wrong:
>
> ```ruby
> @f : static : (Int) ~ Int;
> @g : static : (Int) ~ Int;
>
> function : native : BadCompose(x : Int) ~ Int { return @f(@g(x)); }
>
> function : BadComposer(f : (Int) ~ Int, g : (Int) ~ Int) ~ (Int) ~ Int {
>   @f := f;  @g := g;
>   return BadCompose(Int) ~ Int;
> }
> ```
>
> Every result refers to the same `BadCompose`, which reads whichever pair was
> stored last. Build two and the first silently changes meaning — no error, no
> warning, just a wrong number. Use the lambda above.

---

<a name="models"></a>

## Probabilistic Models

`model`, `sample`, `observe` and `infer` write a program that makes random choices, states what it saw, and asks what the choices were likely to have been. A `model` is a function that returns `Bool`, `Int`, `Float` or `String`; `infer Name(args) using method(settings)` runs it many times and returns a `Posterior`.

```ruby
use System.AI;

model Rain(p_rain : Float) ~ Bool {
  rain := sample Bernoulli(p_rain);        # a random choice
  chance := 0.4;
  if(rain) {
    chance := 0.01;
  };
  sprinkler := sample Bernoulli(chance);
  observe rain | sprinkler;                # keep the runs where the grass is wet
  return rain;
}

class Demo {
  function : Main(args : String[]) ~ Nil {
    posterior := infer Rain(0.2) using enumerate();
    posterior->Probability(true)->PrintLine();
  }
}
```

```
$ obc -src rain.obs -lib ai,gen_collect
$ obr rain.obe
0.384615
```

- `sample Dist(args)` draws a value; `observe holds;` keeps the runs where `holds` is true; `observe value ~ Dist(args);` weighs a run by how likely `Dist` makes `value`.
- The method is `enumerate()` (exact, discrete choices), `importance(runs, seed)` or `rejection(runs, seed)`. There is no default. The same model, count and seed give the same posterior; every platform draws the same random stream, and the last digits can differ between platforms.
- `model`, `sample`, `observe` and `infer` are contextual: they remain ordinary names, and `sample` and `observe` are keywords only inside a model's body.
- A model becomes a class, so an error in its text is reported at the line and column where it was written, and a program that uses none of this compiles to the same `.obe` as before.

The distributions, the `Posterior` calls, the compile errors and the library underneath are in [Probabilistic programs](AI.md#probabilistic-programs-systemai); what a model is rewritten to, the contextual words and the inference methods are on the [Probabilistic programs page](site/probabilistic.md); the runnable example is `programs/deploy/probabilistic_53.obs`. Tests: `prob_model_syntax_test`, `prob_model_bundle_test`, `prob_errors_test` and the `bad_model_*` tests.

---

<a name="reserved"></a>

## Reserved Words

These 40 words cannot be used as identifiers:

```
alias      and        break      bundle     class      consts     continue
critical   do         each       else       enum       false      for
from       function   if         implements in         interface  label
leaving    method     native     not        or         other      private
public     readonly   record     return     reverse    select     static
true       use        virtual    while      xor
```

Using one reports `Expected identifier` at that position, without naming the
word. Four of them read as ordinary identifiers and are worth knowing about:

| word | reserved for | commonly wanted as |
|---|---|---|
| `other` | the default label in `select` | `Equals(other)`, `Compare(other)`, `Add(other)` |
| `label` | `select` case labels | a caption, a graph vertex, a class label |
| `from` | the inheritance clause, `class X from Y` | a date range, a graph edge |
| `reverse` | `each(... reverse ...)` | a sort direction |

`self`, `parent` and `value` are **not** reserved as identifiers. The capitalized
`Byte`, `Int`, `Float`, `Char`, `Bool`, `Nil`, `New`, `Parent`, `As` and `TypeOf` are
keywords of the scanner too (`ident_map` in `scanner.cpp`), so they cannot name a
variable either. `ref`, `try`, `on`, `finally`, `out`, `is`, `json`, `match`, `spawn`, `assert`,
`using`, `prompt`, `agent`, `model`, `infer`, `sample`, `observe`, `get` and `set` are **contextual**: a keyword only where the grammar
expects it, so they remain usable as names. `model` starts a declaration, `infer` is followed by a model's name, and `sample`
and `observe` are keywords only inside the body of a `model` (see [Probabilistic programs](AI.md#probabilistic-programs-systemai)). `prompt` is the keyword only directly before a string
literal that opens on the same line: a `prompt` that ends a line is a variable, and a string on
the next line starts the next statement.

---

<a name="integers"></a>

## Integer Arithmetic

- **Width:** `Int` is 64-bit two's-complement; `Byte` and `Char` widen to `Int`.
- **Overflow:** `+ - *` wrap and never trap.
- **Shifts:** use `n and 63`. `>>` sign-fills, `>>>` zero-fills.
- **Division:** `/` truncates toward zero; `%` takes the dividend's sign.
- **Traps:** a zero divisor is the only integer trap; `MIN / -1 = MIN` and `MIN % -1 = 0`.
- **Byte narrowing:** a `Byte` is unsigned, 0 to 255. A value that lands in a scalar `Byte` -- a local, field or parameter, a `~ Byte` return, `->As(Byte)` or `Int->ToByte` -- keeps its low 8 bits, as a `Byte[]` element store does: `255 + 1` is 0, `0 - 1` is 255, 300 is 44. The arithmetic runs at `Int` width and wraps only where its result lands in a `Byte`: with `b` at 255, `b + 1 = 256` is true, but `(b + 1)->PrintLine()` prints 0, because `PrintLine` takes a `Byte` parameter.
- **Char is not narrowed:** a scalar `Char` holds a whole Unicode code point on every platform, so `0x1F600->As(Char)` keeps its value and `String->Append` writes the surrogate pair where strings are UTF-16 (Windows). Only a `Char[]` element store is limited to the platform's character width (16 bits on Windows, 32 elsewhere).
- **Printing a Byte:** always its decimal value. `ToString`, `Print`/`PrintLine`, interpolation, concatenation and `String->Append(Byte)` all give "65" for 65; use `b->As(Char)` for the character.
- **Consistency:** identical in the interpreter, both JITs and at every `-opt` level.

```ruby
min := -9223372036854775807 - 1;
(9223372036854775807 + 1 = min)->PrintLine(); # true: wraps
(min / -1 = min)->PrintLine();                # true: no trap
(1 << 65)->PrintLine();                       # 2: the count is 65 and 63 = 1
(-8 >>> 64)->PrintLine();                     # -8: a count of 64 shifts by 0
(-7 / 2)->PrintLine();                        # -3
(-7 % 3)->PrintLine();                        # -1

b : Byte := 255;
b += 1;
b->PrintLine();                               # 0: a Byte wraps on store
Int->ToByte(300)->PrintLine();                # 44
(b - 1 = -1)->PrintLine();                    # true: the arithmetic is Int-wide
```

### Operator precedence

Tightest first. How the operators of one row group is said in the row: it is not the same for every row.

| Operators | How they group |
|---|---|
| `x->M()`, `a[i]`, `x->As(T)`, `(e)` | A call, a subscript, a cast, a parenthesis. Calls chain left to right. A subscript is written on a name or on a call's result (`a[i]`, `F()[i]`), not on a parenthesis: `(a)[1]` is not accepted. A `-` directly before a number is part of the number, so a call on it is a call on the negative number: `-3->Abs()` is 3 |
| `-x`, `not x` | Unary minus and bitwise not. The operand is the name, call or parenthesis after the operator with the calls, subscript and cast made on it, and nothing more: `-x->Abs()` is `-(x->Abs())`, `-(a) + b` is `(-a) + b`, `-(a)->Abs() + 1` is `-(|a|) + 1`, `not a + 1` is `(not a) + 1` |
| `*`, `/`, `%`, `<<`, `>>`, `>>>`, `and`, `or`, `xor` | One level, left to right. Multiplication, division, remainder, the shifts and the bitwise operators share it: `a + b and c` is `a + (b and c)`, `a and b * c` is `(a and b) * c` |
| `+`, `-` | Left to right |
| `=`, `<>`, `<`, `>`, `<=`, `>=` | One comparison; they do not chain. `a < b = true` is not accepted: write `(a < b) = true` |
| `<>` before a comparison | Logical not of that one comparison: `<> a = b & c` is `(<>(a = b)) & c` |
| `&`, `|` | Logical and, logical or: ONE level, grouped from the right. `a & b | c` is `a & (b | c)` and `a | b & c` is `a | (b & c)`; `&` does not bind tighter than <code>&#124;</code> as `&&` does in C, so `false & false | true` is false. The left operand is evaluated first and the rest only if it is needed. Write parentheses when the two are mixed |
| `??` | Left to right: `a ?? b ?? c` is `(a ?? b) ?? c`. Its operands are `&`/<code>&#124;</code>-level expressions |
| `? :` | The condition may hold a `??`; each branch is an `&`/<code>&#124;</code>-level expression, so a `??` or another `? :` in a branch is written in parentheses: `c ? 1 : (d ? 2 : 3)` |

The bitwise operators and the shifts take whole numbers (Byte, Char, Int, an enum): a Float operand is a compile error, convert it with `->As(Int)`.

### Increment and decrement

`++i` and `--i` change the variable before it is read. `i++` and `i--` are read first: the expression gets the value from before the change, and the change is made later. When "later" is depends on where the `i++` is written:

| Where `i++` is written | When `i` changes |
|---|---|
| Anywhere not listed below | At the end of the statement, after everything in it has been evaluated: `k := i++ + i;` with `i` at 5 gives 10, then `i` is 6. `a[i++] := i;` stores the old `i` at the old index. Every update of a statement has run when the statement ends. An element's update changes the element that was read, whatever the statement did to its subscript or to the array variable meanwhile: `v := a[k++]++;` with `k` at 0 gives `a[0]`, then `a[0]` is one more and `k` is 1. |
| An operand only one path evaluates: the default of `??`, a branch of `?:`, the second operand of `&` or <code>&#124;</code> in a value, an argument or a subscript of a `?->` call | At the end of the statement too, and only if that operand was evaluated: `i := take ? i++ : 0;` with `i` at 5 leaves 6 for a true `take` (the 5 is assigned, then the update is made, as in `i := i++;`) and 0 for a false one. A skipped operand changes nothing. |
| The subject of `match` or `select` | Before the arm is chosen, so every arm sees the new value; the arm is chosen by the old one. |
| The condition of `if`, `else if`, `while`, `for` or `do { } while(..)` | Every time the condition is tested, between the test and the branch. The test uses the old value; the block or loop body, and the code after it, see the new one. An operand that `&` or <code>&#124;</code> skips does not change it, and the second operand reads what the first one changed. |

**An element that is read and then written is one element.** `a[i]++`, `++a[i]` and `a[i] += v` evaluate the subscripts and the array
once, and write to the element they read: `a[F()] += 1;` calls `F` once, and in `v := Take(@a[0]++, Replace());`, where `Replace` assigns another
array to `@a`, the update goes to the array that was read. The subscripts of a `[..]` are evaluated first, then the array they index is read; for
a jagged element `rows[S0][S1]` that is `S0`, the row, then `S1`, so a row is settled before the next subscripts run.

**In a loop condition the change is made at every test, including the last one, which fails.** This is what C, Java and C# do.

```ruby
i := 3;
while(i-- > 0) {
  "{$i}"->PrintLine();         # 2, then 1, then 0: the new value, in every statement of the body
};
i->PrintLine();                # -1: the failing test, 0 > 0, also changed it

values := [7, 7, 0];
j := values->Size();
while(j-- > 0 & values[j] <> 7);   # values[j] is read with the new j
j->PrintLine();                # 1: the index of the last 7
```

Before v2026.11.4 a `while` or `for` condition made the change inside the loop body, after its first statement: that statement read the old value, the failing test changed nothing (`i` ended at 0 above), and a skipped operand changed it anyway. A loop written to that rule needs its body or the test after the loop adjusted.

---

<a name="strings"></a>

## Strings & Formatting

### Interpolation
Embed a value in a string literal with `{$...}`. The braces may hold any
expression — a bare variable, a field, an arithmetic / comparison / logical
expression, an array access, or a method call:
```ruby
name := "World";
i := 41;
"Hello, {$name}!"->PrintLine();             # Hello, World!
"next = {$i + 1}"->PrintLine();             # next = 42
"even? {$i % 2 = 0}"->PrintLine();          # even? false
"upper = {$name->ToUpper()}"->PrintLine();  # upper = WORLD
```

An interpolation ends at its first `}`, so it cannot hold another `{$...}` (or an unescaped
quote, which ends the string): `"outer {$Id(\"inner {$n}\")}"` is a compile error that says so.
Compute the inner value into a local first and interpolate the local.

A String or object that is `Nil` interpolates as `Nil`, so a message can show a value
that is missing: `s : String; "s={$s}"->PrintLine();` prints `s=Nil`. Only interpolation
does this; `String->Append(Nil)` and `+` with a `Nil` operand still raise a Nil error.

Any object can be interpolated or concatenated. It prints through the nearest
`ToString` in its class chain, ending at `System.Base->ToString`. That method
prints a `Stringify` instance's own `ToString`, and for any other object the
class name and instance ID (`Point@0x1f`). So a mixed `Base[]` prints without a
cast. Methods with a body are bound statically. To make an object print its own
way through a `Base` reference, implement `Stringify` rather than only declaring
a `ToString`:
```ruby
class Point implements Stringify {
  @x : Int; @y : Int;
  New(x : Int, y : Int) { @x := x; @y := y; }
  method : public : ToString() ~ String { return "({$@x}, {$@y})"; }
}

items := Base->New[2];
items[0] := Point->New(1, 2);
items[1] := "text";
each(i : items) { items[i]->ToString()->PrintLine(); };  # (1, 2) / text
```

### Format specifiers
Append `:spec` to an interpolated expression for precision, width, alignment, or
radix (Python / .NET–style):

| Spec | Example | Result |
|------|---------|--------|
| `.N` — precision | `"{$pi:.2}"` | `3.14` |
| `N` — min width (right-justified) | `"[{$n:5}]"` | `[   42]` |
| `0N` — zero-pad | `"{$n:05}"` | `00042` |
| `<N` — left-justify | `"[{$s:<6}]"` | `[hi    ]` |
| `>N` — right-justify | `"[{$s:>6}]"` | `[    hi]` |
| `x` — hexadecimal | `"{$v:x}"` | `0xff` |
| `b` — binary | `"{$v:b}"` | `11111111` |
| width + precision | `"[{$pi:8.2}]"` | `[    3.14]` |

```ruby
pi := 3.14159; n := 42; v := 255;
"pi  = {$pi:.2}"->PrintLine();   # pi  = 3.14
"id  = {$n:05}"->PrintLine();    # id  = 00042
"hex = {$v:x}"->PrintLine();     # hex = 0xff
```

### Escapes

| Escape | Character |
|---|---|
| `\n` `\r` `\t` `\b` `\a` `\e` `\f` | Line feed, carriage return, tab, backspace, bell, escape (27), form feed |
| `\"` `\\` `\$` | A quote, a backslash, a dollar sign that starts no interpolation |
| `\uXXXX` | The character with that code, exactly four hex digits |
| `\xXX` | The character with that code, exactly two hex digits |
| `\0`, `\7`, `\033` | The character with that code, one to three octal digits |

An escape takes no more digits than that, and what follows is text: `"\u00e9cole"` is `école`.
Too few hex digits is a compile error. A character literal takes the same escapes, with `\'` for
`\"`; of the octal ones only `'\0'`.

### String->Format
For a positional template — handy when the format string is reused or built at
runtime — use `String->Format`. Placeholders `{0}`, `{1}`, … are replaced by the
matching argument's `ToString`; `{{` and `}}` produce literal braces:
```ruby
String->Format("{0} = {1}", "x", "y")->PrintLine();      # x = y
String->Format("{1} before {0}", "a", "b")->PrintLine(); # b before a
```
String and object arguments are passed directly; primitive values are boxed with
their holder type (`IntRef`, `FloatRef`, …):
```ruby
use System;
String->Format("n = {0}", IntRef->New(42))->PrintLine(); # n = 42
```
> For mixing primitive values, string interpolation (`"{$x}"` / `"{$x:.2}"`) is
> usually more convenient than `Format`.

### Building strings manually
`String` also provides `Append`, `Pad` / `PadTo`, `Justify`, and `Truncate` for
incremental construction:
```ruby
buffer := String->New();
buffer->Append("count=");
buffer->Append(7);
buffer->ToString()->PrintLine();           # count=7
"42"->PadTo(5, '0', true)->PrintLine();     # 00042
```

---

<a name="platform"></a>

## Platform Support

### Unicode
```ruby
"Καλημέρα κόσμε"->PrintLine();
"こんにちは 世界"->PrintLine();
```

### File System
```ruby
content := System.IO.Filesystem.FileReader->ReadFile(filename);
content->Size()->PrintLine();
System.IO.Filesystem.File->Size(filename)->PrintLine();
```

`File->CreatePrivate(name)` makes a new, empty file that only its owner can open (mode 0600; on Windows an access list for the owner and SYSTEM), never through a symbolic link. It reads the protection back and returns false where the file system cannot give it, such as FAT32, exFAT or a Windows drive under WSL without metadata; the file is not left behind. `File->WritePrivate(name, bytes)` makes the same file and writes the bytes through it before closing it, all of them or no file: use it for confidential text, because opening a name again to write trusts whatever is under the name by then.

### Sockets
```ruby
socket->WriteString("GET / HTTP/1.1\nHost:google.com\nUser Agent: Mozilla/5.0 (compatible)\nConnection: Close\n\n");
line := socket->ReadString();
while(line <> Nil & line->Size() > 0) {
  line->PrintLine();
  line := socket->ReadString();
};
socket->Close();
```

A line read (`ReadLine`, `ReadString`) ends at a carriage return, a line feed or the two
together, on a TCP socket, a TLS socket and a pipe alike. It returns as soon as the line
end has arrived: after a bare carriage return it does not wait to see whether a line feed
follows, and a line feed that arrives later is dropped by the next read, so the pair is one
line end however its two bytes are delivered.

**Known limit: closing a plain socket under another thread's read.** `Close()` on a `TCPSocket`, `TCPSocketServer`, `UDPSocket`, `UDPSocketServer` or `Pipe` may be called twice or from two threads. Whether it ends a read blocked on another thread depends on the system: on Windows and macOS it does; on Linux it ends a blocked `Accept()`, but a blocked TCP read ends only when the peer closes or the receive timeout (30 seconds by default) runs out, and a blocked `Pipe` read only when the other end closes. A thread that has started a read and is paused just before its system call makes that call after the other thread's `Close()`; if the program has opened another connection in between, the system may have given it the closed socket's number and the late read takes that connection's bytes. To stop a reader, have the reading thread close the socket itself (set a flag and use `SetRecvTimeout`), or wait until the reader has returned before opening the next connection. `TCPSecureSocket` and `DTLSSocket` do not have this window.

### Arguments from a File
`obr program.obe @arguments.txt` takes the program's arguments from a file, one a line:

- a line ends in LF or CR LF, on every system, and the last line may end with the file;
- an empty line is an empty argument;
- every other byte is part of the argument: spaces and quotes, a CR that no LF follows (also at
  the end of the file), and 0x1A, which is not an end of file on Windows either;
- the text is UTF-8, on every system. A file that is not is refused, with `Unable to read the argument
  file: invalid UTF-8 at byte N` (counted from 1) and exit code 1: this covers overlong forms, encoded
  surrogates, code points above U+10FFFF and a character cut short. So a file saved as UTF-16 is refused;
- a UTF-8 byte order mark at the start of the file is not part of the first argument;
- a file that holds a NUL byte is refused.

A file that is not there is not an error: the program gets the text `@arguments.txt`. One that is
there and cannot be read, or only in part, is.

### Named Pipes
```ruby
pipe := System.IO.Pipe->New("foobar", Pipe->Mode->CREATE);
if(pipe->Connect()) {
  pipe->ReadLine()->PrintLine();
  pipe->WriteString("Hi Ya!");
  pipe->Close();
};
```

`ReadLine` gives one line for each line end in what the other side wrote, whether the
lines were written one at a time or several in one write. On Windows a write with no line
end in it is also a line by itself, as in the example above; on Linux and macOS the same
bytes are returned when a line end follows or the writer closes.

`Close()` of a pipe ends the reads that other threads are blocked in on Windows, however many there are;
on Linux and macOS they end when the other side closes (see the known limit above).

`ReadBuffer` returns 0 when the other end has closed, and -1 when the read failed or the pipe is
not open. `Console->ReadBuffer` does the same for standard input, and a file's `ReadBuffer` for a file.

A file, a pipe and the console also keep the error of a failed read: `IsOK()` is false and
`GetLastError()` has its number, until `ClearError()`. This does not change what a read returns:
`ReadLine` and `ReadByte` return the same when the read failed as at the end (`Nil` for a file and the
console, an empty line for a pipe, and 0), and only `IsOK()` tells which it was:
```ruby
line := Console->ReadLine();
while(line <> Nil) {
  line->PrintLine();
  line := Console->ReadLine();
};
if(<>Console->IsOK()) {
  "the input was not read to its end"->ErrorLine();
};
```

A file on disk is read one byte ahead when it is opened for reading and after each line, so that
`IsEoF()` is true as soon as the last line has been read. When that byte cannot be read the line is
still returned, and `IsOK()` is false.

### Threading with Mutexes
```ruby
class CalculateThread from Thread {
  ...
  @inc_mutex : static : ThreadMutex;

  New() {
    @inc_mutex := ThreadMutex->New("inc_mutex");
  }

  method : public : Run(param : System.Base) ~ Nil {
    Compute();
  }

  method : native : Compute() ~ Nil {
    y : Int;

    while(true) {
      critical(@inc_mutex) {
        y := @current_line;
        @current_line+=1;
      };
      ...
    };
  }
}
```

`Execute(param)` starts the thread and `Join()` waits for it to end. `Join()` is also what
gives the thread back to the system.

**Known limit: a thread that is never joined.** A `Thread` object that is started and
then neither joined nor started again keeps its native thread until the program exits,
although the thread has ended, because a `Join()` may still come for it: on Linux two memory mappings and about 13 KB resident per thread (limit 65,530 mappings per process), on Windows one open handle per thread. The workaround is `Join()`, or restarting one `Thread` object for each job: from
v2026.11.4 an `Execute` on an object whose earlier run was not joined lets go of the earlier
thread (it used to keep it as well). `Web.HTTP.Server` and the agent library join their own.

### Threads from a block: `spawn`

`spawn { ... }` runs the block on a new thread. The expression is the thread, already
started, so it can be kept and joined:

```ruby
use Collection;
use System.Concurrency;

totals := Map->New()<String, IntRef>;
mutex := ThreadMutex->New("totals");

workers := Vector->New()<Thread>;
each(text in texts) {
  workers->AddBack(spawn {
    words := text->Split(' ');
    critical(mutex) {
      totals->Insert(text, IntRef->New(words->Size()));
    };
  });
};

each(worker in workers) {
  worker->Join();
};
```

The block uses the locals it names. Before `spawn`, the same work took a class per kind
of thread, with its values packed into one object for `Execute(param : Base)` and cast
back out in `Run`:

```ruby
class CountWords from Thread {
  New() {
    Parent("count-words");
  }

  method : public : Run(param : Base) ~ Nil {
    args := param->As(Triplet<String, Map<String, IntRef>, ThreadMutex>);
    text := args->GetFirst();
    totals := args->GetSecond();
    mutex := args->GetThird();

    words := text->Split(' ');
    critical(mutex) {
      totals->Insert(text, IntRef->New(words->Size()));
    };
  }
}

worker := CountWords->New();
worker->Execute(Triplet->New(text, totals, mutex)<String, Map<String, IntRef>, ThreadMutex>);
```

Both forms are in `programs/regression/spawn_before_after.obs`, which runs them side by
side and prints:

```
3 words: one two three
2 words: four five
4 words: six seven eight nine
PASS: spawn before and after
```

What a block may do, and what it holds:

- **It holds values, not variables.** Each local the block names is copied when the
  thread starts. An object is shared with the creator (guard it with a `ThreadMutex`
  when both sides write); an `Int`, `Float`, `Bool`, `Char` or `Byte` is the thread's own
  copy, so a write to it in the block is not seen outside, and a loop that spawns gives
  each thread the loop variable's value at that turn.
- **It follows a lambda's rules**, because that is what it is compiled to: it may call
  functions by name and methods on an object it captured (`me := @self; spawn {
  me->Step(); }`), but not a method with no receiver. In an instance method the block
  reads and writes `@fields` and names `@self` as a lambda there does (`spawn {
  @self->Step(); }`); the thread shares the instance, so guard what both sides write.
- **`return;` ends the thread.** A value has nowhere to go: `return 5;` is a compile
  error (`A 'spawn' block does not return a value`). Hand a result back through an object
  the block shares.
- **The thread is named for where it was started**, `spawn:<file>:<line>`
  (`worker->GetName()`), which is the name the runtime's diagnostics print.
- `spawn` may be nested, and used in a function, a method or a lambda. It may not be used
  in a method of an anonymous class.
- `spawn` is a word of the language only in front of a `{`: a variable, parameter or
  method named `spawn` still compiles.

Nothing in the VM or the JIT is new. The parser writes `spawn { body }` out as an
anonymous `Thread` class whose `Run` calls a lambda holding `body`, so the captured
values live in the lambda's closure, where the collector already traces them.

### Structured Concurrency

A `TaskScope` (nursery) spawns closures as worker `Thread`s. Wrapped in a
`leaving { scope->JoinAll(); }` block it can never exit until every child has joined —
the structured-concurrency invariant (no task outlives its scope), on any exit path
(normal, early return, or unwind). Library: `System.Concurrency` (link
`-lib gen_collect,concurrent`).

```ruby
use System.Concurrency;

scope := TaskScope->New();
leaving { scope->JoinAll(); }              # joins all children on every exit path
a := scope->Spawn(FuncRef->New(\() ~ System.Base : () => { return Work(1); })<System.Base>);
b := scope->Spawn(FuncRef->New(\() ~ System.Base : () => { return Work(2); })<System.Base>);
# after the block: a->GetResult(), b->GetResult(); scope->Cancel() for boundary cancel
```

`TaskScope`: `Spawn(FuncRef<System.Base>)~Task`, `JoinAll()`, `Cancel()`, `IsCancelled()`,
`Size()`. `Task`: `GetResult()~System.Base`, `IsDone()~Bool`, `DidRun()~Bool`. Each `Task`
is a real `Thread`, so mutator register/unregister and the GC stop-the-world contract are
handled for free. Cancellation is cooperative and **boundary-only** — a lambda body can
call static functions but not instance methods, so it can't poll the scope; `Task.Run`
checks cancellation before invoking the body.

### Runtime Diagnostics

`System.Concurrency.Monitor` gives typed access to live VM/GC/thread statistics (thin
wrappers over `System.Runtime->GetProperty("runtime.*")`); all are lock-free reads that do
not affect GC behavior.

```ruby
use System.Concurrency;

Monitor->MajorCollections()->PrintLine();   # GC count
Monitor->LastPauseMicros()->PrintLine();    # last stop-the-world pause (us)
Monitor->ActiveThreads()->PrintLine();      # registered mutator threads
Monitor->MemoryOverhead()->PrintLine();     # RSS - live heap (fragmentation gauge)
```

Or read keys directly: `System.Runtime->GetProperty(key)->ToInt()`.

| key | meaning |
|---|---|
| `runtime.memory.used` / `.peak` / `.allocated` / `.max` / `.overhead` | process RSS / peak RSS / live heap / GC threshold / RSS−heap |
| `runtime.gc.minor` / `.major` / `.total` | collection counts |
| `runtime.gc.pause.last_us` / `.max_us` / `.avg_us` | stop-the-world pause times (µs) |
| `runtime.gc.nursery.used` / `.capacity` / `.occupancy_permille` | young-generation fill / limit (`--nursery`) |
| `runtime.gc.promoted.last` / `.total` / `.bytes` / `runtime.gc.old.bytes` | promotion rate (objects; real bytes copied) / old-gen size |
| `runtime.gc.remembered` / `.contention` | cross-gen writes since minor GC / collector-lock contention |
| `runtime.alloc.since_gc` | bytes allocated since the last collection |
| `runtime.threads.active` / `.parked` / `.running` | mutator threads (`.parked` includes STW/blocked) |
| `runtime.gc.stw` | 1 while a collection is stopping the world |
| `runtime.cpu.count` / `.time` / `runtime.uptime_ms` | CPUs this process may use (affinity mask and cgroup quota; `OBJECK_CPU_COUNT=<n>` overrides) / process CPU ms / uptime |
| `runtime.process.handles` | kernel handles (Windows) or open file descriptors (elsewhere) the process holds |
| `runtime.call.depth_max` | the deepest calls may nest, in frames (`--call-depth`, default 16384) |

### Date/Time Handling
```ruby
yesterday := System.Time.Date->New();
yesterday->AddDays(-1);
yesterday->ToString()->PrintLine();
```

---

## More Information

- [API Documentation](https://www.objeck.org)
- [Code Examples](https://github.com/objeck/objeck-lang/tree/master/programs/examples)
- [Back to README](../README.md)
