#!/usr/bin/env python3
"""AiLog->Save must write the log through the file it made, never by name.

usage: check_tape_save_handle.py [--test]

A log (AiLog, the AgentTape of before 2026.12.1) holds what a model was sent and
what it answered. Save writes it to a new
file beside the one named and moves that file into place. The new file is made
so that only its owner can open it, and that protection is read back from the
open file before a byte is written.

That check is worth nothing if the bytes are then written by opening the NAME a
second time: whoever can write the directory can put another file, or a link to
one, under that name between the check and the write, and the log goes there.
Until 2026.12.1 Save did exactly this (File->CreatePrivate, then
FileWriter->New on the same name). The race cannot be made to happen on demand
in a test, so this reads the source instead: the body of Save may make its file
only with File->WritePrivate, which creates, checks and writes through one open
file, and may not open any file to write in another way.

--test runs the check against the old body and a correct one, to show it can
still fail.
"""

import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
SRC = os.path.join(ROOT, "core", "compiler", "lib_src", "ai_api.obs")

HEAD = re.compile(r"method\s*:\s*public\s*:\s*Save\s*\(\s*path\s*:\s*String\s*\)\s*~\s*Bool\s*\{")
# Save takes the text of the log under the log's lock and hands it to this method, which writes the file:
# the two bodies are read as one
WRITER = re.compile(r"method\s*:\s*private\s*:\s*SaveText\s*\(\s*path\s*:\s*String\s*,\s*text\s*:\s*String\s*\)\s*~\s*Bool\s*\{")
# every way lang.obs has of putting bytes into a file by its name
BY_NAME = ["FileWriter", "FileReaderWriter", "CreatePrivate", "CreateNew", "File->Copy", "WriteFile", "File->Create"]


def strip_comments(text):
    text = re.sub(r"#~.*?~#", "", text, flags=re.S)
    return re.sub(r"(?m)#[^\n]*$", "", text)


def save_body(text):
    """the text between the braces of AiLog->Save, with that of SaveText when Save hands the writing to it, or None"""
    body = body_of(text, HEAD)
    if body is None:
        return None
    if WRITER.search(text):
        if "SaveText(" not in body:
            return body
        rest = body_of(text, WRITER)
        if rest is None:
            return None
        body = body + "\n" + rest
    return body


def body_of(text, head):
    found = head.search(text)
    if not found:
        return None
    depth = 1
    i = found.end()
    quoted = False
    while i < len(text) and depth > 0:
        ch = text[i]
        if quoted:
            if ch == "\\":
                i += 1
            elif ch == '"':
                quoted = False
        elif ch == '"':
            quoted = True
        elif ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
        i += 1
    return text[found.end():i - 1] if depth == 0 else None


def problems(text):
    body = save_body(strip_comments(text))
    if body is None:
        return ["AiLog->Save(path : String) ~ Bool was not found: the check is not looking at anything"]
    found = []
    if len(re.findall(r"File->WritePrivate(Status)?\s*\(", body)) != 1:
        found.append("Save does not make its file with exactly one File->WritePrivate call")
    # the call removes what it made; a file found under the name after a failure may be
    # someone else's, so Save deletes nothing itself and does not go looking
    for call in ["File->Delete", "File->Exists"]:
        if call in body:
            found.append("Save uses %s: after a failed write the name is not this save's to look up or delete" % call)
    for name in re.findall(r"Unmade\s*\(\s*(\w+)\s*\)", body):
        if name != "temp":
            found.append("Save removes '%s': only the file WritePrivate made (temp) may be removed" % name)
    for name in BY_NAME:
        if name in body:
            found.append("Save uses %s: a file opened by its name is not the file that was checked" % name)
    if "File->Rename" not in body:
        found.append("Save no longer moves its file into place with File->Rename")
    return found


# gate 82: a name that was free before and is taken after a failed write was deleted
GUESS = '''
    method : public : Save(path : String) ~ Bool {
      bytes := ToString()->ToByteArray();
      name := "{$path}.tmp";
      if(<>File->WritePrivate(name, bytes)) { Unmade(name); return false; };
      return File->Rename(name, path);
    }
'''

OLD = '''
    method : public : Save(path : String) ~ Bool {
      bytes := ToString()->ToByteArray();
      temp := "{$path}.tmp";
      if(<>File->CreatePrivate(temp)) { return false; };
      writer := FileWriter->New(temp);
      writer->WriteBuffer(bytes);
      writer->Close();
      return File->Rename(temp, path);
    }
'''
SPLIT = '''
    method : public : Save(path : String) ~ Bool {
      text := ToString();
      return SaveText(path, text);
    }
    method : private : SaveText(path : String, text : String) ~ Bool {
      bytes := text->ToByteArray();
      temp := "{$path}.tmp";
      if(<>File->WritePrivate(temp, bytes)) { return false; };
      return File->Rename(temp, path);
    }
'''
SPLIT_OLD = SPLIT.replace("if(<>File->WritePrivate(temp, bytes)) { return false; };", "writer := FileWriter->New(temp); writer->WriteBuffer(bytes); writer->Close();")
NEW = '''
    method : public : Save(path : String) ~ Bool {
      # not FileWriter: see the check
      bytes := ToString()->ToByteArray();
      temp := "{$path}.tmp";
      if(<>File->WritePrivate(temp, bytes)) { return false; };
      return File->Rename(temp, path);
    }
'''


def self_test():
    failed = 0
    if not problems(OLD):
        print("  the old body, which opens the name again, was passed")
        failed += 1
    if problems(NEW):
        print("  a correct body was refused: %s" % problems(NEW))
        failed += 1
    if problems(SPLIT):
        print("  a correct body in two methods was refused: %s" % problems(SPLIT))
        failed += 1
    if not problems(SPLIT_OLD):
        print("  a writing method that opens the name was passed")
        failed += 1
    if not problems(GUESS):
        print("  a body that deletes a name after a failed write was passed")
        failed += 1
    if not problems("class Other { }"):
        print("  a source with no Save was passed")
        failed += 1
    if failed:
        print("FAIL: the log save check cannot tell a save by name from one by handle")
        sys.exit(1)
    print("PASS: the log save check refuses a save that opens its file by name")


def main():
    if "--test" in sys.argv[1:]:
        self_test()
        return
    with open(SRC, encoding="utf-8", errors="replace") as fh:
        found = problems(fh.read())
    if found:
        for line in found:
            print("  " + line)
        print("FAIL: AiLog->Save does not write through the file it made")
        sys.exit(1)
    print("PASS: AiLog->Save writes its file with File->WritePrivate and opens nothing by name")


if __name__ == "__main__":
    main()
