#!/usr/bin/env python3
"""The editor grammars know the contextual words of docs/design/AGENT_SYNTAX.md, and only where they are words
(python tools/docs/test_editor_grammars.py).

'prompt' is a keyword directly before a string and nowhere else, so the grammars must colour 'prompt "..."' and
its holes and must leave a variable, a parameter or a method called 'prompt' alone. 'agent' is a keyword at the
start of a declaration, and 'backend', 'budget', 'steps' and the other setting names are words inside one. The rules' regular
expressions are run here as Python regular expressions, which agree with the editors' engines for these patterns.
Checked: tools/lsp/clients/vscode/syntaxes/objeck.tmLanguage.json (also the source of the site highlighter's word
lists) and tools/lsp/clients/sublime/objeck.sublime-syntax.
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

    if failures:
        print("FAIL: %d check(s) failed" % len(failures))
        return 1
    print("PASS: editor grammars")
    return 0


if __name__ == "__main__":
    sys.exit(main())
