#!/usr/bin/env python3
"""Writes the tiny vision-language folders that local_models_vlm.obs runs.

A real vision-language model is gigabytes and the regression tree ships none. These have
a real one's three graphs and signatures -- a vision graph, an embedding graph and a
decoder that takes inputs_embeds with a KV cache -- and pictures of a few pixels.

The model ECHOES what it was given: the token it writes after k tokens is row k of the
prompt, as the decoder received it, up to the <|go|> that ends a prompt. A text row is its
token's id. A picture's row is a number the vision graph made of a region of the pixels:
'0' to '7', the region's mean colour as 4*red + 2*green + blue, after the normalization is
undone. So the reply says which pixels went in, in what order, and where in the prompt
their features were put. The model writes '!' when the positions, the mask or the KV
cache's length are wrong, or when a pixel_attention_mask is not all ones.

Folders:

  idefics3/        SmolVLM's shape: onnx/{vision_encoder,embed_tokens,decoder_model_merged},
                   tiles of 4 pixels, longest edge 8, 4 image tokens a tile
  idefics3_whole/  the same, longest edge 4, so a picture is one view and no tiles
  phi3v/           Phi-3 Vision's shape: genai_config.json, 4 tiles of 4 pixels, 4 image
                   tokens a tile and a separator run

The expected replies are worked out here, from the two processors' published steps, with
Pillow for the resizes, and written to expected.json. So are the exact pixel values of a few
pictures: a region's digit alone would hide an error smaller than a colour. The pictures are
upright as a person sees them, as the library reads them: exif.jpg is stored on its side and
says so.

    python gen_tiny_vlm.py      # needs the onnx, numpy and Pillow packages
                                # and onnxruntime 1.22 to write decoder_gqa.ort again
"""

import json
import math
import os
import struct
import zlib

import numpy as np
import onnx
from onnx import TensorProto, helper, numpy_helper
from PIL import Image, ImageOps

HERE = os.path.dirname(os.path.abspath(__file__))

ROWS_COLUMNS = [f"<row_{r}_col_{c}>" for r in range(1, 7) for c in range(1, 7)]
SPECIALS = ["<|end_reply|>", "<|im_start|>", "<|im_end|>", "<|go|>", "<|image|>", "<image>",
            "<fake_token_around_image>", "<global-img>"] + ROWS_COLUMNS
ID = {name: 256 + index for index, name in enumerate(SPECIALS)}
END, GO, PAD, IMAGE = ID["<|end_reply|>"], ID["<|go|>"], ID["<|image|>"], ID["<image>"]
VOCABULARY = 256 + len(SPECIALS)
WIDTH = 4                       # of an embedding
CONTEXT = 256
WRONG = ord("!")
SEPARATOR = ord("|")

CLIP_MEAN = [0.48145466, 0.4578275, 0.40821073]
CLIP_STD = [0.26862954, 0.26130258, 0.27577711]


def constant(name, value, kind=np.int64):
    return numpy_helper.from_array(np.array(value, kind), name)


class Graph:
    def __init__(self):
        self.nodes, self.values = [], []

    def node(self, op, args, output, **attributes):
        self.nodes.append(helper.make_node(op, args, [output], **attributes))
        return output

    def constant(self, name, value, kind=np.int64):
        if not any(item.name == name for item in self.values):
            self.values.append(constant(name, value, kind))
        return name

    def save(self, path, name, inputs, outputs, functions=(), domains=()):
        imports = [helper.make_opsetid("", 14)] + [helper.make_opsetid(domain, 1) for domain in domains]
        model = helper.make_model(helper.make_graph(self.nodes, name, inputs, outputs, self.values),
                                  producer_name="gen_tiny_vlm", opset_imports=imports, functions=list(functions))
        model.ir_version = 8 if functions else 7
        onnx.checker.check_model(model)
        onnx.save(model, path)


def info(name, kind, shape):
    return helper.make_tensor_value_info(name, kind, shape)


def embedding(path, half=False, width=WIDTH, features=False, extra_input=None, reverse=False, scale=None,
              concat=False, project=None, pad=None, mix=False):
    """input_ids -> inputs_embeds: a token's row is [id, 0, 0, 0]. With 'features' the graph
    takes image_features too and puts them over the rows of the <|image|> tokens itself --
    with 'reverse' last row first, which is wrong, and with 'scale' each row times that. With
    'concat' it joins the features to the token rows first, so they have to be as wide, though
    the graph does not say how wide. With 'project' it takes features that wide, without
    declaring it, and projects them to its rows' width. With 'pad' its rows are that wide, zeros
    after the first 'width'. With 'mix' the second feature row gets the first added to it on the
    way to its place, which is wrong."""
    g = Graph()
    element = TensorProto.FLOAT16 if half else TensorProto.FLOAT
    table = np.zeros((VOCABULARY, width), np.float32)
    table[:, 0] = np.arange(VOCABULARY)
    g.constant("table", table, np.float32)
    g.node("Gather", ["table", "input_ids"], "rows", axis=0)
    inputs = [info("input_ids", TensorProto.INT64, [1, "n"])]
    if extra_input:
        inputs.append(info(extra_input, TensorProto.INT64, [1]))
    if features:
        inputs.append(info("image_features", TensorProto.FLOAT, ["m", "w" if concat or project else width]))
        g.constant("pad", PAD)
        g.node("Equal", ["input_ids", "pad"], "is_pad")
        g.node("NonZero", ["is_pad"], "where")
        g.node("Transpose", ["where"], "indices", perm=[1, 0])
        given = "image_features"
        base = "rows"
        if project:
            g.constant("projection", np.eye(project, width), np.float32)
            g.node("MatMul", [given, "projection"], "projected")
            given = "projected"
        if concat:
            g.constant("batch_axis", [0])
            g.constant("start", [0])
            g.constant("length_axis", [1])
            g.node("Unsqueeze", [given, "batch_axis"], "as_batch")
            g.node("Concat", ["rows", "as_batch"], "joined", axis=1)
            g.node("Shape", ["input_ids"], "ids_shape")
            g.node("Gather", ["ids_shape", "length_axis"], "tokens", axis=0)
            g.node("Slice", ["joined", "start", "tokens", "length_axis"], "own")
            base = "own"
        if reverse:
            g.constant("last", [-1])
            g.constant("before_first", [-(2 ** 62)])
            g.constant("first_axis", [0])
            g.node("Slice", [given, "last", "before_first", "first_axis", "last"], "reversed")
            given = "reversed"
        if scale is not None:
            g.constant("scale", scale, np.float32)
            g.node("Mul", [given, "scale"], "scaled")
            given = "scaled"
        if mix:
            for name, value in [("mix_zero", 0), ("mix_one", 1), ("mix_axis0", [0]), ("mix_axis1", [1])]:
                g.constant(name, value)
            g.constant("mix_nothing", 0.0, np.float32)
            g.node("Shape", [given], "given_shape")
            g.node("Gather", ["given_shape", "mix_zero"], "given_rows", axis=0)
            g.node("Range", ["mix_zero", "given_rows", "mix_one"], "row_numbers")
            g.node("Equal", ["row_numbers", "mix_one"], "is_second")
            g.node("Unsqueeze", ["is_second", "mix_axis1"], "is_second_row")
            g.node("Slice", [given, "mix_axis0", "mix_axis1", "mix_axis0"], "first_row")
            g.node("Where", ["is_second_row", "first_row", "mix_nothing"], "added")
            g.node("Add", [given, "added"], "mixed")
            given = "mixed"
        g.node("ScatterND", [base, "indices", given], "placed")
        g.node("Cast", ["placed"], "inputs_embeds", to=element)
    elif pad:
        g.constant("pads", [0, 0, 0, 0, 0, pad - width])
        g.node("Pad", ["rows", "pads"], "padded")
        g.node("Cast", ["padded"], "inputs_embeds", to=element)
        width = pad
    else:
        g.node("Cast", ["rows"], "inputs_embeds", to=element)
    g.save(path, "tiny_embedding", inputs, [info("inputs_embeds", element, [1, "n", width])])


def attention(name_in, mask, total, past, present):
    """A GroupQueryAttention of one head, whose present key is the rows so far."""
    return helper.make_node("GroupQueryAttention", [name_in, name_in, name_in, past[0], past[1], mask, total],
                            ["attended", present[0], present[1]], domain="com.microsoft", num_heads=1,
                            kv_num_heads=1)


def decoder(path, half=False, cache=True, width=WIDTH, gqa=None, room=None, split=False, presents=True,
            max_run=None):
    """inputs_embeds -> logits: the echo of the prompt, up to <|go|>. With 'gqa' the cache is a
    GroupQueryAttention node's ("graph"), or one inside a function of the model ("function");
    the operator wants heads of 8 or more, so its rows are the embeddings twice over. With 'room'
    it takes embeddings that wide and reads the first 'width' of each. With 'split' the sequence
    dimension has onnxruntime-genai's name and the first two rows are split apart (and add
    nothing): a graph that does not open with that dimension fixed at 1. Without 'presents' it
    takes a cache and gives none back. With 'max_run' a run fed more tokens than that fails."""
    g = Graph()
    element = TensorProto.FLOAT16 if half else TensorProto.FLOAT
    length = "sequence_length" if split else "n"
    inputs = [info("inputs_embeds", element, [1, length, room or width]),
              info("attention_mask", TensorProto.INT64, [1, "total"]), info("position_ids", TensorProto.INT64, [1, length])]
    names = ["0.key", "0.value"] if cache else []
    held_width = 2 * width if gqa else width
    for name in names:
        inputs.append(info(f"past_key_values.{name}", element, [1, 1, "past", held_width]))

    for name, value in [("zero", 0), ("one", 1), ("two", 2), ("axis0", [0]), ("axis1", [1]), ("shape_rows", [-1, held_width]),
                        ("go", GO), ("end", END), ("wrong", WRONG), ("vocabulary", VOCABULARY),
                        ("c0", 0), ("c2", 2), ("c3", 3)]:
        g.constant(name, value)
    g.constant("half", 0.5, np.float32)
    g.constant("ten", 10, np.float32)

    embeds = "inputs_embeds"
    if room:
        for name, value in [("from_column", [0]), ("to_column", [width]), ("columns", [2])]:
            g.constant(name, value)
        g.node("Slice", ["inputs_embeds", "from_column", "to_column", "columns"], "narrow")
        embeds = "narrow"
    g.node("Unsqueeze", [embeds, "axis1"], "new_rows")
    functions, domains = [], []
    if gqa:
        g.node("Concat", ["inputs_embeds", "inputs_embeds"], "doubled", axis=2)
        past = [f"past_key_values.{name}" for name in names]
        present = [f"present.{name}" for name in names]
        # the operator's two lengths, from the mask: the sequence's last place, and its length
        g.constant("one_index", 1)
        g.node("Shape", ["attention_mask"], "held_shape")
        g.node("Gather", ["held_shape", "one_index"], "total64", axis=0)
        g.node("Cast", ["total64"], "total", to=TensorProto.INT32)
        g.node("Unsqueeze", ["total64", "axis0"], "total1")
        g.constant("one_long", [1])
        g.node("Sub", ["total1", "one_long"], "last64")
        g.node("Cast", ["last64"], "last_place", to=TensorProto.INT32)
        if gqa == "graph":
            g.nodes.append(attention("doubled", "last_place", "total", past, present))
            domains = ["com.microsoft"]
        else:
            functions = [helper.make_function(
                "tiny", "Attend", ["x", "mask", "total", "past_key", "past_value"], ["attended", "key", "value"],
                [attention("x", "mask", "total", ["past_key", "past_value"], ["key", "value"])],
                [helper.make_opsetid("com.microsoft", 1)])]
            g.nodes.append(helper.make_node("Attend", ["doubled", "last_place", "total"] + past, ["attended"] + present,
                                            domain="tiny"))
            domains = ["com.microsoft", "tiny"]
        held = present[0]
    elif cache:
        for name in names:
            g.node("Concat", [f"past_key_values.{name}", "new_rows"], f"all.{name}", axis=2)
        held = "all.0.key"
    else:
        held = "new_rows"
    g.node("Cast", [held], "held", to=TensorProto.FLOAT)
    g.node("Reshape", ["held", "shape_rows"], "rows")
    g.node("Shape", ["rows"], "rows_shape")
    g.node("Gather", ["rows_shape", "zero"], "count", axis=0)

    for column, name in [("c0", "ids_float"), ("c2", "value_float"), ("c3", "flag")]:
        g.node("Gather", ["rows", column], name, axis=1)
    g.node("Cast", ["ids_float"], "ids", to=TensorProto.INT64)
    g.node("Cast", ["value_float"], "value", to=TensorProto.INT64)
    g.node("Greater", ["flag", "half"], "is_picture")
    g.node("Equal", ["ids", "go"], "go_each")
    # ArgMax of floats: ONNX Runtime 1.19, which the Linux build carried until v2026.12.1, has
    # none of integers
    g.node("Cast", ["go_each"], "go_number", to=TensorProto.FLOAT)
    g.node("ArgMax", ["go_number"], "go_at", axis=0, keepdims=0)

    g.node("Sub", ["count", "one"], "last")
    g.node("Sub", ["last", "go_at"], "k")
    g.node("Min", ["k", "last"], "k_in")
    g.node("Where", ["is_picture", "value", "ids"], "echo")
    g.node("Gather", ["echo", "k_in"], "echoed", axis=0)
    g.node("Less", ["k", "go_at"], "before_go")
    g.node("Where", ["before_go", "echoed", "end"], "chosen")

    # what has to agree: the position, the mask, the cache's length
    g.node("ReduceMax", ["position_ids"], "position", keepdims=0)
    g.node("Equal", ["position", "last"], "position_right")
    g.node("Shape", ["attention_mask"], "mask_shape")
    g.node("Gather", ["mask_shape", "one"], "mask_tokens", axis=0)
    g.node("Equal", ["mask_tokens", "count"], "mask_long")
    g.node("And", ["position_right", "mask_long"], "right")
    g.node("Where", ["right", "chosen", "wrong"], "token")

    g.node("Range", ["zero", "vocabulary", "one"], "all_ids")
    g.node("Equal", ["all_ids", "token"], "is_token")
    g.node("Cast", ["is_token"], "hot", to=TensorProto.FLOAT)
    g.node("Mul", ["hot", "ten"], "row_logits")
    g.node("Equal", ["all_ids", "wrong"], "is_wrong")
    g.node("Cast", ["is_wrong"], "wrong_hot", to=TensorProto.FLOAT)
    g.node("Mul", ["wrong_hot", "ten"], "wrong_logits")
    # the last position says the token; every one before it says '!'
    g.node("Shape", ["inputs_embeds"], "fed_shape")
    g.node("Gather", ["fed_shape", "one"], "fed", axis=0)
    g.node("Sub", ["fed", "one"], "last_fed")
    g.node("Range", ["zero", "fed", "one"], "fed_positions")
    g.node("Equal", ["fed_positions", "last_fed"], "is_last")
    g.node("Unsqueeze", ["is_last", "axis1"], "is_last2")
    g.node("Where", ["is_last2", "row_logits", "wrong_logits"], "by_position")
    g.node("Unsqueeze", ["by_position", "axis0"], "logits_float")
    said = "logits_float"
    if split:
        g.constant("first_two", [2])
        g.constant("halves", [1, 1])
        g.constant("nothing", 0.0, np.float32)
        g.node("Slice", [embeds, "axis0", "first_two", "axis1"], "first_rows")
        g.nodes.append(helper.make_node("Split", ["first_rows", "halves"], ["row_a", "row_b"], axis=1))
        g.node("Add", ["row_a", "row_b"], "both_rows")
        g.node("ReduceSum", ["both_rows"], "rows_sum", keepdims=0)
        g.node("Mul", ["rows_sum", "nothing"], "rows_nothing")
        g.node("Add", ["logits_float", "rows_nothing"], "logits_split")
        said = "logits_split"
    if max_run:
        # a run fed more tokens than this takes a number past the end of a list, and fails
        g.constant("allowed", [0.0] * max_run, np.float32)
        g.node("Gather", ["allowed", "last_fed"], "refusal", axis=0)
        g.node("Add", [said, "refusal"], "bounded")
        said = "bounded"
    g.node("Cast", [said], "logits", to=element)

    outputs = [info("logits", element, [1, length, VOCABULARY])]
    for name in names if presents else []:
        if not gqa:
            g.node("Identity", [f"all.{name}"], f"present.{name}")
        outputs.append(info(f"present.{name}", element, [1, 1, "total", held_width]))
    g.save(path, "tiny_decoder", inputs, outputs, functions, domains)


def ort_format(source, target):
    """'source' again in ONNX Runtime's own file format. The format is written by the version
    that reads it: the one the DirectML and Linux builds ship, 1.22. An older runtime does not
    know an attribute 1.22 writes (smooth_softmax)."""
    try:
        import onnxruntime
    except ImportError:
        onnxruntime = None
    if onnxruntime is None or not onnxruntime.__version__.startswith("1.22"):
        print(f"{os.path.basename(target)} is left as it is: it takes onnxruntime 1.22 to write")
        return
    options = onnxruntime.SessionOptions()
    options.graph_optimization_level = onnxruntime.GraphOptimizationLevel.ORT_ENABLE_BASIC
    options.optimized_model_filepath = target
    options.add_session_config_entry("session.save_model_format", "ORT")
    onnxruntime.InferenceSession(source, options, providers=["CPUExecutionProvider"])


def region_colours(g, pixels, mean, std):
    """[views, 3, 4, 4] normalized -> [views * 4, 4] rows [0, 0, '0' + colour, 1], 2x2 regions
    of 2x2 pixels, row by row."""
    g.constant("shape_regions", [-1, 3, 2, 2, 2, 2])
    g.constant("flat3", [-1, 3])
    g.constant("flat1", [-1, 1])
    g.constant("mean", np.array(mean, np.float32).reshape(1, 3), np.float32)
    g.constant("std", np.array(std, np.float32).reshape(1, 3), np.float32)
    g.constant("weights", np.array([4, 2, 1], np.float32), np.float32)
    g.constant("digit0", ord("0"), np.float32)
    g.constant("axis1", [1])
    g.constant("zero_float", 0.0, np.float32)
    g.constant("one_float", 1.0, np.float32)
    g.node("Reshape", [pixels, "shape_regions"], "regions")
    g.node("ReduceMean", ["regions"], "means", axes=[3, 5], keepdims=0)
    g.node("Transpose", ["means"], "moved", perm=[0, 2, 3, 1])
    g.node("Reshape", ["moved", "flat3"], "rgb")
    g.node("Mul", ["rgb", "std"], "scaled")
    g.node("Add", ["scaled", "mean"], "plain")
    g.node("Mul", ["plain", "weights"], "weighed")
    g.node("ReduceSum", ["weighed", "axis1"], "colour", keepdims=1)
    g.node("Round", ["colour"], "rounded")
    g.node("Add", ["rounded", "digit0"], "digit")
    g.node("Mul", ["digit", "zero_float"], "nothing")
    g.node("Add", ["nothing", "one_float"], "ones")
    g.node("Concat", ["nothing", "nothing", "digit", "ones"], "view_rows", axis=1)
    return "view_rows"


def phi_vision(path, half=False, short=False, width=WIDTH, nudge=0.0):
    """pixel_values [1, 5, 3, 4, 4], image_sizes [1, 2] -> visual_features [1, rows, width]:
    the whole view's rows, the tiles', then a '|' row and two more for each row of tiles."""
    g = Graph()
    element = TensorProto.FLOAT16 if half else TensorProto.FLOAT
    for name, value in [("zero", 0), ("one", 1), ("two", 2), ("four", 4), ("axis0", [0]), ("shape_views", [-1, 3, 4, 4]),
                        ("width_shape", [width])]:
        g.constant(name, value)
    g.node("Cast", ["pixel_values"], "pixels", to=TensorProto.FLOAT)
    g.node("Reshape", ["pixels", "shape_views"], "every_view")
    g.node("Gather", ["image_sizes", "zero"], "size", axis=0)
    g.node("Gather", ["size", "zero"], "height", axis=0)
    g.node("Gather", ["size", "one"], "picture_width", axis=0)
    g.node("Div", ["height", "four"], "tile_rows")
    g.node("Div", ["picture_width", "four"], "tile_columns")
    g.node("Mul", ["tile_rows", "tile_columns"], "tiles")
    g.node("Add", ["tiles", "one"], "views")
    g.node("Unsqueeze", ["views", "axis0"], "views1")
    g.node("Slice", ["every_view", "axis0", "views1", "axis0"], "used")
    rows = region_colours(g, "used", CLIP_MEAN, CLIP_STD)

    g.node("Add", ["tile_rows", "one"], "lines")
    g.node("Mul", ["lines", "two"], "line_marks")
    g.node("Add", ["line_marks", "one"], "marks")
    g.node("Unsqueeze", ["marks", "axis0"], "marks1")
    g.constant("four1", [4])
    g.node("Concat", ["marks1", "four1"], "mark_shape", axis=0)
    g.constant("mark", np.array([0, 0, SEPARATOR, 1], np.float32), np.float32)
    g.node("Expand", ["mark", "mark_shape"], "mark_rows")
    g.node("Concat", [rows, "mark_rows"], "all_rows", axis=0)
    last = "all_rows"
    if nudge:
        # below the digit by less than half a float16 step: rounded to the nearest float16 it
        # is the digit again, cut off it is the number before
        g.constant("nudge", np.array([0, 0, nudge, 0], np.float32), np.float32)
        g.node("Sub", ["all_rows", "nudge"], "nudged_rows")
        last = "nudged_rows"
    if short:
        g.constant("minus1", [-1])
        g.node("Slice", ["all_rows", "axis0", "minus1", "axis0"], "short_rows")
        last = "short_rows"
    if width != WIDTH:
        g.constant("starts0", [0])
        g.constant("axis1s", [1])
        g.node("Slice", [last, "starts0", "width_shape", "axis1s"], "narrow")
        last = "narrow"
    g.node("Unsqueeze", [last, "axis0"], "batched")
    g.node("Cast", ["batched"], "visual_features", to=element)
    g.save(path, "tiny_phi_vision",
           [info("pixel_values", element, ["images", "crops", 3, "h", "w"]),
            info("image_sizes", TensorProto.INT64, ["images", 2])],
           [info("visual_features", element, [1, "rows", width])])


def huge_vision(path, width):
    """phi_vision's rows, each as many numbers as 'width': a picture's features are large"""
    small = os.path.join(os.path.dirname(path), "vision.onnx")
    graph = onnx.load(small)
    nodes = graph.graph.node
    nodes[-1].output[0] = "narrow_features"
    graph.graph.initializer.append(numpy_helper.from_array(np.array([1, 1, width], np.int64), "every_width"))
    graph.graph.initializer.append(numpy_helper.from_array(np.array([2], np.int64), "last_axis"))
    nodes.append(helper.make_node("ReduceSum", ["narrow_features", "last_axis"], ["one_each"], keepdims=1))
    nodes.append(helper.make_node("Expand", ["one_each", "every_width"], ["visual_features"]))
    graph.graph.output[0].type.tensor_type.shape.dim[2].dim_value = width
    onnx.save(graph, path)


def idefics_vision(path, half=False):
    """pixel_values [1, frames, 3, 4, 4], pixel_attention_mask [1, frames, 4, 4] ->
    image_features [frames, 4, width]; a mask that is not all ones gives '!' rows."""
    g = Graph()
    element = TensorProto.FLOAT16 if half else TensorProto.FLOAT
    for name, value in [("shape_views", [-1, 3, 4, 4]), ("shape_out", [-1, 4, WIDTH])]:
        g.constant(name, value)
    g.node("Cast", ["pixel_values"], "pixels", to=TensorProto.FLOAT)
    g.node("Reshape", ["pixels", "shape_views"], "every_view")
    rows = region_colours(g, "every_view", [0.5, 0.5, 0.5], [0.5, 0.5, 0.5])
    g.node("Cast", ["pixel_attention_mask"], "mask", to=TensorProto.INT64)
    g.node("ReduceMin", ["mask"], "mask_least", keepdims=0)
    g.constant("one", 1)
    g.node("Equal", ["mask_least", "one"], "masked_right")
    g.constant("bad", np.array([0, 0, WRONG, 1], np.float32), np.float32)
    g.node("Where", ["masked_right", rows, "bad"], "checked")
    g.node("Reshape", ["checked", "shape_out"], "shaped")
    g.node("Cast", ["shaped"], "image_features", to=element)
    g.save(path, "tiny_idefics_vision",
           [info("pixel_values", element, ["batch", "frames", 3, 4, 4]),
            info("pixel_attention_mask", TensorProto.BOOL, ["batch", "frames", 4, 4])],
           [info("image_features", element, ["frames", 4, WIDTH])])


# ---------------------------------------------------------------------------------------
# the processors' published steps, for the expected replies
# ---------------------------------------------------------------------------------------

def cubic_weights(new, old, a=-0.75):
    """torch's bicubic with align_corners false, no antialiasing."""
    weights = np.zeros((new, old))
    for i in range(new):
        x = (i + 0.5) * old / new - 0.5
        base = math.floor(x)
        for k in range(-1, 3):
            t = abs(x - (base + k))
            if t <= 1:
                v = (a + 2) * t ** 3 - (a + 3) * t ** 2 + 1
            elif t < 2:
                v = a * t ** 3 - 5 * a * t ** 2 + 8 * a * t - 4 * a
            else:
                v = 0
            weights[i, min(max(base + k, 0), old - 1)] += v
    return weights


def colours(view):
    """the region digits of one [3, 4, 4] view of pixels in 0..1"""
    out = []
    for r in range(2):
        for c in range(2):
            mean = view[:, 2 * r:2 * r + 2, 2 * c:2 * c + 2].mean(axis=(1, 2))
            value = float(np.dot(mean, [4, 2, 1]))
            # a value near a half would round one way in one runtime and the other in another; a
            # resize that differs by a level of one pixel moves a region's value by up to 0.016
            assert abs(value - math.floor(value) - 0.5) > 0.03, value
            out.append(ord("0") + int(np.rint(value)))
    return out


def phi_views(image, tile=4, crops=4):
    """(the views in 0..1: the whole picture, then the tiles), rows of tiles"""
    width, height = image.size
    turned = width < height
    if turned:
        image = image.transpose(Image.TRANSPOSE)
        width, height = image.size
    ratio = width / height
    scale = 1
    while scale * math.ceil(scale / ratio) <= crops:
        scale += 1
    scale -= 1
    new_width = scale * tile
    new_height = int(new_width / ratio)
    image = image.resize((new_width, new_height), Image.BILINEAR)
    target = math.ceil(new_height / tile) * tile
    padded = Image.new("RGB", (new_width, target), (255, 255, 255))
    padded.paste(image, (0, (target - new_height) // 2))
    if turned:
        padded = padded.transpose(Image.TRANSPOSE)
    pixels = np.asarray(padded, np.float64).transpose(2, 0, 1) / 255.0
    _, height, width = pixels.shape
    rows, columns = height // tile, width // tile
    whole = np.stack([cubic_weights(tile, height) @ pixels[c] @ cubic_weights(tile, width).T for c in range(3)])
    views = [whole]
    for r in range(rows):
        for c in range(columns):
            views.append(pixels[:, r * tile:(r + 1) * tile, c * tile:(c + 1) * tile])
    return views, rows


def phi_rows(image):
    views, rows = phi_views(image)
    out = []
    for view in views:
        out += colours(view)
    out += [SEPARATOR] * (1 + (rows + 1) * 2)
    return out


def rounded(values):
    return [round(float(value), 7) for value in np.ravel(values)]


def phi_pixels(image, crops=4):
    """pixel_values as the graph takes them, the crops a picture does not fill zeros"""
    views, _ = phi_views(image)
    mean = np.array(CLIP_MEAN).reshape(3, 1, 1)
    std = np.array(CLIP_STD).reshape(3, 1, 1)
    out = np.zeros((crops + 1, 3, 4, 4))
    for index, view in enumerate(views):
        out[index] = (view - mean) / std
    return rounded(out)


def phi_size(image, tile=4):
    """image_sizes as the graph takes it: the height and width the tiles were cut from"""
    views, rows = phi_views(image, tile=tile)
    return [rows * tile, (len(views) - 1) // rows * tile]


def idefics_frames(image, longest=8, tile=4):
    """(the tiles and then the view of the whole picture, rows, columns)"""
    width, height = image.size
    ratio = width / height
    if width >= height:
        width, height = longest, int(longest / ratio)
        height = max(height + height % 2, 1)
    else:
        width, height = int(longest * ratio), longest
        width = max(width + width % 2, 1)
    image = image.resize((width, height), Image.LANCZOS)
    ratio = width / height
    if width >= height:
        width = math.ceil(width / tile) * tile
        height = math.ceil(int(width / ratio) / tile) * tile
    else:
        height = math.ceil(height / tile) * tile
        width = math.ceil(int(height * ratio) / tile) * tile
    image = image.resize((width, height), Image.LANCZOS)
    rows = columns = 0
    frames = []
    if width > tile or height > tile:
        rows, columns = height // tile, width // tile
        for r in range(rows):
            for c in range(columns):
                frames.append(image.crop((c * tile, r * tile, (c + 1) * tile, (r + 1) * tile)))
    frames.append(image.resize((tile, tile), Image.LANCZOS))
    return [np.asarray(frame, np.float64).transpose(2, 0, 1) / 255.0 for frame in frames], rows, columns


def idefics_pixels(image):
    frames, _, _ = idefics_frames(image)
    return rounded((np.stack(frames) - 0.5) / 0.5)


def idefics_layout(image, longest=8, features=4):
    """(the tokens in place of <image>, the digits of the image tokens in order)"""
    frames, rows, columns = idefics_frames(image, longest=longest)
    digits = []
    for frame in frames:
        digits += colours(frame)

    run = [IMAGE] * features
    fake = ID["<fake_token_around_image>"]
    layout = []
    for r in range(rows):
        for c in range(columns):
            layout += [fake, ID[f"<row_{r + 1}_col_{c + 1}>"]] + run
        layout += [10]
    if rows:
        layout += [10]
    layout += [fake, ID["<global-img>"]] + run + [fake]
    return layout, digits


# ---------------------------------------------------------------------------------------
# prompts: what the templates write, as ids
# ---------------------------------------------------------------------------------------

def text_ids(text):
    ids, rest = [], text
    while rest:
        for name, identifier in ID.items():
            if rest.startswith(name):
                ids.append(identifier)
                rest = rest[len(name):]
                break
        else:
            ids += list(rest[0].encode("utf-8"))
            rest = rest[1:]
    return ids


def phi_reply(messages, pictures):
    """messages: (role, text, number of pictures); pictures in order."""
    out, number = [], 0
    for role, text, count in messages:
        out.append(ID["<|im_start|>"])
        for _ in range(count):
            out += phi_rows(pictures[number]) + [10]
            number += 1
        out += text_ids(text) + [ID["<|im_end|>"]]
    return out + [END]


def idefics_reply(messages, pictures, longest=8):
    out, number = [], 0
    for role, text, count in messages:
        out.append(ID["<|im_start|>"])
        for _ in range(count):
            layout, digits = idefics_layout(pictures[number], longest=longest)
            number += 1
            values = iter(digits)
            out += [next(values) if token == IMAGE else token for token in layout]
        out += text_ids(text) + [ID["<|im_end|>"]]
    return out + [END]


# ---------------------------------------------------------------------------------------
# pictures and folders
# ---------------------------------------------------------------------------------------

RED, GREEN, BLUE, WHITE = (255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 255)
BLACK, YELLOW, CYAN, MAGENTA = (0, 0, 0), (255, 255, 0), (0, 255, 255), (255, 0, 255)


def blocks(columns, rows, colours_list, size=2):
    image = Image.new("RGB", (columns * size, rows * size))
    for index, colour in enumerate(colours_list):
        x, y = (index % columns) * size, (index // columns) * size
        image.paste(colour, (x, y, x + size, y + size))
    return image


def pictures():
    return {
        # two tiles side by side, not resized by the phi3v processor
        "wide": blocks(4, 2, [RED, GREEN, BLACK, YELLOW, BLUE, WHITE, CYAN, MAGENTA]),
        # taller than wide: handled on its side
        "tall": blocks(2, 4, [WHITE, BLACK, MAGENTA, GREEN, YELLOW, CYAN, RED, BLUE]),
        # three rows of pixels where four are wanted: padded with white
        "flat": blocks(4, 2, [RED, GREEN, BLUE, BLACK, BLUE, CYAN, MAGENTA, WHITE]).crop((0, 0, 8, 3)),
        "square": blocks(4, 4, [RED, RED, GREEN, GREEN, RED, RED, GREEN, GREEN,
                                BLUE, BLUE, WHITE, WHITE, BLUE, BLUE, WHITE, WHITE]),
        "red": Image.new("RGB", (4, 4), RED),
    }


def write(path, value):
    with open(path, "w", encoding="utf-8", newline="\n") as handle:
        handle.write(value)


def write_json(path, value):
    write(path, json.dumps(value, indent=1) + "\n")


def byte_characters():
    printable = list(range(0x21, 0x7F)) + list(range(0xA1, 0xAD)) + list(range(0xAE, 0x100))
    characters, extra = [], 0
    for byte in range(256):
        if byte in printable:
            characters.append(chr(byte))
        else:
            characters.append(chr(256 + extra))
            extra += 1
    return characters


def tokenizer_files(folder, template):
    vocabulary = {character: byte for byte, character in enumerate(byte_characters())}
    added = []
    for name, identifier in ID.items():
        vocabulary[name] = identifier
        added.append({"id": identifier, "content": name, "single_word": False, "lstrip": False, "rstrip": False,
                      "normalized": False, "special": True})
    byte_level = {"type": "ByteLevel", "add_prefix_space": False, "trim_offsets": False, "use_regex": False}
    tokenizer = {"version": "1.0", "truncation": None, "padding": None, "added_tokens": added, "normalizer": None,
                 "pre_tokenizer": byte_level, "post_processor": None, "decoder": byte_level,
                 "model": {"type": "BPE", "dropout": None, "unk_token": None, "continuing_subword_prefix": None,
                           "end_of_word_suffix": None, "fuse_unk": False, "byte_fallback": False, "vocab": vocabulary,
                           "merges": []}}
    write(os.path.join(folder, "tokenizer.json"), json.dumps(tokenizer, separators=(",", ":")) + "\n")
    write_json(os.path.join(folder, "tokenizer_config.json"), {"eos_token": "<|end_reply|>"})
    write(os.path.join(folder, "chat_template.jinja"), template)
    write_json(os.path.join(folder, "generation_config.json"), {"do_sample": False, "eos_token_id": [END]})


IDEFICS_TEMPLATE = ("{% for message in messages %}<|im_start|>{% if message.content is string %}{{ message.content }}"
                    "{% else %}{% for part in message.content %}{% if part.type == 'image' %}<image>{% else %}"
                    "{{ part.text }}{% endif %}{% endfor %}{% endif %}<|im_end|>{% endfor %}"
                    "{% if add_generation_prompt %}<|go|>{% endif %}")
PHI_TEMPLATE = ("{% for message in messages %}<|im_start|>{{ message.content }}<|im_end|>{% endfor %}"
                "{% if add_generation_prompt %}<|go|>{% endif %}")


def idefics_folder(name, longest):
    folder = os.path.join(HERE, name)
    os.makedirs(os.path.join(folder, "onnx"), exist_ok=True)
    tokenizer_files(folder, IDEFICS_TEMPLATE)
    write_json(os.path.join(folder, "config.json"), {
        "model_type": "idefics3", "image_token_id": IMAGE,
        "text_config": {"max_position_embeddings": CONTEXT, "num_attention_heads": 1, "hidden_size": WIDTH}})
    write_json(os.path.join(folder, "preprocessor_config.json"), {
        "image_processor_type": "Idefics3ImageProcessor", "do_resize": True, "size": {"longest_edge": longest},
        "resample": 1, "do_image_splitting": True, "max_image_size": {"longest_edge": 4}, "do_rescale": True,
        "rescale_factor": 1 / 255, "do_normalize": True, "image_mean": [0.5, 0.5, 0.5], "image_std": [0.5, 0.5, 0.5]})
    write_json(os.path.join(folder, "processor_config.json"), {"image_seq_len": 4, "processor_class": "Idefics3Processor"})
    onnx_folder = os.path.join(folder, "onnx")
    idefics_vision(os.path.join(onnx_folder, "vision_encoder.onnx"))
    embedding(os.path.join(onnx_folder, "embed_tokens.onnx"))
    decoder(os.path.join(onnx_folder, "decoder_model_merged.onnx"))
    return folder


def phi_folder():
    folder = os.path.join(HERE, "phi3v")
    os.makedirs(folder, exist_ok=True)
    tokenizer_files(folder, PHI_TEMPLATE)
    write_json(os.path.join(folder, "config.json"), {
        "model_type": "phi3_v", "max_position_embeddings": CONTEXT, "num_attention_heads": 1, "hidden_size": WIDTH,
        "img_processor": {"num_img_tokens": 4}})
    # the form onnxruntime-genai's exports have
    write_json(os.path.join(folder, "processor_config.json"), {"processor": {"name": "image_processing", "transforms": [
        {"operation": {"name": "phi3_image_transform", "type": "Phi3ImageTransform",
                       "attrs": {"num_crops": 4, "num_img_tokens": 4}}}]}})
    # the publisher cuts 336 pixel tiles; these pictures are a few pixels
    write_json(os.path.join(folder, "preprocessor_config.json"), {"crop_size": 4})
    write_json(os.path.join(folder, "genai_config.json"), {
        "model": {"context_length": CONTEXT, "eos_token_id": END, "pad_token_id": PAD, "type": "phi3v",
                  "decoder": {"filename": "decoder.onnx", "head_size": WIDTH, "num_key_value_heads": 1},
                  "embedding": {"filename": "embed.onnx"},
                  "vision": {"filename": "vision.onnx",
                             "inputs": {"pixel_values": "pixel_values", "image_sizes": "image_sizes"},
                             "outputs": {"visual_features": "visual_features"}}},
        "search": {"do_sample": False, "past_present_share_buffer": False}})
    phi_vision(os.path.join(folder, "vision.onnx"))
    embedding(os.path.join(folder, "embed.onnx"))
    decoder(os.path.join(folder, "decoder.onnx"))
    decoder(os.path.join(folder, "decoder_split.onnx"), split=True)

    # variants, chosen with a model description
    variants = {"vision_half": lambda p: phi_vision(p, half=True), "vision_short": lambda p: phi_vision(p, short=True),
                "vision_narrow": lambda p: phi_vision(p, width=3),
                "vision_nudged": lambda p: phi_vision(p, nudge=0.001), "embed_half": lambda p: embedding(p, half=True),
                "embed_takes": lambda p: embedding(p, features=True), "embed_wide": lambda p: embedding(p, width=5),
                "embed_swapped": lambda p: embedding(p, features=True, reverse=True),
                "embed_concat": lambda p: embedding(p, features=True, concat=True),
                "embed_project": lambda p: embedding(p, features=True, project=3),
                "embed_mixed": lambda p: embedding(p, features=True, mix=True),
                "vision_huge": lambda p: huge_vision(p, 1 << 21),
                "embed_scaled": lambda p: embedding(p, features=True, scale=2.0),
                "embed_scaled_swapped": lambda p: embedding(p, features=True, reverse=True, scale=2.0),
                "embed_extra": lambda p: embedding(p, extra_input="other"),
                # rows so wide that the native library's 2^28 numbers hold 256 of them
                "embed_room": lambda p: embedding(p, pad=1 << 20), "decoder_room": lambda p: decoder(p, room=1 << 20),
                "decoder_half": lambda p: decoder(p, half=True), "decoder_nocache": lambda p: decoder(p, cache=False),
                "decoder_past_only": lambda p: decoder(p, presents=False),
                "decoder_short_runs": lambda p: decoder(p, max_run=3),
                "decoder_gqa_short_runs": lambda p: decoder(p, gqa="graph", max_run=3),
                "decoder_gqa": lambda p: decoder(p, gqa="graph"),
                "decoder_gqa_function": lambda p: decoder(p, gqa="function")}
    for name, make in variants.items():
        make(os.path.join(folder, name + ".onnx"))
    ort_format(os.path.join(folder, "decoder_gqa.onnx"), os.path.join(folder, "decoder_gqa.ort"))
    # the decoder with the width of its embeddings left unsaid
    unsaid = onnx.load(os.path.join(folder, "decoder.onnx"))
    unsaid.graph.input[0].type.tensor_type.shape.dim[2].dim_param = "width"
    onnx.checker.check_model(unsaid)
    onnx.save(unsaid, os.path.join(folder, "decoder_anywidth.onnx"))

    def description(name, vision="vision", embed="embed", decode="decoder"):
        write_json(os.path.join(folder, name + ".json"), {"graphs": {
            "vision": vision + ".onnx", "embedding": embed + ".onnx", "decoder": decode + ".onnx"}})

    description("half_vision", vision="vision_half")
    description("half_embed", embed="embed_half")
    description("half_decoder", decode="decoder_half")
    description("half_all", vision="vision_half", embed="embed_half", decode="decoder_half")
    description("takes", embed="embed_takes")
    description("swapped", embed="embed_swapped")
    description("concat", embed="embed_concat")
    description("project", vision="vision_narrow", embed="embed_project")
    description("huge", vision="vision_huge")
    description("no_cache", decode="decoder_nocache")
    description("past_only", decode="decoder_past_only")
    description("short_runs", decode="decoder_short_runs")
    description("gqa_short_runs", decode="decoder_gqa_short_runs")
    description("nudged", vision="vision_nudged", embed="embed_half", decode="decoder_half")
    description("gqa", decode="decoder_gqa")
    description("gqa_function", decode="decoder_gqa_function")
    write_json(os.path.join(folder, "gqa_ort.json"), {"graphs": {
        "vision": "vision.onnx", "embedding": "embed.onnx", "decoder": "decoder_gqa.ort"}})
    description("short", vision="vision_short")
    description("narrow", vision="vision_narrow")
    description("wide_embed", embed="embed_wide")
    description("extra_embed", embed="embed_extra")
    description("room", embed="embed_room", decode="decoder_room")
    description("missing", vision="not_there")
    write_json(os.path.join(folder, "outside.json"), {"graphs": {
        "vision": "../phi3v/vision.onnx", "embedding": "embed.onnx", "decoder": "decoder.onnx"}})
    write_json(os.path.join(folder, "two_graphs.json"), {"graphs": {"vision": "vision.onnx", "decoder": "decoder.onnx"}})
    # a setting that would do nothing: beside the graphs, among them, and in place of them
    whole = {"vision": "vision.onnx", "embedding": "embed.onnx", "decoder": "decoder.onnx"}
    write_json(os.path.join(folder, "extra_setting.json"), {"graphs": whole, "image": {"size": [8, 8]}})
    write_json(os.path.join(folder, "extra_graph.json"), {"graphs": dict(whole, decodr="decoder.onnx")})
    write_json(os.path.join(folder, "no_graphs.json"), {"grahps": whole})
    return folder


def on_white(image):
    """a picture as the publishers' convert_to_rgb (transformers.image_transforms) gives it:
    anything transparent over white"""
    if "A" in image.getbands() or image.info.get("transparency") is not None:
        image = image.convert("RGBA")
        image = Image.alpha_composite(Image.new("RGBA", image.size, (255, 255, 255, 255)), image)
    return image.convert("RGB")


def transparent(folder):
    """pictures whose transparent pixels are black underneath, as a logo's often are: with the
    alpha dropped they would be black where a person sees white. By name, upright, on white"""
    across = np.kron(np.array([[0, 1, 2, 3], [3, 2, 1, 0]]), np.ones((4, 4), int)).astype(np.uint8)
    colours = np.array([[0, 0, 0, 0], [0, 0, 0, 128], [200, 40, 10, 255], [20, 180, 240, 77]], np.uint8)
    rgba = Image.fromarray(colours[across])
    # a quarter turn, so that what is flattened and what is turned have to agree
    exif = Image.Exif()
    exif[274] = 6
    rgba.save(os.path.join(folder, "clear.png"), exif=exif)
    rgba.save(os.path.join(folder, "webp.webp"), lossless=True, exact=True)
    paletted = Image.fromarray(across, "P")
    paletted.putpalette([0, 0, 0, 0, 0, 0, 200, 40, 10, 20, 180, 240])
    paletted.save(os.path.join(folder, "palette.png"), transparency=bytes([0, 128, 255, 77]))
    # one frame of GIF, whose transparency is one colour of its palette
    paletted.save(os.path.join(folder, "cleargif.gif"), transparency=0)
    levels = np.array([10, 90, 170, 250], np.uint8)
    Image.fromarray(levels[across]).save(os.path.join(folder, "keyed.png"), transparency=10)
    out = {}
    for name in ["clear.png", "webp.webp", "palette.png", "keyed.png", "cleargif.gif"]:
        seen = on_white(ImageOps.exif_transpose(Image.open(os.path.join(folder, name))))
        out[name.split(".")[0]] = seen
    # the two that would be black corners come out white
    assert out["keyed"].getpixel((0, 0)) == (255, 255, 255)
    assert out["palette"].getpixel((0, 0)) == (255, 255, 255)
    assert out["cleargif"].getpixel((0, 0)) == (255, 255, 255)
    return out


def headers(folder):
    """files that say a size and hold no pixels: a side of 40000 is refused from the header
    alone, and one of 32768 gets as far as the decoder"""
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    def png(width, height):
        return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))

    def jpeg(width, height):
        # a marker to step over, a fill byte, then a progressive frame
        comment = b"\xff\xfe" + struct.pack(">H", 6) + b"\xff\xc0\x00\x00"
        frame = b"\xff\xc2" + struct.pack(">HBHHB", 11, 8, height, width, 1) + b"\x01\x11\x00"
        return b"\xff\xd8" + comment + b"\xff" + frame

    def gif(width, height):
        return b"GIF89a" + struct.pack("<HH", width, height) + b"\x00\x00\x00"

    def webp(kind, data):
        body = b"WEBP" + kind + struct.pack("<I", len(data)) + data
        return b"RIFF" + struct.pack("<I", len(body)) + body

    def bmp(width, height):
        # a negative height: the rows run from the top
        return b"BM" + struct.pack("<IHHI", 54, 0, 0, 54) + struct.pack("<IiiHHIIiiII", 40, width, height, 1, 24,
                                                                        0, 0, 0, 0, 0, 0)

    def core_bmp(width, height):
        return b"BM" + struct.pack("<IHHI", 26, 0, 0, 26) + struct.pack("<IHHHH", 12, width, height, 1, 24)

    def tiff(width, height, order="<", kind=4):
        # one strip of gray, its bytes not there; the two sides as LONGs (4) or SHORTs (3)
        tags = [(256, kind, width), (257, kind, height), (258, 3, 8), (259, 3, 1), (262, 3, 1), (273, 4, 8),
                (277, 3, 1), (278, 4, height), (279, 4, width * height)]
        entries = b""
        for tag, of, value in tags:
            held = struct.pack(order + "HH", value, 0) if of == 3 else struct.pack(order + "I", value)
            entries += struct.pack(order + "HHI", tag, of, 1) + held
        mark = b"II" if order == "<" else b"MM"
        return mark + struct.pack(order + "HIH", 42, 8, len(tags)) + entries + bytes(4)

    def big_tiff(width, height, order="<"):
        # as tiff, in the 64-bit form: a LONG width and a LONG8 height
        tags = [(256, 4, width), (257, 16, height), (258, 3, 8), (259, 3, 1), (262, 3, 1), (273, 4, 8),
                (277, 3, 1), (278, 4, height), (279, 4, width * height)]
        entries = b""
        for tag, of, value in tags:
            held = struct.pack(order + {3: "H", 4: "I", 16: "Q"}[of], value)
            entries += struct.pack(order + "HHQ", tag, of, 1) + held + bytes(8 - len(held))
        mark = b"II" if order == "<" else b"MM"
        return mark + struct.pack(order + "HHHQQ", 43, 8, 0, 16, len(tags)) + entries + bytes(8)

    def j2k(width, height):
        # a JPEG 2000 codestream up to its SIZ marker; the picture starts at (10, 20) of its grid
        siz = struct.pack(">HHIIIIIIIIH", 41, 0, width + 10, height + 20, 10, 20, width + 10, height + 20, 0, 0, 1)
        return b"\xff\x4f\xff\x51" + siz + b"\x07\x01\x01"

    def jp2(width, height):
        def box(kind, data):
            return struct.pack(">I", len(data) + 8) + kind + data

        head = box(b"ihdr", struct.pack(">IIHBBBB", height, width, 1, 7, 7, 0, 0))
        # the codestream's box gives its length in eight bytes, as a box may
        stream = j2k(width, height)
        return (box(b"jP  ", b"\r\n\x87\n") + box(b"ftyp", b"jp2 \x00\x00\x00\x00jp2 ") + box(b"jp2h", head)
                + struct.pack(">I4sQ", 1, b"jp2c", len(stream) + 16) + stream)

    canvas = bytes(4) + (40000 - 1).to_bytes(3, "little") + (20 - 1).to_bytes(3, "little")
    files = {"huge.png": png(40000, 30), "huge.jpg": jpeg(30, 40000), "huge.gif": gif(40000, 40),
             "huge.webp": webp(b"VP8X", canvas), "limit.png": png(32768, 1),
             # under 16 MB of pixels, and refused all the same
             "huge.bmp": bmp(40000, 100), "huge_down.bmp": bmp(200, -40000), "huge_core.bmp": core_bmp(40000, 100),
             "huge.tif": tiff(200, 40000), "huge_be.tif": tiff(40000, 100, ">", 3),
             "limit.bmp": bmp(32768, -200), "limit.tif": tiff(32768, 1),
             "huge.pgm": b"P5\n# a comment with 1 2 in it\n40000 30\n255\n", "huge.ppm": b"P6 30\t40000 255\n",
             "huge.pam": b"P7\nDEPTH 3\nHEIGHT 20\nWIDTH 40000\nMAXVAL 255\nENDHDR\n",
             "huge.pfm": b"PF\n40000 50\n-1.0\n",
             "huge.ras": struct.pack(">IIIIIIII", 0x59a66a95, 40000, 60, 24, 0, 1, 0, 0),
             "huge.hdr": b"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 70 +X 40000\n",
             "huge.j2k": j2k(40000, 80), "huge.jp2": jp2(90, 40000),
             "huge_big.tif": big_tiff(40000, 110), "huge_big_be.tif": big_tiff(120, 40000, ">"),
             "limit.pgm": b"P5 32768 1 255\n"}
    for name, data in files.items():
        with open(os.path.join(folder, name), "wb") as handle:
            handle.write(data)
    picture = Image.new("RGB", (8, 4), (200, 40, 10))
    picture.save(os.path.join(folder, "real.bmp"))
    picture.save(os.path.join(folder, "real.tif"))


def unloadable(source, target):
    """source with a tensor of nine dimensions, always zero, added to its first output: a graph
    that DirectML cannot build and the CPU can, for the CPU retry."""
    model = onnx.load(os.path.join(HERE, source))
    graph = model.graph
    output = graph.output[0].name
    for old in graph.node:
        old.output[:] = ["rank9_plain" if o == output else o for o in old.output]
        old.input[:] = ["rank9_plain" if i == output else i for i in old.input]
    graph.node.extend([
        helper.make_node("Cast", [graph.input[0].name], ["rank9_numbers"], to=TensorProto.FLOAT),
        helper.make_node("ReduceSum", ["rank9_numbers"], ["rank9_total"], keepdims=0),
        helper.make_node("Reshape", ["rank9_total", "rank9_widen"], ["rank9_widened"]),
        helper.make_node("Relu", ["rank9_widened"], ["rank9_lit"]),
        helper.make_node("Reshape", ["rank9_lit", "rank9_narrow"], ["rank9_one"]),
        helper.make_node("Mul", ["rank9_one", "rank9_nothing"], ["rank9_zero"]),
        helper.make_node("Add", ["rank9_plain", "rank9_zero"], [output])])
    graph.initializer.extend([
        numpy_helper.from_array(np.ones(9, np.int64), "rank9_widen"),
        numpy_helper.from_array(np.zeros(0, np.int64), "rank9_narrow"),
        numpy_helper.from_array(np.zeros((), np.float32), "rank9_nothing")])
    onnx.checker.check_model(model)
    onnx.save(model, os.path.join(HERE, target))


def fallbacks():
    unloadable(os.path.join("idefics3", "onnx", "vision_encoder.onnx"), "rank9_vision.onnx")
    unloadable(os.path.join("idefics3", "onnx", "embed_tokens.onnx"), "rank9_embed.onnx")
    unloadable(os.path.join("idefics3", "onnx", "decoder_model_merged.onnx"), "rank9_decoder.onnx")
    unloadable(os.path.join("..", "decoder", "model.onnx"), "rank9_text.onnx")
    # for local_models_embedder.obs and local_models_text_classifier.obs
    bert = os.path.join("..", "bert")
    unloadable(os.path.join(bert, "tiny_bert.onnx"), os.path.join(bert, "rank9_bert.onnx"))
    one = os.path.join(bert, "classifier", "distilbert_cased")
    unloadable(os.path.join(one, "model.onnx"), os.path.join(one, "rank9.onnx"))


def main():
    shots = pictures()
    pictures_folder = os.path.join(HERE, "pictures")
    os.makedirs(pictures_folder, exist_ok=True)
    for name, image in shots.items():
        image.save(os.path.join(pictures_folder, name + ".png"))

    # a JPEG stored on its side, with the EXIF tag that says which way up it goes; blocks of
    # 8 pixels, JPEG's own, so it decodes to flat colours
    upright = blocks(4, 2, [CYAN, RED, BLACK, MAGENTA, BLUE, GREEN, WHITE, YELLOW], size=8)
    exif = Image.Exif()
    exif[274] = 6       # orientation: turn a quarter clockwise to see it
    exif_path = os.path.join(pictures_folder, "exif.jpg")
    upright.transpose(Image.ROTATE_90).save(exif_path, quality=100, subsampling=0, exif=exif)
    seen = ImageOps.exif_transpose(Image.open(exif_path)).convert("RGB")
    assert seen.size == upright.size

    idefics_folder("idefics3", 8)
    idefics_folder("idefics3_whole", 4)
    phi_folder()
    fallbacks()

    # a gray PNG of 16 bits a sample: Pillow's convert("RGB") clips it at 255, where the
    # high byte of each sample would give other pixels
    levels = np.array([[0, 100, 200, 255], [256, 1000, 40000, 65535]], np.uint16)
    deep_path = os.path.join(pictures_folder, "deep.png")
    Image.fromarray(np.kron(levels, np.ones((2, 2), np.uint16))).save(deep_path)
    # for the pixels only: its levels are no digits for the tiny decoder to read
    deep = {"deep": Image.open(deep_path).convert("RGB")}
    deep.update(transparent(pictures_folder))
    # strips so thin that the short side of the resized picture rounds down to nothing
    thin = blocks(4, 1, [RED, GREEN, BLUE, BLACK], size=10).crop((0, 0, 40, 1))
    for name, image in [("thin", thin), ("sliver", thin.transpose(Image.ROTATE_90))]:
        image.save(os.path.join(pictures_folder, name + ".png"))
        deep[name] = image
    headers(pictures_folder)

    def one(name):
        return [("user", "go?", 1)], [shots[name]]

    history = [("user", "a", 1), ("assistant", "b", 0), ("user", "c", 2)]
    expected = {"phi3v": {name: phi_reply(*one(name)) for name in shots},
                "phi3v_history": phi_reply(history, [shots["wide"], shots["red"], shots["tall"]]),
                "phi3v_text": phi_reply([("user", "hi", 0)], []),
                "idefics3": {name: idefics_reply(*one(name)) for name in ["wide", "tall", "square", "red"]},
                "idefics3_history": idefics_reply(history, [shots["wide"], shots["red"], shots["tall"]]),
                "idefics3_text": idefics_reply([("user", "hi", 0)], []),
                "idefics3_whole": {name: idefics_reply(*one(name), longest=4) for name in ["square", "red"]},
                "phi3v_exif": phi_reply([("user", "go?", 1)], [seen]),
                "idefics3_exif": idefics_reply([("user", "go?", 1)], [seen]),
                "phi3v_pixels": {name: phi_pixels({**shots, **deep}[name])
                                for name in ["wide", "tall", "flat", "deep", "clear", "webp", "palette", "keyed", "cleargif"]},
                "phi3v_sizes": {name: phi_size({**shots, **deep}[name])
                               for name in ["wide", "tall", "flat", "deep", "clear", "webp", "palette", "keyed", "cleargif"]},
                "idefics3_pixels": {name: idefics_pixels({**shots, **deep}[name])
                                  for name in ["wide", "tall", "deep", "clear", "webp", "palette", "keyed", "cleargif",
                                               "thin", "sliver"]}}
    write(os.path.join(HERE, "expected.json"), json.dumps(expected, separators=(",", ":")) + "\n")
    for key, value in expected.items():
        for name, ids in (value.items() if isinstance(value, dict) else [("", value)]):
            print(key, name, len(ids))


if __name__ == "__main__":
    main()
