#!/usr/bin/env python3
"""Generate programs/deploy/README.md from welcome.obs.

`welcome.obs` is the index program that ships with the examples, and
`check_examples_index.py` already asserts it stays in step with the folder. It
carries three parallel arrays -- file names, library lists and one-line
descriptions -- so it is the only place those three facts live together.

A hand-written README beside it would be a fourth copy of the same data with
nothing keeping it honest, which is exactly how "33 demos" sat wrong in two
public files for five releases. This derives the README from that source
instead, so the pair cannot drift: regenerate it, or let CI tell you it is
stale.

  write:  python3 tools/cicd/gen_examples_readme.py
  check:  python3 tools/cicd/gen_examples_readme.py --check
"""
import io
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
INDEX = os.path.join(ROOT, "programs", "deploy", "welcome.obs")
README = os.path.join(ROOT, "programs", "deploy", "README.md")


def _array(src, name):
    """Pull one `name := [ "a", "b" ];` array out of the source, in order."""
    m = re.search(re.escape(name) + r"\s*:=\s*\[(.*?)\];", src, re.S)
    if not m:
        raise SystemExit("could not find the '%s' array in welcome.obs" % name)
    return re.findall('"([^"]*)"', m.group(1))


def build():
    src = io.open(INDEX, encoding="utf-8-sig").read()
    files, libs, about = _array(src, "files"), _array(src, "libs"), _array(src, "about")
    if not (len(files) == len(libs) == len(about)):
        raise SystemExit(
            "welcome.obs arrays disagree: %d files, %d libs, %d descriptions"
            % (len(files), len(libs), len(about))
        )

    out = []
    out.append("# Objeck example programs\n")
    out.append(
        "\nThe programs in this folder ship with every Objeck release, in the\n"
        "`examples/` directory of the distribution. `welcome.obs` prints this same\n"
        "index at the terminal:\n"
    )
    out.append("\n```\nobc -src welcome.obs -lib json,net,cipher\nobr welcome.obe\n```\n")
    out.append(
        "\nEach program is self-contained and opens with a comment giving its exact\n"
        "compile and run lines. Run them from this folder (or from `examples/` in an\n"
        "install): two of them read files from `data/`, which ships alongside.\n"
    )
    out.append("\n| Example | Libraries | What it shows |\n|---|---|---|\n")
    for f, l, a in zip(files, libs, about):
        libcell = "`-lib %s`" % l if l else "none"
        out.append("| [`%s`](%s) | %s | %s |\n" % (f, f, libcell, a))

    out.append(
        "\n## Games\n\n"
        "Installed packages also carry three games in `games/`: `checkers`, `draughts`\n"
        "(International draughts in a 3D arena) and `lifter_one` (a helicopter rescue).\n"
        "Each folder has a README, and `play.cmd` (Windows) or `./play.sh` (Linux, macOS)\n"
        "builds and runs it.\n"
        "\n## Building all of them\n"
        "\n`build_examples.py` beside this file reads the **Libraries** column above and\n"
        "compiles each example with exactly what it names:\n"
        "\n```\n"
        "python build_examples.py              compile every example, report\n"
        "python build_examples.py --only json  just the ones whose name matches\n"
        "python build_examples.py --keep       leave the .obe files behind\n"
        "python build_examples.py --opt s0,s3  compile at each optimizer level\n"
        "python build_examples.py --run        also run them, and check each against the\n"
        "                                      'output:' block in its own header\n"
        "```\n"
        "\nIt finds `obc` in `../bin` (an install) or the repo's deploy tree, and exits\n"
        "non-zero if any example fails. CI runs it on every change, so the table above is\n"
        "verified rather than merely written down: a wrong entry in the Libraries column\n"
        "fails the build. With `--run` it also runs the examples that need no display,\n"
        "database, key or network and compares what each prints with the `output:`\n"
        "block at the top of its source, so what a header says an example prints is\n"
        "checked too. In that block `...` stands for text left out, and where a value\n"
        "differs every run `<int>` (a whole number) or `<any>` (some text) stands for just\n"
        "that field; the rest of the line is compared exactly. An example that prints\n"
        "nothing says `# output: none`, and one with no block fails.\n"
    )
    out.append(
        "\n## Building one\n"
        "\nWith no libraries:\n"
        "\n```\nobc -src hello_0.obs\nobr hello_0.obe\n```\n"
        "\nWith them, naming the list from the table above:\n"
        "\n```\nobc -src json_14.obs -lib json,json_stream\nobr json_14.obe\n```\n"
    )
    out.append(
        "\n## Notes\n"
        "\n- Read them in order: 0-13 teach the language, 14-21 work with data, 22-24\n"
        "  are networking, 25-30 are AI and machine learning, 31 is a game, and 32-48 are\n"
        "  AI engineering (MCP tools, agents, actors, retrieval, structured output,\n"
        "  telemetry, forecasting, typed results, prompt literals, agent declarations).\n"
        "  49-51 return to the language (Nil safety, assert, using) and 52 runs an\n"
        "  agent on a model on your own machine.\n"
        "- 32-52 run offline and print the same thing every time: a scripted model stands\n"
        "  in for a real one, so they need no key. Swap in a real backend to use one.\n"
        "- Each program's header gives its compile and run lines and what it prints.\n"
        "- `obc` does not pull in a library's own dependencies, so some `-lib` lists name\n"
        "  libraries the program never uses directly: `ml` needs `csv`, and `query` needs\n"
        "  the rest of its list.\n"
        "- `game_31.obs` opens a window and needs a display; the rest run in a terminal.\n"
        "- `odbc_21.obs` needs an ODBC data source (it explains how to set one up when\n"
        "  it cannot connect), and `llm_29.obs` needs a Gemini API key.\n"
        "- `http_client_22.obs` and `rss_reader_24.obs` need an internet connection.\n"
    )
    out.append(
        "\n---\n"
        "\n*Generated from `welcome.obs` by `tools/cicd/gen_examples_readme.py`.\n"
        "Edit the arrays there, not this file, and regenerate.*\n"
    )
    return "".join(out)


def main():
    text = build()
    check = "--check" in sys.argv
    current = io.open(README, encoding="utf-8").read() if os.path.exists(README) else None
    if check:
        if current != text:
            print("programs/deploy/README.md is stale.")
            print("Regenerate it:  python3 tools/cicd/gen_examples_readme.py")
            return 1
        print("programs/deploy/README.md is current.")
        return 0
    io.open(README, "w", encoding="utf-8", newline="\n").write(text)
    print("wrote programs/deploy/README.md")
    return 0


if __name__ == "__main__":
    sys.exit(main())
