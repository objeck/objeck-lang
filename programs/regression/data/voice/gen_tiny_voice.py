#!/usr/bin/env python3
"""Writes the tiny speech graphs that core/lib/onnx/eq/test/test_voice_generator.cpp runs.

A real speech model is 166 MB and the regression tree ships none. What the test needs is the
SIGNATURE of the two graphs -- a flow graph that is prompted with a voice and a text and then
run in blocks, and a decoder that turns its frames into samples -- with audio that can be
worked out by hand and that is wrong when the generator feeds a graph wrongly.

The flow graph makes BLOCK frames of LATENT values in a run:

    value 0    the KEY: the sum of the text's ids plus the first value of each voice frame.
               It is kept in the first frame of the graph's state, so it is the same in
               every frame only when the state is fed back and the text and the voice are
               fed once
    value 1    the frame's index, plus 1000 for each of these that is wrong: the mask (ones,
               as long as the cache and the new positions), the positions (they follow the
               cache), what each cache tensor holds (every position, once), and text or a
               voice fed again after the first run
    value 2    the frame's noise: n0 + 2 n1 + 4 n2

    eos_logits 10 from frame (KEY - 100) on, -10 before it

The state (present.audio_latents) holds those values. The output (audio_latents) holds half
of each plus 1, as a real model's output is not its state. The voice in voice.bin sums to
100 in the first value of its frames, and to something else if the file is not turned from
[size, frames] to [frames, size], so a text of the one id 5 ends at frame 5.

Three ids are special: 250 makes the end-of-speech value NaN, 251 makes the frames NaN, and
252 makes the end-of-speech value infinite.

The decoder gives SAMPLES samples for a frame (a, b, c):  a / 100,  b / 100,  c / 10,
(a + b + c) / 1000.

The broken variants each get one thing wrong; the test says which message each must give.

    python gen_tiny_voice.py      # needs the onnx package (and numpy)
"""

import os

import numpy as np
import onnx
from onnx import TensorProto, helper, numpy_helper

HERE = os.path.dirname(os.path.abspath(__file__))

BLOCK = 2
LATENT = 3
VOICE_SIZE = 4
VOICE_FRAMES = 4
HEADS = 2
SIZE = 2
LAYERS = 2
SAMPLES = 4
VOICE_SUM = 100
NAN_END = 250
NAN_FRAME = 251
INFINITE_END = 252


def constant(name, value, kind=np.int64):
    return numpy_helper.from_array(np.array(value, kind), name)


class Builder:
    def __init__(self):
        self.nodes = []
        self.values = []
        self.count = 0

    def node(self, op, args, output=None, **attributes):
        if output is None:
            self.count += 1
            output = f"t{self.count}"
        self.nodes.append(helper.make_node(op, args, [output], **attributes))
        return output

    def const(self, value, kind=np.int64):
        self.count += 1
        name = f"c{self.count}"
        self.values.append(constant(name, value, kind))
        return name

    def length(self, tensor, axis):
        return self.node("Gather", [self.node("Shape", [tensor]), self.const(axis)], axis=0)

    def to_float(self, tensor):
        return self.node("Cast", [tensor], to=TensorProto.FLOAT)

    def total(self, tensor):
        return self.node("ReduceSum", [tensor], keepdims=0)

    def wrong(self, left, right):
        """1.0 where the two scalars differ"""
        return self.to_float(self.node("Not", [self.node("Equal", [left, right])]))

    def save(self, name, inputs, outputs):
        graph = helper.make_graph(self.nodes, "tiny_voice", inputs, outputs, self.values)
        model = helper.make_model(graph, opset_imports=[helper.make_opsetid("", 17)], producer_name="gen_tiny_voice")
        model.ir_version = 8
        onnx.checker.check_model(model)
        onnx.save(model, os.path.join(HERE, name))


def flow(name, mask=True, positions=True, whole=True, extra_input=None, noise_type=TensorProto.FLOAT, drop_noise=False,
         open_block=False, drop_end=False, drop_present=False, batch=1, short_frames=False, long_cache=False,
         end_size=BLOCK, short_state=False, drop_state=False, open_voice=False, cache_type=TensorProto.FLOAT,
         frames_type=TensorProto.FLOAT, text_size="text", heads=HEADS, head_size=SIZE, layers=LAYERS,
         nan_state=False, nan_cache=False):
    b = Builder()
    caches = [f"{layer}.{part}" for layer in range(layers) for part in ("key", "value")]

    inputs = [helper.make_tensor_value_info("input_ids", TensorProto.INT64, [batch, text_size]),
              helper.make_tensor_value_info("audio_prompt_latents", TensorProto.FLOAT,
                                            [1, "voice", "size" if open_voice else VOICE_SIZE])]
    if mask:
        inputs.append(helper.make_tensor_value_info("attention_mask", TensorProto.INT64, [1, "total"]))
    if positions:
        inputs.append(helper.make_tensor_value_info("position_ids", TensorProto.INT64, [1, "new"]))
    if not drop_state:
        inputs.append(helper.make_tensor_value_info("past_key_values.audio_latents", TensorProto.FLOAT, [1, "frames", LATENT]))
    if not drop_noise:
        inputs.append(helper.make_tensor_value_info("noise", noise_type, [1, "block" if open_block else BLOCK, LATENT]))
    for cache in caches:
        inputs.append(helper.make_tensor_value_info(f"past_key_values.{cache}", cache_type, [1, heads, "past", head_size]))
    if extra_input:
        inputs.append(helper.make_tensor_value_info(extra_input, TensorProto.INT64, [1]))

    ids = "input_ids"
    if batch > 1:
        ids = b.node("Slice", ["input_ids", b.const([0]), b.const([1]), b.const([0])])
    state = "past_key_values.audio_latents"
    if drop_state:
        state = b.node("ConstantOfShape", [b.const([1, 0, LATENT])], value=helper.make_tensor("v", TensorProto.FLOAT, [1], [0.0]))
    first_cache = f"past_key_values.{caches[0]}"
    if cache_type != TensorProto.FLOAT:
        first_cache = b.to_float(first_cache)

    text = b.length(ids, 1)
    voice = b.length("audio_prompt_latents", 1)
    past = b.length(first_cache, 2)
    frames = b.length(state, 1)
    new = b.node("Add", [b.node("Add", [text, voice]), b.const(BLOCK)])
    total = b.node("Add", [past, new])
    past_float = b.to_float(past)

    # the cache: every position, once, and 100 more for each tensor after the first
    span = b.node("Range", [past, total, b.const(1)])
    entries = b.node("Expand", [b.node("Reshape", [b.to_float(span), b.const([1, 1, -1, 1])]), b.const([1, heads, 1, head_size])])
    held = b.node("Mul", [b.node("Mul", [past_float, b.node("Sub", [past_float, b.const(1, np.float32)])]),
                          b.const(heads * head_size / 2, np.float32)])
    wrongs = []
    present = {}
    for index, cache in enumerate(caches):
        fed = f"past_key_values.{cache}"
        fed_float = fed if cache_type == TensorProto.FLOAT else b.to_float(fed)
        offset = b.const(100 * index, np.float32)
        added = b.node("Add", [entries, offset])
        if cache_type != TensorProto.FLOAT:
            added = b.node("Cast", [added], to=cache_type)
        parts = [fed, added, added] if long_cache and index == 1 else [fed, added]
        if nan_cache and index == 1:
            # the new positions of one tensor are not numbers; nothing else of the run is wrong
            parts = [fed, b.node("Add", [added, b.const(float("nan"), np.float32)])]
        present[cache] = b.node("Concat", parts, f"present.{cache}", axis=2)
        expected = b.node("Add", [held, b.node("Mul", [past_float, b.const(100 * index * heads * head_size, np.float32)])])
        wrongs.append(b.wrong(b.total(fed_float), expected))
        wrongs.append(b.wrong(b.length(fed_float, 2), past))

    if mask:
        wrongs.append(b.wrong(b.length("attention_mask", 1), total))
        wrongs.append(b.wrong(b.total("attention_mask"), total))
        wrongs.append(b.wrong(b.node("ReduceMin", ["attention_mask"], keepdims=0), b.const(1)))
    if positions:
        wrongs.append(b.wrong(b.length("position_ids", 1), new))
        wrongs.append(b.wrong(b.total("position_ids"), b.total(span)))
        wrongs.append(b.wrong(b.node("ReduceMin", ["position_ids"], keepdims=0), past))
    # the text and the voice are fed in the first run alone
    again = b.node("And", [b.node("Greater", [frames, b.const(0)]),
                           b.node("Greater", [b.node("Add", [text, voice]), b.const(0)])])
    wrongs.append(b.to_float(again))
    penalty = b.node("Mul", [b.node("Sum", wrongs), b.const(1000, np.float32)])

    # the key: from the prompt in the first run, from the state after it
    voice_first = b.node("Slice", ["audio_prompt_latents", b.const([0]), b.const([1]), b.const([2])])
    prompt = b.node("Add", [b.total(b.to_float(ids)), b.total(voice_first)])
    kept = b.total(b.node("Slice", [state, b.const([0, 0, 0]), b.const([1, 1, 1])]))
    key = b.node("Add", [prompt, kept])

    indices = b.node("Add", [b.to_float(frames), b.const(list(range(BLOCK)), np.float32)])
    if drop_noise:
        mixed = b.node("ConstantOfShape", [b.const([1, BLOCK, 1])], value=helper.make_tensor("v", TensorProto.FLOAT, [1], [0.0]))
    else:
        noise = "noise" if noise_type == TensorProto.FLOAT else b.to_float("noise")
        if open_block:
            noise = b.node("Slice", [noise, b.const([0]), b.const([BLOCK]), b.const([1])])
        mixed = b.node("MatMul", [noise, b.const([[1], [2], [4]], np.float32)])
    made = b.node("Concat", [b.node("Expand", [b.node("Reshape", [key, b.const([1, 1, 1])]), b.const([1, BLOCK, 1])]),
                             b.node("Reshape", [b.node("Add", [indices, penalty]), b.const([1, BLOCK, 1])]),
                             mixed], axis=2)
    nan = b.const(float("nan"), np.float32)
    made = b.node("Where", [b.node("Equal", [key, b.const(VOICE_SUM + NAN_FRAME, np.float32)]), nan, made])

    state_parts = [state, made] if not short_state else [made]
    if nan_state:
        # The third value of every frame the state holds is not a number. The frames that
        # are shown are right, and the next run reads the first value of the state alone.
        all_state = b.node("Concat", state_parts, axis=1)
        b.node("Add", [all_state, b.const([0, 0, float("nan")], np.float32)], "present.audio_latents")
    else:
        all_state = b.node("Concat", state_parts, "present.audio_latents", axis=1)
    shown = all_state if whole else made
    if short_frames:
        shown = b.node("Slice", [made, b.const([0]), b.const([1]), b.const([1])])
    shown = b.node("Add", [b.node("Mul", [shown, b.const(0.5, np.float32)]), b.const(1, np.float32)])
    if frames_type != TensorProto.FLOAT:
        shown = b.node("Cast", [shown], to=frames_type)
    b.node("Identity", [shown], "audio_latents")

    end = b.node("Where", [b.node("GreaterOrEqual", [indices, b.node("Sub", [key, b.const(VOICE_SUM, np.float32)])]),
                           b.const(10, np.float32), b.const(-10, np.float32)])
    end = b.node("Where", [b.node("Equal", [key, b.const(VOICE_SUM + NAN_END, np.float32)]), nan, end])
    end = b.node("Where", [b.node("Equal", [key, b.const(VOICE_SUM + INFINITE_END, np.float32)]),
                           b.const(float("inf"), np.float32), end])
    if end_size != BLOCK:
        end = b.node("Concat", [end] + [b.const([-10.0], np.float32)] * (end_size - BLOCK), axis=0)
    # the size as a value the runtime cannot work out before the run, so that what is
    # declared is not what comes back
    size = b.node("Add", [b.node("Mul", [text, b.const(0)]), b.const(end_size)])
    b.node("Reshape", [end, b.node("Concat", [b.const([1]), b.node("Reshape", [size, b.const([1])])], axis=0)], "eos_logits")

    outputs = [helper.make_tensor_value_info("audio_latents", frames_type, [1, "frames_out", LATENT]),
               helper.make_tensor_value_info("present.audio_latents", TensorProto.FLOAT, [1, "frames_all", LATENT])]
    if not drop_end:
        outputs.append(helper.make_tensor_value_info("eos_logits", TensorProto.FLOAT, [1, BLOCK if end_size == BLOCK else "ends"]))
    for cache in caches:
        if drop_present and cache == caches[-1]:
            continue
        outputs.append(helper.make_tensor_value_info(f"present.{cache}", cache_type, [1, heads, "total_out", head_size]))
    b.save(name, inputs, outputs)


def decoder(name, count=True, lengths=True, extra_input=None, latent=LATENT, lying=False, short=False, nan=False,
            drop_audio=False, whole_numbers=False, channels=1, flat=False, negative=False, padded=False):
    b = Builder()
    inputs = [helper.make_tensor_value_info("audio_latents", TensorProto.FLOAT, [1, "frames", latent])]
    if count:
        inputs.append(helper.make_tensor_value_info("num_frames", TensorProto.INT64, [1]))
    if extra_input:
        inputs.append(helper.make_tensor_value_info(extra_input, TensorProto.INT64, [1]))

    weights = np.zeros((latent, SAMPLES), np.float32)
    weights[0] = [0.01, 0, 0, 0.001]
    weights[1] = [0, 0.01, 0, 0.001]
    weights[2] = [0, 0, 0.1, 0.001]
    samples = b.node("Reshape", [b.node("MatMul", ["audio_latents", b.const(weights, np.float32)]), b.const([1, 1, -1])])
    if count:
        wanted = b.node("Mul", ["num_frames", b.const(SAMPLES)])
    else:
        wanted = b.node("Mul", [b.node("Reshape", [b.length("audio_latents", 1), b.const([1])]), b.const(SAMPLES)])
    if short:
        wanted = b.node("Sub", [wanted, b.const([1])])
    samples = b.node("Slice", [samples, b.const([0]), wanted, b.const([2])])
    if padded:
        # a frame's worth of something loud after the speech, which the length leaves out
        samples = b.node("Concat", [samples, b.const([[[0.9] * SAMPLES]], np.float32)], axis=2)
    if nan:
        samples = b.node("Add", [samples, b.const(float("nan"), np.float32)])
    if channels != 1:
        samples = b.node("Concat", [samples] * channels, axis=1)
    if flat:
        samples = b.node("Reshape", [samples, b.const([1, -1])])
    kind = TensorProto.FLOAT
    if whole_numbers:
        kind = TensorProto.INT64
        samples = b.node("Cast", [samples], to=kind)
    b.node("Identity", [samples], "audio_values")
    said = wanted
    if lying:
        said = b.node("Mul", [wanted, b.const([100])])
    if negative:
        said = b.node("Neg", [wanted])
    b.node("Identity", [said], "audio_lengths")

    outputs = []
    if not drop_audio:
        shape = [1, "samples"] if flat else [1, channels, "samples"]
        outputs.append(helper.make_tensor_value_info("audio_values", kind, shape))
    if lengths:
        outputs.append(helper.make_tensor_value_info("audio_lengths", TensorProto.INT64, [1]))
    b.save(name, inputs, outputs)


def voice():
    """[size, frames]: the first row sums to VOICE_SUM, the first column does not."""
    rows = np.array([[10, 20, 30, 40], [1, 1, 1, 1], [2, 2, 2, 2], [3, 3, 3, 3]], "<f4")
    assert rows.shape == (VOICE_SIZE, VOICE_FRAMES) and rows[0].sum() == VOICE_SUM and rows[:, 0].sum() != VOICE_SUM
    rows.tofile(os.path.join(HERE, "voice.bin"))


def main():
    voice()

    flow("flow.onnx")
    flow("flow_plain.onnx", mask=False, positions=False, whole=False)   # the block alone, no mask, no positions
    flow("flow_bad_input.onnx", extra_input="speaker_id")
    flow("flow_bad_fp16.onnx", noise_type=TensorProto.FLOAT16)
    flow("flow_bad_fp16_cache.onnx", cache_type=TensorProto.FLOAT16)
    flow("flow_bad_no_noise.onnx", drop_noise=True)
    flow("flow_bad_open_block.onnx", open_block=True)
    flow("flow_bad_open_voice.onnx", open_voice=True)
    flow("flow_bad_no_end.onnx", drop_end=True)
    flow("flow_bad_no_present.onnx", drop_present=True)
    flow("flow_bad_no_state.onnx", drop_state=True)
    flow("flow_bad_batch.onnx", batch=2)
    flow("flow_bad_frames_type.onnx", frames_type=TensorProto.DOUBLE)
    # a size of 0 is a fixed size, and nothing can be fed to it
    flow("flow_bad_zero_text.onnx", text_size=0)
    flow("flow_bad_zero_batch.onnx", batch=0)
    # caches no speech model needs: one tensor too wide, and many that are each allowed
    flow("flow_bad_wide_cache.onnx", head_size=2048)
    flow("flow_bad_many_heads.onnx", heads=128)
    flow("flow_bad_big_cache.onnx", heads=64, head_size=1024, layers=8)
    # two tensors of 4 heads of 1024 values: within the budget once, and over it when the
    # cache that is fed and the cache that comes back are both counted
    flow("flow_bad_two_caches.onnx", heads=4, head_size=1024, layers=1)
    # these declare what is expected and give something else when run
    flow("flow_bad_short_frames.onnx", short_frames=True)
    flow("flow_bad_long_cache.onnx", long_cache=True)
    flow("flow_bad_short_state.onnx", short_state=True)
    flow("flow_bad_end_size.onnx", end_size=BLOCK + 1)
    # these give frames and an end that are right, and a state that is not a number
    flow("flow_bad_nan_state.onnx", nan_state=True)
    flow("flow_bad_nan_cache.onnx", nan_cache=True)

    decoder("decoder.onnx")
    decoder("decoder_plain.onnx", count=False, lengths=False, flat=True)   # no frame count, no lengths, [1, samples]
    decoder("decoder_padded.onnx", padded=True)   # a tensor longer than the length it reports
    decoder("decoder_bad_input.onnx", extra_input="speaker_id")
    decoder("decoder_bad_latent.onnx", latent=LATENT + 2)
    decoder("decoder_bad_no_audio.onnx", drop_audio=True)
    decoder("decoder_bad_type.onnx", whole_numbers=True)
    decoder("decoder_bad_lying.onnx", lying=True)
    decoder("decoder_bad_negative.onnx", negative=True)
    decoder("decoder_bad_short.onnx", short=True)
    decoder("decoder_bad_nan.onnx", nan=True)
    decoder("decoder_bad_channels.onnx", channels=2)


if __name__ == "__main__":
    main()
