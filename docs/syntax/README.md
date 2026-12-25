# Objeck syntax highlighting for other editors

One folder per editor; see [../editors.md](../editors.md) for how to install each. VS Code and Sublime Text
(`tools/lsp/clients/vscode/syntaxes/objeck.tmLanguage.json`, `tools/lsp/clients/sublime/objeck.sublime-syntax`) are the
reference grammars: the copies in `vscode/` and `sublime/` here are the same files, and `tools/docs/test_editor_grammars.py`
checks them. The other formats are brought as close to them as each format can go.

Folders with notes of their own: [geany](geany/README.md), [jedit](jedit/README.md), [lite-xl](lite-xl/README.md),
[textadept](textadept/README.md) and [vscode](vscode/README.md).

## Contextual words

`prompt`, `agent`, `model`, `infer`, `sample`, `observe`, `json`, `match`, `is`, `using` and `assert` are keywords only
where the grammar expects one, and are ordinary names everywhere else
([AGENT_SYNTAX.md](../design/AGENT_SYNTAX.md), [PROBABILISTIC_SYNTAX.md](../design/PROBABILISTIC_SYNTAX.md)):

| word | a keyword only | in the reference grammars |
|---|---|---|
| `prompt` | directly before a string literal; `{name}` and `{name : Type}` are holes, `{{` `}}` literal braces | `prompt\s*"` |
| `agent` | at the start of a declaration, `agent Name(...) {`; `backend`, `instructions`, `tools`, `mcp`, `allow`, `deny`, `trace`, `budget` and the limit names are words only inside its braces | `^\s*agent\s+Name\s*[({]` |
| `model` | at the start of a declaration, `model Name(`, `model Name ~`, `model Name {` | `^\s*model\s+Name\s*[(~{]` |
| `infer` | before a model call, `infer Name(...) using importance(...)` (`using` and its method are words there too) | `infer\s+Name\s*\(` |
| `sample` | before a distribution, `sample Dist(...)` | `sample\s+Name\s*\(` |
| `observe` | at the start of a statement, followed by a value: `observe rain;`, `observe 3.5 ~ Normal(m, s);`, `observe (x + 1.0) ~ Normal(m, s);`. `observe (x);` alone is written as a call of a function named `observe` is, which is what it is outside a model, so it is left alone | `observe\s+value`, or `observe (...)` with an operator after the parenthesis |
| `json` | before `{` (a JSON literal, and the `class Name : json` modifier) | `json\s*\{` |

A format whose keyword list has no context (Geany, Notepad++, Lite XL, BBEdit, GeSHi) must **not** get these words,
because they would colour a variable, parameter or method with the same name. `record` and `readonly` are reserved
words and are in every list.

| editor | contextual words |
|---|---|
| Vim, Neovim, Emacs, Kate, jEdit, GtkSourceView (`objeck.lang`), Textadept | all of them, by lookahead rules (Textadept, Emacs and the prompt holes of jEdit: see the comments in the file for what is left out) |
| Geany, Notepad++, Lite XL, BBEdit (`objeck.plist`), GeSHi (`objeck-syntax.php`) | none: plain word lists; the file says so |
| Helix | no highlighting grammar here (`languages.toml` only configures the language server) |
