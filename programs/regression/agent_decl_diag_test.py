#!/usr/bin/env python3
"""
Agent declarations (docs/design/AGENT_SYNTAX.md, section 3): what the compiler says about a declaration it
cannot make, where it says it, and what it must leave alone.

Usage: agent_decl_diag_test.py <bin_dir>

<bin_dir> holds obc and obr; the libraries are read from the sibling lib/ directory. No network is used.

Diagnostics (each source is compiled, as an LF and as a CRLF file; obc must fail, write no program, name the
problem and point at the line and column of the text that is wrong):
  the declaration itself: an unknown setting, a setting twice, no model, an empty list, a list that ends in a
  comma, a missing ';', a missing ':', a setting that is not a name, a declaration that is not closed; an unknown
  limit, a limit twice, an empty budget, a budget without braces; one function given as a tool; a class with no '@tool' function given as a tool.
  the user's own text, reported where it was written: a model, instructions, tool, MCP server, tool name,
  limit or trace of the wrong type; a class that does not exist; an undefined name on the second line of a
  value; a parenthesis that is not closed; two values where one is expected; a parameter of an unknown type,
  also when the declaration is the first line of the file; a mistake in the second setting of a line that
  holds two.
  a damaged declaration, before a class with a mistake of its own that must still be reported: a ')' or ']' that
  closes nothing; a '(', '[' or '{' that nothing closes, where a setting starts, after 'budget', where a limit
  starts, in a value and in the parameter list; closers of the wrong kind; no closing '}' at all.

At run time (the program compiles; it must stop with the message and a non-zero exit):
  a tool that is Nil, an MCP server that is Nil.

Left alone or supported (each source must compile and, run, print what it should):
  names that start like the ones the compiler writes ('agent__b', 'agent__x0', 'agent__a'): the parameters of an
  agent and the locals of the code around it (the compiler's own names have a '$' inside, which no program can write);
  an agent in a named bundle, reached by its full name and through 'use'; an agent on the first line of a file;
  a CRLF file; an agent whose tools class is in another file; an agent that needs no MCP library; 'agent' as the
  name of a class with a function called Build; 'agent' as a variable at the start of a statement, a function, a
  method, a parameter and an instance variable; a program with no declaration compiles without the agent library.

Damaged programs (syntax_mutants.py): 300 random mutants of agent_decl_test.obs, from a fixed seed, are compiled;
the compiler may accept or refuse each one, and must not crash or hang on any.
"""
import os, subprocess, sys, tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import syntax_mutants  # noqa: E402

EXE = ".exe" if os.name == "nt" else ""
LIBS = "gen_collect,json,mcp,agent,ai_api,llm_util,regex,mcp_agent,net,net_server,cipher,misc"

HEAD = """use API.MCP, API.Agent, API.AI, Data.JSON, Collection;

class Tools {
\t#~
\tAdd two integers.
\t@tool
\t~#
\tfunction : Add(a : Int, b : Int) ~ Int {
\t\treturn a + b;
\t}
}

class NoTools {
\tfunction : Add(a : Int, b : Int) ~ Int {
\t\treturn a + b;
\t}
}

class T {
\tfunction : Main(args : String[]) ~ Nil {
\t}
}

"""


def run(cmd, env, cwd, timeout=300):
    p = subprocess.run(cmd, cwd=cwd, env=env, capture_output=True, timeout=timeout)
    return p.returncode, (p.stdout + p.stderr).decode("utf-8", "replace")


def where(text, marker, start=0):
    """The 1-based (line, column) of the marker's first character at or after 'start'; a tab is one column, as the compiler counts."""
    at = text.index(marker, start)
    return text.count("\n", 0, at) + 1, at - (text.rfind("\n", 0, at) + 1) + 1


OKB = "\tmodel : ScriptedModel->New(script);\n"

# what, the declaration (after HEAD), text the error must hold, and the text at whose first character the
# error must point
BAD = [
    # ---- the declaration itself ----
    ("an unknown setting", "agent A(script : Vector<AiReply>) {\n" + OKB + "\tengine : \"claude\";\n}\n",
     ["Unknown setting 'engine' in the agent 'A'", "model, instructions, tools, mcp, allow, deny, budget and trace"], "engine :"),
    # the name the setting had before 2026.12.1 is refused, and the message says what to write
    ("the setting's old name", "agent A(script : Vector<AiReply>) {\n\tbackend : ScriptedModel->New(script);\n}\n",
     ["The setting 'backend' of an agent is now 'model': write 'model : ...;' in the agent 'A'"], "backend :"),
    ("the old name beside the new one", "agent A(script : Vector<AiReply>) {\n" + OKB + "\tbackend : ScriptedModel->New(script);\n}\n",
     ["The setting 'backend' of an agent is now 'model'"], "backend :"),
    ("a setting twice", "agent A(script : Vector<AiReply>) {\n" + OKB + "\tinstructions : \"a\";\n\tinstructions : \"b\";\n}\n",
     ["The agent 'A' has 'instructions' twice"], "instructions : \"b\""),
    ("no model", "agent Quiet {\n\tinstructions : \"a\";\n}\n",
     ["The agent 'Quiet' has no model", "model : AnthropicModel->New("], "Quiet {"),
    ("an empty declaration", "agent Empty {\n}\n",
     ["The agent 'Empty' has no model"], "Empty {"),
    ("an empty list", "agent A(script : Vector<AiReply>) {\n" + OKB + "\ttools : ;\n}\n",
     ["Expected a value for an entry of 'tools' of the agent 'A'"], ";\n}\n"),
    ("a list that ends in a comma", "agent A(script : Vector<AiReply>) {\n" + OKB + "\ttools : Tools, ;\n}\n",
     ["Expected a value for an entry of 'tools'"], ";\n}\n"),
    ("a missing ';'", "agent A(script : Vector<AiReply>) {\n\tmodel : ScriptedModel->New(script)\n}\n",
     ["Expected ';' after 'model' of the agent 'A', found '}'"], "}\n"),
    ("a missing ':'", "agent A(script : Vector<AiReply>) {\n\tmodel ScriptedModel->New(script);\n}\n",
     ["Expected ':' after 'model', found identifier 'ScriptedModel'"], "ScriptedModel->New(script);\n}"),
    ("a setting that is not a name", "agent A(script : Vector<AiReply>) {\n" + OKB + "\t\"tools\" : Tools;\n}\n",
     ["Expected a setting of the agent 'A'", "each written 'name : value;'"], "tools\" : Tools"),
    ("a declaration that is not closed", "agent Open(script : Vector<AiReply>) {\n" + OKB,
     ["The agent 'Open' is not closed: expected '}'"], "agent Open"),
    ("an unknown limit", "agent A(script : Vector<AiReply>) {\n" + OKB + "\tbudget { turns : 3; }\n}\n",
     ["Unknown limit 'turns' in the budget of the agent 'A'", "steps, tokens, tool_calls, model_calls, wall_ms, model_call_ms and cost"], "turns : 3"),
    ("a limit twice", "agent A(script : Vector<AiReply>) {\n" + OKB + "\tbudget { steps : 3; tokens : 9; steps : 4; }\n}\n",
     ["The budget of the agent 'A' has 'steps' twice"], "steps : 4"),
    ("an empty budget", "agent A(script : Vector<AiReply>) {\n" + OKB + "\tbudget { }\n}\n",
     ["The budget of the agent 'A' is empty"], "budget { }"),
    ("a budget without braces", "agent A(script : Vector<AiReply>) {\n" + OKB + "\tbudget : 8;\n}\n",
     ["Expected '{' after 'budget'", "budget { steps : 8; tokens : 5000; }"], ": 8;"),
    ("a limit with no ';'", "agent A(script : Vector<AiReply>) {\n" + OKB + "\tbudget { steps : 3 }\n}\n",
     ["Expected ';' after the limit 'steps', found '}'"], "}\n}\n"),
    ("one function as a tool", "agent A(script : Vector<AiReply>) {\n" + OKB + "\ttools : Tools->Add;\n}\n",
     ["A tool of an agent is a class, not one function", "'allow' or 'deny'"], "Tools->Add;"),
    ("a class with no '@tool' function as a tool", "agent A(script : Vector<AiReply>) {\n" + OKB + "\ttools : Tools, NoTools;\n}\n",
     ["The class 'NoTools', named in 'tools' of the agent 'A', has no '@tool' function"], "NoTools;"),
    # ---- the user's own text ----
    ("a model that is not one", "agent A {\n\tmodel : \"not a model\";\n}\n",
     ["Invalid cast between classes: 'API.AI.AiModel' and 'System.String'"], "not a model\";"),
    ("instructions that are a number", "agent A(script : Vector<AiReply>) {\n" + OKB + "\tinstructions : 42;\n}\n",
     ["Invalid cast with classes: System.String and Int"], "42;"),
    ("a tool that is a string", "agent A(script : Vector<AiReply>) {\n" + OKB + "\ttools : Tools, script->Size()->ToString();\n}\n",
     ["Invalid cast between classes: 'API.Agent.AgentTool' and 'System.String'"], "ToString();"),
    ("a class that does not exist", "agent A(script : Vector<AiReply>) {\n" + OKB + "\ttools : Tools, Missing;\n}\n",
     ["Undefined class: 'Missing'"], "Missing;"),
    ("an MCP server that is not one", "agent A(script : Vector<AiReply>) {\n" + OKB + "\tmcp : script;\n}\n",
     ["Invalid cast between classes: 'API.MCP.McpClient' and 'Collection.Vector'"], "script;\n}"),
    ("a tool name that is a number", "agent A(script : Vector<AiReply>) {\n" + OKB + "\tallow : \"add\", 7;\n}\n",
     ["Invalid cast with classes: System.String and Int"], "7;"),
    ("a limit that is a string", "agent A(script : Vector<AiReply>) {\n" + OKB + "\tbudget { tokens : 100; steps : \"eight\"; }\n}\n",
     ["Invalid cast with classes: System.Int and System.String"], "eight\";"),
    ("a trace that is a number", "agent A(script : Vector<AiReply>) {\n" + OKB + "\ttrace : script->Size();\n}\n",
     ["Invalid cast with classes: API.Agent.AgentTraceSink and Int"], "script->Size();"),
    ("an undefined name on the second line of a value", "agent A(script : Vector<AiReply>) {\n" + OKB + "\tinstructions : \"a\" +\n\t\t\tundefined_name;\n}\n",
     ["Undefined variable: 'undefined_name'"], "undefined_name;"),
    # a word that starts a declaration is not the end of the agent when no name follows it: it is the value's mistake
    ("a declaration's keyword used as a name in a value", "agent A(script : Vector<AiReply>) {\n\tmodel : ScriptedModel->New(record);\n\ttools : Tools;\n}\n",
     ["Expected expression, found keyword 'record'"], "record);"),
    ("a declaration's keyword used as a limit", "agent A(script : Vector<AiReply>) {\n" + OKB + "\tbudget { steps : class; }\n\ttools : Tools;\n}\n",
     ["Expected expression, found keyword 'class'"], "class;"),
    ("a parenthesis that is not closed", "agent A(script : Vector<AiReply>) {\n\tmodel : ScriptedModel->New(script;\n\tinstructions : \"a\";\n}\n",
     ["found ';'"], ";\n\tinstructions"),
    ("two values where one is expected", "agent A(script : Vector<AiReply>, extra : String) {\n" + OKB + "\tinstructions : extra extra;\n}\n",
     ["found identifier 'extra'"], "extra;"),
    ("a parameter of an unknown type", "agent A(script : Vector<AiReply>, n : Intt) {\n" + OKB + "}\n",
     ["Undefined class or enum: 'Intt'"], "n : Intt)"),
    ("a mistake in the second setting of a line that holds two", "agent A(script : Vector<AiReply>) { model : ScriptedModel->New(script); instructions : 42; }\n",
     ["Invalid cast with classes: System.String and Int"], "42; }"),
    ("a mistake in the third entry of a list on one line", "agent A(script : Vector<AiReply>) {\n" + OKB + "\ttools : Tools, AgentTools->Calculator(), Nope;\n}\n",
     ["Undefined class: 'Nope'"], "Nope;"),
]

# a declaration on the first line of a file, where there is no line above it for the compiler's own code
FIRST_LINE = ("agent A(n : Intt) { model : API.AI.ScriptedModel->New(Nil); }\nclass T {\n\tfunction : Main(args : String[]) ~ Nil {\n\t}\n}\n",
              "Undefined class or enum: 'Intt'", "n : Intt)")

RUNTIME = [
    ("a tool that is Nil",
     "agent A(script : Vector<AiReply>, extra : AgentTool) {\n" + OKB + "\ttools : extra;\n}\n"
     "class Go {\n\tfunction : Main(args : String[]) ~ Nil {\n\t\tA->Build(Nil, Nil);\n\t\t\"not reached\"->PrintLine();\n\t}\n}\n",
     "agent 'A': a tool is Nil"),
    ("an MCP server that is Nil",
     "agent A(script : Vector<AiReply>, remote : McpClient) {\n" + OKB + "\tmcp : remote;\n}\n"
     "class Go {\n\tfunction : Main(args : String[]) ~ Nil {\n\t\tA->Build(Nil, Nil);\n\t\t\"not reached\"->PrintLine();\n\t}\n}\n",
     "agent 'A': an 'mcp' server is Nil"),
]

SCRIPT = ("\t\tscript := Vector->New()<AiReply>;\n\t\tscript->AddBack(AiReply->Ask(\"1\", \"add\", \"{\\\"a\\\":2,\\\"b\\\":3}\"));\n"
          "\t\tscript->AddBack(AiReply->Say(\"done\"));\n")
SHOW = ("\t\teach(step in result->GetSteps()) {\n\t\t\teach(r in step->GetResults()) {\n\t\t\t\t\"{$r->GetToolName()}={$r->GetContent()}\"->PrintLine();\n\t\t\t};\n\t\t};\n"
        "\t\tresult->GetText()->PrintLine();\n")
TOOLS = "class Tools {\n\t#~\n\tAdd two integers.\n\t@tool\n\t~#\n\tfunction : Add(a : Int, b : Int) ~ Int {\n\t\treturn a + b;\n\t}\n}\n"

# what, {file: text}, what the program prints, libraries, CRLF
OK = [
    ("an agent in a named bundle, by its full name",
     {"main.obs": "use API.MCP, API.Agent, API.AI, Collection;\n\nbundle Shop {\n" + TOOLS + "\tagent Clerk(script : Vector<AiReply>) {\n\t" + OKB + "\t\ttools : Tools;\n\t}\n}\n\n"
                  "class Go {\n\tfunction : Main(args : String[]) ~ Nil {\n" + SCRIPT + "\t\tresult := Shop.Clerk->Build(script)->Run(\"go\");\n" + SHOW + "\t}\n}\n"},
     "add=5\ndone\n", LIBS, False),
    ("an agent in a named bundle, through 'use'",
     {"main.obs": "use API.MCP, API.Agent, API.AI, Collection, Shop;\n\nbundle Shop {\n" + TOOLS + "\tagent Clerk(script : Vector<AiReply>) {\n\t" + OKB + "\t\ttools : Shop.Tools;\n\t}\n}\n\n"
                  "bundle Default {\nclass Go {\n\tfunction : Main(args : String[]) ~ Nil {\n" + SCRIPT + "\t\tresult := Clerk->Build(script)->Run(\"go\");\n" + SHOW + "\t}\n}\n}\n"},
     "add=5\ndone\n", LIBS, False),
    ("an agent on the first line of a file",
     {"main.obs": "agent First { model : API.AI.ScriptedModel->New(Nil)->Add(API.AI.AiReply->Say(\"first\")); }\n"
                  "class Go {\n\tfunction : Main(args : String[]) ~ Nil {\n\t\tFirst->Build()->Run(\"go\")->GetText()->PrintLine();\n\t}\n}\n"},
     "first\n", "gen_collect,json,agent,ai_api,llm_util,regex,net,cipher,misc", False),
    ("a CRLF file",
     {"main.obs": "use API.MCP, API.Agent, API.AI, Collection;\n\n" + TOOLS + "\nagent Clerk(script : Vector<AiReply>) {\n" + OKB + "\tinstructions : \"two\n lines\";\n\ttools : Tools,\n\t\tAgentTools->Calculator();\n"
                  "\tbudget {\n\t\tsteps : 4;\n\t}\n}\n\nclass Go {\n\tfunction : Main(args : String[]) ~ Nil {\n" + SCRIPT + "\t\tresult := Clerk->Build(script)->Run(\"go\");\n" + SHOW + "\t}\n}\n"},
     "add=5\ndone\n", LIBS, True),
    ("an agent whose tools class is in another file",
     {"main.obs": "use API.MCP, API.Agent, API.AI, Collection;\n\nagent Clerk(script : Vector<AiReply>) {\n" + OKB + "\ttools : Tools;\n}\n\n"
                  "class Go {\n\tfunction : Main(args : String[]) ~ Nil {\n" + SCRIPT + "\t\tresult := Clerk->Build(script)->Run(\"go\");\n" + SHOW + "\t}\n}\n",
      "tools.obs": "use API.MCP;\n\n" + TOOLS},
     "add=5\ndone\n", LIBS, False),
    # the names the compiler writes for an agent ('agent$b', 'agent$x0', 'agent$a', ...) cannot be written by a program, so a
    # program's own 'agent__b', 'agent__x0' and 'agent__a' are ordinary names, in the parameters and the code around the agent
    ("parameters and locals named like the compiler's own names",
     {"main.obs": "use API.MCP, API.Agent, API.AI, Collection;\n\nagent Clerk(agent__b : Vector<AiReply>, agent__x0 : Int, agent__a : Int) {\n\tmodel : ScriptedModel->New(agent__b);\n"
                  "\ttools : Tools;\n\tbudget { steps : agent__x0 + agent__a; }\n}\n\n" + TOOLS + "\n"
                  "class Go {\n\tfunction : Main(args : String[]) ~ Nil {\n" + SCRIPT + "\t\tagent__r := 3;\n\t\tagent__g := 4;\n"
                  "\t\tresult := Clerk->Build(script, agent__r, agent__g)->Run(\"go\");\n" + SHOW + "\t}\n}\n"},
     "add=5\ndone\n", LIBS, False),
    ("an agent that needs no MCP library",
     {"main.obs": "use API.Agent, API.AI, Collection;\n\nagent Clerk(script : Vector<AiReply>) {\n" + OKB + "\ttools : AgentTools->Calculator();\n\tbudget { steps : 2; }\n}\n\n"
                  "class Go {\n\tfunction : Main(args : String[]) ~ Nil {\n\t\tscript := Vector->New()<AiReply>;\n\t\tscript->AddBack(AiReply->Say(\"no mcp\"));\n"
                  "\t\tClerk->Build(script)->Run(\"go\")->GetText()->PrintLine();\n\t}\n}\n"},
     "no mcp\n", "gen_collect,json,agent,ai_api,llm_util,regex,net,cipher,misc", False),
    # the ',' between type arguments is not the end of a list entry (it was: 'Expected expression, found '->'')
    ("list entries with type arguments, nested ones, and a '<' that compares",
     {"main.obs": "use API.MCP, API.Agent, API.AI, Collection;\n\nclass Factory<K : Compare, V> {\n\tNew() {}\n\tmethod : public : MakeTool() ~ AgentTool {\n\t\treturn AgentTools->Calculator();\n\t}\n"
                  "\tmethod : public : MakeClock() ~ AgentTool {\n\t\treturn AgentTools->CurrentTime();\n\t}\n}\n\n"
                  "agent One(script : Vector<AiReply>) {\n" + OKB + "\ttools : Factory->New()<String, IntRef>->MakeTool();\n}\n\n"
                  "agent Two(script : Vector<AiReply>, n : Int) {\n" + OKB +
                  "\ttools : Factory->New()<String, Vector<Pair<IntRef, String>>>->MakeTool(), Tools, Factory->New()<String, IntRef>->MakeClock();\n"
                  "\tallow : n < 3 ? \"calculator\" : \"none\", Map->New()<String, IntRef>->Size() = 0 ? \"add\" : \"none\";\n}\n\n" + TOOLS +
                  "\nclass Go {\n\tfunction : Main(args : String[]) ~ Nil {\n\t\tscript := Vector->New()<AiReply>;\n\t\tscript->AddBack(AiReply->Say(\"one\"));\n"
                  "\t\tOne->Build(script)->Run(\"go\")->GetText()->PrintLine();\n" + SCRIPT + "\t\tresult := Two->Build(script, 1)->Run(\"go\");\n" + SHOW + "\t}\n}\n"},
     "one\nadd=5\ndone\n", LIBS, False),
    ("'agent' as the name of a class, with a function called Build",
     {"main.obs": "class agent {\n\t@name : String;\n\tNew(name : String) {\n\t\t@name := name;\n\t}\n\tmethod : public : Name() ~ String {\n\t\treturn @name;\n\t}\n"
                  "\tfunction : Build(count : Int) ~ Int {\n\t\treturn count + 1;\n\t}\n}\n\n"
                  "class Go {\n\tfunction : Main(args : String[]) ~ Nil {\n\t\tmade := agent->New(\"named\");\n\t\tmade->Name()->PrintLine();\n\t\tagent->Build(1)->PrintLine();\n\t}\n}\n"},
     "named\n2\n", "", False),
    ("'agent' as a variable at the start of a statement, a function, a method, a parameter and an instance variable",
     {"main.obs": "class Go {\n\t@agent : String;\n\tNew(agent : String) {\n\t\t@agent := agent;\n\t}\n\tmethod : public : agent() ~ String {\n\t\treturn @agent;\n\t}\n"
                  "\tfunction : agent(agent : Int) ~ Int {\n\t\treturn agent * 2;\n\t}\n"
                  "\tfunction : Main(args : String[]) ~ Nil {\n\t\tagent := 4;\n\t\tagent += 1;\n\t\tagent->PrintLine();\n\t\tagent(agent)->PrintLine();\n"
                  "\t\tGo->New(\"field\")->agent()->PrintLine();\n\t\tbudget := agent;\n\t\ttools := budget + 1;\n\t\ttools->PrintLine();\n\t}\n}\n"},
     "5\n10\nfield\n6\n", "", False),
]


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    bin_dir = os.path.abspath(sys.argv[1])
    obc = os.path.join(bin_dir, "obc" + EXE)
    obr = os.path.join(bin_dir, "obr" + EXE)
    env = dict(os.environ)
    env["OBJECK_LIB_PATH"] = os.path.join(os.path.dirname(bin_dir), "lib")
    failures = []

    def check(name, cond, detail=""):
        line = "  [%s] %s%s" % ("PASS" if cond else "FAIL", name, "" if cond else "\n         " + str(detail)[-900:])
        print(line.encode("ascii", "replace").decode("ascii"))
        if not cond:
            failures.append(name)

    with tempfile.TemporaryDirectory(prefix="agent-decl-") as work:
        def compile_files(name, files, crlf=False, libs=LIBS):
            sources = []
            for file_name, text in files.items():
                src = os.path.join(work, name + "_" + file_name)
                with open(src, "wb") as f:
                    f.write(text.replace("\n", "\r\n").encode("utf-8") if crlf else text.encode("utf-8"))
                sources.append(src)
            obe = os.path.join(work, name + ".obe")
            if os.path.exists(obe):
                os.remove(obe)
            cmd = [obc, "-src", ",".join(sources), "-dest", obe]
            if libs:
                cmd += ["-lib", libs]
            code, out = run(cmd, env, work)
            return code, out, obe

        def diagnostic(tag, label, text, needles, marker, crlf, start=0):
            line, col = where(text, marker, start)
            code, out, obe = compile_files(tag, {"main.obs": text}, crlf=crlf)
            ok = code != 0 and not os.path.exists(obe) and all(n in out for n in needles)
            check("diagnostic: %s" % label, ok, out)
            at = [l for l in out.splitlines() if needles[0] in l]
            check("  at line %d, column %d" % (line, col), bool(at) and ":(%d,%d):" % (line, col) in at[0], out)

        for i, (what, body, needles, marker) in enumerate(BAD):
            for crlf in (False, True):
                diagnostic("bad%d%s" % (i, "c" if crlf else ""), "%s%s" % (what, " (CRLF)" if crlf else ""), HEAD + body, needles, marker, crlf, len(HEAD))

        text, needle, marker = FIRST_LINE
        diagnostic("first", "a parameter of an unknown type, in a declaration on the first line of a file", text, [needle], marker, False)

        # an error inside a declaration leaves the rest of the file checked as before: one error, not a flood
        code, out, obe = compile_files("one", {"main.obs": HEAD + "agent A(script : Vector<AiReply>) {\n" + OKB + "\tmodel : \"x\";\n}\n"})
        errors = [l for l in out.splitlines() if ".obs:(" in l and "Warning:" not in l]
        check("one mistake in a declaration is one error", len(errors) == 1, out)

        for i, (what, body, message) in enumerate(RUNTIME):
            code, out, obe = compile_files("run%d" % i, {"main.obs": HEAD.replace("class T {\n\tfunction : Main(args : String[]) ~ Nil {\n\t}\n}\n", "") + body})
            if code != 0:
                check("at run time: %s" % what, False, out)
                continue
            code, out = run([obr, obe], env, work)
            check("at run time: %s stops the program with a message" % what, code != 0 and message in out and "not reached" not in out, out)

        for i, (what, files, expect, libs, crlf) in enumerate(OK):
            code, out, obe = compile_files("ok%d" % i, files, crlf=crlf, libs=libs)
            if code != 0:
                check("works: %s" % what, False, out)
                continue
            code, out = run([obr, obe], env, work)
            check("works: %s" % what, code == 0 and expect in out.replace("\r\n", "\n"), out)

        # the agent library is needed by a declaration and only by a declaration
        code, out, obe = compile_files("plain", {"main.obs": "class T {\n\tfunction : Main(args : String[]) ~ Nil { \"x\"->PrintLine(); }\n}\n"}, libs="")
        check("a program with no declaration needs no agent library", code == 0, out)
        code, out, obe = compile_files("nolib", {"main.obs": "agent A { model : Nil; }\nclass T {\n\tfunction : Main(args : String[]) ~ Nil {}\n}\n"}, libs="gen_collect")
        check("a declaration without the agent library is an error that names its classes", code != 0 and not os.path.exists(obe) and "API.Agent." in out, out)

        # a mistake that ends the reading of a setting early does not flood the rest of the file with errors
        code, out, obe = compile_files("few", {"main.obs": HEAD + "agent A(script : Vector<AiReply>) {\n" + OKB + "\tbudget : 8;\n\tinstructions : \"a\";\n}\n"})
        errors = [l for l in out.splitlines() if ".obs:(" in l and "Warning:" not in l]
        check("a budget without braces is one error", len(errors) == 1, out)

        # A value with more chained operators than a statement may have: the reading of the file is given up
        # from inside the two scanners an agent is read with (the class written for it, and the piece of the
        # user's text inside that class). It is one error, and the parser is put back as it was for the files
        # read after it: the names the compiler uses for the pieces ('agent__x0') are ordinary names there, and
        # a mistake in a later file is reported at its place. (Neither scanner swap was undone, so two scanners
        # were never released and the parser was left pointing at the pieces of an agent that was gone: a
        # sanitizer build of obc shows both, and in a release build the mistake in the later file went unsaid.)
        long_sum = " + ".join(["1"] * 2100)
        later_ok = "class Later {\n\tfunction : F() ~ Int {\n\t\tagent__x0 := 1;\n\t\tagent__x7 := 2;\n\t\treturn agent__x0 + agent__x7;\n\t}\n}\n"
        later_bad = "class Later {\n\tfunction : F() ~ Int {\n\t\tagent__x0 := 1;\n\t\treturn agent__x0 +;\n\t}\n}\n"
        for label, setting in (("model", "\tmodel : ScriptedModel->New(script)->Add(AiReply->Say((%s)->ToString()));\n" % long_sum),
                               ("instructions", OKB + "\tinstructions : (%s)->ToString();\n" % long_sum),
                               ("an entry of tools", OKB + "\ttools : Tools, script->Size() = %s ? AgentTools->Calculator() : Nil;\n" % long_sum),
                               ("a limit", OKB + "\tbudget { steps : %s; }\n" % long_sum)):
            first = HEAD + "agent Deep(script : Vector<AiReply>) {\n" + setting + "}\n"
            for files, want in (({"a.obs": first}, 1), ({"a.obs": first, "b.obs": later_ok}, 1), ({"a.obs": first, "b.obs": later_bad}, 2)):
                code, out, obe = compile_files("deep", files)
                errors = [l for l in out.splitlines() if ".obs:(" in l and "Warning:" not in l]
                ok = code != 0 and not os.path.exists(obe) and len(errors) == want and "Expression is too long" in errors[0] and "deep_a.obs" in errors[0]
                if want == 2:
                    ok = ok and "deep_b.obs:(4,21): Expected expression" in errors[1]
                check("%s with more than 2000 chained operators is one error%s" %
                      (label, "" if len(files) == 1 else ", and a later file is read as any other (%d error(s) in all)" % want), ok, out[-900:])

        # A ')' or ']' that closes nothing, where a setting starts or after 'budget': the declaration still ends
        # at its own '}', so a mistake in the class after it is reported, at its place. (The stray token used
        # to take the recovery's depth below zero; the agent's '}' was then skipped as nested, the rest of the
        # file was read as part of the agent, and the later mistake was never reported.)
        later = "\nclass Later {\n\tfunction : F() ~ Int {\n\t\treturn 1 +;\n\t}\n}\n"
        for label, body, first in (
                ("a stray ')' where a setting starts", "agent Broken { ); }\n", "Expected a setting of the agent 'Broken', found ')'"),
                ("a stray ']' where a setting starts", "agent Broken { ]; }\n", "Expected a setting of the agent 'Broken', found ']'"),
                ("a stray ')' with no ';' after it", "agent Broken {\n\t)\n}\n", "Expected a setting of the agent 'Broken', found ')'"),
                ("a stray ')' after 'budget'", "agent Broken { budget ); }\n", "Expected '{' after 'budget'"),
                ("a stray ']' after 'budget'", "agent Broken {\n\tbudget ] 8;\n}\n", "Expected '{' after 'budget'")):
            text = HEAD + body + later
            line, col = where(text, ";\n\t}\n}\n", len(HEAD))
            code, out, obe = compile_files("stray", {"main.obs": text})
            errors = [l for l in out.splitlines() if ".obs:(" in l and "Warning:" not in l]
            check("%s: the mistake in the class after the agent is still reported, at line %d, column %d" % (label, line, col),
                  code != 0 and not os.path.exists(obe) and first in out and any("Expected expression" in l and ":(%d,%d):" % (line, col) in l for l in errors), out)
            check("  and nothing else is: the agent's two errors and that one", len(errors) == 3 and "has no model" in out, out)
            # with nothing wrong after it, the agent's errors are the only ones
            code, out, obe = compile_files("stray_alone", {"main.obs": HEAD + body})
            errors = [l for l in out.splitlines() if ".obs:(" in l and "Warning:" not in l]
            check("%s: the rest of the file is read as before" % label, code != 0 and len(errors) == 2 and first in out and "has no model" in out, out)
        # brackets that do pair are still skipped whole: the ';' inside them does not end the setting
        code, out, obe = compile_files("paired", {"main.obs": HEAD + "agent Broken { (a; b) [c; d] {e; f}; model : API.AI.ScriptedModel->New(Nil); }\n" + later})
        errors = [l for l in out.splitlines() if ".obs:(" in l and "Warning:" not in l]
        check("paired brackets where a setting starts are skipped whole", code != 0 and len(errors) == 2 and "found '('" in out and "Expected expression" in out, out)

        # An opener that nothing closes, or that the wrong kind of closer follows. The recovery counted '(',
        # '[' and '{' as one depth, so in 'agent Broken { ( }' the agent's own '}' closed the '(': it was
        # skipped, the class after the agent was read as part of it, and that class's mistake was never
        # reported. A closer now closes only its own kind ('}' also what is left open inside its braces), a '}'
        # with no '{' open is the agent's, and a declaration that was never closed ends in front of the next
        # 'class' rather than at the end of the file. Each shape: the agent's first error, the mistake in the
        # class after it at its place, and no more errors than listed.
        for label, body, first, count in (
                ("an unclosed '(' where a setting starts", "agent Broken { ( }\n", "Expected a setting of the agent 'Broken', found '('", 3),
                ("an unclosed '[' where a setting starts", "agent Broken { [ }\n", "Expected a setting of the agent 'Broken', found '['", 3),
                ("an unclosed '{' where a setting starts", "agent Broken { { }\n", "The agent 'Broken' is not closed", 3),
                ("an unclosed '(', a ';' and a setting", "agent Broken { ( ; model : Nil; }\n", "Expected a setting of the agent 'Broken', found '('", 3),
                ("a '(' closed by ']'", "agent Broken { ( ] }\n", "Expected a setting of the agent 'Broken', found '('", 3),
                ("a '[' closed by ')'", "agent Broken { [ ) }\n", "Expected a setting of the agent 'Broken', found '['", 3),
                ("an unclosed '(' inside braces", "agent Broken { { ( } }\n", "Expected a setting of the agent 'Broken', found '{'", 3),
                ("a '{' inside an unclosed '('", "agent Broken { ( { } }\n", "Expected a setting of the agent 'Broken', found '('", 3),
                ("a '(' and a '{' closed in the wrong order", "agent Broken { ( { ) } }\n", "Expected a setting of the agent 'Broken', found '('", 3),
                ("an unclosed '(' after 'budget'", "agent Broken { budget ( }\n", "Expected '{' after 'budget'", 3),
                ("an unclosed '[' after 'budget'", "agent Broken { budget [ }\n", "Expected '{' after 'budget'", 3),
                ("an unclosed '(' where a limit starts", "agent Broken { budget { ( } }\n", "Expected a limit of the budget, found '('", 4),
                ("an unclosed '(' where a limit starts, the budget's '}' missing", "agent Broken { budget { ( }\n", "Expected a limit of the budget, found '('", 4),
                ("an unclosed '(' in a limit's value", "agent Broken { budget { steps : ( ; } }\n", "has no model", 2),
                ("an unclosed '{' in a limit's value", "agent Broken { budget { steps : { ; } }\n", "Expected ';' after the limit 'steps'", 3),
                ("an unclosed '(' in a value", "agent Broken { model : Later( }\n", "Expected ';' after 'model' of the agent 'Broken', found '}'", 2),
                ("an unclosed '{' in a value", "agent Broken { model : Later({ ; }\n", "The agent 'Broken' is not closed", 3),
                ("an unclosed '[' in a list", "agent Broken { tools : Tools[ , Later }\n", "Expected ';' after 'tools' of the agent 'Broken', found '}'", 3),
                ("an unclosed parameter list", "agent Broken(count : Int { model : Nil; }\n", "The parameter list of the agent 'Broken' is not closed", 2),
                ("a declaration with no '}' at all", "agent Broken { model : Nil;\n", "The agent 'Broken' is not closed", 2)):
            text = HEAD + body + later
            line, col = where(text, ";\n\t}\n}\n", len(HEAD))
            for crlf in (False, True):
                code, out, obe = compile_files("damaged", {"main.obs": text}, crlf=crlf)
                errors = [l for l in out.splitlines() if ".obs:(" in l and "Warning:" not in l]
                check("%s%s: the mistake in the class after the agent is still reported, at line %d, column %d" % (label, " (CRLF)" if crlf else "", line, col),
                      code != 0 and not os.path.exists(obe) and first in out and any("Expected expression" in l and ":(%d,%d):" % (line, col) in l for l in errors), out)
                check("  and the agent's errors are the only others (%d in all)" % count, len(errors) == count, out)

        with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "agent_decl_test.obs"), encoding="utf-8") as f:
            source = f.read()
        accepted, refused, findings = syntax_mutants.smoke(bin_dir, [source], LIBS + ",llm_util,regex", work, 300, 20261126)
        check("300 damaged programs: the compiler answers every one (%d accepted, %d refused)" % (accepted, refused),
              not findings and accepted + refused == 300, findings)

    if failures:
        print("FAIL: %d check(s) failed" % len(failures))
        return 1
    print("PASS: agent declaration diagnostics")
    return 0


if __name__ == "__main__":
    sys.exit(main())
