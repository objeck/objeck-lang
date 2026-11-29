#!/usr/bin/env python3
"""
test_bash_compat.py -- a static guard for macOS's /bin/bash 3.2 (R4-S4-1, tightened in the second look).

Every gate script that runs on the Mac starts with #!/bin/bash or #!/usr/bin/env bash, which
there is bash 3.2.57. Two things bite:

  * under `set -u` (any spelling: `set -u`, `set -eu`, `set -e -u`, `set -euo pipefail`,
    `set -o nounset`, a `#!/bin/bash -u` shebang), expanding an EMPTY array as "${name[@]}",
    unquoted ${name[@]}, or ${name[*]} is an "unbound variable" error (fixed in bash 4.4). An array
    that can be empty is expanded as ${name[@]+"${name[@]}"}. A bare expansion is allowed only for
    an array listed in PROVEN_NONEMPTY with the reason.
  * bash 4+ only constructs: associative arrays, ${v,,} ${v^^}, mapfile/readarray, &>>, |&,
    negative array indices, [[ -v ]], local -n, wait -n, coproc, ;;& and ;&.

The behavioural twin is tools/cicd/test_bash32_arrays.sh, which the Mac session runs under the
real 3.2 shell. Linux cannot run 3.2, so this lint is what keeps the next change honest here.
"""
import glob
import os
import re
import unittest

REPO = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
GATE_GLOBS = ["tools/cicd/*.sh", "tools/packaging/*.sh", "tools/packaging/*/*.sh", "tools/deps/*.sh",
              "core/release/*.sh", "programs/regression/*.sh"]

# (file, array) -> why it cannot be empty where it is expanded bare
PROVEN_NONEMPTY = {
    ("tools/cicd/check_release_config.sh", "STEPS"): "a literal list of steps",
    ("tools/cicd/post_release.sh", "ARCHIVES"): "guarded by `[ ${#ARCHIVES[@]} -gt 0 ] || bad` just above",
    ("tools/cicd/macos_install_test.sh", "FAILURES"): "printed only after `[ ${#FAILURES[@]} -eq 0 ]` returned",
    ("tools/cicd/release_finish.sh", "ARGS"): "starts as (--playground --site)",
    ("tools/cicd/verify_platform.sh", "STUBS"): "inside `if [ ${#STUBS[@]} -gt 0 ]`",
    ("tools/packaging/build_deb.sh", "CORE"): "`[ ${#CORE[@]} -gt 0 ] || die` just above (Debian only)",
    ("tools/packaging/build_deb.sh", "OPTIONAL"): "inside `if [ ${#OPTIONAL[@]} -gt 0 ]` (Debian only)",
    ("tools/packaging/build_portable_linux.sh", "DOCKER"): "defaults to (docker); Linux/docker host",
    ("tools/packaging/test_portable_linux.sh", "DOCKER"): "defaults to docker; Linux/docker host",
    ("tools/packaging/test_portable_linux.sh", "IMAGES"): "`[ ${#IMAGES[@]} -gt 0 ] || die` before the loop",
    ("tools/packaging/test_portable_linux.sh", "run"): "set to a docker command line just before",
    ("tools/packaging/test_deb.sh", "DOCKER"): "defaults to docker; Linux/docker host",
    ("tools/packaging/test_deb.sh", "IMAGES"): "`[ ${#IMAGES[@]} -gt 0 ] || exit 1` before the loop",
    ("tools/packaging/test_smoke_hang.sh", "DOCKER"): "defaults to docker; Linux/docker host",
    ("tools/packaging/test_build_portable_failure.sh", "DOCKER"): "defaults to docker; Linux/docker host",
    ("tools/packaging/test_build_portable_failure.sh", "real"): "split from the non-empty $REAL_DOCKER",
    ("tools/packaging/test_portable_linux.sh", "mounts"): "a literal pair of -v options",
    ("core/release/macos_uninstall.sh", "RC_FILES"): "a literal list of two files",
    ("tools/cicd/verify_platform.sh", "DEPLOY"): "set by every supported platform branch of the case; the others exit 2",
    ("tools/packaging/test_deb.sh", "FAILED"): "printed inside `if [ ${#FAILED[@]} -gt 0 ]`",
    ("tools/packaging/test_portable_linux.sh", "FAILED"): "printed inside `if [ ${#FAILED[@]} -gt 0 ]`",
    ("tools/deps/build_linux_portable_deps.sh", "CMAKE_COMMON"): "a literal list of cmake options",
    ("tools/deps/build_macos_deps.sh", "CMAKE_COMMON"): "a literal list of cmake options",
    ("tools/deps/build_macos_deps.sh", "AUTOTOOLS_ENV"): "a literal list of environment assignments",
    ("tools/deps/build_quic_deps.sh", "COMMON"): "a literal list of cmake options",
}

# files where a bash 4+ construct is acceptable, with the reason
BASH4_OK = {
    "tools/packaging/build_deb.sh": "builds a .deb; dpkg exists only on Debian-family Linux",
}

BASH4 = [
    (re.compile(r"\b(declare|local|typeset)\s+-[a-zA-Z]*A"), "associative array"),
    (re.compile(r"\$\{[A-Za-z_][A-Za-z_0-9]*(,,|\^\^|,|\^)\}"), "case-modifying expansion"),
    (re.compile(r"(^|[\s;&|(])(mapfile|readarray)\s"), "mapfile/readarray"),
    (re.compile(r"&>>"), "&>>"),
    (re.compile(r"\|&"), "|&"),
    (re.compile(r"\[\[\s+-v\s"), "[[ -v ]]"),
    (re.compile(r"\b(local|declare)\s+-[a-zA-Z]*n\b"), "nameref"),
    (re.compile(r"\bwait\s+-n\b"), "wait -n"),
    (re.compile(r"\bcoproc\b"), "coproc"),
    (re.compile(r";;&|;&\s*$"), ";;& / ;&"),
    (re.compile(r"\$\{[A-Za-z_][A-Za-z_0-9]*\[-[0-9]+\]\}"), "negative array index"),
]
# `set ...` as a command: at the start of a line or after ; && || ( { then do else elif, so
# `if true; then set -u; fi` counts. The argument list ends at the next ; & | ) or }.
SET_LINE = re.compile(r"(?:^|[;&|({]|\bthen\b|\bdo\b|\belse\b|\belif\b)\s*set\s+([^;&|)}]*)")
SHEBANG_U = re.compile(r"^#!\S*bash\S*\s+(-\S*u\S*|(.*\s)?-o\s+nounset)")
# ${name[@]} or ${name[*]}, quoted or not, unless it is the inner half of the safe form
# ${name[@]+"${name[@]}"} (the character before the opening quote, or before the $, is the '+')
BARE = re.compile(r'(?<!\+")(?<![+$])\$\{([A-Za-z_][A-Za-z_0-9]*)\[[@*]\]\}')


# ${b[@]+"${a[@]}"}: the guard tests b and expands a. Safe only when b and a are the same array.
GUARDED = re.compile(r'\$\{([A-Za-z_][A-Za-z_0-9]*)\[[@*]\]\+"?\$\{([A-Za-z_][A-Za-z_0-9]*)\[[@*]\]\}"?\}')


def sets_nounset(lines):
    """True when the script turns on `set -u` in any spelling."""
    if lines and SHEBANG_U.match(lines[0]):
        return True
    for l in lines:
        for m in SET_LINE.finditer(l.split(" #")[0]):
            toks = [t.strip("\"'") for t in m.group(1).split()]   # set -o "nounset" is set -o nounset
            if _toks_set_u(toks):
                return True
    return False


def _toks_set_u(toks):
    for i, t in enumerate(toks):
        if re.fullmatch(r"-[a-zA-Z]*u[a-zA-Z]*", t):
            return True
        if t == "-o" and i + 1 < len(toks) and toks[i + 1] == "nounset":
            return True
    return False


def bare_expansions(rel, lines, allow=PROVEN_NONEMPTY):
    """(line number, message) for each expansion of an array that can be empty, in a script that
    runs under set -u."""
    if not sets_nounset([l for _, l in lines] if lines and isinstance(lines[0], tuple) else lines):
        return []
    out = []
    for n, l in (lines if lines and isinstance(lines[0], tuple) else enumerate(lines, 1)):
        for tested, expanded in GUARDED.findall(l):
            if tested != expanded:
                out.append((n, '%s:%d guards ${%s[@]} with a test of ${%s[@]}: the guard must test the array it expands'
                            % (rel, n, expanded, tested)))
        for name in BARE.findall(l):
            if (rel, name) not in allow:
                out.append((n, '%s:%d expands ${%s[@]} without the guard under set -u: use ${%s[@]+"${%s[@]}"}'
                            % (rel, n, name, name, name)))
    return out


def scripts():
    for g in GATE_GLOBS:
        for p in sorted(glob.glob(os.path.join(REPO, g))):
            rel = os.path.relpath(p, REPO).replace(os.sep, "/")
            if rel != "tools/cicd/test_bash32_arrays.sh":   # holds the bad pattern on purpose, as a control
                yield rel, p


def code_lines(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        for n, line in enumerate(f, 1):
            if n > 1 and line.lstrip().startswith("#"):
                continue
            yield n, line.rstrip("\n")


class BashCompat(unittest.TestCase):
    def test_no_bare_empty_array_expansion_under_set_u(self):
        problems = []
        for rel, path in scripts():
            problems += [m for _, m in bare_expansions(rel, list(code_lines(path)))]
        self.assertEqual(problems, [])

    def test_allowlist_has_no_stale_entries(self):
        seen = set()
        for rel, path in scripts():
            for _, l in code_lines(path):
                for name in BARE.findall(l):
                    seen.add((rel, name))
        self.assertEqual(sorted(set(PROVEN_NONEMPTY) - seen), [])

    def test_the_gate_scripts_are_all_covered(self):
        listed = {rel for rel, _ in scripts()}
        for must in ("tools/cicd/verify_platform.sh", "tools/cicd/macos_install_test.sh", "tools/deps/build_macos_deps.sh",
                     "tools/deps/build_linux_portable_deps.sh", "core/release/macos_uninstall.sh"):
            self.assertIn(must, listed)

    def test_no_bash4_only_constructs(self):
        problems = []
        for rel, path in scripts():
            if rel in BASH4_OK:
                continue
            for n, l in code_lines(path):
                for rx, what in BASH4:
                    if rx.search(l):
                        problems.append("%s:%d uses %s (bash 4+): %s" % (rel, n, what, l.strip()[:80]))
        self.assertEqual(problems, [])

    def test_every_set_u_spelling_is_recognised_and_every_bare_form_is_caught(self):
        for header in ("set -u", "set -eu", "set -e -u", "set -euo pipefail", "set -uo pipefail", "set -o nounset",
                       "set -e -o nounset", "set -o errexit -o nounset", "  set -eu  ", "set -e; set -u"):
            for use in ('"${args[@]}"', "${args[@]}", '"${args[*]}"', "${args[*]}"):
                text = ["#!/bin/bash", header, "x=()", "run " + use]
                found = bare_expansions("fixture.sh", text)
                self.assertEqual(len(found), 1, "%r then %r was not flagged: %r" % (header, use, found))
        self.assertEqual(len(bare_expansions("fixture.sh", ["#!/bin/bash -u", "run ${args[@]}"])), 1)
        self.assertEqual(len(bare_expansions("fixture.sh", ["#!/bin/bash -o nounset", 'run "${args[@]}"'])), 1)

    def test_quoted_option_names_compound_positions_and_wrong_guards_are_caught(self):
        for header in ('set -o "nounset"', "set -o 'nounset'", "if true; then set -u; fi", "true && set -eu",
                       "{ set -u; }", "for i in 1; do set -u; done", "( set -o nounset )", "if x; then :; else set -u; fi"):
            found = bare_expansions("fixture.sh", ["#!/bin/bash", header, 'run "${args[@]}"'])
            self.assertEqual(len(found), 1, "%r was not recognised as set -u: %r" % (header, found))
        # the guard tests b, the expansion is a: with b set and a empty this is still unbound
        wrong = bare_expansions("fixture.sh", ["#!/bin/bash", "set -u", 'run ${b[@]+"${a[@]}"}'])
        self.assertEqual(len(wrong), 1, wrong)
        self.assertIn("must test the array it expands", wrong[0][1])
        self.assertEqual(bare_expansions("fixture.sh", ["#!/bin/bash", "set -u", 'run ${a[@]+"${a[@]}"}']), [])
        # `set` the word in other positions is not the builtin with options
        self.assertEqual(bare_expansions("fixture.sh", ["#!/bin/bash", "echo set -u", 'run "${a[@]}"']), [])

    def test_the_lint_leaves_safe_code_alone(self):
        safe = ["#!/bin/bash", "set -euo pipefail", 'run ${args[@]+"${args[@]}"}', 'echo "${#args[@]}"',
                'for i in ${!args[@]}; do :; done']
        self.assertEqual(bare_expansions("fixture.sh", safe), [])
        # no -u anywhere: an empty array is fine on 3.2
        self.assertEqual(bare_expansions("fixture.sh", ["#!/bin/bash", "set -e", 'run "${args[@]}"']), [])
        self.assertEqual(bare_expansions("fixture.sh", ["#!/bin/bash", "set +u", 'run "${args[@]}"']), [])
        # a proven-nonempty array is allowed by name
        self.assertEqual(bare_expansions("fixture.sh", ["#!/bin/bash", "set -u", 'run "${a[@]}"'], {("fixture.sh", "a"): "x"}), [])

    def test_the_bash4_patterns_catch_what_they_are_for(self):
        for sample in ("mapfile -t A < <(ls)", "declare -A m", 'echo "${v,,}"', "cmd |& tee x", "[[ -v name ]]", "wait -n"):
            self.assertTrue(any(rx.search(sample) for rx, _ in BASH4), sample)


if __name__ == "__main__":
    unittest.main()
