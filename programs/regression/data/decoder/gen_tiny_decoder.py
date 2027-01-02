#!/usr/bin/env python3
"""Writes the tiny decoder folder that local_models_text_generator.obs runs.

A real decoder is hundreds of megabytes and the regression tree ships none. What the test
needs is a decoder's SIGNATURE -- input_ids, attention_mask, position_ids, a KV cache in
and out, logits -- with a next token that can be worked out by hand and that is wrong when
the generator feeds the graph wrongly.

Each tensor of the KV cache holds each token's id, plus 300 for each tensor before it, so
that one fed back in the wrong place shows. The FIRST cached id picks a row of a script, and
the next token is read from that row at the position of the last token:

    first byte   the next tokens
    H            the bytes of "ello, world!", then the end token
    U            the bytes of "e\u0301 \u4e16\U0001F600 ok", one token each, then the end token
    P            'a' with 'b' just behind it (10 against 9), for the repetition penalty
    R            'x' with 'y' just behind it, for sampling
    S, and       '0' + (sum of every cached id) mod 10, so a cache with a lost, doubled or
    <|im_start|> changed entry gives another digit
    L            'z' for ever
    N            logits that are not numbers
    X            id 259, which the model has and the tokenizer does not
    K            'a', <|endoftext|>, 'b', then the end token
    other        the end token

The position is the last position_id where the graph has that input, else the length of the
attention mask. The model says '!' when any of these is wrong: a position_id, the mask (ones,
one for each token, as long as the cache), the length of the cache, use_cache_branch, or what
a cache tensor holds. Only the last position's logits say the next token; the positions before
it say '!', as a real decoder's say something else.

The tokenizer is byte-level with no merges: a byte's id is the byte, then <|endoftext|>
256, <|im_start|> 257 and <|im_end|> 258, the end token. The model's vocabulary has one id
more, as a real model's is often larger than its tokenizer's.

slow.onnx is model.onnx with work added to every step, so that a step takes long enough for a
deadline to pass while it runs.

part_nan.onnx is model.onnx but for the N row, where the end token has a score and nothing else does.
part_inf.onnx is model.onnx but for the N row, which says "ok" and then has +Inf as the end token's
score, so that a generation breaks after some of its text.

ranked.onnx is model.onnx with a score of its own added to every token, all below a quarter, so
that no two tokens tie. top_k keeps every token tied with the k-th, so a test of which top_k
holds needs scores that differ.

short_runs.onnx and runs_512.onnx are model.onnx but for the run that is fed more than 4 tokens,
or more than 512, which fails: a prompt the generator does not feed in pieces cannot be run.

../decoder_longrope holds model.onnx but for what it caches, which depends on the length of the run as a
LongRoPE graph's rotations do: in a run whose mask is longer than SWITCH_AT every entry is 0.5
more, which the digits count. Its config.json says so, as Phi-3's does.

external.onnx is model.onnx with its larger tensors in a file of their own, which the graph names
as .weights/external.bin. That file is kept here as external.bin, for a test to put in place.

    python gen_tiny_decoder.py      # needs the onnx package (and numpy)
"""

import json
import os
import shutil
import tempfile

import numpy as np
import onnx
from onnx import TensorProto, helper, numpy_helper

HERE = os.path.dirname(os.path.abspath(__file__))

SPECIALS = ["<|endoftext|>", "<|im_start|>", "<|im_end|>"]
UNKNOWN = 256 + len(SPECIALS)
VOCABULARY = UNKNOWN + 1
APART = 300
END = 258
HEADS = 2
SIZE = 4
LAYERS = 2
CONTEXT = 64
# of slow.onnx: the side of the matrices it multiplies, and how many times, for each step
SLOW_SIDE = 1024
SLOW_PRODUCTS = 48
WRONG = ord("!")

SUM = -2
NOT_A_NUMBER = -3


def script():
    """rows[row][position] = the likeliest next token; second[row][position] the one behind it."""
    end_row = [END] * CONTEXT

    def text(value):
        data = list(value.encode("utf-8"))
        return data + [END] * (CONTEXT - len(data))

    special = [ord("a"), 256, ord("b")] + [END] * (CONTEXT - 3)
    rows = [end_row, text("ello, world!"), text("e\u0301 \u4e16\U0001F600 ok"), [ord("a")] * CONTEXT,
            [ord("x")] * CONTEXT, [SUM] * CONTEXT, [ord("z")] * CONTEXT, [NOT_A_NUMBER] * CONTEXT,
            [UNKNOWN] * CONTEXT, special]
    second = [[-1] * CONTEXT for _ in rows]
    second[3] = [ord("b")] * CONTEXT
    second[4] = [ord("y")] * CONTEXT

    of_token = [0] * VOCABULARY
    for letter, row in [("H", 1), ("U", 2), ("P", 3), ("R", 4), ("S", 5), ("L", 6), ("N", 7), ("X", 8), ("K", 9)]:
        of_token[ord(letter)] = row
    of_token[257] = 5
    return np.array(rows, np.int64), np.array(second, np.int64), np.array(of_token, np.int64)


def constant(name, value, kind=np.int64):
    return numpy_helper.from_array(np.array(value, kind), name)


def graph(positions=True, branch=False, half=False, cache=True, open_shape=False, extra_input=None,
          drop_present=False, logits_name="logits", fixed_past=False, short_present=False, last_only=False,
          long_logits=False, batch=1, present_rank=4, slow=False, part_nan=False, part_inf=False, ranked=False,
          max_run=None, switch_at=None):
    rows, second, of_token = script()
    if part_inf:
        rows = rows.copy()
        rows[7, :2] = [ord("o"), ord("k")]
    element = TensorProto.FLOAT16 if half else TensorProto.FLOAT
    names = [f"{layer}.{part}" for layer in range(LAYERS) for part in ("key", "value")] if cache else []
    heads = "heads" if open_shape else HEADS
    size = "size" if open_shape else SIZE

    inputs = [helper.make_tensor_value_info("input_ids", TensorProto.INT64, [batch, "n"]),
              helper.make_tensor_value_info("attention_mask", TensorProto.INT64, [1, "total"])]
    if positions:
        inputs.append(helper.make_tensor_value_info("position_ids", TensorProto.INT64, [1, "n"]))
    if branch:
        inputs.append(helper.make_tensor_value_info("use_cache_branch", TensorProto.BOOL, [1]))
    for name in names:
        past = 8 if fixed_past else "past"
        inputs.append(helper.make_tensor_value_info(f"past_key_values.{name}", element, [1, heads, past, size]))
    if extra_input:
        inputs.append(helper.make_tensor_value_info(extra_input, TensorProto.INT64, [1]))

    nodes = []

    def node(op, args, output, **attributes):
        nodes.append(helper.make_node(op, args, [output], **attributes))
        return output

    values = [constant("zero", 0), constant("one", 1), constant("zero1", [0]), constant("one1", [1]),
              constant("two1", [2]), constant("axes13", [1, 3]), constant("axis0", [0]),
              constant("starts", [0, 0, 0, 0]), constant("firsts", [1, 1, 1, 1]), constant("alls", [1, 1, CONTEXT * 4, 1]),
              constant("expand", [1, HEADS, 1, SIZE]), constant("scalar", np.zeros(0, np.int64)),
              constant("last", CONTEXT - 1), constant("rows", rows), constant("second", second),
              constant("of_token", of_token), constant("vocabulary", VOCABULARY), constant("vocabulary1", [VOCABULARY]),
              constant("ten", 10, np.float32), constant("nine", 9, np.float32), constant("digits", 10),
              constant("digit0", ord("0")), constant("sum_mode", SUM), constant("nan_mode", NOT_A_NUMBER),
              constant("nan", float("nan"), np.float32), constant("wrong", WRONG), constant("none", -1),
              constant("axes02", [0, 2]), constant("two", 2), constant("one_float", 0.5, np.float32)]

    row_ids = "input_ids"
    if batch != 1:
        # the first row only, so that the runtime takes the graph
        row_ids = node("Slice", ["input_ids", "zero1", "one1", "zero1"], "first_row")
    node("Cast", [row_ids], "ids_float", to=element)
    node("Unsqueeze", ["ids_float", "axes13"], "new_entries")
    node("Expand", ["new_entries", "expand"], "new_cache")
    new_cache = "new_cache"
    if switch_at:
        values.extend([constant("switch_at", switch_at), constant("halved", 0.5, np.float32)])
        node("Shape", ["attention_mask"], "run_shape")
        node("Gather", ["run_shape", "one"], "run_length", axis=0)
        node("Greater", ["run_length", "switch_at"], "is_long")
        node("Cast", ["is_long"], "long_number", to=TensorProto.FLOAT)
        node("Mul", ["long_number", "halved"], "long_part")
        node("Cast", ["long_part"], "long_element", to=element)
        node("Add", ["new_cache", "long_element"], "switched_cache")
        new_cache = "switched_cache"
    if cache:
        kind = np.float16 if half else np.float32
        for index, name in enumerate(names):
            values.append(constant(f"offset.{index}", APART * index, kind))
            values.append(constant(f"offset_float.{index}", APART * index, np.float32))
            node("Add", [new_cache, f"offset.{index}"], f"new.{name}")
            node("Concat", [f"past_key_values.{name}", f"new.{name}"], f"all.{name}", axis=2)
        held = f"all.{names[0]}"
    else:
        held = "new_cache"

    node("Cast", [held], "held_float", to=TensorProto.FLOAT)
    node("Slice", ["held_float", "starts", "firsts"], "first_part")
    node("Reshape", ["first_part", "scalar"], "first_float")
    node("Cast", ["first_float"], "first", to=TensorProto.INT64)
    node("Gather", ["of_token", "first"], "row", axis=0)

    if positions:
        node("ReduceMax", ["position_ids"], "position", keepdims=0)
    else:
        node("ReduceSum", ["attention_mask"], "mask_length", keepdims=0)
        node("Sub", ["mask_length", "one"], "position")

    # what must agree with the position: the cache's length, the mask and the branch flag
    node("Shape", [held], "held_shape")
    node("Gather", ["held_shape", "two"], "held_length", axis=0)
    node("Add", ["position", "one"], "expected_length")
    node("Equal", ["held_length", "expected_length"], "length_right")
    node("Shape", [row_ids], "ids_shape")
    node("Gather", ["ids_shape", "one"], "fed", axis=0)
    node("Shape", ["attention_mask"], "mask_shape")
    node("Gather", ["mask_shape", "one"], "mask_tokens", axis=0)
    node("Equal", ["mask_tokens", "held_length"], "mask_long")
    node("ReduceMin", ["attention_mask"], "mask_least", keepdims=0)
    node("Equal", ["mask_least", "one"], "mask_ones")
    node("ReduceMax", ["attention_mask"], "mask_most", keepdims=0)
    node("Equal", ["mask_most", "one"], "mask_no_more")
    checks = ["length_right", "mask_long", "mask_ones", "mask_no_more"]
    if positions:
        # each new token's position follows the cache's
        node("Sub", ["held_length", "fed"], "past_tokens")
        node("Range", ["past_tokens", "held_length", "one"], "expected_positions")
        node("Equal", ["position_ids", "expected_positions"], "positions_each")
        node("Cast", ["positions_each"], "positions_int", to=TensorProto.INT64)
        node("ReduceMin", ["positions_int"], "positions_least", keepdims=0)
        node("Equal", ["positions_least", "one"], "positions_right")
        checks.append("positions_right")
    # each tensor of the cache is the first with its own offset
    for index, name in enumerate(names[1:], 1):
        node("Cast", [f"all.{name}"], f"float.{name}", to=TensorProto.FLOAT)
        node("Sub", [f"float.{name}", f"offset_float.{index}"], f"plain.{name}")
        node("Sub", [f"plain.{name}", "held_float"], f"differs.{name}")
        node("Abs", [f"differs.{name}"], f"distance.{name}")
        node("ReduceMax", [f"distance.{name}"], f"most.{name}", keepdims=0)
        node("Less", [f"most.{name}", "one_float"], f"same.{name}")
        checks.append(f"same.{name}")
    if branch:
        node("Shape", [f"past_key_values.{names[0]}"], "past_shape")
        node("Gather", ["past_shape", "two"], "past_length", axis=0)
        node("Greater", ["past_length", "zero"], "has_past")
        node("Equal", ["use_cache_branch", "has_past"], "branch_right")
        checks.append("branch_right")
    right = checks[0]
    for index, check in enumerate(checks[1:]):
        right = node("And", [right, check], f"right.{index}")

    node("Min", ["position", "last"], "index")
    node("Gather", ["rows", "row"], "row_values", axis=0)
    node("Gather", ["row_values", "index"], "scripted", axis=0)
    node("Gather", ["second", "row"], "second_values", axis=0)
    node("Gather", ["second_values", "index"], "behind", axis=0)

    node("Slice", ["held_float", "starts", "alls"], "column")
    node("ReduceSum", ["column"], "sum_float", keepdims=0)
    node("Cast", ["sum_float"], "sum", to=TensorProto.INT64)
    node("Mod", ["sum", "digits"], "digit")
    node("Add", ["digit", "digit0"], "digit_token")
    node("Equal", ["scripted", "sum_mode"], "is_sum")
    node("Where", ["is_sum", "digit_token", "scripted"], "chosen")
    node("Where", [right, "chosen", "wrong"], "token")
    node("Where", [right, "behind", "none"], "token_behind")

    node("Range", ["zero", "vocabulary", "one"], "all_ids")
    node("Equal", ["all_ids", "token"], "is_token")
    node("Cast", ["is_token"], "token_hot", to=TensorProto.FLOAT)
    node("Mul", ["token_hot", "ten"], "token_logits")
    node("Equal", ["all_ids", "token_behind"], "is_behind")
    node("Cast", ["is_behind"], "behind_hot", to=TensorProto.FLOAT)
    node("Mul", ["behind_hot", "nine"], "behind_logits")
    node("Add", ["token_logits", "behind_logits"], "scored")
    node("Equal", ["token", "nan_mode"], "is_nan")
    if part_nan:
        # the stop token keeps its score, so there is a number to take among the ones that are not
        node("Equal", ["all_ids", "end"], "is_end")
        node("Not", ["is_end"], "not_end")
        node("And", ["is_nan", "not_end"], "nan_here")
        values.append(constant("end", END))
        node("Where", ["nan_here", "nan", "scored"], "row_logits")
    elif part_inf:
        node("Equal", ["all_ids", "end"], "is_end")
        node("And", ["is_nan", "is_end"], "inf_here")
        values.append(constant("end", END))
        values.append(constant("inf", float("inf"), np.float32))
        node("Where", ["inf_here", "inf", "scored"], "row_logits")
    else:
        node("Where", ["is_nan", "nan", "scored"], "row_logits")

    last_row = "row_logits"
    if ranked:
        # a permutation of the ids, so that no two tokens have one score
        values.append(constant("ranks", [(i * 101 % VOCABULARY) / 1000 for i in range(VOCABULARY)], np.float32))
        last_row = node("Add", ["row_logits", "ranks"], "ranked_logits")

    if last_only:
        node("Unsqueeze", [last_row, "axes02"], "columns")
        node("Reshape", ["columns", "last_shape"], "logits_float")
        values.append(constant("last_shape", [1, 1, VOCABULARY]))
    else:
        # the last position says the token; every one before it says '!'
        node("Sub", ["fed", "one"], "last_fed")
        node("Range", ["zero", "fed", "one"], "fed_positions")
        node("Equal", ["fed_positions", "last_fed"], "is_last")
        node("Unsqueeze", ["is_last", "axes02"], "is_last3")
        node("Equal", ["all_ids", "wrong"], "is_wrong")
        node("Cast", ["is_wrong"], "wrong_hot", to=TensorProto.FLOAT)
        node("Mul", ["wrong_hot", "ten"], "wrong_logits")
        node("Where", ["is_last3", last_row, "wrong_logits"], "by_position")
        if long_logits:
            node("Add", ["fed", "one"], "one_more")
            node("Unsqueeze", ["one_more", "axis0"], "one_more1")
            node("Concat", ["one1", "one_more1", "vocabulary1"], "long_shape", axis=0)
            node("ReduceMax", ["by_position"], "flat", axes=[1], keepdims=1)
            node("Expand", ["flat", "long_shape"], "logits_float")
        else:
            node("Identity", ["by_position"], "logits_float")
    said = "logits_float"
    if max_run:
        # a run fed more tokens than this takes a number past the end of a list, and fails
        values.append(constant("allowed", [0.0] * max_run, np.float32))
        node("Sub", ["fed", "one"], "last_allowed")
        node("Gather", ["allowed", "last_allowed"], "refusal", axis=0)
        node("Add", [said, "refusal"], "bounded")
        said = "bounded"
    if slow:
        # work no step can skip, so that each takes long enough to measure: products of a matrix that
        # is made from the ids, all 1/side so that they stay the same size, added to the logits as 0
        values.extend([constant("square", [SLOW_SIDE, SLOW_SIDE]), constant("nothing", 0.0, np.float32),
                       constant("share", 1.0 / SLOW_SIDE, np.float32), constant("below", -1.0, np.float32)])
        node("Cast", [row_ids], "slow_ids", to=TensorProto.FLOAT)
        node("ReduceMax", ["slow_ids"], "slow_id", keepdims=0)
        node("Mul", ["slow_id", "nothing"], "slow_zero")
        node("Add", ["slow_zero", "share"], "slow_value")
        node("Expand", ["slow_value", "square"], "matrix")
        product = "matrix"
        for index in range(SLOW_PRODUCTS):
            product = node("MatMul", [product, "matrix"], f"product.{index}")
        node("ReduceMax", [product], "peak", keepdims=0)
        node("Less", ["peak", "below"], "never")
        node("Cast", ["never"], "never_float", to=TensorProto.FLOAT)
        said = node("Add", ["logits_float", "never_float"], "logits_slow")
    node("Cast", [said], logits_name, to=element)

    outputs = [helper.make_tensor_value_info(logits_name, element, [1, "n", VOCABULARY])]
    for index, name in enumerate(names):
        if drop_present and index == len(names) - 1:
            continue
        shape = [1, heads, "total", size]
        if short_present:
            node("Identity", ["new_cache"], f"present.{name}")
        elif present_rank == 3:
            values.append(constant(f"flat.{name}", [0, 0, -1]))
            node("Reshape", [f"all.{name}", f"flat.{name}"], f"present.{name}")
            shape = [1, heads, "flat"]
        else:
            node("Identity", [f"all.{name}"], f"present.{name}")
        outputs.append(helper.make_tensor_value_info(f"present.{name}", element, shape))

    used = {name for item in nodes for name in item.input}
    values = [value for value in values if value.name in used]
    model = helper.make_model(helper.make_graph(nodes, "tiny_decoder", inputs, outputs, values),
                              producer_name="gen_tiny_decoder", opset_imports=[helper.make_opsetid("", 14)])
    model.ir_version = 7
    onnx.checker.check_model(model)
    return model


def byte_characters():
    """GPT-2's printable character for each byte."""
    printable = list(range(0x21, 0x7F)) + list(range(0xA1, 0xAD)) + list(range(0xAE, 0x100))
    characters, extra = [], 0
    for byte in range(256):
        if byte in printable:
            characters.append(chr(byte))
        else:
            characters.append(chr(256 + extra))
            extra += 1
    return characters


def write(name, value):
    with open(os.path.join(HERE, name), "w", encoding="utf-8", newline="\n") as handle:
        handle.write(value)


def main():
    vocabulary = {character: byte for byte, character in enumerate(byte_characters())}
    added = []
    for index, content in enumerate(SPECIALS):
        vocabulary[content] = 256 + index
        added.append({"id": 256 + index, "content": content, "single_word": False, "lstrip": False, "rstrip": False,
                      "normalized": False, "special": True})
    byte_level = {"type": "ByteLevel", "add_prefix_space": False, "trim_offsets": False, "use_regex": False}
    tokenizer = {"version": "1.0", "truncation": None, "padding": None, "added_tokens": added, "normalizer": None,
                 "pre_tokenizer": byte_level, "post_processor": None, "decoder": byte_level,
                 "model": {"type": "BPE", "dropout": None, "unk_token": None, "continuing_subword_prefix": None,
                           "end_of_word_suffix": None, "fuse_unk": False, "byte_fallback": False, "vocab": vocabulary,
                           "merges": []}}
    write("tokenizer.json", json.dumps(tokenizer, ensure_ascii=True, separators=(",", ":")) + "\n")
    write("tokenizer_config.json", json.dumps({"eos_token": "<|im_end|>"}) + "\n")
    write("chat_template.jinja",
          "{% for message in messages %}<|im_start|>{{ message.role }}\n{{ message.content }}<|im_end|>\n"
          "{% endfor %}{% if add_generation_prompt %}<|im_start|>assistant\n{% endif %}")
    write("config.json", json.dumps({"max_position_embeddings": CONTEXT, "num_attention_heads": HEADS,
                                     "hidden_size": HEADS * SIZE}, indent=1) + "\n")
    write("generation_config.json", json.dumps({"do_sample": False, "eos_token_id": [END]}, indent=1) + "\n")

    variants = {
        "model": {},
        "no_positions": {"positions": False},
        "branch": {"branch": True},
        "half": {"half": True},
        "no_cache": {"cache": False},
        "open_shape": {"open_shape": True},
        "bad_input": {"extra_input": "num_logits_to_keep"},
        "bad_no_present": {"drop_present": True},
        "bad_no_logits": {"logits_name": "scores"},
        "bad_fixed_past": {"fixed_past": True},
        "bad_short_present": {"short_present": True},
        "last_only": {"last_only": True},
        "bad_long_logits": {"long_logits": True},
        "bad_batch": {"batch": 2},
        "bad_present_rank": {"present_rank": 3},
        "slow": {"slow": True},
        "part_nan": {"part_nan": True},
        "part_inf": {"part_inf": True},
        "ranked": {"ranked": True},
        "short_runs": {"max_run": 4},
        "runs_512": {"max_run": 512},
    }
    for name, settings in variants.items():
        onnx.save(graph(**settings), os.path.join(HERE, name + ".onnx"))
        print(name, os.path.getsize(os.path.join(HERE, name + ".onnx")), "bytes")

    longrope = os.path.join(HERE, "..", "decoder_longrope")
    os.makedirs(longrope, exist_ok=True)
    onnx.save(graph(switch_at=16), os.path.join(longrope, "model.onnx"))
    with open(os.path.join(longrope, "config.json"), "w", encoding="utf-8", newline="\n") as handle:
        handle.write(json.dumps({"max_position_embeddings": CONTEXT, "original_max_position_embeddings": 16,
                                 "rope_scaling": {"type": "su"}}, indent=1) + "\n")

    # written elsewhere, since onnx appends to a file of weights that is already there
    with tempfile.TemporaryDirectory() as folder:
        os.mkdir(os.path.join(folder, ".weights"))
        onnx.save_model(graph(), os.path.join(folder, "external.onnx"), save_as_external_data=True,
                        all_tensors_to_one_file=True, location=".weights/external.bin", size_threshold=1024)
        shutil.copyfile(os.path.join(folder, "external.onnx"), os.path.join(HERE, "external.onnx"))
        shutil.copyfile(os.path.join(folder, ".weights", "external.bin"), os.path.join(HERE, "external.bin"))


if __name__ == "__main__":
    main()
