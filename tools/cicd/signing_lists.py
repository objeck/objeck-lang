#!/usr/bin/env python3
"""The two lists that decide which PE files a Windows package signs, and the check that holds a tree to them.

signing_manifest.txt   first-party PE files: signed with our certificate
signing_thirdparty.txt other people's PE files: never signed by us

A PE in a tree that is on neither list is an error, so a new native library cannot ship unsigned by
accident and a new third-party DLL cannot be signed by accident. A PE is a file with a PE extension or a
PE header, whatever it is called.

    python tools/cicd/signing_lists.py <tree>            check a tree, exit 1 on any unlisted PE
    python tools/cicd/signing_lists.py <tree> --print    print the files to sign, one per line
"""
import fnmatch
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
PE_EXTENSIONS = (".exe", ".dll", ".sys", ".ocx", ".pyd")


def load(path):
    patterns = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if line and not line.startswith("#"):
                patterns.append(line.replace("\\", "/"))
    return patterns


def path_matches(rel, pattern):
    """Folder by folder, so that '*' and '?' stay inside one name: fnmatch alone lets '*' cross '/'."""
    names, parts = rel.lower().split("/"), pattern.lower().split("/")
    return len(names) == len(parts) and all(fnmatch.fnmatchcase(n, p) for n, p in zip(names, parts))


def matches(rel, patterns):
    """True when the tree-relative path `rel` matches any pattern (a '/' pattern: the path; otherwise the file name)."""
    rel = rel.replace("\\", "/")
    name = rel.rsplit("/", 1)[-1]
    for p in patterns:
        if "/" in p:
            if path_matches(rel, p):
                return True
        elif fnmatch.fnmatchcase(name.lower(), p.lower()):
            return True
    return False


def has_pe_header(path):
    """True when the file starts as a Windows executable does: 'MZ', and 'PE\\0\\0' where offset 60 points."""
    with open(path, "rb") as f:
        head = f.read(64)
        if len(head) < 64 or head[:2] != b"MZ":
            return False
        f.seek(int.from_bytes(head[60:64], "little"))
        return f.read(4) == b"PE\0\0"


def pe_files(tree):
    """Tree-relative paths (forward slashes) of every PE file under `tree`."""
    found = []
    for root, _dirs, files in os.walk(tree):
        for f in files:
            if f.lower().endswith(PE_EXTENSIONS) or has_pe_header(os.path.join(root, f)):
                rel = os.path.relpath(os.path.join(root, f), tree).replace(os.sep, "/")
                found.append(rel)
    return sorted(found)


def classify(tree, manifest=None, thirdparty=None):
    """Returns (to_sign, third_party, unlisted, both) as sorted lists of tree-relative paths."""
    manifest = manifest if manifest is not None else load(os.path.join(HERE, "signing_manifest.txt"))
    thirdparty = thirdparty if thirdparty is not None else load(os.path.join(HERE, "signing_thirdparty.txt"))
    to_sign, third, unlisted, both = [], [], [], []
    for rel in pe_files(tree):
        ours, theirs = matches(rel, manifest), matches(rel, thirdparty)
        if ours and theirs:
            both.append(rel)
        elif ours:
            to_sign.append(rel)
        elif theirs:
            third.append(rel)
        else:
            unlisted.append(rel)
    return to_sign, third, unlisted, both


def main(argv):
    args = [a for a in argv if not a.startswith("--")]
    if len(args) != 1:
        print(__doc__)
        return 2
    tree = args[0]
    if not os.path.isdir(tree):
        print("signing_lists: not a folder: %s" % tree)
        return 2
    to_sign, third, unlisted, both = classify(tree)
    if "--print" in argv and to_sign and not unlisted and not both:
        print("\n".join(to_sign))
        return 0
    for rel in both:
        print("ON BOTH LISTS (a file cannot be ours and someone else's): %s" % rel)
    for rel in unlisted:
        print("UNLISTED PE (add it to signing_manifest.txt if we built it, signing_thirdparty.txt if not): %s" % rel)
    if not to_sign:
        print("signing_lists: nothing in %s matches signing_manifest.txt (wrong folder?)" % tree)
        return 1
    if unlisted or both:
        return 1
    print("signing_lists: %d to sign, %d third-party, 0 unlisted in %s" % (len(to_sign), len(third), tree))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
