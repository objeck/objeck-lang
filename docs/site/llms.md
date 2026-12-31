# Objeck

> Objeck is a general-purpose, statically typed language, object-oriented and functional, with its own compiler
> (`obc`) and JIT virtual machine (`obr`). Tools, agents, MCP and local models are built in. This page is a primer
> for coding assistants; every program below is compiled and run by the project's tests. Version {{version}}.

## Compile and run

Source files end in `.obs`. `obc -src prog.obs -dest prog.obe` compiles, `obr prog.obe` runs. A program that uses
a library beyond the standard ones names it with `-lib` (the command line under each example shows the list).
Every program starts at `function : Main(args : String[]) ~ Nil` in some class.

## Syntax that differs from other languages

- `:=` assigns, `=` compares, `<>` is not equal; `&` is and, `|` is or. `<>x` is not x.
- Statements end with `;`, and so does a closing brace of `if`, `while`, `for` and `each`: `};`.
- `->` calls methods and functions: `value->ToString()->PrintLine();`.
- `function` belongs to the class, `method` to an instance. The return type follows `~`.
- `New` is the constructor, `Name->New(...)` creates an object, `@name` is a field.
- `# line comment`, `#~ block comment ~#`. `"{$value}"` and `"{$(expression)}"` interpolate.
- The `for` header has three statements, each ending with `;`: `for(i := 0; i < n; i += 1;)`.
- Collections hold objects: box `Int` as `IntRef`, `Float` as `FloatRef`.
- `label` is a reserved word.

## Syntax tour

{{example:syntax}}

## Enums, match, closures and Nil

{{example:language}}

## Classes and virtual methods

{{example:shapes}}

## Lambdas

{{example:lambdas}}

## JSON

{{example:json}}

## A tool served over MCP

A doc comment with `@tool` declares a tool, and the schema comes from the parameter types.
`obr --mcp tool.obe` serves it to any MCP client.

{{example:tool}}

## An agent

{{example:agent}}

## More

- Language reference: https://www.objeck.org/doc_features.html
- Agents, MCP and AI libraries: https://www.objeck.org/agents.html
- API reference: https://www.objeck.org/api/latest/index.html
- Source, examples and issues: https://github.com/objeck/objeck-lang
