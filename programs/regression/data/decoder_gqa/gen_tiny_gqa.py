#!/usr/bin/env python3
"""Writes the tiny GroupQueryAttention decoder folder that local_models_text_generator.obs
runs for the KV buffer written in place (genai_config.json's past_present_share_buffer).

The other tiny decoder (../decoder) joins its past and its new entries with Concat, which
cannot be run in place. This one is shaped as onnxruntime-genai's model builder shapes a
decoder: two layers of com.microsoft GroupQueryAttention, the past length taken from the sum
of the attention mask, and that builder's dimension names. Its weights are random numbers
from a fixed seed, so its text means nothing, but every token depends on every token before
it through the attention: a cache with a lost, moved or stale entry writes other text. The
test compares the buffer written in place with the cache that grows, on the same machine.

Only the printable ASCII characters can be written, never the end token, so a reply always
runs to its limit.

    model.onnx      open dimensions
    fixed.onnx      one token a run, a KV buffer and a mask of FIXED tokens: what a session
                    on DirectML is given through free dimension overrides
    bad_mask.onnx   fixed.onnx with a mask one longer than its KV buffer
    open_mask.onnx  fixed.onnx with a mask whose length is open, under a name that is not
                    onnxruntime-genai's (mask_length): what DirectML has to refuse
    open_positions.onnx  fixed.onnx with position_ids whose length is open (pos_seq)
    mask_probe.onnx fixed.onnx with logits that also depend on the attention mask's length
                    and on how many ones it has: a mask of another shape or count writes
                    other tokens
    part_nan.onnx, part_inf.onnx  model.onnx but for the end token's score, which is NaN or
                    +Inf: the generator has to fail, not end the reply
    short_runs.onnx  model.onnx but for the run that is fed more than 3 tokens, which fails: for
                    local_models_prompt_chunks.obs, a prompt fed in pieces
    two_lengths.onnx  no decoder: two inputs whose dimensions, Length and length, differ
                    only in case, for the free_dimension settings
    expected_ids.txt  the tokens of all of these but two_lengths.onnx, from a loop written here over ONNX Runtime
                    on the CPU with a cache that grows and no buffer written in place. The
                    probe's are model.onnx's logits with the probe's two rows added here.

    python gen_tiny_gqa.py      # needs the onnx package (and numpy); onnxruntime to check
"""

import json
import os
import shutil

import numpy as np
import onnx
from onnx import TensorProto, helper, numpy_helper

HERE = os.path.dirname(os.path.abspath(__file__))
DECODER = os.path.join(HERE, "..", "decoder")

VOCABULARY = 260
END = 258
HEADS = 2
SIZE = 8
HIDDEN = HEADS * SIZE
LAYERS = 2
CONTEXT = 64
FIXED = 24
PROBE = 32


def weights():
    random = np.random.RandomState(20261228)
    values = {"embedding": random.randn(VOCABULARY, HIDDEN), "positions": random.randn(CONTEXT, HIDDEN) * 0.7,
              "unembedding": random.randn(HIDDEN, VOCABULARY)}
    for layer in range(LAYERS):
        for part in ("q", "k", "v", "o"):
            values[f"{part}.{layer}"] = random.randn(HIDDEN, HIDDEN) * (0.5 if part in ("q", "k") else 1.0)
    # printable ASCII only: every other id is far below
    bias = np.full(VOCABULARY, -1000.0)
    bias[32:127] = 0.0
    values["bias"] = bias
    # mask_probe.onnx: a row for the mask's length and one for its count of ones
    values["probe_length"] = random.randn(PROBE, VOCABULARY) * 4.0
    values["probe_count"] = random.randn(PROBE, VOCABULARY) * 4.0
    return {name: value.astype(np.float32) for name, value in values.items()}


def graph(fixed=0, mask_extra=0, open_mask=False, open_positions=False, probe=False, spoil=None,
          max_run=0):
    batch = 1 if fixed else "batch_size"
    fed = 1 if fixed else "sequence_length"
    past = fixed if fixed else "past_sequence_length"
    total = fixed + mask_extra if fixed else "total_sequence_length"

    inputs = [helper.make_tensor_value_info("input_ids", TensorProto.INT64, [batch, fed]),
              helper.make_tensor_value_info("attention_mask", TensorProto.INT64,
                                            [batch, "mask_length" if open_mask else total]),
              helper.make_tensor_value_info("position_ids", TensorProto.INT64,
                                            [batch, "pos_seq" if open_positions else fed])]
    outputs = [helper.make_tensor_value_info("logits", TensorProto.FLOAT, [batch, fed, VOCABULARY])]
    held = weights()
    if spoil is not None:
        held["bias"][END] = spoil
    values = [numpy_helper.from_array(value, name) for name, value in held.items()
              if probe or not name.startswith("probe_")]
    values += [numpy_helper.from_array(np.array([1], np.int64), "axis1"),
               numpy_helper.from_array(np.array(1, np.int64), "one")]
    nodes = []

    def node(op, args, output, domain="", **attributes):
        nodes.append(helper.make_node(op, args, output if isinstance(output, list) else [output], domain=domain,
                                      **attributes))
        return output

    # the past length, as onnxruntime-genai's graphs take it: from the mask
    node("ReduceSum", ["attention_mask", "axis1"], "mask_sum", keepdims=1)
    node("Sub", ["mask_sum", "one"], "seqlens_k_int64")
    node("Cast", ["seqlens_k_int64"], "seqlens_k", to=TensorProto.INT32)
    node("Shape", ["attention_mask"], "mask_shape")
    node("Gather", ["mask_shape", "one"], "total_int64", axis=0)
    node("Cast", ["total_int64"], "total_seq_len", to=TensorProto.INT32)

    node("Gather", ["embedding", "input_ids"], "token_part", axis=0)
    node("Gather", ["positions", "position_ids"], "position_part", axis=0)
    hidden = node("Add", ["token_part", "position_part"], "hidden.0")
    for layer in range(LAYERS):
        for part in ("q", "k", "v"):
            node("MatMul", [hidden, f"{part}.{layer}"], f"{part}_out.{layer}")
        for part in ("key", "value"):
            inputs.append(helper.make_tensor_value_info(f"past_key_values.{layer}.{part}", TensorProto.FLOAT,
                                                        [batch, HEADS, past, SIZE]))
            outputs.append(helper.make_tensor_value_info(f"present.{layer}.{part}", TensorProto.FLOAT,
                                                         [batch, HEADS, total, SIZE]))
        node("GroupQueryAttention",
             [f"q_out.{layer}", f"k_out.{layer}", f"v_out.{layer}", f"past_key_values.{layer}.key",
              f"past_key_values.{layer}.value", "seqlens_k", "total_seq_len"],
             [f"attention.{layer}", f"present.{layer}.key", f"present.{layer}.value"], domain="com.microsoft",
             num_heads=HEADS, kv_num_heads=HEADS)
        node("MatMul", [f"attention.{layer}", f"o.{layer}"], f"o_out.{layer}")
        node("Tanh", [f"o_out.{layer}"], f"squashed.{layer}")
        hidden = node("Add", [hidden, f"squashed.{layer}"], f"hidden.{layer + 1}")
    node("MatMul", [hidden, "unembedding"], "scores")
    if probe:
        node("Add", ["scores", "bias"], "plain_logits")
        node("Gather", ["probe_length", "total_int64"], "length_row", axis=0)   # [vocabulary]
        node("Gather", ["probe_count", "mask_sum"], "count_row", axis=0)        # [1, 1, vocabulary]
        node("Add", ["plain_logits", "length_row"], "with_length")
        node("Add", ["with_length", "count_row"], "logits")
    elif max_run:
        # a run fed more tokens than this takes a number past the end of a list, and fails
        values.append(numpy_helper.from_array(np.zeros(max_run, np.float32), "allowed"))
        node("Shape", ["input_ids"], "fed_shape")
        node("Gather", ["fed_shape", "one"], "fed", axis=0)
        node("Sub", ["fed", "one"], "last_allowed")
        node("Gather", ["allowed", "last_allowed"], "refusal", axis=0)
        node("Add", ["scores", "bias"], "unbounded")
        node("Add", ["unbounded", "refusal"], "logits")
    else:
        node("Add", ["scores", "bias"], "logits")

    model = helper.make_model(helper.make_graph(nodes, "tiny_gqa", inputs, outputs, values),
                              producer_name="gen_tiny_gqa",
                              opset_imports=[helper.make_opsetid("", 14), helper.make_opsetid("com.microsoft", 1)])
    model.ir_version = 7
    return model


def two_lengths():
    """Two inputs passed through, each of one dimension, named Length and length."""
    names = (("first", "Length"), ("second", "length"))
    nodes = [helper.make_node("Identity", [name], [name + "_out"]) for name, _ in names]
    inputs = [helper.make_tensor_value_info(name, TensorProto.FLOAT, [length]) for name, length in names]
    outputs = [helper.make_tensor_value_info(name + "_out", TensorProto.FLOAT, [length]) for name, length in names]
    model = helper.make_model(helper.make_graph(nodes, "two_lengths", inputs, outputs),
                              producer_name="gen_tiny_gqa", opset_imports=[helper.make_opsetid("", 14)])
    model.ir_version = 7
    return model


def write(name, value):
    with open(os.path.join(HERE, name), "w", encoding="utf-8", newline="\n") as handle:
        handle.write(value)


def check():
    """The buffer written in place gives the tokens of the cache that grows, and a spoilt cache others."""
    import onnxruntime

    def tokens_of(name, prompt, count, rows=0, one=False, spoil=0, probe=0):
        session = onnxruntime.InferenceSession(os.path.join(HERE, name), providers=["CPUExecutionProvider"])
        names = [f"past_key_values.{layer}.{part}" for layer in range(LAYERS) for part in ("key", "value")]
        held = {name: np.zeros((1, HEADS, rows, SIZE), np.float32) for name in names}
        tokens, cached, written = list(prompt), 0, []
        while len(written) < count:
            end = cached + 1 if one else len(tokens)
            mask = np.zeros((1, rows), np.int64) if one else np.ones((1, end), np.int64)
            mask[0, :end] = 1
            feed = {"input_ids": np.array([tokens[cached:end]], np.int64), "attention_mask": mask,
                    "position_ids": np.arange(cached, end, dtype=np.int64)[None, :]}
            feed.update(held)
            if rows:
                binding = session.io_binding()
                for key, value in feed.items():
                    binding.bind_cpu_input(key, value)
                binding.bind_output("logits", "cpu")
                for key in names:
                    binding.bind_output(key.replace("past_key_values.", "present."), "cpu", 0, np.float32,
                                        list(held[key].shape), held[key].ctypes.data)
                session.run_with_iobinding(binding)
                logits = binding.get_outputs()[0].numpy()
            else:
                results = session.run(None, feed)
                logits = results[0]
                held = {key: value.copy() for key, value in zip(names, results[1:])}
                if spoil and len(written) == 3:
                    held[names[spoil - 1]][0, 0, 1, :] = 0.0
            cached = end
            if cached == len(tokens):
                last = logits[0, -1]
                if probe:
                    # what mask_probe.onnx adds for a mask of 'probe' tokens with 'end' ones
                    last = last + values["probe_length"][probe] + values["probe_count"][end]
                written.append(int(np.argmax(last)))
                tokens.append(written[-1])
        return written

    values = weights()
    prompt = [ord("S"), ord("e"), ord("e")]
    grown = tokens_of("model.onnx", prompt, CONTEXT - len(prompt))
    assert tokens_of("model.onnx", prompt, CONTEXT - len(prompt), rows=CONTEXT) == grown, "in place differs"
    assert tokens_of("fixed.onnx", prompt, FIXED - len(prompt) + 1, rows=FIXED, one=True) == grown[:FIXED - len(prompt) + 1], \
        "fixed differs"
    for tensor in range(1, 2 * LAYERS + 1):
        assert tokens_of("model.onnx", prompt, CONTEXT - len(prompt), spoil=tensor) != grown, \
            f"one entry lost from cache tensor {tensor} shows nothing"
    assert len(set(grown)) >= 12 and all(32 <= token < 127 for token in grown), "the text is too plain"

    # The expected tokens, all from the cache that grows. The probe's come from model.onnx and
    # the two rows added here, so nothing of them was made with a mask of fixed length.
    room = FIXED - len(prompt) + 1
    probed = tokens_of("model.onnx", prompt, room, probe=FIXED)
    assert probed != grown[:room], "the probe changes nothing"
    assert tokens_of("mask_probe.onnx", prompt, room, rows=FIXED, one=True) == probed, "the probe graph differs"
    second = [ord("T"), ord("w"), ord("o"), ord(" ")]
    second_grown = tokens_of("model.onnx", second, CONTEXT - len(second))
    assert second_grown[:8] != grown[:8], "the two prompts write the same"
    # the token after a context that is full: what a buffer of CONTEXT tokens gives last
    last = tokens_of("model.onnx", prompt, CONTEXT - len(prompt) + 1)
    assert last[:-1] == grown
    lines = {"see": prompt, "see_grown": grown, "see_last": last[-1:], "see_probe": probed, "two": second, "two_grown": second_grown,
             "two_probe": tokens_of("model.onnx", second, FIXED - len(second) + 1, probe=FIXED)}
    write("expected_ids.txt", "".join(f"{name} {' '.join(str(token) for token in ids)}\n"
                                      for name, ids in lines.items()))
    print("checked:", "".join(chr(token) for token in grown))


def main():
    for name in ("tokenizer.json", "tokenizer_config.json", "chat_template.jinja"):
        shutil.copyfile(os.path.join(DECODER, name), os.path.join(HERE, name))
    write("config.json", json.dumps({"max_position_embeddings": CONTEXT, "num_attention_heads": HEADS,
                                     "hidden_size": HIDDEN}, indent=1) + "\n")
    write("genai_config.json", json.dumps({
        "model": {"context_length": CONTEXT, "eos_token_id": END, "decoder": {"filename": "model.onnx"}},
        "search": {"do_sample": False, "past_present_share_buffer": True}}, indent=1) + "\n")

    variants = {"model": {}, "fixed": {"fixed": FIXED}, "bad_mask": {"fixed": FIXED, "mask_extra": 1},
                "open_mask": {"fixed": FIXED, "open_mask": True},
                "open_positions": {"fixed": FIXED, "open_positions": True},
                "mask_probe": {"fixed": FIXED, "probe": True},
                "part_nan": {"spoil": float("nan")}, "part_inf": {"spoil": float("inf")},
                "short_runs": {"max_run": 3}}
    for name, settings in variants.items():
        onnx.save(graph(**settings), os.path.join(HERE, name + ".onnx"))
        print(name, os.path.getsize(os.path.join(HERE, name + ".onnx")), "bytes")
    onnx.save(two_lengths(), os.path.join(HERE, "two_lengths.onnx"))
    check()


if __name__ == "__main__":
    main()
