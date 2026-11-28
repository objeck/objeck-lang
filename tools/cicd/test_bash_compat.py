#!/usr/bin/env python3
"""
test_bash_compat.py -- a static guard for macOS's /bin/bash 3.2 (R4-S4-1).

Every gate script that runs on the Mac starts with #!/bin/bash or #!/usr/bin/env bash, which
there is bash 3.2.57. Two things bite:

  * under `set -u`, expanding an EMPTY array as "${name[@]}" is an "unbound variable" error
    (fixed in bash 4.4). An array that can be empty is expanded as ${name[@]+"${name[@]}"}.
    A bare expansion is allowed only for an array listed in PROVEN_NONEMPTY with the reason.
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
GATE_GLOBS = ["tools/cicd/*.sh", "tools/packaging/*.sh", "tools/packaging/*/*.sh",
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
SET_U = re.compile(r"^\s*set\s+(-[a-zA-Z]*u[a-zA-Z]*)")
BARE = re.compile(r'(?<![+])"\$\{([A-Za-z_][A-Za-z_0-9]*)\[@\]\}"')


def scripts():
    for g in GATE_GLOBS:
        for p in sorted(glob.glob(os.path.join(REPO, g))):
            rel = os.path.relpath(p, REPO).replace(os.sep, "/")
            if rel != "tools/cicd/test_bash32_arrays.sh":   # holds the bad pattern on purpose, as a control
                yield rel, p


def code_lines(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        for n, line in enumerate(f, 1):
            if line.lstrip().startswith("#"):
                continue
            yield n, line.rstrip("\n")


class BashCompat(unittest.TestCase):
    def test_no_bare_empty_array_expansion_under_set_u(self):
        problems = []
        for rel, path in scripts():
            lines = list(code_lines(path))
            if not any(SET_U.match(l) for _, l in lines):
                continue
            for n, l in lines:
                for name in BARE.findall(l):
                    if (rel, name) not in PROVEN_NONEMPTY:
                        problems.append('%s:%d expands "${%s[@]}" bare under set -u: use ${%s[@]+"${%s[@]}"}'
                                        % (rel, n, name, name, name))
        self.assertEqual(problems, [])

    def test_allowlist_has_no_stale_entries(self):
        seen = set()
        for rel, path in scripts():
            for _, l in code_lines(path):
                for name in BARE.findall(l):
                    seen.add((rel, name))
        self.assertEqual(sorted(set(PROVEN_NONEMPTY) - seen), [])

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

    def test_the_lint_catches_what_it_is_for(self):
        self.assertTrue(BARE.search('x "${base_args[@]}" y'))
        self.assertFalse(BARE.search('x ${base_args[@]+"${base_args[@]}"} y'))
        self.assertTrue(any(rx.search("mapfile -t A < <(ls)") for rx, _ in BASH4))
        self.assertTrue(any(rx.search("declare -A m") for rx, _ in BASH4))
        self.assertTrue(any(rx.search('echo "${v,,}"') for rx, _ in BASH4))


if __name__ == "__main__":
    unittest.main()
