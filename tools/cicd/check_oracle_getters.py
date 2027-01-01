#!/usr/bin/env python3
"""Every public getter of a record that an oracle test fingerprints is in the fingerprint.

The record_oracle_*_test.obs files write down what every public getter of a record says, then change the
sample the record was read from one place at a time (see the comment at the head of each). The getters
they call are named in lines of the form

    # ORACLE-CLASS <library source> <class> <getter>,<getter>,...

This check reads the library source and fails when a listed class has a public method with no arguments
(a getter) that the oracle does not call, so that a getter added to a record is not left out of the
oracle. A method that is not data (a function, the closing of a stream) is listed in SKIP below, with the reason.

Usage: python3 tools/cicd/check_oracle_getters.py [--test]
"""
import glob
import os
import re
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
LIB = os.path.join(ROOT, "core", "compiler", "lib_src")
TESTS = os.environ.get("ORACLE_TESTS_DIR") or os.path.join(ROOT, "programs", "regression")

# methods that are not the data of a record
SKIP = {
    "ToString": "the text form of the record, not a member of it",
    "Close": "ends a connection",
    "Print": "prints the record",
    "GetClass": "the type of the record",
    "Delete": "a request",
    "Cancel": "a request",
    "Stream": "a request",
    "Next": "reads a stream",
    "HasNext": "reads a stream",
    "GetHandler": "a function a server runs, not data",
    "Copied": "the whole reply again, not a member of it",
    "Withhold": "marks, inside the library, that a reply's calls were not run",
    "IsWithheld": "that mark: what this library did, not data of the reply",
    "Ends": "marks, inside the library, the piece that completes a stream",
    "IsEnd": "that mark: how a part arrived, not data of it",
    "GetSends": "what the call sent as credentials, kept so that they can be struck, not data of the reply",
    "GetGuessed": "which of those are only guessed to be secrets, not data of the reply",
}

GETTER = re.compile(r"method\s*:\s*public\s*:\s*([A-Za-z0-9_]+)\(\)\s*~\s*([A-Za-z0-9_.<>\[\], ]+?)\s*\{")


def source(name, cache={}):
    if name not in cache:
        with open(os.path.join(LIB, name), encoding="utf-8", newline="") as f:
            cache[name] = f.read().replace("\r\n", "\n")
    return cache[name]


def class_body(text, cls):
    m = re.search(r"^(\t*)class\s+(?::\s*private\s*:\s*)?" + re.escape(cls) + r"\b[^\n{]*\{", text, re.M)
    if not m:
        return None, None
    indent = m.group(1)
    end = text.find("\n" + indent + "}\n", m.end())
    return text[m.end():end], m.group(0)


def getters_of(name, cls):
    """The public getters of a class and of the classes it comes from (but not an end point)."""
    text = source(name)
    body, head = class_body(text, cls)
    if body is None:
        return None
    names = {n for n, _ in GETTER.findall(body)}
    base = re.search(r"\bfrom\s+([A-Za-z0-9_]+)", head)
    while base and base.group(1) not in ("EndPoint", "OAuthEndPoint"):
        parent, head = class_body(text, base.group(1))
        if parent is None:
            break
        names |= {n for n, _ in GETTER.findall(parent)}
        base = re.search(r"\bfrom\s+([A-Za-z0-9_]+)", head)
    return names


def check():
    problems = []
    classes = 0
    for path in sorted(glob.glob(os.path.join(TESTS, "record_oracle_*_test.obs"))):
        with open(path, encoding="utf-8") as f:
            lines = f.read().split("\n")
        listed = [l for l in lines if l.startswith("# ORACLE-CLASS ")]
        if not listed:
            problems.append("%s: no # ORACLE-CLASS line" % os.path.basename(path))
        for line in listed:
            parts = line.split()
            if len(parts) < 4:
                problems.append("%s: %s" % (os.path.basename(path), line))
                continue
            lib, cls, names = parts[2], parts[3], set(parts[4].split(",")) if len(parts) > 4 else set()
            have = getters_of(lib, cls)
            classes += 1
            if have is None:
                problems.append("%s: the class %s is not in %s" % (os.path.basename(path), cls, lib))
                continue
            for n in sorted(have):
                if n not in names and n not in SKIP:
                    problems.append("%s: %s->%s() is a public getter that the oracle does not call" % (os.path.basename(path), cls, n))
            for n in sorted(names - have):
                problems.append("%s: the oracle calls %s->%s(), which the class does not have" % (os.path.basename(path), cls, n))
    return classes, problems


def self_test():
    # a getter that is added to a record must be found: look for a made-up one
    global GETTER
    text = "class Probe {\n\t\tmethod : public : GetOne() ~ Int {\n\t\t}\n\t\tmethod : public : GetTwo() ~ String {\n\t\t}\n}\n"
    names = {n for n, _ in GETTER.findall(text)}
    if names != {"GetOne", "GetTwo"}:
        print("the getter pattern does not find the getters of a class")
        return 1
    classes, problems = check()
    if classes == 0 or problems:
        print("the check does not pass on the oracle tests")
        return 1
    # a getter left out of a list must be found: take one name out of a copy of a test
    import shutil
    import tempfile
    with tempfile.TemporaryDirectory() as tmp:
        for path in glob.glob(os.path.join(TESTS, "record_oracle_*_test.obs")):
            shutil.copy(path, tmp)
        victim = os.path.join(tmp, "record_oracle_ollama_test.obs")
        with open(victim, encoding="utf-8", newline="") as f:
            body = f.read()
        changed = re.sub(r"(# ORACLE-CLASS ai_api.obs AiReply [^\n]*?)GetText,", r"\1", body, count=1)
        if changed == body:
            print("the self-test cannot find the line to change")
            return 1
        with open(victim, "w", encoding="utf-8", newline="") as f:
            f.write(changed)
        os.environ["ORACLE_TESTS_DIR"] = tmp
        globals()["TESTS"] = tmp
        found, problems = check()
        if not any("GetText" in p for p in problems):
            print("a getter taken out of the list was not found")
            return 1
    print("the oracle check reads %d classes and finds a getter that is left out" % classes)
    return 0


def main(argv):
    if "--test" in argv:
        return self_test()
    classes, problems = check()
    if problems:
        print("The oracle tests leave a public getter out of the fingerprint:")
        for p in problems:
            print("  " + p)
        return 1
    print("every public getter of the %d fingerprinted classes is in its oracle" % classes)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
