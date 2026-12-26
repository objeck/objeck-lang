#!/usr/bin/env python3
"""Mutation campaign over compiled programs: every mutant must be refused by the
loader, stop with a runtime error, or run; none may crash the VM.

    python3 obe_campaign.py --obr <obr> --seeds <dir of .obe> --out <dir>
                            [--count 10000] [--seed 1] [--jobs 16]
                            [--modes default,off,jit1] [--structured 0.7]
                            [--timeout 10] [--gdb] [--keep-hangs] [--focus closures]
                            [--checker <loader_check>]

obe_mutfuzz.py changes bytes blindly, and a blind change lands in a string or a
library method the program never runs nine times in ten. This driver also reads
the image (tools/fuzz/loader/obe_image.py) and changes one thing the loader and
the interpreter act on: an opcode (for another with the same operand layout, so
the image still parses), an operand, an instruction (dropped, repeated or
swapped with its neighbour), a method's parameter count, frame size or a
declaration's type, a class's sizes or parent. Six in ten structured changes
land in the program's own classes (the ones that run), the rest anywhere.

--focus closures puts every change where a lambda's captures are described: the size
NEW_FUNC_INST asks for, the class record's closure, instance and class declarations and
sizes (counts, types, ids; bytes flipped, put in and taken out), the method's lambda flag,
the ids of captured variables and of the lambda; one to three changes to a mutant.
--focus handles puts every change where a native handle is kept (File, the sockets, locks,
Thread, DllProxy, and the native libraries' classes): a number made up, the handle with a bit
changed, another variable, or the handle of before a close put back after it.
--checker names a loader built with sanitizers (tools/fuzz/loader/build.sh --check): each
mutant is loaded by it first, and a report or a hang there is a crash. An image it accepts
must also hold what the loader promises of closures (closure_faults), or the mutant is a
crash of the kind 'accepted-invalid'.

Each mutant runs once per mode: 'default' (JIT at its usual threshold), 'off'
(--jit=off) and 'jit1' (OBJECK_JIT_THRESHOLD=1: every method compiled on its
first call). Outcomes: ran (status 0), refused (status 1 and a message: the
loader or a runtime error), error (another small status), hang (timeout: a
changed loop bound is not a defect, so hangs are counted, not failed), crash
(a signal or an NTSTATUS). A crash is kept in <out>/crashes with a line in
<out>/crashes.jsonl saying what was changed; with --gdb (Linux) the faulting
frames are recorded and the crashes are grouped by them.

Verdict. The inputs that make a run reproducible are printed and written to <out>/verdict.json
(rng seed, mutant count, the hash of the seed list by content, modes, structured share), with the
number of mutants attempted and completed: fewer completed than requested fails (status 3). A crash
passes only by SIGNATURE (the function that faulted, from the --jit=off gdb frames; '(jit code)'
for a fault in generated code) listed in obe_accepted_crashes.json, whose every entry carries a
reason and the class number from docs/design/OBE_TYPE_VERIFIER.md / the residual assessment. When the
run's inputs equal the ones the file was measured with, a crash must also be one of that signature's
witness mutants, so a NEW crash at a known site cannot replace a known one. A signature that is not
listed, or a crash whose signature cannot be established (no --gdb), fails (status 1); a listed
signature not seen is reported, not failed (a fix landed: remove the entry). With no accepted file
(or --no-accepted) any crash fails. --replay DIR runs known crash images instead of mutating, to
re-derive the signatures; --write-accepted FILE writes a skeleton to complete by hand.
"""
import argparse
import collections
import hashlib
import json
import os
import random
import re
import struct
import subprocess
import sys
import zlib
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "loader"))
import obe_image  # noqa: E402

OP = obe_image.OP
NAMES = obe_image.NAMES
INTS = [0, 1, -1, 2, 3, 7, 255, 256, 65535, 0x7fffffff, -0x80000000, 0x40000000, 1 << 24, 100000]
# opcodes the loader refuses outright or that never appear in an executable
_SKIP = {"LIB_NEW_OBJ_INST", "LIB_MTHD_CALL", "LIB_OBJ_INST_CAST", "LIB_FUNC_DEF", "END_STMTS",
         "MTHD_CALL_JIT", "DYN_MTHD_CALL_JIT"}
# opcodes whose stand-in would block the run rather than test the VM
_BLOCKING = {"THREAD_SLEEP", "THREAD_JOIN", "THREAD_MUTEX", "CRITICAL_START", "CRITICAL_END"}


def layout_groups():
    """Loadable opcodes grouped by how many operand bytes follow them."""
    loader_cpp = os.path.normpath(os.path.join(HERE, "..", "..", "..", "core", "vm", "loader.cpp"))
    with open(loader_cpp, encoding="utf-8", errors="replace") as f:
        text = f.read()
    body = text[text.index("void Loader::LoadStatements"):]
    body = body[:body.index("void Loader::VerifyFailed")]
    loadable = set(re.findall(r"case ([A-Z0-9_]+):", body))
    groups = collections.defaultdict(list)
    for name, num in OP.items():
        if name not in loadable or name in _SKIP or name in _BLOCKING:
            continue
        if name in ("LOAD_INT_LIT", "LOAD_FLOAT_LIT"):
            groups["lit8"].append(num)
        elif name == "LOAD_CHAR_LIT":
            continue
        else:
            groups[obe_image.OPERAND_INTS.get(num, 0)].append(num)
    return groups


GROUPS = layout_groups()
GROUP_OF = {num: key for key, nums in GROUPS.items() for num in nums}


class Seed:
    """A decompressed image and where its methods are."""

    def __init__(self, path):
        self.path = path
        self.name = os.path.splitext(os.path.basename(path))[0]
        with open(path, "rb") as f:
            raw = f.read()
        self.raw = raw
        self.image = zlib.decompress(raw[4:])
        _, classes, _ = obe_image.parse(self.image)
        self.classes = classes
        self.types_at, self.types = obe_image.types_of(self.image)
        self.methods = []  # (class index, method name, start)
        self.own = []
        for ci, cls in enumerate(classes):
            own = "." not in cls["name"] and not cls["name"].startswith("$")
            for name, start, end in cls["methods"]:
                if end - start < 40:
                    continue
                self.methods.append((ci, name, start))
                if own:
                    self.own.append((ci, name, start))
        self._code = {}

    def code(self, method):
        ci, _, start = method
        if start not in self._code:
            self._code[start] = obe_image.method_code(self.image, start, self.classes[ci]["debug"])
        return self._code[start]

    def header(self, method):
        """Offsets of a method record's parameter count and frame size."""
        r = obe_image.Reader(self.image, method[2])
        r.int()
        obe_image.skip_method_flags(r)
        r.string()
        obe_image.read_return(r)
        return r.pos, r.pos + 4

    def class_fields(self, ci):
        """Offsets of a class record's parent id, class size and instance size."""
        cls = self.classes[ci]
        r = obe_image.Reader(self.image, cls["start"])
        r.int()
        r.string()
        parent_at = r.pos
        r.int()
        r.string()
        r.skip(4 * max(r.int(), 0))
        r.byte()
        if r.byte() != 0:
            r.string()
        return parent_at, r.pos, r.pos + 4


def near(rng, value):
    pick = rng.random()
    if pick < 0.35:
        return value + rng.choice([-2, -1, 1, 2])
    if pick < 0.5:
        return value ^ (1 << rng.randrange(8))
    if pick < 0.6:
        return 0
    return rng.choice(INTS)


def put_int(b, at, value):
    struct.pack_into("<i", b, at, max(-0x80000000, min(0x7fffffff, value)))


def get_int(b, at):
    return struct.unpack_from("<i", b, at)[0]


def class_id(rng, seed, old):
    """Another class for a declaration or a return: one of the program's, none said, or a
    type with type arguments."""
    if seed.types and rng.random() < 0.4:
        return obe_image.TYPE_FIRST - rng.randrange(len(seed.types) + 1)
    if rng.random() < 0.2:
        return rng.choice([obe_image.CLASS_UNSAID, obe_image.CLASS_ABSENT, obe_image.CLASS_ENUM])
    if rng.random() < 0.3:
        return near(rng, old if isinstance(old, int) else 0)
    return rng.randrange(len(seed.classes))


def function_type(rng, seed):
    """The function type of another declaration of the program, or one written here."""
    if not hasattr(seed, "function_types"):
        seed.function_types = sorted({of for info in closure_layout(seed.image) for _, _, _, dclrs in info["lists"]
                                      for of in (d.of for d in dclrs) if isinstance(of, str)}) or [""]
    return rng.choice(seed.function_types + ["", "m.()~n", "m.(i,)~i", "m.(o.?,)~o.?", "m.(f,)~f", "m.(o.System.String,)~i"])


def dclr_record(kind, of):
    """The bytes of a declaration in a program built without debug symbols."""
    out = struct.pack("<i", kind)
    if kind in (obe_image.OBJ_PARM, obe_image.OBJ_ARY_PARM):
        out += struct.pack("<i", of if isinstance(of, int) and -0x80000000 <= of <= 0x7fffffff else obe_image.CLASS_UNSAID)
    elif kind == FUNC_PARM:
        text = (of if isinstance(of, str) else "").encode("utf-8")
        out += struct.pack("<i", len(text)) + text
    return out


def change_dclr(rng, seed, dclr):
    """What a declaration becomes: another type, or another class or function type.
    (The bytes of the class id come and go with the type, so that the change is read
    as one and not as a record out of step.)"""
    kind, of = dclr.type, dclr.of
    if dclr.of_at is None or rng.random() < 0.4:
        kind = rng.randrange(CHAR_PARM - 1, FUNC_PARM + 2)
    if kind == FUNC_PARM and (kind != dclr.type or rng.random() < 0.9):
        of = function_type(rng, seed)
    elif kind in (obe_image.OBJ_PARM, obe_image.OBJ_ARY_PARM) and (kind == dclr.type or rng.random() < 0.8):
        of = class_id(rng, seed, of)
    return dclr_record(kind, of)


def change_type(rng, seed):
    """One of the listed types with one of its parts another's. Returns (description, image)."""
    at, old = rng.choice(seed.types)
    parts = re.split(r"([<>,]|o\.)", old)
    if rng.random() < 0.3:
        new = rng.choice(seed.types)[1]
    else:
        names = ["?", "$0", "$1", "$7", "%T", "&1$0", "System.String", "System.Base"] + [c["name"] for c in seed.classes]
        parts[rng.randrange(len(parts))] = rng.choice(names + ["", "<", ">", ",", "o."])
        new = "".join(parts)
    end = at + 4 + len(old.encode("utf-8"))
    text = new.encode("utf-8")
    image = seed.image[:at] + struct.pack("<i", len(text)) + text + seed.image[end:]
    return "type %s -> %s" % (old, new), image


def structured(rng, seed):
    """One change to something the VM acts on. Returns (description, image)."""
    b = bytearray(seed.image)
    pool = seed.own if seed.own and rng.random() < 0.6 else seed.methods
    for _ in range(50):
        method = rng.choice(pool)
        dclrs_at, code = seed.code(method)
        if code:
            break
    else:
        return blind(rng, seed)
    where = "%s" % method[1]
    kind = rng.choice(["opcode", "opcode", "opcode", "operand", "operand", "operand", "drop", "repeat", "swap",
                       "params", "frame", "dclr", "dclr", "return", "class", "lit", "type"])
    if kind == "type":
        if seed.types:
            return change_type(rng, seed)
        kind = "operand"
    count_at = code[0][1] - 4
    idx = rng.randrange(len(code))
    op, at, operands_at = code[idx]
    end = code[idx + 1][1] if idx + 1 < len(code) else None
    if kind == "opcode":
        group = GROUPS.get(GROUP_OF.get(op))
        if not group or len(group) < 2:
            kind = "operand"
        else:
            new = rng.choice([o for o in group if o != op])
            b[at] = new
            return "opcode %s[%d] %s -> %s" % (where, idx, NAMES.get(op, op), NAMES[new]), bytes(b)
    if kind == "operand":
        n = obe_image.OPERAND_INTS.get(op, 0)
        if n == 0:
            kind = "lit"
        else:
            which = rng.randrange(n)
            old = get_int(b, operands_at + 4 * which)
            new = near(rng, old)
            put_int(b, operands_at + 4 * which, new)
            return "operand %s[%d] %s #%d %d -> %d" % (where, idx, NAMES.get(op, op), which, old, new), bytes(b)
    if kind == "lit":
        lits = [c for c in code if c[0] == OP["LOAD_INT_LIT"]]
        if not lits:
            kind = "drop"
        else:
            op, at, operands_at = rng.choice(lits)
            old = struct.unpack_from("<q", b, operands_at)[0]
            new = near(rng, old) if rng.random() < 0.8 else rng.choice([1 << 40, -(1 << 40), 0x7fffffffffff])
            struct.pack_into("<q", b, operands_at, new)
            return "literal %s %d -> %d" % (where, old, new), bytes(b)
    if kind in ("drop", "repeat", "swap"):
        if end is None:
            end = at + 1 + (operands_at - at - 1) + 4 * obe_image.OPERAND_INTS.get(op, 0)
            if op in (OP["LOAD_INT_LIT"], OP["LOAD_FLOAT_LIT"]):
                end = operands_at + 8
            kind = "drop" if kind == "swap" else kind
        count = struct.unpack_from("<I", b, count_at)[0]
        if kind == "drop":
            del b[at:end]
            struct.pack_into("<I", b, count_at, count - 1)
            return "drop %s[%d] %s" % (where, idx, NAMES.get(op, op)), bytes(b)
        if kind == "repeat":
            b[at:at] = b[at:end]
            struct.pack_into("<I", b, count_at, count + 1)
            return "repeat %s[%d] %s" % (where, idx, NAMES.get(op, op)), bytes(b)
        nxt_end = code[idx + 2][1] if idx + 2 < len(code) else None
        if nxt_end is None:
            del b[at:end]
            struct.pack_into("<I", b, count_at, count - 1)
            return "drop %s[%d] %s" % (where, idx, NAMES.get(op, op)), bytes(b)
        first, second = bytes(b[at:end]), bytes(b[end:nxt_end])
        b[at:nxt_end] = second + first
        return "swap %s[%d] %s <-> %s" % (where, idx, NAMES.get(op, op), NAMES.get(code[idx + 1][0], "?")), bytes(b)
    if kind in ("params", "frame"):
        params_at, frame_at = seed.header(method)
        at = params_at if kind == "params" else frame_at
        old = get_int(b, at)
        new = near(rng, old)
        put_int(b, at, new)
        return "%s %s %d -> %d" % (kind, where, old, new), bytes(b)
    if kind == "dclr":
        n = get_int(b, dclrs_at)
        debug = seed.classes[method[0]]["debug"]
        if n < 1 or debug:
            old = get_int(b, dclrs_at)
            put_int(b, dclrs_at, near(rng, old))
            return "dclr count %s %d" % (where, old), bytes(b)
        r = obe_image.Reader(seed.image, dclrs_at)
        which = rng.randrange(n)
        dclr = obe_image.read_dclrs(r, False)[which]
        new = change_dclr(rng, seed, dclr)
        b[dclr.at:dclr.end] = new
        return "dclr %s #%d %d (%s) -> %s" % (where, which, dclr.type, dclr.of, new.hex()), bytes(b)
    if kind == "return":
        r = obe_image.Reader(seed.image, obe_image.method_name_at(method[2]))
        r.string()
        rtrn, of_at, of = obe_image.read_return(r)
        if isinstance(of, int):
            new = class_id(rng, seed, of)
            put_int(b, of_at, new)
            return "return %s %d -> %d" % (where, of, new), bytes(b)
        if of is not None:
            new = function_type(rng, seed)
            b[of_at:r.pos] = struct.pack("<i", len(new.encode())) + new.encode()
            return "return %s %s -> %s" % (where, of, new), bytes(b)
    # class
    parent_at, cls_size_at, inst_size_at = seed.class_fields(method[0])
    # the word of an instance that holds its type arguments, and how many there are
    types_slot_at = seed.classes[method[0]]["types_slot_at"]
    at = rng.choice([parent_at, cls_size_at, inst_size_at, types_slot_at, types_slot_at + 4])
    old = get_int(b, at)
    new = near(rng, old)
    put_int(b, at, new)
    label = {parent_at: "parent", cls_size_at: "class size", inst_size_at: "instance size",
             types_slot_at: "type argument slot", types_slot_at + 4: "type parameter count"}[at]
    return "class %s %s %d -> %d" % (seed.classes[method[0]]["name"], label, old, new), bytes(b)


def closure_layout(image):
    """Where an image describes captures: one dict a class (its spans, declarations and sizes)."""
    _, classes, _ = obe_image.parse(image)
    layout = []
    for cls in classes:
        r = obe_image.Reader(image, cls["start"])
        r.int()
        r.string()
        r.int()
        r.string()
        r.skip(4 * max(r.int(), 0))
        r.byte()
        debug = r.byte() != 0
        if debug:
            r.string()
        info = {"name": cls["name"], "start": cls["start"], "methods_at": cls["methods_at"], "debug": debug,
                "sizes_at": r.pos, "lists": [], "closures": [], "methods": cls["methods"]}
        r.skip(8)
        # the word of an instance that holds its type arguments, and a byte a type parameter
        r.int()
        r.skip(max(r.int(), 0))

        def dclrs():
            count_at = r.pos
            records = obe_image.read_dclrs(r, debug)
            types = [(d.at, d.type) for d in records]
            info["lists"].append((count_at, types, r.pos, records))
            return types

        info["class"] = dclrs()
        info["instance"] = dclrs()
        info["closure_count_at"] = r.pos
        for _ in range(r.int()):
            id_at = r.pos
            r.int()
            info["closures"].append((id_at, dclrs()))
        layout.append(info)
    return layout


def words_of(types):
    # a function value is two words
    return sum(2 if t == FUNC_PARM else 1 for _, t in types)


# core/shared: ParamType's first and last value, and MemoryContext's INST
CHAR_PARM, FUNC_PARM, INST_CONTEXT = -1500, -1491, -3499


def closure_faults(image):
    """What an image that was accepted must hold: every NEW_FUNC_INST asks for the size of some
    lambda's captures, and every size covers its declarations. Returns what does not."""
    faults = []
    layout = closure_layout(image)
    captures = {8 * words_of(types) for info in layout for _, types in info["closures"]}
    for info in layout:
        cls_size, inst_size = struct.unpack_from("<ii", image, info["sizes_at"])
        if inst_size < 8 * words_of(info["instance"]) or cls_size < 8 * words_of(info["class"]):
            faults.append("class %s is smaller than its declarations" % info["name"])
        for name, start, _ in info["methods"]:
            for op, _, operands_at in obe_image.method_code(image, start, info["debug"])[1]:
                if op == OP["NEW_FUNC_INST"] and get_int(image, operands_at) not in captures:
                    faults.append("%s asks for %d bytes of captures" % (name, get_int(image, operands_at)))
    return faults


def closures(rng, seed):
    """One to three changes to what describes a lambda's captures. Returns (description, image)."""
    if not hasattr(seed, "layout"):
        layout = [info for info in closure_layout(seed.image) if info["closures"]]
        # per class with lambdas: where its methods make closures, and use variables of an instance
        for info in layout:
            info["makes"], info["uses"], info["ids"] = [], [], []
            for name, start, _ in info["methods"]:
                code = obe_image.method_code(seed.image, start, info["debug"])[1]
                for op, _, at in code:
                    if op == OP["NEW_FUNC_INST"]:
                        info["makes"].append(at)
                    elif op in _FIELD_OPS and get_int(seed.image, at + 4) == INST_CONTEXT:
                        info["uses"].append(at)
                    elif op == OP["LOAD_INT_LIT"]:
                        value = struct.unpack_from("<q", seed.image, at)[0]
                        if value > 65535:
                            info["ids"].append(at)
        seed.layout = layout
    if not seed.layout:
        return structured(rng, seed)
    b = bytearray(seed.image)
    touched = []  # where whole values were changed, for the description
    own = [info for info in seed.layout if "." not in info["name"]]
    what = []
    cuts = []  # changes of length, made last and from the end
    for _ in range(rng.choice([1, 1, 1, 2, 2, 3])):
        info = rng.choice(own if own and rng.random() < 0.8 else seed.layout)
        kind = rng.choice(["space", "space", "space", "field", "field", "id", "flag", "size", "closure-id", "closure-count",
                           "dclr-count", "dclr-type", "dclr-type", "dclr-type", "dclr-type", "dclr-add", "dclr-drop", "flip", "insert", "delete"])
        lists = info["lists"][2:] if rng.random() < 0.7 else info["lists"]
        count_at, types, end, records = rng.choice(lists)
        if kind == "space" and info["makes"]:
            at = rng.choice(info["makes"])
            old = get_int(b, at)
            touched.append(at)
            put_int(b, at, rng.choice([old + 8 * rng.randint(-4, 8), near(rng, old), rng.choice(INTS)]))
        elif kind == "field" and info["uses"]:
            at = rng.choice(info["uses"])
            touched.append(at)
            put_int(b, at, near(rng, get_int(b, at)))
        elif kind == "id" and info["ids"]:
            at = rng.choice(info["ids"])
            old = struct.unpack_from("<q", b, at)[0]
            touched.append(at)
            struct.pack_into("<q", b, at, old + rng.choice([-65536, -2, -1, 1, 2, 65536]))
        elif kind == "flag":
            _, start, _ = rng.choice(info["methods"])
            b[obe_image.method_flag_at(start, "lambda")] ^= 1
        elif kind == "size":
            at = info["sizes_at"] + rng.choice([0, 4])
            touched.append(at)
            put_int(b, at, near(rng, get_int(b, at)))
        elif kind == "closure-id":
            at = rng.choice(info["closures"])[0]
            touched.append(at)
            put_int(b, at, near(rng, get_int(b, at)))
        elif kind == "closure-count":
            touched.append(info["closure_count_at"])
            put_int(b, info["closure_count_at"], near(rng, get_int(b, info["closure_count_at"])))
        elif kind == "dclr-count":
            touched.append(count_at)
            put_int(b, count_at, near(rng, get_int(b, count_at)))
        elif kind == "dclr-type" and types:
            dclr = rng.choice(records)
            if info["debug"]:
                touched.append(dclr.at)
                put_int(b, dclr.at, rng.randrange(CHAR_PARM - 1, FUNC_PARM + 2))
            else:
                cuts.append((dclr.at, dclr.end - dclr.at, change_dclr(rng, seed, dclr)))
        elif kind == "dclr-add" and not info["debug"]:
            put_int(b, count_at, get_int(b, count_at) + 1)
            cuts.append((rng.choice([count_at + 4, end]), 0, 
                         dclr_record(rng.randrange(CHAR_PARM, FUNC_PARM + 1), None)))
        elif kind == "dclr-drop" and types and not info["debug"]:
            put_int(b, count_at, get_int(b, count_at) - 1)
            dclr = rng.choice(records)
            cuts.append((dclr.at, dclr.end - dclr.at, b""))
        elif kind == "flip":
            for _ in range(rng.randint(1, 4)):
                b[rng.randrange(info["start"], info["methods_at"])] ^= 1 << rng.randrange(8)
        elif kind == "insert":
            cuts.append((rng.randrange(info["start"], info["methods_at"]), 0,
                         bytes(rng.randrange(256) for _ in range(rng.randint(1, 8)))))
        elif kind == "delete":
            cuts.append((rng.randrange(info["start"], info["methods_at"]), rng.randint(1, 8), b""))
        else:
            continue
        what.append("%s of %s" % (kind, info["name"]))
    changed = [at for at in touched if get_int(b, at) != get_int(seed.image, at)]
    if len({at for at, _, _ in cuts}) != len(cuts):
        cuts = cuts[:1]  # (two changes of one place would undo each other's bounds)
    for at, size, new in sorted(cuts, reverse=True):
        b[at:at + size] = new
    if bytes(b) == seed.image:
        return structured(rng, seed)
    diff = "" if cuts else ", ".join("@%d %d -> %d" % (at, get_int(seed.image, at), get_int(b, at)) for at in changed)
    return "closures %s %s" % ("; ".join(what), diff), bytes(b)


_FIELD_OPS = {OP[n] for n in ("LOAD_INT_VAR", "LOAD_FUNC_VAR", "LOAD_FLOAT_VAR", "STOR_INT_VAR", "STOR_FUNC_VAR",
                              "STOR_FLOAT_VAR", "COPY_INT_VAR", "COPY_FLOAT_VAR")}
# The classes that keep a native handle in an Int of their own, and where: the first variable,
# or the second after a name
_HANDLE_CLASSES = re.compile(r"^(System\.IO\.|System\.Concurrency\.|System\.API\.DllProxy$|System\.Diagnostics\.Analysis$|"
                             r"Game\.SDL2\.|Database\.ODBC\.|API\.OpenCV\.|API\.Onnx\.)")
_LEAVES = {OP[name] for name in ("JMP", "RTRN", "LBL", "TRY_START", "JMP_TABLE", "JMP_TABLE_SLOT") if name in OP}


def handles(rng, seed):
    """One to three instructions put into a method of a class that keeps a native handle, which
    store to the handle: a number, the handle with a bit changed, the class's other variable, or
    (replay) what was there some instructions before, across a close or an open between the two.
    Returns (description, image)."""
    if not hasattr(seed, "keeps"):
        seed.keeps = [m for m in seed.methods if _HANDLE_CLASSES.match(seed.classes[m[0]]["name"])
                      and any(op == OP["LOAD_INST_MEM"] for op, _, _ in seed.code(m)[1])]
        seed.traps = [m for m in seed.keeps if any(op in (OP["TRAP"], OP["TRAP_RTRN"], OP["EXT_LIB_FUNC_CALL"]) for op, _, _ in seed.code(m)[1])]
    if not seed.keeps:
        return structured(rng, seed)
    method = rng.choice(seed.traps if seed.traps and rng.random() < 0.7 else seed.keeps)
    code = seed.code(method)[1]
    slot = rng.choice([0, 0, 0, 1, 2])
    target = [("LOAD_INST_MEM",), ("STOR_INT_VAR", slot, INST_CONTEXT)]
    own = [("LOAD_INST_MEM",), ("LOAD_INT_VAR", slot, INST_CONTEXT)]
    at = rng.randrange(len(code))
    kind = rng.choice(["forge", "tweak", "move", "replay", "replay", "replay"])
    if kind == "forge":
        value = rng.choice([3, 255, 65536, 0x7ff612345678, -2, 1 << 62, (rng.getrandbits(35) << 28) | rng.randrange(64), rng.getrandbits(62)])
        put = [(at, [("LOAD_INT_LIT", value)] + target)]
        about = "%#x" % value
    elif kind == "tweak":
        value = rng.choice([1, 2, 1 << 20, 1 << 27, 1 << 28, 1 << 40, 1 << 61])
        put = [(at, [("LOAD_INT_LIT", value)] + own + [("ADD_INT",)] + target)]
        about = "+ %#x" % value
    elif kind == "move":
        source = rng.choice([v for v in range(4) if v != slot])
        put = [(at, [("LOAD_INST_MEM",), ("LOAD_INT_VAR", source, INST_CONTEXT)] + target)]
        about = "from @%d" % source
    else:
        # nothing is joined between the two, so the word that waits under the stack is balanced
        last = at
        while last < len(code) and code[last][0] not in _LEAVES:
            last += 1
        until = rng.randint(at, last) if last < len(code) else at
        put = [(until, target), (at, own)]
        about = "to [%d]" % until
    image = seed.image
    count_at = code[0][1] - 4
    out = bytearray(image)
    jumps = [o for op, _, o in code if op in (OP["JMP"], OP["TRY_START"])]
    for index, added in put:
        for o in jumps:
            if get_int(image, o) > index:
                put_int(out, o, get_int(out, o) + len(added))
    struct.pack_into("<I", out, count_at, len(code) + sum(len(added) for _, added in put))
    for index, added in put:
        raw = b"".join(bytes([OP[name]]) + (struct.pack("<q", ints[0]) if name == "LOAD_INT_LIT" else struct.pack("<%di" % len(ints), *ints))
                       for name, *ints in added)
        out[code[index][1]:code[index][1]] = raw
    return "%s %s[%d] @%d %s" % (kind, method[1], at, slot, about), bytes(out)


FOCUS = {"closures": closures, "handles": handles}


def blind(rng, seed):
    """obe_mutfuzz.py's byte-level changes."""
    b = bytearray(seed.image)
    kind = rng.choice(["flip", "int", "int", "chunkdel", "chunkdup", "trunc", "zero", "head"])
    n = len(b)
    if kind == "flip":
        for _ in range(rng.randint(1, 8)):
            b[rng.randrange(n)] ^= 1 << rng.randrange(8)
    elif kind == "int":
        for _ in range(rng.randint(1, 4)):
            p = rng.randrange(0, n - 4) & ~3 if rng.random() < .7 else rng.randrange(0, n - 4)
            struct.pack_into("<i", b, p, rng.choice(INTS))
    elif kind == "chunkdel":
        p = rng.randrange(n)
        del b[p:p + rng.randint(1, 64)]
    elif kind == "chunkdup":
        p = rng.randrange(n)
        b[p:p] = b[p:p + rng.randint(1, 64)]
    elif kind == "trunc":
        del b[rng.randrange(8, n):]
    elif kind == "zero":
        p = rng.randrange(n)
        size = rng.randint(1, 128)
        b[p:p + size] = bytes(len(b[p:p + size]))
    elif kind == "head":
        for _ in range(rng.randint(1, 3)):
            b[rng.randrange(0, min(n, 64))] = rng.randrange(256)
    return "blind " + kind, bytes(b)


def pack(image):
    return struct.pack("<I", len(image)) + zlib.compress(image, 1)


MODES = {
    "default": ([], {}),
    "off": (["--jit=off"], {}),
    "jit1": ([], {"OBJECK_JIT_THRESHOLD": "1"}),
    # not a default mode: collections as often as they come, each checked
    "gc": (["--jit=off", "--nursery=64k"], {"OBJECK_GC_VERIFY": "1"}),
}


def _die_with_parent():
    """Linux: a child is killed when this process goes, so stopping a campaign cannot
    leave a mutant that loops forever running (PR_SET_PDEATHSIG)."""
    try:
        import ctypes
        import signal
        ctypes.CDLL("libc.so.6", use_errno=True).prctl(1, signal.SIGKILL)
    except (OSError, AttributeError):
        pass


CHILD = {"preexec_fn": _die_with_parent} if sys.platform.startswith("linux") else {}


def said(text):
    """The line of a run's output that names it: a sanitizer's or a verifier's report, else the first."""
    lines = text.strip().splitlines()
    named = [line for line in lines if "SUMMARY:" in line or "runtime error:" in line or ">>> gc-verify" in line]
    return (named or lines or [""])[0][:160]


def classify(rc, text):
    if rc == 0:
        return "ran"
    # (0xFFFFFFFF is exit(-1), 'load error: ...', on Windows)
    if rc < 0 or 0xC0000000 <= rc < 0xFFFFFFFF or rc in (139, 134, 136, 132, 135, 138):
        return "crash"
    if rc in (1, 255, 4294967295) and text.strip():
        return "refused"
    if rc == 1:
        return "silent-exit1"
    return "error"


_FRAME = re.compile(r"^#\d+\s+(?:0x[0-9a-f]+ in )?([^\s(]+)")


def gdb_frames(obr, flags, env, path, timeout):
    """The named frames at the fault, innermost first."""
    cmd = ["gdb", "-q", "-batch", "-ex", "run", "-ex", "bt 12", "--args", obr] + flags + [path]
    try:
        p = subprocess.run(cmd, capture_output=True, timeout=timeout * 4, env=env, stdin=subprocess.DEVNULL, **CHILD)
    except subprocess.TimeoutExpired:
        return ["(gdb timeout)"]
    frames = []
    for line in p.stdout.decode("utf-8", "replace").splitlines():
        m = _FRAME.match(line)
        if m:
            frames.append(m.group(1))
    return frames or ["(no frames)"]


# ---- the verdict: crashes are accepted by SIGNATURE from a checked-in file, never by count ----

ACCEPTED_FORMAT = 1
DEFAULT_ACCEPTED = os.path.join(HERE, "obe_accepted_crashes.json")
RC_CRASH, RC_INCOMPLETE, RC_USAGE = 1, 3, 2


def seed_list_hash(seeds):
    """sha256 over 'name sha256(file)' lines of the sorted seed images: the seed LIST, by content."""
    h = hashlib.sha256()
    for s in sorted(seeds, key=lambda s: s.name):
        h.update(("%s %s\n" % (s.name, hashlib.sha256(s.raw).hexdigest())).encode())
    return h.hexdigest()


# Class-table validators the compiler may or may not inline into the interpreter handler that calls them
# (a -g build at one commit showed ObjInstCast as the top frame, at the next GetClass < GetObjectID <
# ValidObjectCast < ObjInstCast). They are not the site of a fault: the handler is. Only these three are
# skipped, only while they lead the unwind, so a fault in any other function keeps its own name.
INLINED_HELPERS = ("MemoryManager::GetClass", "MemoryManager::GetObjectID", "MemoryManager::ValidObjectCast")


def site_frame(frames):
    """The faulting function: the first frame that is not a leading inlinable validator helper."""
    for f in frames:
        if f not in INLINED_HELPERS:
            return f
    return frames[0]


def crash_signature(record):
    """What a crash is, apart from which mutant made it: the function that faulted.

    Taken from the --jit=off run when it crashed (the interpreter's frames are named; compiled
    code has none), else from the first crashing mode: '(jit code)' for a fault in generated code,
    'silent-exit1' for a status 1 with no message. None when the frames were not recorded."""
    results = record["results"]
    crashed = [m for m, v in results.items() if v[0] == "crash"]
    if not crashed:
        return "silent-exit1"
    frames = record.get("frames_by_mode", {})
    pick = "off" if "off" in crashed and "off" in frames else crashed[0]
    got = frames.get(pick) or (record.get("frames") if pick == (crashed[0]) else None)
    if not got:
        return None
    if got[0] in ("??", "(no frames)", "(gdb timeout)"):
        return "(jit code)" if got[0] == "??" else None
    return site_frame(got)


def load_accepted(path):
    """The accepted-crash file: {format, inputs, entries: [{signature, classes, reason, witnesses}]}.
    Raises ValueError naming what is wrong: an entry with no reason or class is not accepted."""
    with open(path, encoding="utf-8") as f:
        data = json.load(f)
    if data.get("format") != ACCEPTED_FORMAT or not isinstance(data.get("entries"), list):
        raise ValueError("%s: not a format-%d accepted-crash file" % (path, ACCEPTED_FORMAT))
    seen = set()
    for i, e in enumerate(data["entries"]):
        for key in ("signature", "classes", "reason"):
            if not e.get(key):
                raise ValueError("%s: entry %d has no %s" % (path, i, key))
        if not all(isinstance(c, int) for c in e["classes"]):
            raise ValueError("%s: entry %d: classes must be the assessment's class numbers" % (path, i))
        if e["signature"] in seen:
            raise ValueError("%s: signature %s listed twice" % (path, e["signature"]))
        seen.add(e["signature"])
    return data


def assess(crashes, accepted, inputs, attempted, completed, gdb):
    """(rc, lines, report). crashes: records; accepted: loaded file or None; inputs: the run's pinned
    inputs {seed, count, seeds_sha256, modes, structured}.

    PASS needs: every requested mutant completed; no crash at all when there is no accepted file;
    otherwise every crash has a signature in the file and, when the run's inputs are the ones the file
    was measured with, is one of that signature's witness mutants, so a NEW crash at a known site
    cannot stand in for a known one. Accepted signatures this run did not see are reported (a fix
    landed: remove the entry), not failed."""
    lines, bad = [], []
    if completed < attempted:
        bad.append("only %d of %d mutants completed" % (completed, attempted))
    sigs = {}
    if accepted is None:
        if crashes:
            bad.append("%d crash(es) and no accepted-crash file: none is accepted" % len(crashes))
    else:
        entries = {e["signature"]: e for e in accepted["entries"]}
        pinned = accepted.get("inputs", {})
        same = all(pinned.get(k) == inputs.get(k) for k in ("seed", "count", "seeds_sha256", "modes", "structured"))
        lines.append("accepted-crash file inputs %s this run's: crash identity is %s"
                     % ("equal" if same else "NOT equal to", "signature and witness mutant" if same else "signature only"))
        for r in crashes:
            sig = crash_signature(r)
            if sig is None:
                bad.append("%s: crashed and its signature could not be established (run with --gdb on a -g build)" % r["file"])
                continue
            sigs.setdefault(sig, []).append(r["file"])
            e = entries.get(sig)
            if e is None:
                bad.append("%s: UNACCEPTED crash signature %s (%s)" % (r["file"], sig, r["change"]))
            elif same and e.get("witnesses") and os.path.splitext(r["file"])[0] not in e["witnesses"]:
                bad.append("%s: signature %s is accepted but this mutant is not one of its witnesses (a new crash at a known site)"
                           % (r["file"], sig))
        for sig, e in sorted(entries.items()):
            if sig not in sigs:
                lines.append("accepted signature not seen (fixed? remove it from the file): %s (classes %s)" % (sig, e["classes"]))
    classes_of = {e["signature"]: e["classes"] for e in accepted["entries"]} if accepted else {}
    for sig, files in sorted(sigs.items()):
        lines.append("  %3d  %s  classes %s" % (len(files), sig, classes_of.get(sig, "UNACCEPTED")))
    report = {"inputs": inputs, "attempted": attempted, "completed": completed, "crashes": len(crashes),
              "signatures": {s: len(f) for s, f in sorted(sigs.items())}, "problems": bad}
    if bad:
        crash_problem = any(not b.startswith("only ") for b in bad)
        return (RC_CRASH if crash_problem else RC_INCOMPLETE), lines + ["verdict: FAIL"] + ["  - " + b for b in bad], report
    return 0, lines + ["verdict: PASS (%d crash(es), all accepted by signature)" % len(crashes)], report


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--obr", required=True)
    ap.add_argument("--seeds", default=None, help="directory of the seed .obe images (not needed with --replay)")
    ap.add_argument("--out", required=True)
    ap.add_argument("--count", type=int, default=10000)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--jobs", type=int, default=16)
    ap.add_argument("--modes", default="default,off,jit1")
    ap.add_argument("--structured", type=float, default=0.7)
    ap.add_argument("--timeout", type=float, default=10)
    ap.add_argument("--gdb", action="store_true")
    ap.add_argument("--keep-hangs", action="store_true")
    ap.add_argument("--focus", choices=sorted(FOCUS), default=None, help="change only what describes this")
    ap.add_argument("--checker", default=None, help="a sanitizer build of the loader to load each mutant with first")
    ap.add_argument("--accepted", default=None,
                    help="accepted-crash file (default: obe_accepted_crashes.json beside this script when it "
                         "exists): a crash passes only if its signature is listed")
    ap.add_argument("--no-accepted", action="store_true", help="accept no crash at all, even if a file exists")
    ap.add_argument("--replay", default=None, metavar="DIR",
                    help="do not mutate: run the .obe files of DIR (known crash images) as the mutants, to "
                         "derive or re-check the accepted signatures; --count and --seeds are not used")
    ap.add_argument("--write-accepted", default=None, metavar="FILE",
                    help="write the crashes of this run as a NEW accepted-crash file skeleton (reasons and "
                         "class numbers are filled in by hand from the assessment)")
    args = ap.parse_args()

    modes = [m for m in args.modes.split(",") if m]
    unknown = [m for m in modes if m not in MODES]
    if not modes or unknown:
        print("unknown or no --modes: %s (known: %s)" % (",".join(unknown) or "none given", ",".join(MODES)))
        return RC_USAGE
    replay = None
    if args.replay:
        replay = sorted(f for f in os.listdir(args.replay) if f.endswith(".obe"))
        if not replay:
            print("no .obe files in", args.replay)
            return RC_USAGE
        args.count = len(replay)
        seeds = []
    else:
        if not args.seeds:
            print("--seeds is required (or --replay DIR)")
            return RC_USAGE
        seeds = [Seed(os.path.join(args.seeds, f)) for f in sorted(os.listdir(args.seeds)) if f.endswith(".obe")]
        if not seeds:
            print("no seeds in", args.seeds)
            return RC_USAGE
    # The inputs that make a run reproducible, printed and written with the verdict: the same seed,
    # count and seed list give the same mutants at any --jobs.
    inputs = {"seed": args.seed, "count": args.count, "seeds": len(seeds),
              "seeds_sha256": seed_list_hash(seeds) if seeds else "replay", "modes": ",".join(modes),
              "structured": args.structured}
    if args.focus:
        inputs["focus"] = args.focus
    out = os.path.abspath(args.out)
    work = os.path.join(out, "work")
    keep = os.path.join(out, "crashes")
    os.makedirs(work, exist_ok=True)
    os.makedirs(keep, exist_ok=True)
    obr = os.path.abspath(args.obr)

    # the control: an unchanged seed must run, or every count below means nothing
    if seeds:
        control = os.path.join(work, "control.obe")
        with open(control, "wb") as f:
            f.write(pack(seeds[0].image))
        p = subprocess.run([obr, control], capture_output=True, timeout=args.timeout, cwd=work, stdin=subprocess.DEVNULL)
        if p.returncode != 0:
            print("control failed: the unchanged seed %s exits %d: %s" % (seeds[0].name, p.returncode, p.stdout[:200]))
            return RC_USAGE

    def check(path):
        """The mutant under the sanitizer build of the loader: 'ran' is accepted, and then sound."""
        try:
            p = subprocess.run([os.path.abspath(args.checker), path], capture_output=True, timeout=6 * args.timeout,
                               cwd=work, stdin=subprocess.DEVNULL, **CHILD)
        except subprocess.TimeoutExpired:
            return "crash", None, "the loader did not return"
        text = (p.stdout + p.stderr).decode("utf-8", "replace")
        if p.returncode == 0 and text.startswith("accepted"):
            with open(path, "rb") as f:
                faults = closure_faults(zlib.decompress(f.read()[4:]))
            return ("crash", 0, "accepted-invalid: " + faults[0]) if faults else ("ran", 0, "")
        if p.returncode == 0 and text.startswith("refused"):
            return "refused", 1, text.strip().splitlines()[0][:120]
        named = [line for line in text.splitlines() if "ERROR:" in line or "runtime error:" in line]
        return "crash", p.returncode, (named or ["no report"])[0][:200]

    def one(i):
        # each mutant draws from its own stream, so a run is the same at any --jobs
        path = os.path.join(work, "m%d_%d.obe" % (args.seed, i))
        if replay is not None:
            with open(os.path.join(args.replay, replay[i]), "rb") as src:
                data = src.read()
            with open(path, "wb") as f:
                f.write(data)
            what = "replay " + replay[i]
            seed = argparse.Namespace(name=os.path.splitext(replay[i])[0])
        else:
            r = random.Random((args.seed << 32) ^ i)
            seed = r.choice(seeds)
            try:
                what, image = FOCUS[args.focus](r, seed) if args.focus else structured(r, seed) if r.random() < args.structured else blind(r, seed)
            except (ValueError, struct.error, IndexError):
                what, image = blind(r, seed)
            with open(path, "wb") as f:
                f.write(pack(image))
        results = {}
        if args.checker:
            results["checker"] = check(path)
        for mode in modes:
            flags, extra = MODES[mode]
            env = dict(os.environ, **extra)
            try:
                p = subprocess.run([obr] + flags + [path], capture_output=True, timeout=args.timeout, env=env,
                                   cwd=work, stdin=subprocess.DEVNULL, **CHILD)
                text = (p.stdout + p.stderr).decode("utf-8", "replace")
                cls = classify(p.returncode, text)
                first = said(text)
                results[mode] = (cls, p.returncode, first)
            except subprocess.TimeoutExpired:
                results[mode] = ("hang", None, "")
        record = None
        bad = [m for m in results if results[m][0] in ("crash", "silent-exit1")]
        hung = [m for m in modes if results[m][0] == "hang"]
        if bad or (hung and args.keep_hangs):
            kept = os.path.join(keep, seed.name + ".obe" if replay is not None else "%s_%d_%d.obe" % (seed.name, args.seed, i))
            os.replace(path, kept)
            record = {"file": os.path.basename(kept), "seed": seed.name, "change": what,
                      "results": {m: list(results[m]) for m in results}}
            if args.gdb and [m for m in bad if m != "checker"]:
                # the interpreter's frames name the faulting function; compiled code has none. So the
                # --jit=off run is traced when it crashed, and the first crashing mode otherwise.
                traced = "off" if "off" in bad and results["off"][0] == "crash" else [m for m in bad if m != "checker"][0]
                flags, extra = MODES[traced]
                record["frames"] = gdb_frames(obr, flags, dict(os.environ, **extra), kept, args.timeout)
                record["frames_by_mode"] = {traced: record["frames"]}
        else:
            os.remove(path)
        return what.split(" ")[0] if not what.startswith("blind") else what, results, record

    if args.checker:
        columns = ["checker"] + modes
    else:
        columns = modes
    totals = {m: collections.Counter() for m in columns}
    by_kind = collections.defaultdict(collections.Counter)
    records = []
    completed = 0
    harness_errors = []

    def guarded(i):
        # a harness failure for one mutant is counted (attempted != completed fails the verdict), not
        # allowed to end the run with a traceback and a status that reads like a crash
        try:
            return one(i)
        except Exception as e:  # noqa: BLE001
            harness_errors.append("mutant %d: %s: %s" % (i, type(e).__name__, e))
            return None

    with ThreadPoolExecutor(args.jobs) as ex:
        for done in ex.map(guarded, range(args.count)):
            if done is None:
                continue
            completed += 1
            kind, results, record = done
            worst = "ran"
            for m in columns:
                totals[m][results[m][0]] += 1
                for level in ("crash", "silent-exit1", "hang", "error", "refused"):
                    if results[m][0] == level:
                        if ["ran", "refused", "error", "hang", "silent-exit1", "crash"].index(level) > \
                           ["ran", "refused", "error", "hang", "silent-exit1", "crash"].index(worst):
                            worst = level
            by_kind[kind][worst] += 1
            if record:
                records.append(record)

    with open(os.path.join(out, "crashes.jsonl"), "w", encoding="utf-8") as f:
        for record in records:
            f.write(json.dumps(record) + "\n")

    print("inputs: seed=%d count=%d seeds=%d seeds_sha256=%s modes=%s structured=%s"
          % (inputs["seed"], inputs["count"], inputs["seeds"], inputs["seeds_sha256"], inputs["modes"], inputs["structured"]))
    print("mutants attempted %d, completed %d%s" % (args.count, completed,
          "" if not harness_errors else " (harness errors: %s)" % "; ".join(harness_errors[:3])))
    print("mutants %d, seeds %d, rng seed %d" % (args.count, len(seeds), args.seed))
    for m in columns:
        print("  %-8s %s" % (m, dict(sorted(totals[m].items()))))
    print("by change (worst outcome over the modes):")
    for kind, counts in sorted(by_kind.items()):
        print("  %-14s %s" % (kind, dict(sorted(counts.items()))))
    crashes = [r for r in records if any(v[0] in ("crash", "silent-exit1") for v in r["results"].values())]
    if crashes:
        clusters = collections.defaultdict(list)
        for r in crashes:
            frames = r.get("frames")
            if frames:
                named = [f for f in frames if f != "??"][:3]
                key = " < ".join(named) if named else "(jit code)"
            else:
                key = "status " + ",".join(sorted({str(v[1]) for v in r["results"].values() if v[0] == "crash"}))
            clusters[key].append(r)
        print("crash clusters: %d (%d mutants)" % (len(clusters), len(crashes)))
        for key, rs in sorted(clusters.items(), key=lambda kv: -len(kv[1])):
            print("  %5d  %s" % (len(rs), key))
            for r in rs[:3]:
                print("           %s: %s" % (r["file"], r["change"]))
    accepted_path = None if args.no_accepted else (args.accepted or (DEFAULT_ACCEPTED if os.path.isfile(DEFAULT_ACCEPTED) else None))
    if args.write_accepted:
        skeleton = {"format": ACCEPTED_FORMAT, "inputs": inputs, "entries": []}
        by_sig = collections.defaultdict(list)
        for r in crashes:
            by_sig[crash_signature(r) or "UNKNOWN"].append(os.path.splitext(r["file"])[0])
        for sig, files in sorted(by_sig.items()):
            skeleton["entries"].append({"signature": sig, "classes": [], "reason": "", "witnesses": sorted(files)})
        with open(args.write_accepted, "w", encoding="utf-8") as f:
            json.dump(skeleton, f, indent=1)
            f.write(chr(10))
        print("wrote %d signature(s) to %s: fill in classes and reasons by hand" % (len(by_sig), args.write_accepted))
    try:
        accepted = load_accepted(accepted_path) if accepted_path else None
    except (ValueError, OSError, json.JSONDecodeError) as e:
        print("accepted-crash file: %s" % e)
        return RC_USAGE
    rc, lines, report = assess(crashes, accepted, inputs, args.count, completed, args.gdb)
    print("accepted-crash file: %s" % (accepted_path or "none (any crash fails)"))
    for line in lines:
        print(line)
    report["harness_errors"] = harness_errors
    with open(os.path.join(out, "verdict.json"), "w", encoding="utf-8") as f:
        json.dump(report, f, indent=1)
    return rc


if __name__ == "__main__":
    sys.exit(main())
