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

The regular expressions are not the whole of a grammar, so the same sample is also run through the editors' own engines
where they are installed (each is skipped, and says so, where it is not): the VS Code grammar through vscode-textmate and
vscode-oniguruma (the packages VS Code itself ships; set TEXTMATE_MODULES to a node_modules directory holding them) and
both Emacs modes through Emacs's font-lock in batch mode.  The files of the editors that cannot be run here (Kate, jEdit,
Notepad++, GtkSourceView, BBEdit, Helix, Sublime Text) are checked to be well formed, and the Sublime and TextMate patterns
are compiled by Oniguruma.  Not run in their editors: Sublime Text, Kate, jEdit, Notepad++, Geany, GtkSourceView, BBEdit,
GeSHi, Textadept, Lite XL and Neovim's Lua file.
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


# Statements, and whether the contextual word that is their first (or only) one is a keyword there. Every grammar with
# such rules is asked the same questions: the regular expressions of the files below, and the files Vim runs.
WORDS = {
    "observe": (
        ("observe rain;", True), ("observe rain | sprinkler;", True), ("observe 3.5 ~ Normal(x, 1.0);", True), ("observe -1.5 ~ Normal(x, 1.0);", True),
        ('observe "a" ~ Categorical(names, odds);', True), ("observe !rain;", True), ("observe  @seen ~ Bernoulli(p);".replace("@", ""), True),
        ("observe (rain + 1.0) ~ Normal(0.0, 1.0);", True), ("observe(rain + 1.0) ~ Normal(0.0, 1.0);", True), ("observe (a) | b;", True),
        ("observe (F(x, (y + 1)) * 2.0) ~ Normal(G(0.0), 1.0);", True), ("observe (a > 1) & (b > 1);", True), ("observe (a) - 1 > 0;", True),
        ("observe (1);", False), ("observe(1);", False), ("observe();", False), ("observe (a, F(b), (c));", False), ("observe (a)->Run();", False),
        ("observe ((a) + b);", False), ("observe (F(a) ~ b);", False), ("observe := 3;", False), ("observe->Add(1);", False), ("observe  := x;", False),
        ("observe -> Add(1);", False), ("observe : Int;", False), ("observed (x) ~ 1;", False), ("my_observe x;", False), ("observer x;", False)),
    "sample": (
        ("sample Bernoulli(0.5);", True), ("sample System.AI.Normal(0.0, 1.0);", True), ("sample  Uniform (0.0, 1.0);", True),
        ("sample (1);", False), ("sample(1);", False), ("sample := 3;", False), ("sample->Size();", False), ("sample : Int;", False), ("sample + F(1);", False),
        ("resample Bernoulli(0.5);", False), ("samples Bernoulli(0.5);", False)),
    "infer": (
        ("infer Rain(0.2) using enumerate();", True), ("infer Games.Rain (0.2) using enumerate();", True),
        ("infer (1);", False), ("infer(1);", False), ("infer := 3;", False), ("infer->Run();", False), ("infer : Int;", False), ("infers Rain(0.2);", False)),
    "model": (
        ("model Rain(p : Float) ~ Bool {", True), ("model Coin ~ Bool {", True), ("model Coin {", True),
        ("model (1);", False), ("model(1);", False), ("model := 3;", False), ("model->Run();", False), ("model : String;", False), ("remodel Rain(1) {", False)),
    "agent": (
        ("agent Helper(script : Vector<AgentReply>) {", True), ("agent Plain {", True),
        ("agent (1);", False), ("agent(budget, tools);", False), ("agent := 3;", False), ("agent->Run(x);", False), ("agent : Agent;", False), ("agents Helper {", False)),
}
# words that need not be the first of their statement
INNER = ("sample", "infer")


def grammar_rules():
    """{(file, contextual word): its regular expression, as Python's}, for the files whose rules are ones."""
    import xml.etree.ElementTree as ET
    out = {}

    def add(rel, pattern, word, prefix=""):
        out[(rel, word)] = re.compile(prefix + pattern)

    def holds(pattern, word):
        return re.search(r"(?<![A-Za-z|])%s(?![A-Za-z|])" % word, re.sub(r"\\[bs]", " ", pattern)) is not None

    for rel in ("tools/lsp/clients/vscode/syntaxes/objeck.tmLanguage.json", "docs/syntax/vscode/syntaxes/objeck.tmLanguage.json"):
        with io.open(os.path.join(ROOT, rel), encoding="utf-8") as f:
            repo = json.load(f)["repository"]
        rules = [r["match"] for r in repo["model-declarations"]["patterns"] if "match" in r] + [repo["agent-declarations"]["begin"]]
        for word in WORDS:
            for rule in rules:
                if holds(rule, word):
                    add(rel, rule, word)
    for rel in ("tools/lsp/clients/sublime/objeck.sublime-syntax", "docs/syntax/sublime/objeck.sublime-syntax"):
        with io.open(os.path.join(ROOT, rel), encoding="utf-8") as f:
            rules = sublime_rules(f.read(), "main")
        for word in WORDS:
            for rule in rules:
                if holds(rule.pattern, word):
                    add(rel, rule.pattern, word)
    rel = "docs/syntax/kate/objeck.xml"
    for rule in ET.parse(os.path.join(ROOT, rel)).iter("RegExpr"):
        for word in WORDS:
            if holds(rule.get("String"), word):
                # Kate tries a rule at every column but not inside a word, or at the first that is not blank
                add(rel, rule.get("String"), word, r"^\s*" if rule.get("firstNonSpace") == "true" else r"\b")
    rel = "docs/syntax/jedit/objeck.xml"
    for rule in ET.parse(os.path.join(ROOT, rel)).iter("SEQ_REGEXP"):
        for word in WORDS:
            if holds(rule.text, word):
                add(rel, rule.text, word, r"^\s*" if rule.get("AT_WHITESPACE_END") == "TRUE" else r"\b")
    rel = "docs/syntax/objeck.lang"
    root = ET.parse(os.path.join(ROOT, rel))
    for rule in list(root.iter("match")) + list(root.iter("start")):
        for word in WORDS:
            if rule.text and holds(rule.text, word):
                add(rel, rule.text, word)
    for rel in ("docs/syntax/emacs/objeck-mode.el", "tools/lsp/clients/emacs/objeck-mode.el"):
        with io.open(os.path.join(ROOT, rel), encoding="utf-8") as f:
            text = f.read()
        for quoted in re.findall(r'^\s*\("((?:[^"\\]|\\.)*)"', text, re.M):
            rule = quoted.replace("\\t", "\t").replace("\\n", "\n").replace('\\"', '"').replace("\\\\", "\\")
            # Emacs's groups and alternatives are Python's with the backslash moved to the plain parenthesis
            swapped = re.sub(r"\\([(){}|<>])|\[\^?\]?[^\]]*\]|[(){}|]",
                             lambda m: {"<": r"\b", ">": r"\b"}.get(m.group(1), m.group(1)) if m.group(1) else
                             (m.group(0) if m.group(0).startswith("[") else "\\" + m.group(0)), rule)
            for word in WORDS:
                if holds(swapped, word):
                    add(rel, swapped, word)
    return out


def word_checks():
    """Each contextual word, where it is one and where it is a name, in every grammar with rules for it."""
    import time
    rules = grammar_rules()
    files = sorted({rel for rel, _ in rules})
    check("contextual words: the rules of 9 files are read", len(files) == 9)
    for rel in files:
        for word, lines in WORDS.items():
            rule = rules.get((rel, word))
            if rule is None:
                check("%s: has a rule for '%s'" % (rel, word), False)
                continue
            wrong = [line for line, want in lines for lead in ("", "\t\t") + (("x := ",) if word in INNER else ())
                     if (rule.search(lead + line) is not None) != want]
            check("%s: '%s' is a word in the lines where it is one, and a name in the others" % (rel, word), not wrong)
            for line in wrong[:4]:
                print("      %r" % line)
            # An editor runs the rule on every line it shows, whatever is in it: a minified file, a table, a paste.
            slowest = 0.0
            for tail in ("(" * 40000, "()" * 20000, "(()" * 15000, "((a) (b)" * 6000, "a " * 20000, "(" + "(a, b) + " * 6000, "(" + " " * 40000, " " * 40000,
                         "(((((" + "a" * 40000, "(a) " * 10000, "-" * 40000, ("; " + word + " (a)") * 4000, "a." * 20000, "(" * 200 + ")" * 200):
                started = time.time()
                rule.search(word + " " + tail)
                rule.search("  " + word + tail)
                slowest = max(slowest, time.time() - started)
            check("%s: the rule for '%s' takes a line of 40,000 characters in its stride" % (rel, word), slowest < 1.0)
            if slowest >= 1.0:
                print("      %.1f s" % slowest)
    # the site highlighter reads the same places
    sys.path.insert(0, os.path.join(ROOT, "tools", "docs"))
    import objeck_highlight
    for word, lines in WORDS.items():
        wrong = [line for line, want in lines if ('<span class="t-kw">%s</span>' % word in objeck_highlight.highlight_objeck("\t" + line)) != want]
        check("the site highlighter agrees on '%s'" % word, not wrong)
        for line in wrong[:4]:
            print("      %r" % line)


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


# the group of the first word of each line, which is a contextual one
VIM_WORDS = r"""set nocompatible
syntax on
set synmaxcol=0
execute 'source ' . $SYNFILE
let out = []
for l in range(1, line('$'))
  let c = match(getline(l), '\S') + 1
  call add(out, synIDattr(synID(l, c, 1), 'name'))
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

        # the table of WORDS, and the long lines, in Vim itself
        listed = [(word, line, want) for word, lines in WORDS.items() for line, want in lines]
        long_lines = ["\tobserve " + tail for tail in ("(" * 5000, "()" * 2500, "((a) (b)" * 800, "(" + "(a, b) + " * 700, "a " * 2500, " " * 5000)]
        with io.open(os.path.join(tmp, "words.obs"), "w", encoding="utf-8", newline="\n") as f:
            # each in its own braces: what one leaves open is not the next one's
            f.write("".join("\t%s\n" % line for _, line, _ in listed))
        with io.open(os.path.join(tmp, "long.obs"), "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(long_lines) + "\n")
        with io.open(os.path.join(tmp, "words.vim"), "w", encoding="utf-8", newline="\n") as f:
            f.write(VIM_WORDS)
        for rel, control, decl in files:
            out = os.path.join(tmp, "out.txt")
            for sample in ("words.obs", "long.obs"):
                env = dict(os.environ, SYNFILE=os.path.join(ROOT, rel).replace("\\", "/"), OUTF=out.replace("\\", "/"))
                if os.path.exists(out):
                    os.remove(out)
                try:
                    subprocess.run([vim, "-es", "-u", "NONE", "-N", "-S", os.path.join(tmp, "words.vim").replace("\\", "/"), os.path.join(tmp, sample).replace("\\", "/")],
                                   env=env, timeout=60, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                except subprocess.TimeoutExpired:
                    pass
                got = io.open(out, encoding="utf-8").read().split("\n") if os.path.exists(out) else []
                if sample == "long.obs":
                    check("%s: long lines are highlighted without a hang" % rel, len(got) >= len(long_lines))
                    continue
                wrong = [(line, group) for (word, line, want), group in zip(listed, got) if (group in (control, decl)) != want]
                check("%s: every contextual word is one where it is, and a name elsewhere" % rel, len(got) >= len(listed) and not wrong)
                for line, group in wrong[:6]:
                    print("      %r: %r" % (line, group))


# One sample for the editors that are run: the line numbers below index into it.
ENGINE_SAMPLE = """class Weather : json { }
model Rain(p : Float) ~ Bool {
	rain := sample Bernoulli(p);
	observe (rain + 1.0) ~ Normal(0.0, 1.0);
	observe rain;
	sample := 1;
	observe := 2;
	return rain;
}
class Main {
	function : Main(args : String[]) ~ Nil {
		post := infer Rain(0.2) using enumerate();
		model := 3;
		infer->Size();
		observe->Add(1);
		answer := prompt "Hi {name} {n : Int}";
		plain := "Hi {name} {n : Int}";
		prompt := 1;
	}
}
agent Helper(script : Vector<AgentReply>) {
	backend : ScriptedBackend->New(script);
	tools := 3;
	budget { steps : 8; }
}
"""
PLAIN_NAMES = (5, 6, 12, 13, 14, 17)    # lines where sample, observe, model, infer and prompt are names


def find_node():
    import shutil
    found = shutil.which("node")
    if found:
        return found
    for candidate in (r"C:\Program Files\nodejs\node.exe", "/usr/local/bin/node", "/opt/homebrew/bin/node"):
        if os.path.exists(candidate):
            return candidate
    return None


def find_textmate_modules():
    """A node_modules directory holding vscode-textmate and vscode-oniguruma (with its onig.wasm), or None."""
    candidates = [os.environ.get("TEXTMATE_MODULES", "")]
    for base in (os.environ.get("LOCALAPPDATA", ""), os.environ.get("ProgramFiles", "")):
        if base:
            candidates.append(os.path.join(base, "Programs", "Microsoft VS Code", "resources", "app", "node_modules"))
            candidates.append(os.path.join(base, "Microsoft VS Code", "resources", "app", "node_modules"))
    candidates += ["/usr/share/code/resources/app/node_modules", "/opt/visual-studio-code/resources/app/node_modules",
                   "/Applications/Visual Studio Code.app/Contents/Resources/app/node_modules"]
    for directory in candidates:
        if directory and os.path.exists(os.path.join(directory, "vscode-oniguruma", "release", "onig.wasm")) \
                and os.path.isdir(os.path.join(directory, "vscode-textmate")):
            return directory
    return None


def textmate_checks():
    """The VS Code grammar, tokenized by the engine VS Code uses."""
    import subprocess
    import tempfile
    node, modules = find_node(), find_textmate_modules()
    if not node or not modules:
        print("  [SKIP] VS Code grammar in vscode-textmate: %s" % ("no node" if not node else "no vscode-textmate and vscode-oniguruma (set TEXTMATE_MODULES)"))
        return
    with tempfile.TemporaryDirectory() as tmp:
        source = os.path.join(tmp, "sample.obs")
        with io.open(source, "w", encoding="utf-8", newline="\n") as f:
            f.write(ENGINE_SAMPLE)
        for rel in ("tools/lsp/clients/vscode/syntaxes/objeck.tmLanguage.json", "docs/syntax/vscode/syntaxes/objeck.tmLanguage.json"):
            label = "%s in vscode-textmate" % rel
            done = subprocess.run([node, os.path.join(ROOT, "tools", "docs", "textmate_tokens.js"), modules, os.path.join(ROOT, rel), source],
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=120)
            if done.returncode != 0:
                check("%s: loads and tokenizes (%s)" % (label, done.stderr.decode("utf-8", "replace").strip().splitlines()[:1]), False)
                continue
            lines = json.loads(done.stdout.decode("utf-8"))

            def scope(line, text):
                """The innermost scope of the first token on the line that is exactly `text` (None: no such token; '': no scope)."""
                for piece, scopes in lines[line]:
                    if piece.strip() == text:
                        return scopes[-1] if scopes else ""
                return None

            def plain(line, word):
                """The word is in no token of its own: it is a name, written as one."""
                return all(not scopes for piece, scopes in lines[line] if re.search(r"\b%s\b" % word, piece))

            check("%s: loads and tokenizes" % label, len(lines) > 20)
            check("%s: a model declaration is coloured as the class declaration is" % label,
                  scope(1, "model") is not None and scope(1, "model") == scope(9, "class"))
            check("%s: and its name as a model" % label, "model" in (scope(1, "Rain") or ""))
            check("%s: sample and observe are keywords" % label,
                  all(scope(n, w) == "keyword.control.objeck" for n, w in ((2, "sample"), (3, "observe"), (4, "observe"))))
            check("%s: infer and using are keywords, and the method after using is a function" % label,
                  scope(11, "infer") == "keyword.control.objeck" and scope(11, "using") == "keyword.control.objeck"
                  and scope(11, "enumerate") == "support.function.objeck")
            check("%s: sample, observe, model, infer and prompt as names are left alone" % label,
                  all(plain(n, w) for n, w in ((5, "sample"), (6, "observe"), (12, "model"), (13, "infer"), (14, "observe"), (17, "prompt"))))
            check("%s: a prompt literal and its holes" % label,
                  scope(15, "prompt") == "keyword.control.prompt.objeck" and scope(15, "name") == "variable.parameter.prompt-hole.objeck"
                  and scope(15, "n") == "variable.parameter.prompt-hole.objeck")
            check("%s: a hole in a plain string is just text" % label,
                  all("prompt-hole" not in "".join(scopes) for piece, scopes in lines[16]))
            check("%s: an agent declaration and its settings" % label,
                  "agent" in (scope(20, "Helper") or "") and scope(21, "backend") == "keyword.other.agent-setting.objeck"
                  and scope(23, "steps") == "variable.parameter.agent-limit.objeck")
            check("%s: an assigned setting name is left alone" % label, plain(22, "tools"))


def find_emacs():
    import shutil
    found = shutil.which("emacs")
    if found:
        return found
    import glob
    for pattern in (r"C:\Program Files\Emacs\*\bin\emacs.exe", "/Applications/Emacs.app/Contents/MacOS/Emacs"):
        hits = sorted(glob.glob(pattern))
        if hits:
            return hits[-1]
    return None


def emacs_checks():
    """Both Emacs modes, run in Emacs itself (batch font-lock)."""
    import subprocess
    import tempfile
    emacs = find_emacs()
    if not emacs:
        print("  [SKIP] Emacs modes: no emacs on PATH")
        return
    with tempfile.TemporaryDirectory() as tmp:
        source = os.path.join(tmp, "sample.obs")
        with io.open(source, "w", encoding="utf-8", newline="\n") as f:
            f.write(ENGINE_SAMPLE)
        for rel in ("docs/syntax/emacs/objeck-mode.el", "tools/lsp/clients/emacs/objeck-mode.el"):
            dump = os.path.join(tmp, "dump.txt")
            if os.path.exists(dump):
                os.remove(dump)
            env = dict(os.environ, OBJECK_MODE=os.path.join(ROOT, rel).replace("\\", "/"), SAMPLE=source.replace("\\", "/"),
                       DUMP=dump.replace("\\", "/"))
            try:
                subprocess.run([emacs, "--batch", "-Q", "-l", os.path.join(ROOT, "tools", "docs", "emacs_font_lock_dump.el").replace("\\", "/")],
                               env=env, timeout=90, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            except subprocess.TimeoutExpired:
                # a font-lock matcher that never returns hangs the editor, not just the colours
                check("%s: highlights the sample in Emacs without hanging" % rel, False)
                continue
            if not os.path.exists(dump):
                check("%s: highlights the sample in Emacs" % rel, False)
                continue
            with io.open(dump, encoding="utf-8") as f:
                lines = f.read().split("\n")
            check("%s: highlights the sample in Emacs without hanging" % rel, len(lines) > 20)
            check("%s: a model declaration" % rel, "font-lock-keyword-face[model]" in lines[1] and "font-lock-type-face[Rain]" in lines[1])
            check("%s: sample, observe, infer and using are keywords" % rel,
                  "font-lock-keyword-face[sample]" in lines[2] and "font-lock-keyword-face[observe]" in lines[3]
                  and "font-lock-keyword-face[observe]" in lines[4] and "font-lock-keyword-face[infer]" in lines[11]
                  and "font-lock-keyword-face[using]" in lines[11] and "font-lock-builtin-face[enumerate]" in lines[11])
            check("%s: sample, observe, model, infer and prompt as names are left alone" % rel,
                  all(not re.search(r"\[(sample|observe|model|infer|prompt)\]", lines[n]) for n in PLAIN_NAMES))
            check("%s: a prompt literal's holes are coloured, and the hole and not the word before it" % rel,
                  "font-lock-keyword-face[prompt]" in lines[15] and "font-lock-variable-name-face[{name}]" in lines[15]
                  and "font-lock-variable-name-face[{n : Int}]" in lines[15])
            check("%s: a hole in a plain string is just text (and the string does not hang Emacs)" % rel,
                  "variable-name-face" not in lines[16] and "font-lock-string-face[\"Hi {name} {n : Int}\"]" in lines[16])
            check("%s: an agent declaration, its settings and limits" % rel,
                  "font-lock-keyword-face[agent]" in lines[20] and "font-lock-keyword-face[backend]" in lines[21]
                  and "font-lock-keyword-face[budget]" in lines[23] and "font-lock-variable-name-face[steps]" in lines[23])
            check("%s: an assigned setting name is left alone" % rel, "[tools]" not in lines[22])


def textmate_patterns(node, out):
    """Every regular expression of a TextMate grammar, whatever rule holds it."""
    if isinstance(node, dict):
        for key, value in node.items():
            if key in ("match", "begin", "end", "while") and isinstance(value, str):
                out.append(value)
            else:
                textmate_patterns(value, out)
    elif isinstance(node, list):
        for value in node:
            textmate_patterns(value, out)
    return out


def textmate_includes(node, out):
    if isinstance(node, dict):
        for key, value in node.items():
            if key == "include" and isinstance(value, str):
                out.append(value)
            else:
                textmate_includes(value, out)
    elif isinstance(node, list):
        for value in node:
            textmate_includes(value, out)
    return out


def onig_rejects(patterns):
    """The (label, message) of each pattern Oniguruma rejects; None when it cannot be run here."""
    import subprocess
    import tempfile
    node, modules = find_node(), find_textmate_modules()
    if not node or not modules:
        return None
    with tempfile.TemporaryDirectory() as tmp:
        listing = os.path.join(tmp, "patterns.json")
        with io.open(listing, "w", encoding="utf-8") as f:
            json.dump(patterns, f)
        done = subprocess.run([node, os.path.join(ROOT, "tools", "docs", "onig_compile.js"), modules, listing],
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=120)
    if done.returncode != 0:
        return [("onig_compile.js", done.stderr.decode("utf-8", "replace").strip()[:200])]
    return json.loads(done.stdout.decode("utf-8"))


def sublime_structure(label, rel):
    """The Sublime syntax is YAML, every context it names exists, and every pattern compiles in Oniguruma."""
    try:
        import yaml
    except ImportError:
        print("  [SKIP] %s: no PyYAML" % label)
        return
    with io.open(os.path.join(ROOT, rel), encoding="utf-8") as f:
        text = f.read()
    syntax = yaml.safe_load(text)
    contexts = syntax.get("contexts", {})
    variables = syntax.get("variables", {})
    check("%s: parses as YAML and has a main context" % label, "main" in contexts)
    named, patterns = set(), []

    def visit(items, where):
        for item in items or []:
            if not isinstance(item, dict):
                continue
            for key in ("push", "set", "include"):
                target = item.get(key)
                for name in ([target] if isinstance(target, str) else [t for t in target or [] if isinstance(t, str)]):
                    named.add(name)
                if isinstance(target, list) and target and all(isinstance(t, dict) for t in target):
                    visit(target, where)
            if "match" in item:
                pattern = str(item["match"])
                for _ in range(3):
                    pattern = re.sub(r"\{\{(\w+)\}\}", lambda m: str(variables.get(m.group(1), m.group(0))), pattern)
                patterns.append(("%s: %s" % (where, item["match"]), pattern))

    for name, rules in contexts.items():
        visit(rules, name)
    missing = sorted(n for n in named if n not in contexts and "." not in n)
    check("%s: every context it pushes, sets or includes exists" % label, not missing)
    if missing:
        print("      missing: %s" % missing)
    rejected = onig_rejects(patterns)
    if rejected is None:
        print("  [SKIP] %s: patterns compiled in Oniguruma: no node, or no vscode-oniguruma" % label)
    else:
        check("%s: all %d patterns compile in Oniguruma" % (label, len(patterns)), not rejected)
        for label_, message in rejected[:5]:
            print("      %s: %s" % (label_, message))


def structure_checks():
    """The files of the editors that cannot be run here are at least well formed: XML, property lists, YAML, TOML,
    JSON, and the TextMate and Sublime patterns in the engine those editors use."""
    import xml.etree.ElementTree as ET
    import plistlib
    for rel in ("docs/syntax/kate/objeck.xml", "docs/syntax/jedit/objeck.xml", "docs/syntax/notepadxx/objeck.xml", "docs/syntax/objeck.lang",
                "docs/syntax/sublime/objeck.tmPreferences"):
        try:
            ET.parse(os.path.join(ROOT, rel))
            ok = True
        except ET.ParseError as error:
            ok = False
            print("      %s: %s" % (rel, error))
        check("%s is well-formed XML" % rel, ok)
    for rel in ("docs/syntax/objeck.plist", "docs/syntax/sublime/objeck.tmPreferences"):
        try:
            with io.open(os.path.join(ROOT, rel), "rb") as f:
                plistlib.load(f)
            ok = True
        except Exception as error:
            ok = False
            print("      %s: %s" % (rel, error))
        check("%s is a property list" % rel, ok)
    try:
        import tomllib
        with io.open(os.path.join(ROOT, "tools/lsp/clients/helix/languages.toml"), "rb") as f:
            tomllib.load(f)
        check("tools/lsp/clients/helix/languages.toml is TOML", True)
    except ImportError:
        print("  [SKIP] tools/lsp/clients/helix/languages.toml: no tomllib")
    except Exception as error:
        check("tools/lsp/clients/helix/languages.toml is TOML (%s)" % error, False)
    for rel in ("docs/syntax/vscode/language-configuration.json", "docs/syntax/vscode/package.json"):
        try:
            with io.open(os.path.join(ROOT, rel), encoding="utf-8") as f:
                # language-configuration.json is JSON with comments, which VS Code reads
                json.loads(re.sub(r"^\s*//.*$", "", f.read(), flags=re.M))
            ok = True
        except ValueError:
            ok = False
        check("%s is JSON" % rel, ok)

    with io.open(VSCODE, encoding="utf-8") as f:
        grammar = json.load(f)
    repository = grammar["repository"]
    unresolved = sorted(i for i in textmate_includes(grammar, []) if i.startswith("#") and i[1:] not in repository)
    check("VS Code grammar: every include names a rule of the repository", not unresolved)
    patterns = [("VS Code: %s" % p, p) for p in textmate_patterns(grammar, [])]
    rejected = onig_rejects(patterns)
    if rejected is None:
        print("  [SKIP] VS Code grammar: patterns compiled in Oniguruma: no node, or no vscode-oniguruma")
    else:
        check("VS Code grammar: all %d patterns compile in Oniguruma" % len(patterns), not rejected)
        for label_, message in rejected[:5]:
            print("      %s: %s" % (label_, message))
    for rel in ("tools/lsp/clients/sublime/objeck.sublime-syntax", "docs/syntax/sublime/objeck.sublime-syntax"):
        sublime_structure(rel, rel)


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
    pieces = [next((r for r in main_rules if w in r.pattern), None) for w in (r"^\s*(model)", r"\b(sample)", r"\b(observe)", r"\b(infer)", r"\b(using)\s+(importance")]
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

    word_checks()
    plain_list_checks()
    mirror_checks()
    vim_checks()
    structure_checks()
    textmate_checks()
    emacs_checks()

    if failures:
        print("FAIL: %d check(s) failed" % len(failures))
        return 1
    print("PASS: editor grammars")
    return 0


if __name__ == "__main__":
    sys.exit(main())
