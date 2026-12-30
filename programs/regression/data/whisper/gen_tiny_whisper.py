#!/usr/bin/env python3
"""Writes the tiny Whisper folder that the speech recognition tests run.

A real Whisper model is 40 MB at its smallest and the regression tree ships none. What a
test needs is the SIGNATURE of the Optimum (onnx-community) export -- an encoder, and a merged
decoder with a cache for its own tokens and one for the encoder's values -- with a next token
that can be worked out by hand, that depends on the audio, and that is wrong when the graphs
are fed wrongly.

THE AUDIO CODE. Half a second of audio is one byte of text: a slot. Ten tones stand for ten
bits, one in each tenth of the 80 mel bins (audio_code.json has their frequencies):

    tones 0..7   the byte's bits, lowest first; a slot with none of them is silence
    tone 8       the speech is French (any slot of the window)
    tone 9       not used

THE ENCODER takes input_features [1, 80, 3000] and gives last_hidden_state [1, 1500, 10]:
for each of its 1500 frames (two feature frames) and each tenth of the mel bins, the largest
feature. A tone is heard where that is above THRESHOLD, which lies between a tone's own
feature (about 1.0 at amplitude 0.1) and what leaks into the next tenth.

THE DECODER reads the middle frame of each slot. Its vocabulary is the tokenizer's: a byte is
its own id, then <|endoftext|> 256, <|startoftranscript|> 257, <|en|> 258, <|fr|> 259,
<|translate|> 260, <|transcribe|> 261, <|startoflm|> 262, <|startofprev|> 263, <|nospeech|> 264,
<|notimestamps|> 265 and the timestamps <|0.00|> 266 to <|30.00|> 1766. What it says next:

    after <|startoftranscript|>    <|fr|> or <|en|>; and <|nospeech|>, ahead of both (12
                                   against 10), when the window has no speech
    with <|notimestamps|>          the bytes of the slots that have speech, in order, then
                                   <|endoftext|>
    without                        for each run of slots with speech: the time it starts, its
                                   bytes, the time it ends; then <|endoftext|>. A run that
                                   reaches the window's end without having begun it is left
                                   open -- its bytes, no end time -- as a real model leaves a
                                   sentence that the window cut
    with <|translate|>             the same, with a..z as A..Z

Every score is -id / 1000, so that when the likeliest token is suppressed the choice does
not depend on how a tie is broken; the token said has 10 more. Two bytes have a second
choice at 9 more, for the suppressed tokens of generation_config.json: '#' (suppressed
always) falls to '*', and ' ' (suppressed as the first token) to '_'.

Each tensor of the caches holds what it was given plus 300 for each tensor before it, so
that one fed back in the wrong place shows: a decoder tensor each token's id, an encoder
tensor the encoder's values. The decoder says '!' when any of these is wrong: what a cache
tensor holds, use_cache_branch (true exactly when there is a past), or a sequence with no
<|startoftranscript|>. Only the last position's scores say the next token, and the start
token's position always says the language; the others say '!'.

THE CACHED BRANCH is Optimum's: with use_cache_branch true the decoder reads the audio from
past_key_values.*.encoder.* and NOT from encoder_hidden_states, and its present.*.encoder.*
are empty tensors of shape [0, heads, 1, size] (optimum.onnx.graph_transformations
._unify_onnx_outputs: the first dynamic axis 0, the others 1). A generator must keep the
encoder tensors of the first pass and feed those.

hi.flac and hi.mp3 are hi.wav as another encoder writes it, made once with ffmpeg:

    ffmpeg -i hi.wav -map_metadata -1 -fflags +bitexact -flags:a +bitexact -c:a flac hi.flac
    ffmpeg -i hi.wav -map_metadata -1 -fflags +bitexact -flags:a +bitexact -c:a libmp3lame -b:a 64k hi.mp3

    python gen_tiny_whisper.py           # needs the onnx package (and numpy)
    python gen_tiny_whisper.py --check   # and runs them: needs onnxruntime, torch, transformers

--check decodes each scene of SCENES greedily with ONNX Runtime, the features of
transformers' WhisperFeatureExtractor and transformers' own logits processors, and writes
what it hears to expected.json.
"""

import json
import os
import struct
import sys

import numpy as np
import onnx
from onnx import TensorProto, helper, numpy_helper

HERE = os.path.dirname(os.path.abspath(__file__))

MELS = 80
FEATURE_FRAMES = 3000
FRAMES = 1500               # the encoder's: two feature frames each
HEADS = 2
SIZE = 5
HIDDEN = HEADS * SIZE       # ten tones
LAYERS = 2
BAND = MELS // HIDDEN       # mel bins a tone
SLOT_FRAMES = 25            # half a second
SLOTS = FRAMES // SLOT_FRAMES
THRESHOLD = 0.4
AMPLITUDE = 0.1
APART = 300

END = 256
START = 257
ENGLISH = 258
FRENCH = 259
TRANSLATE = 260
TRANSCRIBE = 261
START_LM = 262
START_PREVIOUS = 263
NO_SPEECH = 264
NO_TIMESTAMPS = 265
TIMESTAMP_BEGIN = 266
VOCABULARY = TIMESTAMP_BEGIN + FRAMES + 1
SPECIALS = ["<|endoftext|>", "<|startoftranscript|>", "<|en|>", "<|fr|>", "<|translate|>", "<|transcribe|>",
            "<|startoflm|>", "<|startofprev|>", "<|nospeech|>", "<|notimestamps|>"]
WRONG = ord("!")
SUPPRESSED = [ord("#"), START, TRANSLATE, TRANSCRIBE, START_LM, START_PREVIOUS, NO_SPEECH]
BEGIN_SUPPRESSED = [ord(" "), END]
MAX_INITIAL_TIMESTAMP = 50  # one second

TENSORS = [f"{layer}.{side}.{part}" for layer in range(LAYERS) for side in ("decoder", "encoder")
           for part in ("key", "value")]
DECODER_TENSORS = [name for name in TENSORS if ".decoder." in name]
ENCODER_TENSORS = [name for name in TENSORS if ".encoder." in name]


# ---- the audio code ----

def tone_frequencies():
    """the middle of each tenth of the mel bins, in Hz: between its fourth and fifth filters"""
    def to_hertz(mel):
        return 1000.0 * np.exp(np.log(6.4) / 27.0 * (mel - 15.0)) if mel >= 15.0 else 200.0 * mel / 3.0
    mel_most = 15.0 + np.log(8000.0 / 1000.0) * 27.0 / np.log(6.4)
    centres = [to_hertz(index * mel_most / (MELS + 1)) for index in range(1, MELS + 1)]
    return [int(round((centres[BAND * tone + 3] + centres[BAND * tone + 4]) / 2)) for tone in range(HIDDEN)]


def synthesize(slots, french=False, rate=16000):
    """the audio of a list of bytes (0: silence), half a second each, as floats"""
    frequencies = tone_frequencies()
    length = rate // 2
    fade = rate // 100
    envelope = np.ones(length)
    envelope[:fade] = 0.5 - 0.5 * np.cos(np.pi * np.arange(fade) / fade)
    envelope[-fade:] = envelope[:fade][::-1]
    samples = np.zeros(length * len(slots))
    for slot, byte in enumerate(slots):
        if byte == 0:
            continue
        time = (slot * length + np.arange(length)) / rate
        tones = [tone for tone in range(8) if byte >> tone & 1] + ([8] if french else [])
        for tone in tones:
            samples[slot * length:(slot + 1) * length] += AMPLITUDE * np.sin(2 * np.pi * frequencies[tone] * time) * envelope
    return samples


def write_wav(name, samples, rate):
    data = np.round(samples * 32767.0).astype("<i2").tobytes()
    with open(os.path.join(HERE, name), "wb") as handle:
        handle.write(b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVE")
        handle.write(b"fmt " + struct.pack("<IHHIIHH", 16, 1, 1, rate, rate * 2, 2, 16))
        handle.write(b"data" + struct.pack("<I", len(data)) + data)
    print(name, os.path.getsize(os.path.join(HERE, name)), "bytes")


# ---- the graphs ----

def constant(name, value, kind=np.int64):
    return numpy_helper.from_array(np.array(value, kind), name)


def save(model, name):
    model.ir_version = 9
    onnx.checker.check_model(model, full_check=True)
    path = os.path.join(HERE, name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    onnx.save(model, path)
    print(name, os.path.getsize(path), "bytes")


def encoder(input_name="input_features", output_name="last_hidden_state", mels=MELS, frames=FEATURE_FRAMES, rank=3):
    values = [constant("split", [1, HIDDEN, BAND, FRAMES, 2])]
    nodes = [helper.make_node("Reshape", [input_name, "split"], ["tones"]),
             helper.make_node("ReduceMax", ["tones"], ["loudest"], axes=[2, 4], keepdims=0),
             helper.make_node("Transpose", ["loudest"], ["by_frame"], perm=[0, 2, 1])]
    shape = ["batch_size", FRAMES, HIDDEN]
    if rank == 3:
        nodes.append(helper.make_node("Identity", ["by_frame"], [output_name]))
    else:
        nodes.append(helper.make_node("ReduceMax", ["by_frame"], [output_name], axes=[2], keepdims=0))
        shape = ["batch_size", FRAMES]
    inputs = [helper.make_tensor_value_info(input_name, TensorProto.FLOAT, ["batch_size", mels, frames])]
    outputs = [helper.make_tensor_value_info(output_name, TensorProto.FLOAT, shape)]
    return helper.make_model(helper.make_graph(nodes, "tiny_whisper_encoder", inputs, outputs, values),
                             producer_name="gen_tiny_whisper", opset_imports=[helper.make_opsetid("", 14)])


def decoder(branch=True, encoder_past=True, full_present=False, logits_name="logits", drop_present=None,
            extra_input=None, hidden=HIDDEN):
    inputs = [helper.make_tensor_value_info("input_ids", TensorProto.INT64, ["batch_size", "decoder_sequence_length"]),
              helper.make_tensor_value_info("encoder_hidden_states", TensorProto.FLOAT,
                                            ["batch_size", "encoder_sequence_length / 2", hidden])]
    if branch:
        for name in TENSORS:
            if ".decoder." in name:
                shape = ["batch_size", HEADS, "past_decoder_sequence_length", SIZE]
            elif encoder_past:
                shape = ["batch_size", HEADS, "encoder_sequence_length_out", SIZE]
            else:
                continue
            inputs.append(helper.make_tensor_value_info(f"past_key_values.{name}", TensorProto.FLOAT, shape))
        inputs.append(helper.make_tensor_value_info("use_cache_branch", TensorProto.BOOL, [1]))
    if extra_input:
        inputs.append(helper.make_tensor_value_info(extra_input, TensorProto.INT64, [1]))

    values = [constant("zero", 0), constant("one", 1), constant("two", 2), constant("axis0", [0]), constant("axis1", [1]),
              constant("axes02", [0, 2]), constant("axes13", [1, 3]), constant("flat", [-1]),
              constant("scalar", np.zeros(0, np.int64)), constant("expand", [1, HEADS, 1, SIZE]),
              constant("starts", [0, 0, 0, 0]), constant("firsts", [1, 1, 1 << 40, 1]),
              constant("rows", [-1, HIDDEN]), constant("heads", [1, -1, HEADS, SIZE]),
              constant("near", 0.01, np.float32), constant("half", 0.5, np.float32),
              constant("start", START), constant("end", END), constant("english", ENGLISH), constant("french", FRENCH),
              constant("translate", TRANSLATE), constant("no_speech", NO_SPEECH), constant("no_timestamps", NO_TIMESTAMPS),
              constant("timestamp_begin", TIMESTAMP_BEGIN), constant("bytes", 256), constant("wrong", WRONG),
              constant("none", -1), constant("slot_frames", SLOT_FRAMES), constant("slots", SLOTS),
              constant("last_slot", SLOTS - 1),
              constant("middles", [slot * SLOT_FRAMES + SLOT_FRAMES // 2 for slot in range(SLOTS)]),
              constant("threshold", THRESHOLD, np.float32), constant("bit_values", [[1 << bit for bit in range(8)]]),
              constant("eight", [8]), constant("nine", [9]),
              constant("before_a", ord("a") - 1), constant("after_z", ord("z") + 1), constant("case", 32),
              constant("hash", ord("#")), constant("star", ord("*")), constant("space", ord(" ")),
              constant("underline", ord("_")),
              constant("vocabulary", VOCABULARY), constant("slope", -0.001, np.float32),
              constant("ten", 10, np.float32), constant("second", 9, np.float32), constant("twelve", 12, np.float32),
              constant("nothing", 0, np.float32), constant("yes", True, np.bool_)]
    for index, name in enumerate(TENSORS):
        values.append(constant(f"offset.{name}", APART * index, np.float32))

    nodes = []

    def node(op, args, output, into=None, **attributes):
        (nodes if into is None else into).append(helper.make_node(op, args, [output], **attributes))
        return output

    # what each new token adds to the decoder's cache
    node("Cast", ["input_ids"], "ids_float", to=TensorProto.FLOAT)
    node("Unsqueeze", ["ids_float", "axes13"], "new_entries")
    node("Expand", ["new_entries", "expand"], "new_cache")
    for name in DECODER_TENSORS:
        node("Add", ["new_cache", f"offset.{name}"], f"new.{name}")

    def no_past(into, prefix):
        """the first pass: the audio from encoder_hidden_states, and the encoder's cache made"""
        for name in DECODER_TENSORS:
            node("Identity", [f"new.{name}"], f"{prefix}present.{name}", into)
        node("Reshape", ["encoder_hidden_states", "heads"], f"{prefix}by_head", into)
        node("Transpose", [f"{prefix}by_head"], f"{prefix}cache", into, perm=[0, 2, 1, 3])
        for name in ENCODER_TENSORS:
            node("Add", [f"{prefix}cache", f"offset.{name}"], f"{prefix}present.{name}", into)
        node("Reshape", ["encoder_hidden_states", "rows"], f"{prefix}audio", into)
        node("Identity", ["yes"], f"{prefix}encoder_right", into)

    def with_past(into, prefix):
        """a later pass: the audio from the encoder's cache, which is not given again"""
        for name in DECODER_TENSORS:
            node("Concat", [f"past_key_values.{name}", f"new.{name}"], f"{prefix}present.{name}", into, axis=2)
        if not encoder_past:
            node("Reshape", ["encoder_hidden_states", "rows"], f"{prefix}audio", into)
            node("Identity", ["yes"], f"{prefix}encoder_right", into)
            node("Reshape", ["encoder_hidden_states", "heads"], f"{prefix}by_head", into)
            node("Transpose", [f"{prefix}by_head"], f"{prefix}cache", into, perm=[0, 2, 1, 3])
            for name in ENCODER_TENSORS:
                node("Add", [f"{prefix}cache", f"offset.{name}"], f"{prefix}present.{name}", into)
            return
        first = ENCODER_TENSORS[0]
        node("Sub", [f"past_key_values.{first}", f"offset.{first}"], f"{prefix}plain", into)
        node("Transpose", [f"{prefix}plain"], f"{prefix}by_frame", into, perm=[0, 2, 1, 3])
        node("Reshape", [f"{prefix}by_frame", "rows"], f"{prefix}audio", into)
        right = None
        for name in ENCODER_TENSORS[1:]:
            node("Sub", [f"past_key_values.{name}", f"offset.{name}"], f"{prefix}plain.{name}", into)
            node("Sub", [f"{prefix}plain.{name}", f"{prefix}plain"], f"{prefix}differs.{name}", into)
            node("Abs", [f"{prefix}differs.{name}"], f"{prefix}distance.{name}", into)
            node("ReduceMax", [f"{prefix}distance.{name}"], f"{prefix}most.{name}", into, keepdims=0)
            same = node("Less", [f"{prefix}most.{name}", "near"], f"{prefix}same.{name}", into)
            right = same if right is None else node("And", [right, same], f"{prefix}right.{name}", into)
        node("Identity", [right], f"{prefix}encoder_right", into)
        for name in ENCODER_TENSORS:
            if full_present:
                node("Identity", [f"past_key_values.{name}"], f"{prefix}present.{name}", into)
            else:
                # Optimum's constant for an output the cached decoder does not have
                empty = helper.make_tensor("empty", TensorProto.FLOAT, [0, HEADS, 1, SIZE], [])
                into.append(helper.make_node("Constant", [], [f"{prefix}present.{name}"], value=empty))

    shared = [f"present.{name}" for name in TENSORS] + ["audio", "encoder_right"]
    if branch:
        def subgraph(build, name, prefix):
            inner = []
            build(inner, prefix)
            outputs = [helper.make_tensor_value_info(prefix + output, TensorProto.BOOL if output == "encoder_right"
                                                     else TensorProto.FLOAT, None) for output in shared]
            return helper.make_graph(inner, name, [], outputs)
        nodes.append(helper.make_node("If", ["use_cache_branch"], shared, name="optimum::if",
                                      then_branch=subgraph(with_past, "with_past", "then."),
                                      else_branch=subgraph(no_past, "no_past", "else.")))
    else:
        no_past(nodes, "")

    # every token so far, from the first tensor of the decoder's cache
    held = f"present.{DECODER_TENSORS[0]}"
    node("Slice", [held, "starts", "firsts"], "first_part")
    node("Reshape", ["first_part", "flat"], "tokens_float")
    node("Cast", ["tokens_float"], "tokens", to=TensorProto.INT64)
    checks = ["encoder_right"]
    for name in DECODER_TENSORS[1:]:
        node("Sub", [f"present.{name}", f"offset.{name}"], f"plain.{name}")
        node("Sub", [f"plain.{name}", held], f"differs.{name}")
        node("Abs", [f"differs.{name}"], f"distance.{name}")
        node("ReduceMax", [f"distance.{name}"], f"most.{name}", keepdims=0)
        checks.append(node("Less", [f"most.{name}", "half"], f"same.{name}"))
    node("Shape", ["tokens"], "tokens_shape")
    node("Gather", ["tokens_shape", "zero"], "total", axis=0)
    node("Shape", ["input_ids"], "ids_shape")
    node("Gather", ["ids_shape", "one"], "fed", axis=0)
    if branch:
        node("Shape", [f"past_key_values.{DECODER_TENSORS[0]}"], "past_shape")
        node("Gather", ["past_shape", "two"], "past_length", axis=0)
        node("Greater", ["past_length", "zero"], "has_past")
        node("Reshape", ["use_cache_branch", "scalar"], "branch")
        checks.append(node("Equal", ["branch", "has_past"], "branch_right"))

    # where the transcript starts, and what follows it
    node("Sub", ["total", "one"], "last_index")
    node("Gather", ["tokens", "last_index"], "last_token", axis=0)
    node("Equal", ["tokens", "start"], "is_start")
    node("Cast", ["is_start"], "start_int", to=TensorProto.INT64)
    node("ReduceMax", ["start_int"], "start_found", keepdims=0)
    checks.append(node("Equal", ["start_found", "one"], "has_start"))
    node("ArgMax", ["start_int"], "start_index", axis=0, keepdims=0)
    node("Range", ["zero", "total", "one"], "positions")
    node("Greater", ["positions", "start_index"], "after")

    def count(test, name):
        node("And", ["after", test], f"{name}_after")
        node("Cast", [f"{name}_after"], f"{name}_int", to=TensorProto.INT64)
        return node("ReduceSum", [f"{name}_int"], f"{name}_count", keepdims=0)

    count(node("Less", ["tokens", "bytes"], "is_text"), "text")
    count(node("Greater", ["tokens", "no_timestamps"], "is_time"), "time")
    node("Greater", [count(node("Equal", ["tokens", "no_timestamps"], "is_plain"), "plain"), "zero"], "plain")
    node("Greater", [count(node("Equal", ["tokens", "translate"], "is_translate"), "translate"), "zero"], "translated")
    node("Greater", ["last_token", "no_timestamps"], "last_is_time")
    node("Equal", ["last_token", "start"], "last_is_start")

    # the audio: a byte for each slot
    node("Gather", ["audio", "middles"], "slot_values", axis=0)
    node("Greater", ["slot_values", "threshold"], "heard")
    node("Cast", ["heard"], "heard_int", to=TensorProto.INT64)
    node("Slice", ["heard_int", "axis0", "eight", "axis1"], "bits")
    node("Mul", ["bits", "bit_values"], "bit_weights")
    node("ReduceSum", ["bit_weights", "axis1"], "slot_bytes", keepdims=0)
    node("Slice", ["heard_int", "eight", "nine", "axis1"], "french_bits")
    node("ReduceMax", ["french_bits"], "french_heard", keepdims=0)
    node("Equal", ["french_heard", "one"], "is_french")
    node("Greater", ["slot_bytes", "zero"], "spoken")
    node("Cast", ["spoken"], "spoken_int", to=TensorProto.INT64)
    node("CumSum", ["spoken_int", "zero"], "running")
    node("ReduceSum", ["spoken_int"], "speech", keepdims=0)
    node("Equal", ["speech", "zero"], "silent")

    # the slot of the next byte, and of the one before it
    node("Less", ["text_count", "speech"], "has_more")
    node("Add", ["text_count", "one"], "text_next")
    node("Equal", ["running", "text_next"], "reaches_next")
    node("And", ["reaches_next", "spoken"], "at_next")
    node("Cast", ["at_next"], "at_next_int", to=TensorProto.INT64)
    node("ArgMax", ["at_next_int"], "slot", axis=0, keepdims=0)
    node("Equal", ["running", "text_count"], "reaches_last")
    node("And", ["reaches_last", "spoken"], "at_last")
    node("Cast", ["at_last"], "at_last_int", to=TensorProto.INT64)
    node("ArgMax", ["at_last_int"], "slot_before", axis=0, keepdims=0)
    node("Gather", ["slot_bytes", "slot"], "byte", axis=0)
    node("Greater", ["byte", "before_a"], "from_a")
    node("Less", ["byte", "after_z"], "to_z")
    node("And", ["from_a", "to_z"], "is_lower")
    node("And", ["is_lower", "translated"], "raise")
    node("Sub", ["byte", "case"], "raised")
    node("Where", ["raise", "raised", "byte"], "said")

    # without timestamps
    node("Where", ["has_more", "said", "end"], "token_plain")
    # with them: an even count of timestamps is between runs, an odd one inside a run
    node("Mul", ["slot", "slot_frames"], "slot_time")
    node("Add", ["slot_time", "timestamp_begin"], "time_start")
    node("Add", ["slot_before", "one"], "slot_after")
    node("Mul", ["slot_after", "slot_frames"], "slot_after_time")
    node("Add", ["slot_after_time", "timestamp_begin"], "time_end")
    node("Mod", ["time_count", "two"], "time_odd")
    node("Equal", ["time_odd", "zero"], "between")
    node("Where", ["has_more", "time_start", "end"], "token_between")
    node("Equal", ["slot", "slot_after"], "next_to")
    node("Or", ["last_is_time", "next_to"], "joined")
    node("And", ["has_more", "joined"], "continues")
    node("Gather", ["spoken_int", "last_slot"], "tail_int", axis=0)
    node("Equal", ["tail_int", "one"], "tail_spoken")
    node("Less", ["speech", "slots"], "not_all")
    node("Not", ["has_more"], "no_more")
    node("And", ["tail_spoken", "not_all"], "tail_cut")
    node("And", ["tail_cut", "no_more"], "left_open")
    node("Equal", ["text_count", "zero"], "no_text")
    node("Or", ["left_open", "no_text"], "no_end_time")
    node("Where", ["no_end_time", "end", "time_end"], "token_ended")
    node("Where", ["continues", "said", "token_ended"], "token_inside")
    node("Where", ["between", "token_between", "token_inside"], "token_timed")
    node("Where", ["plain", "token_plain", "token_timed"], "token_fed_right")
    node("Equal", ["token_fed_right", "said"], "is_said")
    node("Equal", ["said", "hash"], "is_hash")
    node("Equal", ["said", "space"], "is_space")
    node("Where", ["is_space", "underline", "none"], "space_second")
    node("Where", ["is_hash", "star", "space_second"], "second_of_said")
    node("Where", ["is_said", "second_of_said", "none"], "second_fed_right")

    right = checks[0]
    for index, check in enumerate(checks[1:]):
        right = node("And", [right, check], f"right.{index}")
    node("Where", [right, "token_fed_right", "wrong"], "token")
    node("Where", [right, "second_fed_right", "none"], "token_second")

    # the scores
    node("Range", ["zero", "vocabulary", "one"], "all_ids")
    node("Cast", ["all_ids"], "all_float", to=TensorProto.FLOAT)
    node("Mul", ["all_float", "slope"], "base")

    def ahead(token, by, name):
        node("Equal", ["all_ids", token], f"{name}_is")
        node("Cast", [f"{name}_is"], f"{name}_hot", to=TensorProto.FLOAT)
        return node("Mul", [f"{name}_hot", by], f"{name}_ahead")

    node("Add", [ahead("token", "ten", "token"), ahead("token_second", "second", "token_second")], "token_both")
    node("Add", ["token_both", "base"], "token_row")
    node("Add", [ahead("wrong", "ten", "wrong"), "base"], "wrong_row")
    node("Where", ["is_french", "french", "english"], "language")
    node("Where", ["silent", "twelve", "nothing"], "no_speech_by")
    node("Add", [ahead("language", "ten", "language"), ahead("no_speech", "no_speech_by", "no_speech")], "start_both")
    node("Add", ["start_both", "base"], "start_fed_right")
    node("Where", [right, "start_fed_right", "wrong_row"], "start_row")
    node("Where", ["last_is_start", "start_row", "token_row"], "last_row")

    node("Sub", ["fed", "one"], "last_fed")
    node("Range", ["zero", "fed", "one"], "fed_positions")
    node("Equal", ["fed_positions", "last_fed"], "is_last")
    node("Unsqueeze", ["is_last", "axes02"], "is_last3")
    node("Sub", ["total", "fed"], "before_fed")
    node("Add", ["fed_positions", "before_fed"], "absolute")
    node("Equal", ["absolute", "start_index"], "at_start")
    node("And", ["at_start", "has_start"], "is_start_position")
    node("Unsqueeze", ["is_start_position", "axes02"], "is_start3")
    node("Where", ["is_start3", "start_row", "wrong_row"], "not_last")
    node("Where", ["is_last3", "last_row", "not_last"], logits_name)

    outputs = [helper.make_tensor_value_info(logits_name, TensorProto.FLOAT,
                                             ["batch_size", "decoder_sequence_length", VOCABULARY])]
    for name in TENSORS:
        if name == drop_present:
            continue
        length = "past_decoder_sequence_length + 1" if ".decoder." in name else "encoder_sequence_length_out"
        outputs.append(helper.make_tensor_value_info(f"present.{name}", TensorProto.FLOAT, ["batch_size", HEADS, length, SIZE]))

    used = {name for item in nodes for name in item.input}
    for item in nodes:
        for attribute in item.attribute:
            if attribute.type == onnx.AttributeProto.GRAPH:
                used |= {name for inner in attribute.g.node for name in inner.input}
    values = [value for value in values if value.name in used]
    return helper.make_model(helper.make_graph(nodes, "tiny_whisper_decoder", inputs, outputs, values),
                             producer_name="gen_tiny_whisper", opset_imports=[helper.make_opsetid("", 14)])


# ---- the folder ----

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
    print(name, os.path.getsize(os.path.join(HERE, name)), "bytes")


def write_json(name, value):
    write(name, json.dumps(value, indent=1) + "\n")


def folder():
    vocabulary = {character: byte for byte, character in enumerate(byte_characters())}
    added = []
    names = SPECIALS + [f"<|{step * 0.02:.2f}|>" for step in range(FRAMES + 1)]
    for index, content in enumerate(names):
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
    write_json("tokenizer_config.json", {"bos_token": "<|endoftext|>", "eos_token": "<|endoftext|>",
                                         "pad_token": "<|endoftext|>", "unk_token": "<|endoftext|>",
                                         "tokenizer_class": "WhisperTokenizer"})
    write_json("config.json", {"model_type": "whisper", "d_model": HIDDEN, "encoder_layers": 1, "decoder_layers": LAYERS,
                               "encoder_attention_heads": HEADS, "decoder_attention_heads": HEADS,
                               "num_mel_bins": MELS, "max_source_positions": FRAMES, "max_target_positions": 448,
                               "vocab_size": VOCABULARY, "bos_token_id": END, "eos_token_id": END, "pad_token_id": END,
                               "decoder_start_token_id": START})
    write_json("generation_config.json", {"begin_suppress_tokens": BEGIN_SUPPRESSED, "bos_token_id": END,
                                          "decoder_start_token_id": START, "eos_token_id": END, "is_multilingual": True,
                                          "lang_to_id": {"<|en|>": ENGLISH, "<|fr|>": FRENCH},
                                          "max_initial_timestamp_index": MAX_INITIAL_TIMESTAMP, "max_length": 448,
                                          "no_timestamps_token_id": NO_TIMESTAMPS, "pad_token_id": END,
                                          "prev_sot_token_id": START_PREVIOUS, "return_timestamps": False,
                                          "suppress_tokens": SUPPRESSED,
                                          "task_to_id": {"transcribe": TRANSCRIBE, "translate": TRANSLATE}})
    write_json("preprocessor_config.json", {"chunk_length": 30, "feature_extractor_type": "WhisperFeatureExtractor",
                                            "feature_size": MELS, "hop_length": 160, "n_fft": 400, "n_samples": 480000,
                                            "nb_max_frames": FEATURE_FRAMES, "padding_side": "right",
                                            "padding_value": 0.0, "processor_class": "WhisperProcessor",
                                            "return_attention_mask": False, "sampling_rate": 16000})
    write_json("audio_code.json", {"slot_seconds": 0.5, "amplitude": AMPLITUDE, "fade_seconds": 0.01,
                                   "threshold": THRESHOLD, "tone_hertz": tone_frequencies(),
                                   "tones": "0..7 the byte's bits, lowest first; 8 French; 9 not used"})

    save(encoder(), "onnx/encoder_model.onnx")
    save(decoder(), "onnx/decoder_model_merged.onnx")
    variants = {
        # the cached branch gives the encoder's cache back whole: to be taken as well
        "full_present": decoder(full_present=True),
        # other layouts and broken graphs: to be refused, each by what is wrong with it
        "bad_decoder_no_branch": decoder(branch=False),
        "bad_decoder_no_encoder_past": decoder(encoder_past=False),
        "bad_decoder_no_logits": decoder(logits_name="scores"),
        "bad_decoder_no_present": decoder(drop_present=TENSORS[-1]),
        "bad_decoder_extra_input": decoder(extra_input="cache_position"),
        "bad_decoder_hidden_size": decoder(hidden=HIDDEN + 2),
        "bad_encoder_input": encoder(input_name="input_values"),
        "bad_encoder_output": encoder(output_name="hidden"),
        "bad_encoder_rank": encoder(rank=2),
        "bad_encoder_mels": encoder(mels=MELS // 2, frames=FEATURE_FRAMES * 2),
    }
    for name, model in variants.items():
        save(model, f"variants/{name}.onnx")

    for name, scene in SCENES.items():
        if "audio" in scene:
            write_wav(scene["audio"], synthesize(scene["slots"], scene.get("french", False), scene["rate"]), scene["rate"])


def slots_of(text, gaps=()):
    """a byte a slot, with a silent slot before each index of `gaps`"""
    slots = []
    for index, byte in enumerate(text.encode("utf-8")):
        if index in gaps:
            slots.append(0)
        slots.append(byte)
    return slots


# what --check decodes; a scene with "audio" is also written as a WAV file
SCENES = {
    # one window, one run of speech from its start
    "hi": {"slots": slots_of("Hi!") + [0], "audio": "hi.wav", "rate": 16000},
    # French at another rate; C3 A7 is one character
    "french": {"slots": slots_of("\u00e7a"), "french": True, "audio": "french.wav", "rate": 22050},
    # a suppressed token, a late start (the first timestamp may not pass one second), two runs
    "runs": {"slots": [0, 0, 0] + slots_of("a#b") + [0, 0] + slots_of("to me")},
    # nothing
    "silence": {"slots": [0] * 8},
    # three windows: a run cut by the first window's end, then silence past the second's
    "long": {"slots": slots_of("first.") + [0] * 40 + slots_of("the cut is here, in this run") + [0] * 70 + slots_of("last")},
    # a window filled from its first slot to its last
    "full": {"slots": slots_of("x" * 64)},
}


# ---- the check ----

def check():
    import onnxruntime
    import torch
    from transformers import GenerationConfig, WhisperFeatureExtractor
    from transformers.generation.logits_process import (SuppressTokensAtBeginLogitsProcessor,
                                                        SuppressTokensLogitsProcessor,
                                                        WhisperTimeStampLogitsProcessor)

    extractor = WhisperFeatureExtractor(feature_size=MELS)
    options = onnxruntime.SessionOptions()
    options.log_severity_level = 3
    encoder_session = onnxruntime.InferenceSession(os.path.join(HERE, "onnx/encoder_model.onnx"), options)
    config = GenerationConfig(eos_token_id=END, no_timestamps_token_id=NO_TIMESTAMPS,
                              max_initial_timestamp_index=MAX_INITIAL_TIMESTAMP)

    def decode(decoder_session, hidden, prompt, timestamps):
        """greedy, as Optimum runs a merged decoder: the encoder's cache from the first pass only"""
        rules = [SuppressTokensAtBeginLogitsProcessor(BEGIN_SUPPRESSED, begin_index=len(prompt)),
                 SuppressTokensLogitsProcessor(SUPPRESSED)]
        if timestamps:
            rules.append(WhisperTimeStampLogitsProcessor(config, begin_index=len(prompt)))
        ids = list(prompt)
        empty = np.zeros([1, HEADS, 0, SIZE], np.float32)
        feeds = {"input_ids": np.array([ids], np.int64), "encoder_hidden_states": hidden,
                 "use_cache_branch": np.array([False])}
        feeds.update({f"past_key_values.{name}": empty for name in TENSORS})
        names = [output.name for output in decoder_session.get_outputs()]
        first = None
        while len(ids) < 448:
            outputs = dict(zip(names, decoder_session.run(None, feeds)))
            if first is None:
                first = outputs
            else:
                assert all(outputs[f"present.{name}"].shape == (0, HEADS, 1, SIZE) for name in ENCODER_TENSORS) or \
                    decoder_session is not merged
            scores = torch.from_numpy(outputs["logits"][:, -1])
            sequence = torch.tensor([ids], dtype=torch.long)
            for rule in rules:
                scores = rule(sequence, scores)
            token = int(scores[0].argmax())
            ids.append(token)
            if token == END:
                break
            feeds = {"input_ids": np.array([[token]], np.int64), "encoder_hidden_states": np.zeros_like(hidden),
                     "use_cache_branch": np.array([True])}
            for name in TENSORS:
                source = first if ".encoder." in name else outputs
                feeds[f"past_key_values.{name}"] = source[f"present.{name}"]
        return ids[len(prompt):], first["logits"][0]

    def text_of(ids):
        return bytes(token for token in ids if token < 256).decode("utf-8", errors="replace")

    def shown(ids):
        return "".join(chr(token) if 32 <= token < 127 else f"<{token}>" if token < 256 else
                       (SPECIALS[token - 256] if token < TIMESTAMP_BEGIN else f"<|{(token - TIMESTAMP_BEGIN) * 0.02:.2f}|>")
                       for token in ids)

    merged = onnxruntime.InferenceSession(os.path.join(HERE, "onnx/decoder_model_merged.onnx"), options)
    full = onnxruntime.InferenceSession(os.path.join(HERE, "variants/full_present.onnx"), options)

    # each byte, and each tone beside its neighbours: how far a tone is from the threshold
    quietest, loudest_leak = 10.0, -10.0
    for start in range(1, 256, 58):
        slots = list(range(start, min(start + 58, 256)))
        for french in (False, True):
            features = extractor(synthesize(slots, french).astype(np.float32), sampling_rate=16000,
                                 return_tensors="np").input_features
            hidden = encoder_session.run(None, {"input_features": features})[0]
            for slot, byte in enumerate(slots):
                for tone in range(HIDDEN):
                    value = hidden[0, slot * SLOT_FRAMES + SLOT_FRAMES // 2, tone]
                    if (tone < 8 and byte >> tone & 1) or (tone == 8 and french):
                        quietest = min(quietest, value)
                    else:
                        loudest_leak = max(loudest_leak, value)
            heard, _ = decode(merged, hidden, [START, ENGLISH, TRANSCRIBE, NO_TIMESTAMPS], False)
            assert heard[:-1] == [ord("*") if byte == ord("#") else byte for byte in slots], (start, heard)
    print(f"a tone is at least {quietest:.3f}, what leaks from its neighbours at most {loudest_leak:.3f}; "
          f"the threshold is {THRESHOLD}")
    assert quietest > THRESHOLD + 0.4 and loudest_leak < THRESHOLD - 0.4

    expected = {}
    for name, scene in SCENES.items():
        rate = scene.get("rate", 16000)
        samples = synthesize(scene["slots"], scene.get("french", False), rate)
        if rate != 16000:
            import torchaudio
            samples = torchaudio.functional.resample(torch.from_numpy(samples), rate, 16000).numpy()
        samples = np.round(samples * 32767.0) / 32768.0 if "audio" in scene else samples
        windows, seek, language = [], 0, None
        while seek < len(samples):
            features = extractor(samples[seek:seek + 480000].astype(np.float32), sampling_rate=16000,
                                 return_tensors="np").input_features
            hidden = encoder_session.run(None, {"input_features": features})[0]
            # the language, from the start token alone
            _, start_scores = decode(merged, hidden, [START], False)
            detected = ENGLISH + int(np.argmax(start_scores[-1][ENGLISH:FRENCH + 1]))
            language = detected if language is None else language
            probabilities = np.exp(start_scores[-1] - start_scores[-1].max())
            no_speech = float(probabilities[NO_SPEECH] / probabilities.sum())

            plain, _ = decode(merged, hidden, [START, language, TRANSCRIBE, NO_TIMESTAMPS], False)
            timed, _ = decode(merged, hidden, [START, language, TRANSCRIBE], True)
            translated, _ = decode(merged, hidden, [START, language, TRANSLATE, NO_TIMESTAMPS], False)
            assert decode(full, hidden, [START, language, TRANSCRIBE], True)[0] == timed
            assert WRONG not in plain + timed + translated or WRONG in scene["slots"], shown(timed)

            # where the next window starts, as openai/whisper and transformers seek
            times = [index for index, token in enumerate(timed) if token >= TIMESTAMP_BEGIN]
            pairs = [index for index in times if index > 0 and index - 1 in times]
            single_ending = len(timed) >= 3 and timed[-2] >= TIMESTAMP_BEGIN and timed[-3] < TIMESTAMP_BEGIN
            if pairs and not single_ending:
                step = (timed[pairs[-1] - 1] - TIMESTAMP_BEGIN) * 320
            else:
                step = 480000
            windows.append({"seek_samples": seek, "detected": SPECIALS[detected - 256], "no_speech": round(no_speech, 6),
                            "plain_ids": plain, "plain_text": text_of(plain), "translated_text": text_of(translated),
                            "timed_ids": timed, "timed": shown(timed), "next_seek_samples": seek + step})
            print(f"{name} @{seek / 16000:6.2f}s {SPECIALS[detected - 256]} no speech {no_speech:.4f}: {shown(timed)}")
            seek += step
        expected[name] = {"slots": scene["slots"], "french": scene.get("french", False), "rate": rate,
                          "audio": scene.get("audio"), "windows": windows}

    # fed wrongly, the decoder says so
    features = extractor(synthesize(SCENES["hi"]["slots"]).astype(np.float32), sampling_rate=16000,
                         return_tensors="np").input_features
    hidden = encoder_session.run(None, {"input_features": features})[0]
    prompt = [START, ENGLISH, TRANSCRIBE, NO_TIMESTAMPS]
    empty = np.zeros([1, HEADS, 0, SIZE], np.float32)
    names = [output.name for output in merged.get_outputs()]
    feeds = {"input_ids": np.array([prompt], np.int64), "encoder_hidden_states": hidden, "use_cache_branch": np.array([False])}
    feeds.update({f"past_key_values.{name}": empty for name in TENSORS})
    first = dict(zip(names, merged.run(None, feeds)))
    assert int(first["logits"][0, -1].argmax()) == ord("H")
    assert int(first["logits"][0, 0].argmax()) == ENGLISH and int(first["logits"][0, 1].argmax()) == WRONG

    def second(change):
        feeds = {"input_ids": np.array([[ord("H")]], np.int64), "encoder_hidden_states": np.zeros_like(hidden),
                 "use_cache_branch": np.array([True])}
        feeds.update({f"past_key_values.{name}": first[f"present.{name}"] for name in TENSORS})
        change(feeds)
        return int(merged.run(None, feeds)[0][0, -1].argmax())

    def swapped(feeds):
        feeds["past_key_values.0.encoder.key"], feeds["past_key_values.1.encoder.key"] = \
            feeds["past_key_values.1.encoder.key"], feeds["past_key_values.0.encoder.key"]

    def unflagged(feeds):
        feeds["use_cache_branch"] = np.array([False])

    def decoder_swapped(feeds):
        feeds["past_key_values.0.decoder.value"] = feeds["past_key_values.1.decoder.value"]

    assert second(lambda feeds: None) == ord("i")
    assert second(swapped) == WRONG and second(unflagged) == WRONG and second(decoder_swapped) == WRONG
    print("fed wrongly, the decoder says '!'")

    write_json("expected.json", expected)


if __name__ == "__main__":
    folder()
    if "--check" in sys.argv:
        check()
