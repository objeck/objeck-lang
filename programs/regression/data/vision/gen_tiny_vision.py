#!/usr/bin/env python3
"""Writes the tiny models, pictures and reference numbers that the local_models_vision_*.obs
tests run.

A real vision model is tens to hundreds of megabytes and the regression tree ships none.
What the tests need is graphs whose answer says what they were fed:

    identity.onnx     the input, flattened: with no activation a classifier's scores are the
                      tensor itself, in order
    means.onnx        each channel's mean, then the first and the last value of the input
    bytes.onnx        the means of a UINT8 input laid out [1, height, width, 3]
    embed.onnx        two outputs, "last_hidden_state" and "pooler_output" (the means)
    face_embed.onnx   the input, flattened: an aligned face's embedding is its pixels
    yolo.onnx         a YOLOv8 output whose first box is the white rectangle of the picture,
                      found by the graph in its input
    scrfd.onnx        the nine outputs of an SCRFD detector, its first face the white rectangle
    bad_*.onnx        graphs the task classes refuse

The reference numbers come from the code that the library has to agree with: Hugging Face's
image processors (their Pillow backend) and OpenCV.

    python gen_tiny_vision.py     # needs onnx, numpy, pillow 13 or later, transformers, opencv-python
"""

import io
import json
import os
import struct
import zlib

import numpy as np
import onnx
from onnx import TensorProto, helper, numpy_helper
from PIL import Image, ImageOps

HERE = os.path.dirname(os.path.abspath(__file__))


def path(*names):
    full = os.path.join(HERE, *names)
    os.makedirs(os.path.dirname(full), exist_ok=True)
    return full


def write_json(name, value):
    with open(path(name), "w", newline="\n") as out:
        json.dump(value, out, indent=1)
        out.write("\n")


def write_numbers(name, values):
    """One float32 a line, written so that reading it gives the same float32 back."""
    with open(path(name), "w", newline="\n") as out:
        for value in np.asarray(values, dtype=np.float32).ravel():
            out.write("%.9g\n" % value)


# ---------------------------------------------------------------------------- graphs
def value_info(name, shape, kind=TensorProto.FLOAT):
    return helper.make_tensor_value_info(name, kind, shape)


def save(name, nodes, inputs, outputs, constants=()):
    used = {i for n in nodes for i in n.input}
    graph = helper.make_graph(nodes, name, inputs, outputs,
                              [numpy_helper.from_array(v, n) for n, v in constants if n in used])
    model = helper.make_model(graph, opset_imports=[helper.make_opsetid("", 17)])
    model.ir_version = 8
    onnx.checker.check_model(model)
    onnx.save(model, path(name + ".onnx"))


def floats(*values):
    return np.array(values, dtype=np.float32)


def ints(*values):
    return np.array(values, dtype=np.int64)


def node(op, inputs, outputs, **attributes):
    return helper.make_node(op, inputs, outputs if isinstance(outputs, list) else [outputs], **attributes)


def identity(name, shape):
    save(name, [node("Flatten", ["pixel_values"], "logits", axis=1)],
         [value_info("pixel_values", shape)], [value_info("logits", ["batch", "n"])])


def typed_identity(name, kind):
    """The input back, as FP32, from a graph that takes FP16 or UINT8."""
    nodes = [
        node("Cast", ["pixel_values"], "float", to=TensorProto.FLOAT),
        node("Flatten", ["float"], "logits", axis=1),
    ]
    save(name, nodes, [value_info("pixel_values", ["batch", "channels", "height", "width"], kind)],
         [value_info("logits", ["batch", "n"])])


def means():
    nodes = [
        node("ReduceMean", ["pixel_values"], "means", axes=[2, 3], keepdims=0),
        node("Flatten", ["pixel_values"], "flat", axis=1),
        node("Gather", ["flat", "first"], "a", axis=1),
        node("Gather", ["flat", "last"], "b", axis=1),
        node("Concat", ["means", "a", "b"], "logits", axis=1),
    ]
    save("means", nodes, [value_info("pixel_values", ["batch", 3, 4, 4])],
         [value_info("logits", ["batch", 5])], [("first", ints(0)), ("last", ints(-1))])


def byte_means():
    nodes = [
        node("Cast", ["pixel_values"], "float", to=TensorProto.FLOAT),
        node("ReduceMean", ["float"], "logits", axes=[1, 2], keepdims=0),
    ]
    save("bytes", nodes, [value_info("pixel_values", ["batch", "h", "w", 3], TensorProto.UINT8)],
         [value_info("logits", ["batch", 3])])


def embed():
    nodes = [
        node("ReduceMean", ["pixel_values"], "pooled", axes=[2, 3], keepdims=0),
        node("Unsqueeze", ["pooled", "one"], "once"),
        node("Mul", ["once", "triple"], "thrice"),
        node("Concat", ["once", "thrice"], "hidden", axis=1),
    ]
    save("embed", nodes, [value_info("pixel_values", ["batch", 3, "h", "w"])],
         [value_info("hidden", ["batch", 2, 3]), value_info("pooled", ["batch", 3])],
         [("one", ints(1)), ("triple", floats(3))])
    # the names a Hugging Face export gives them
    model = onnx.load(path("embed.onnx"))
    names = {"hidden": "last_hidden_state", "pooled": "pooler_output"}
    for n in model.graph.node:
        n.input[:] = [names.get(i, i) for i in n.input]
        n.output[:] = [names.get(o, o) for o in n.output]
    for o in model.graph.output:
        o.name = names.get(o.name, o.name)
    onnx.checker.check_model(model)
    onnx.save(model, path("embed.onnx"))


def constant(name, value, input_name="pixel_values", side=4):
    """A graph that answers 'value' whatever it is fed."""
    value = np.asarray(value, dtype=np.float32)
    nodes = [
        node("ReduceMean", [input_name], "seen", keepdims=0),
        node("Mul", ["seen", "nothing"], "none"),
        node("Add", ["value", "none"], "logits"),
    ]
    save(name, nodes, [value_info(input_name, [1, 3, side, side])],
         [value_info("logits", list(value.shape))], [("nothing", floats(0).reshape(())), ("value", value)])


def few_candidates():
    """A YOLOv8 output of 80 classes and only six candidates, [1, 84, 6]: fewer candidates than
    a candidate has numbers. One object, class 7, in the middle of the 32x32 input; the other
    candidates score nothing."""
    across = np.zeros((1, 84, 6), dtype=np.float32)
    for k in range(6):
        across[0, 0:4, k] = [4 + 4 * k, 6, 4, 4]
    across[0, 0:4, 0] = [16, 16, 8, 6]
    across[0, 4 + 7, 0] = 0.9
    constant("yolo_few", across, "images", 32)


def either_way():
    """[1, 84, 6] again, its last two candidates all 0: read the other way round, as 84
    candidates of 2 classes, every score is 0, so the numbers do not say which way is right."""
    across = np.zeros((1, 84, 6), dtype=np.float32)
    across[0, 0:4, 0] = [16, 16, 8, 6]
    across[0, 4 + 7, 0] = 0.9
    constant("yolo_either", across, "images", 32)


def old_sessions():
    """For API.Onnx's deprecated ResNetSession and YoloSession: logits whose first one is above
    every probability, and a YOLO head of two boxes with their classes' probabilities."""
    constant("session_resnet", [[2.0, 5.0, 1.0]], "data", 8)
    typed("session_resnet_fp16", [[[2.0, 5.0, 1.0]]], TensorProto.FLOAT16, "data", 8)
    typed("session_resnet_fp64", [[[2.0, 5.0, 1.0]]], TensorProto.DOUBLE, "data", 8)
    typed("session_resnet_empty", [np.zeros((1, 0))], TensorProto.FLOAT, "data", 8)
    head = np.zeros((1, 6, 8), dtype=np.float32)
    head[0, :, 0] = [10, 10, 6, 6, 0.9, 0.0]
    head[0, :, 1] = [22, 22, 6, 6, 0.1, 0.0]
    constant("session_yolo", head, "images", 32)
    typed("session_yolo_fp16", [head], TensorProto.FLOAT16, "images", 32)
    # what YoloSession refuses: numbers it does not read, and shapes without a box's four
    # numbers and a class's score
    typed("session_yolo_fp64", [head], TensorProto.DOUBLE, "images", 32)
    typed("session_yolo_two", [head[:, :, :2]], TensorProto.FLOAT, "images", 32)
    typed("session_yolo_four", [head[:, :4, :]], TensorProto.FLOAT, "images", 32)
    typed("session_yolo_flat", [head[0]], TensorProto.FLOAT, "images", 32)
    typed("session_yolo_batch", [np.concatenate([head, head])], TensorProto.FLOAT, "images", 32)


def names_classes(name, names):
    """The "names" metadata an Ultralytics or a YOLOv5 export carries."""
    model = onnx.load(path(name + ".onnx"))
    helper.set_model_props(model, {"names": names})
    onnx.save(model, path(name + ".onnx"))


def old_heads():
    """YOLO heads of one box for YoloSession, whose callers name fewer or more classes than the
    model has."""
    def head(*scores):
        values = np.zeros((1, 4 + len(scores), 8), dtype=np.float32)
        values[0, :, 0] = [10, 10, 6, 6, *scores]
        return values

    # three classes, the third found
    constant("session_yolo_classes", head(0.1, 0.2, 0.9), "images", 32)
    # two classes, which the model says, the second found: not a class and objectness
    constant("session_yolo_named", head(0.0, 0.9), "images", 32)
    names_classes("session_yolo_named", "{0: 'a', 1: \"b: c's\"}")
    # objectness 0.8 and one class of 0.5, as YOLOv5 gives them, with and without its names
    constant("session_yolo_v5", head(0.8, 0.5), "images", 32)
    constant("session_yolo_v5_named", head(0.8, 0.5), "images", 32)
    names_classes("session_yolo_v5_named", "{0: 'square'}")


def old_wide_heads():
    """A head with fewer candidates than a candidate has numbers: 20 classes and 8 candidates,
    as an 80 class export of 32 x 32 has 84 numbers and 21 candidates."""
    names = "{%s}" % ", ".join("%d: 'c%d'" % (i, i) for i in range(20))
    head = np.zeros((1, 24, 8), dtype=np.float32)
    head[0, :4, 0] = [10, 10, 6, 6]
    head[0, 4 + 17, 0] = 0.9
    for name, values in (("session_yolo_wide", head), ("session_yolo_wide_turned", head.transpose(0, 2, 1))):
        constant(name, values, "images", 32)
        names_classes(name, names)


def suppressed_heads():
    """Outputs of an end-to-end or NMS export, [1, boxes, 6]: two corners, a score and a class
    number. As many columns as a raw head of two classes turned round has."""
    def rows(*found):
        # an export pads to the boxes it may give (300), with rows of zeros
        values = np.zeros((1, 8, 6), dtype=np.float32)
        for row, numbers in enumerate(found):
            values[0, row, :] = numbers
        return values

    two = rows([4, 4, 20, 20, 0.9, 1], [2, 2, 10, 10, 0.6, 0])
    many = rows([10, 12, 20, 30, 0.9, 3])
    empty = np.zeros((1, 8, 6), dtype=np.float32)
    one = np.asarray([[[4, 4, 20, 20, 0.9, 0]]], dtype=np.float32)
    names = "{%s}" % ", ".join("%d: 'c%d'" % (i, i) for i in range(80))
    for name, values in (("yolo_nms", two), ("yolo_nms_many", many), ("yolo_nms_empty", empty),
                         ("yolo_nms_one", one)):
        constant(name, values, "images", 32)
    constant("session_yolo_nms_named", two, "images", 32)
    names_classes("session_yolo_nms_named", "{0: 'square', 1: 'other'}")
    constant("session_yolo_nms_many", many, "images", 32)
    names_classes("session_yolo_nms_many", names)

    image = dict(PLAIN, scale=1.0 / 255.0, size=[32, 32], resize="stretch")

    def described(name, model, labels=None):
        description = {"task": "object-detection", "model": model + ".onnx", "decoder": "yolo-v8",
                       "image": image}
        if labels:
            description["labels"] = labels
        write_json(name + ".json", description)

    described("yolo_nms", "yolo_nms", ["square", "other"])
    described("yolo_nms_bare", "yolo_nms")
    described("yolo_nms_many", "yolo_nms_many", ["person"])
    described("yolo_nms_empty", "yolo_nms_empty", ["square", "other"])
    described("yolo_nms_one", "yolo_nms_one", ["square", "other"])

    # raw heads that must still be read: a turned one in which the second class is nowhere, and
    # YOLOv5's of one class turned round
    seen_once = np.zeros((1, 8, 6), dtype=np.float32)
    seen_once[0, 0, :] = [20, 20, 6, 6, 0.9, 0]
    constant("yolo_rows_one", seen_once, "images", 32)
    described("yolo_rows_one", "yolo_rows_one", ["square", "other"])
    v5 = np.zeros((1, 8, 6), dtype=np.float32)
    v5[0, 0, :] = [10, 10, 6, 6, 0.8, 0.5]
    constant("session_yolo_v5_rows", v5, "images", 32)

    # three classes, the third found, for a description that names one or five
    three = np.zeros((1, 7, 8), dtype=np.float32)
    # (every candidate has a box, as in a real head, so only one way round reads as scores)
    three[0, :4, :] = np.asarray([16, 16, 8, 6], dtype=np.float32)[:, None]
    three[0, 4:, 0] = [0.1, 0.2, 0.9]
    constant("yolo_three", three, "images", 32)
    described("yolo_three_one", "yolo_three", ["square"])
    described("yolo_three_five", "yolo_three", ["a", "b", "c", "d", "e"])
    described("yolo_few_one", "yolo_few", ["person"])


def sized_descriptions():
    """A "size" the description gives where the preprocessor resizes by the shortest edge, or
    not at all."""
    write_json("sized_cropped.json", {"activation": "none", "image": {"size": [8, 8]}})
    write_json("sized_as_crop.json", {"activation": "none", "image": {"size": [4, 4]}})
    write_json("sized_edge.json", {"model": "fixed.onnx", "activation": "none",
                                   "image": dict(PLAIN, resize="shortest-edge", shortest_edge=4, size=[8, 8])})


def old_vision_types():
    """Phi3VisionSession with each pairing of FP32 and FP16 in its image tower and text
    embedding. The decoder's next token is 3 where it is given the image, else 2."""
    features = np.zeros((1, 2, 3), dtype=np.float32)
    features[0, 0, 2] = 5
    size = [1, 17, 3, 336, 336]
    for name, kind in (("session_phi3v_seen", TensorProto.FLOAT), ("session_phi3v_seen_fp16", TensorProto.FLOAT16),
                       ("session_phi3v_seen_fp64", TensorProto.DOUBLE)):
        save(name, [node("Cast", ["features"], "visual_features", to=kind)],
             [value_info("pixel_values", size), value_info("image_sizes", [1, 2], TensorProto.INT64)],
             [value_info("visual_features", [1, 2, 3], kind)], [("features", features)])
    # FP16 holds 1.0007 as 1.0009765625, rounded to the nearest, and as 1 cut off
    near = np.zeros((1, 2, 3), dtype=np.float32)
    near[0, 0, 2] = 1.0007
    save("session_phi3v_seen_round", [node("Identity", ["features"], "visual_features")],
         [value_info("pixel_values", size), value_info("image_sizes", [1, 2], TensorProto.INT64)],
         [value_info("visual_features", [1, 2, 3])], [("features", near)])
    for name, batch, rank4 in (("session_phi3v_looks_rank4", 1, True), ("session_phi3v_looks_batch", 2, False)):
        nodes = [node("MatMul", ["inputs_embeds", "weights"], "weighed"),
                 node("Add", ["weighed", "bias"], "one")]
        if rank4:
            nodes.append(node("Unsqueeze", ["one", "last"], "logits"))
            shape, constants = [1, "sequence", 4, 1], [("last", ints(3))]
        else:
            nodes.append(node("Concat", ["one", "one"], "logits", axis=0))
            shape, constants = [batch, "sequence", 4], []
        save(name, nodes, [value_info("inputs_embeds", [1, "sequence", 3])], [value_info("logits", shape)],
             [("weights", np.zeros((3, 4), dtype=np.float32)), ("bias", floats(0, 0, 1, 0))] + constants)
    save("session_phi3v_embed_fp16", [node("Cast", ["input_ids"], "ids", to=TensorProto.FLOAT),
                                      node("Unsqueeze", ["ids", "two"], "column"),
                                      node("Mul", ["column", "none"], "zeros"),
                                      node("Cast", ["zeros"], "inputs_embeds", to=TensorProto.FLOAT16)],
         [value_info("input_ids", [1, "sequence"], TensorProto.INT64)],
         [value_info("inputs_embeds", [1, "sequence", 3], TensorProto.FLOAT16)],
         [("two", ints(2)), ("none", floats(0, 0, 0))])
    weights = np.zeros((3, 4), dtype=np.float32)
    weights[2, 3] = 1
    for name, kind in (("session_phi3v_looks", TensorProto.FLOAT), ("session_phi3v_looks_fp16", TensorProto.FLOAT16)):
        # every token's logits are of the largest of all the embeddings
        save(name, [node("Cast", ["inputs_embeds"], "wide", to=TensorProto.FLOAT),
                    node("ReduceMax", ["wide"], "most", axes=[1], keepdims=1),
                    node("Mul", ["wide", "nothing"], "none"),
                    node("Add", ["none", "most"], "every"),
                    node("MatMul", ["every", "weights"], "weighed"),
                    node("Add", ["weighed", "bias"], "logits")],
             [value_info("inputs_embeds", [1, "sequence", 3], kind)], [value_info("logits", [1, "sequence", 4])],
             [("nothing", floats(0).reshape(())), ("weights", weights), ("bias", floats(0, 0, 1, 0))])


def old_vision_pixels():
    """An FP16 image tower that answers only where a pixel was rounded to the nearest FP16
    value, not cut off: the blue of the first local crop's first pixel, whose picture is gray 40
    there, is -0.911417 in FP32, which rounds to -0.91162109375 and is cut to -0.9111328125."""
    size = [1, 17, 3, 336, 336]
    features = np.zeros((1, 2, 3), dtype=np.float32)
    features[0, 0, 2] = 5
    first = 3 * 336 * 336 + 2 * 336 * 336
    save("session_phi3v_pixels_fp16", [node("Flatten", ["pixel_values"], "flat", axis=1),
                                       node("Gather", ["flat", "first"], "pixel", axis=1),
                                       node("Cast", ["pixel"], "wide", to=TensorProto.FLOAT),
                                       node("Equal", ["wide", "rounded"], "same"),
                                       node("Cast", ["same"], "one", to=TensorProto.FLOAT),
                                       node("Mul", ["features", "one"], "visual_features")],
         [value_info("pixel_values", size, TensorProto.FLOAT16), value_info("image_sizes", [1, 2], TensorProto.INT64)],
         [value_info("visual_features", [1, 2, 3])],
         [("first", ints(first)), ("rounded", floats(-0.91162109375).reshape(())), ("features", features)])


def unfinite_detections():
    """Detectors with a NaN or an infinite number where a score or a box is."""
    for name, spoiled in (("session_yolo_nan", (4, np.nan)), ("session_yolo_inf", (4, np.inf)),
                          ("session_yolo_inf_box", (2, np.inf))):
        head = np.zeros((1, 6, 8), dtype=np.float32)
        head[0, :, 0] = [16, 16, 8, 8, 0.9, 0.0]
        head[0, spoiled[0], 0] = spoiled[1]
        constant(name, head, "images", 32)
    for name, kind, value in (("session_face_nan", "score", np.nan), ("session_face_inf_box", "box", np.inf)):
        unfinite_face(name, 0.9, kind, value)


def unfinite_face(name, score, kind, value):
    """SCRFD's nine outputs for the 640 x 640 the session makes, each stride with two anchors a
    cell: 'value' where the first anchor's 'kind' starts, else a face of 'score' there."""
    outputs, constants, nodes = [], [], [node("ReduceMean", ["input.1"], "seen", keepdims=0),
                                         node("Mul", ["seen", "nothing"], "none")]
    constants.append(("nothing", floats(0).reshape(())))
    for stride, count in ((8, 12800), (16, 3200), (32, 800)):
        for part, columns in (("score", 1), ("box", 4), ("mark", 10)):
            out = "out_%s%d" % (part, stride)
            # the first anchor's row, then zeros that the graph makes, to keep the file small
            first = np.zeros((1, columns), dtype=np.float32)
            if stride == 8:
                if part == "score":
                    first[0, 0] = score
                elif part == "box":
                    first[0] = 1
                if part == kind:
                    first[0, 0] = value
            constants += [(out + "_first", first), (out + "_rest", ints(count - 1, columns))]
            nodes += [node("ConstantOfShape", [out + "_rest"], out + "_zeros"),
                      node("Concat", [out + "_first", out + "_zeros"], out + "_values", axis=0),
                      node("Add", [out + "_values", "none"], out)]
            outputs.append(value_info(out, [count, columns]))
    save(name, nodes, [value_info("input.1", [1, 3, 640, 640])], outputs, constants)


def unfinite_below_threshold():
    """A NaN box or a -Inf score of a candidate that no threshold would keep: it is a broken
    export's all the same, and a detector of such numbers must not answer that it found nothing.
    An infinite box there is let pass by the YOLO decoders (a size taken through exp() can
    overflow for background), beside one good box."""
    def head(*rows):
        values = np.zeros((1, 6, 8), dtype=np.float32)
        for column, numbers in enumerate(rows):
            values[0, :, column] = numbers
        return values

    constant("session_yolo_nan_low", head([np.nan, 16, 8, 8, 0.1, 0.0]), "images", 32)
    constant("session_yolo_neg_inf", head([16, 16, 8, 8, -np.inf, 0.0]), "images", 32)
    constant("session_yolo_inf_box_low", head([16, 16, 8, 8, 0.9, 0.0], [16, 16, np.inf, 8, 0.1, 0.0]),
             "images", 32)
    unfinite_face("session_face_nan_low", 0.1, "box", np.nan)
    unfinite_face("session_face_neg_inf", 0.9, "score", -np.inf)

    image = dict(PLAIN, scale=1.0 / 255.0, size=[32, 32], resize="stretch")
    for name in ("nan_low", "inf_box_low"):
        write_json("yolo_%s.json" % name, {"task": "object-detection", "model": "session_yolo_%s.onnx" % name,
                                           "decoder": "yolo-v8", "image": image,
                                           "labels": ["square", "other"]})
    for name in ("nan_low", "neg_inf"):
        write_json("scrfd_%s.json" % name, {"task": "face-detection", "model": "session_face_%s.onnx" % name,
                                            "decoder": "scrfd", "image": dict(image, size=[640, 640])})


def typed(name, values, kind, input_name, side):
    """A graph that answers 'values', one output each and as 'kind', whatever it is fed."""
    nodes = [
        node("ReduceMean", [input_name], "seen", keepdims=0),
        node("Mul", ["seen", "nothing"], "none"),
    ]
    constants = [("nothing", floats(0).reshape(()))]
    outputs = []
    for i, value in enumerate(values):
        value = np.asarray(value, dtype=np.float32)
        constants.append(("value%d" % i, value))
        nodes.append(node("Add", ["value%d" % i, "none"], "sum%d" % i))
        nodes.append(node("Cast", ["sum%d" % i], "out%d" % i, to=kind))
        outputs.append(value_info("out%d" % i, list(value.shape), kind))
    save(name, nodes, [value_info(input_name, [1, 3, side, side])], outputs, constants)


def old_faces():
    """For API.Onnx's deprecated FaceSession, whose detector is fed 640 x 640: SCRFD's nine
    outputs with one face at the first anchor of stride 8, in scene.png (64 x 48, a tenth of the
    input, 80 rows down) at 8,8 24x16, and a recognizer whose embedding is 3, 4, 0, 0."""
    nodes = [
        node("ReduceMean", ["input.1"], "seen", keepdims=0),
        node("Mul", ["seen", "nothing"], "none"),
    ]
    # distances from the anchor in strides of 8: a negative one reaches to the other side
    first = {"score": [0.9], "box": [-10, -20, 40, 40],
             "mark": [20, 25, 30, 25, 25, 30, 21, 35, 29, 35]}
    constants = [("nothing", floats(0).reshape(()))]
    outputs = {}
    for stride, count in zip((8, 16, 32), (12800, 3200, 800)):
        for kind, row in first.items():
            out = "%s%d" % (kind, stride)
            head = np.array([row], dtype=np.float32) * (1.0 if stride == 8 else 0.0)
            constants += [(out + "_first", head), (out + "_rest", ints(count - 1, len(row)))]
            nodes += [
                node("ConstantOfShape", [out + "_rest"], out + "_zero"),
                node("Concat", [out + "_first", out + "_zero"], out + "_all", axis=0),
                node("Add", [out + "_all", "none"], out),
            ]
            outputs[out] = [count, len(row)]
    for name, kind in (("session_face", TensorProto.FLOAT), ("session_face_fp16", TensorProto.FLOAT16),
                       ("session_face_fp64", TensorProto.DOUBLE)):
        cast = [node("Cast", [out], out + "_as", to=kind) for out in outputs]
        save(name, nodes + cast, [value_info("input.1", [1, 3, 640, 640])],
             [value_info(out + "_as", shape, kind) for out, shape in outputs.items()], constants)
    # and a detector with a second face, at the anchor 20 cells to the right of the first: in
    # scene.png's coordinates at 40,8 16x16
    second = {"score": [0.8], "box": [-30, -20, 50, 40],
              "mark": [35, 25, 45, 25, 40, 30, 36, 35, 44, 35]}
    nodes = [nodes[0], nodes[1]]
    constants = [("nothing", floats(0).reshape(()))]
    two = {}
    for stride, count in zip((8, 16, 32), (12800, 3200, 800)):
        for kind, row in first.items():
            out = "%s%d" % (kind, stride)
            head = np.zeros((41, len(row)), dtype=np.float32)
            if stride == 8:
                head[0] = row
                head[40] = second[kind]
            constants += [(out + "_first", head), (out + "_rest", ints(count - 41, len(row)))]
            nodes += [
                node("ConstantOfShape", [out + "_rest"], out + "_zero"),
                node("Concat", [out + "_first", out + "_zero"], out + "_all", axis=0),
                node("Add", [out + "_all", "none"], out),
            ]
            two[out] = [count, len(row)]
    save("session_face_two", nodes, [value_info("input.1", [1, 3, 640, 640])],
         [value_info(out, shape) for out, shape in two.items()], constants)
    for name, kind in (("session_arc", TensorProto.FLOAT), ("session_arc_fp16", TensorProto.FLOAT16),
                       ("session_arc_fp64", TensorProto.DOUBLE)):
        typed(name, [face_numbers(512, 3.0, 4.0)], kind, "input.1", 112)
    # a recognizer of another kind: it takes the same picture and gives 128 numbers
    typed("session_arc_128", [face_numbers(128, 3.0, 4.0)], TensorProto.FLOAT, "input.1", 112)


def face_numbers(count, *first):
    """[1, count] numbers, the given ones and zeros"""
    numbers = np.zeros((1, count), dtype=np.float32)
    numbers[0, :len(first)] = first
    return numbers


def old_segmenter():
    """For API.Onnx's deprecated DeepLabSession: three classes over 4 x 4, class 1 everywhere
    but the top left pixel, which is class 2."""
    logits = np.zeros((1, 3, 4, 4), dtype=np.float32)
    logits[0, 1] = 1.0
    logits[0, 2, 0, 0] = 5.0
    for name, values, kind in (("session_deeplab", logits, TensorProto.FLOAT),
                               ("session_deeplab_fp16", logits, TensorProto.FLOAT16),
                               ("session_deeplab_fp64", logits, TensorProto.DOUBLE),
                               ("session_deeplab_empty", logits[:, :0], TensorProto.FLOAT),
                               ("session_deeplab_flat", logits[0], TensorProto.FLOAT),
                               ("session_deeplab_batch", np.concatenate([logits, logits]), TensorProto.FLOAT)):
        typed(name, [values], kind, "pixel_values", 4)


def old_pose():
    """For API.Onnx's deprecated OpenPoseSession, fed 32 x 32: 19 heatmaps of 8 x 8, the first
    point at 2,3 and the second at 5,3."""
    maps = np.zeros((1, 19, 8, 8), dtype=np.float32)
    maps[0, 0, 3, 2] = 0.9
    maps[0, 1, 3, 5] = 0.8
    for name, values, kind in (("session_openpose", maps, TensorProto.FLOAT),
                               ("session_openpose_fp16", maps, TensorProto.FLOAT16),
                               ("session_openpose_fp64", maps, TensorProto.DOUBLE),
                               ("session_openpose_small", maps[:, :, :4, :4], TensorProto.FLOAT)):
        typed(name, [values], kind, "pixel_values", 32)


def old_unfinite():
    """For API.Onnx's deprecated sessions, outputs that hold a NaN or an infinity, and a DeepLab
    output laid out channels last (old_segmenter's numbers)."""
    for name, spoiled in (("session_resnet_nan", np.nan), ("session_resnet_inf", np.inf)):
        typed(name, [[[2.0, spoiled, 1.0]]], TensorProto.FLOAT, "pixel_values", 8)
    logits = np.zeros((1, 3, 4, 4), dtype=np.float32)
    logits[0, 1] = 1.0
    logits[0, 2, 0, 0] = 5.0
    typed("session_deeplab_last", [logits.transpose(0, 2, 3, 1)], TensorProto.FLOAT, "pixel_values", 4)
    logits[0, 0, 1, 1] = np.nan
    typed("session_deeplab_nan", [logits], TensorProto.FLOAT, "pixel_values", 4)
    maps = np.zeros((1, 19, 8, 8), dtype=np.float32)
    maps[0, 0, 3, 2] = 0.9
    maps[0, 1, 3, 5] = np.nan
    typed("session_openpose_nan", [maps], TensorProto.FLOAT, "pixel_values", 32)
    typed("session_arc_nan", [face_numbers(512, 3.0, np.nan)], TensorProto.FLOAT, "input.1", 112)


def old_generator():
    """For API.Onnx's deprecated Phi3Session: one layer of past and present key and value, and
    logits whose largest is token 2 of 4."""
    def graph(name, logits_kind, present_kind, heads=1, width=2):
        zero = numpy_helper.from_array(np.zeros(1, dtype=helper.tensor_dtype_to_np_dtype(present_kind)))
        nodes = [
            node("Shape", ["input_ids"], "ids_shape"),
            node("Concat", ["ids_shape", "vocabulary"], "logits_shape", axis=0),
            node("ConstantOfShape", ["logits_shape"], "zeros"),
            node("Add", ["zeros", "third"], "scores"),
            node("Cast", ["scores"], "logits", to=logits_kind),
            node("Gather", ["ids_shape", "one"], "new", axis=0),
            node("Shape", ["past_key_values.0.key"], "past_shape"),
            node("Gather", ["past_shape", "two"], "old", axis=0),
            node("Add", ["new", "old"], "total"),
            node("Concat", ["batch_heads", "total", "width"], "present_shape", axis=0),
            node("ConstantOfShape", ["present_shape"], "present.0.key", value=zero),
            node("ConstantOfShape", ["present_shape"], "present.0.value", value=zero),
        ]
        constants = [("vocabulary", ints(4)), ("third", floats(0, 0, 1, 0)), ("one", ints(1)),
                     ("two", ints(2)), ("batch_heads", ints(1, heads)), ("width", ints(width))]
        past = [value_info("past_key_values.0." + part, [1, 1, "past", 2]) for part in ("key", "value")]
        present = [value_info("present.0." + part, [1, heads, "total", width], present_kind)
                   for part in ("key", "value")]
        save(name, nodes, [value_info("input_ids", [1, "sequence"], TensorProto.INT64)] + past,
             [value_info("logits", [1, "sequence", 4], logits_kind)] + present, constants)

    graph("session_slm", TensorProto.FLOAT, TensorProto.FLOAT)
    graph("session_slm_int", TensorProto.INT32, TensorProto.FLOAT)
    # a present key that is not of the past's type, or not of its shape
    graph("session_slm_present", TensorProto.FLOAT, TensorProto.FLOAT16)
    graph("session_slm_heads", TensorProto.FLOAT, TensorProto.FLOAT, heads=2)
    # as many numbers as the past's shape holds, laid out another way: heads and width turned round
    graph("session_slm_turned", TensorProto.FLOAT, TensorProto.FLOAT, heads=2, width=1)
    # a present value shorter than its key: the past's length, not the past's and the new ids'
    model = onnx.load(path("session_slm.onnx"))
    for old in model.graph.node:
        if old.output[0] == "present.0.value":
            old.input[0] = "short_shape"
    model.graph.node.append(node("Concat", ["batch_heads", "old", "width"], "short_shape", axis=0))
    nodes = list(model.graph.node)
    nodes.insert(len(nodes) - 2, nodes.pop())
    del model.graph.node[:]
    model.graph.node.extend(nodes)
    model.graph.output[2].type.tensor_type.shape.dim[2].dim_param = "past"
    onnx.checker.check_model(model)
    onnx.save(model, path("session_slm_value.onnx"))


def old_vision():
    """For API.Onnx's Phi3VisionSession: an image tower that answers 'features' for any picture,
    a text embedding that answers zeros, and a decoder whose next token is 2."""
    size = [1, 17, 3, 336, 336]
    for name, features in (("session_phi3v", np.zeros((1, 2, 3), dtype=np.float32)),
                           ("session_phi3v_flat", np.zeros((2, 3), dtype=np.float32)),
                           ("session_phi3v_batch", np.zeros((2, 2, 3), dtype=np.float32)),
                           # a hidden size under and over the text embedding's 3
                           ("session_phi3v_narrow", np.zeros((1, 2, 2), dtype=np.float32)),
                           ("session_phi3v_wide", np.zeros((1, 2, 64), dtype=np.float32))):
        save(name, [node("Identity", ["features"], "visual_features")],
             [value_info("pixel_values", size), value_info("image_sizes", [1, 2], TensorProto.INT64)],
             [value_info("visual_features", list(features.shape))], [("features", features)])
    save("session_phi3v_embed", [node("Cast", ["input_ids"], "ids", to=TensorProto.FLOAT),
                                 node("Unsqueeze", ["ids", "two"], "column"),
                                 node("Mul", ["column", "none"], "inputs_embeds")],
         [value_info("input_ids", [1, "sequence"], TensorProto.INT64)],
         [value_info("inputs_embeds", [1, "sequence", 3])], [("two", ints(2)), ("none", floats(0, 0, 0))])
    # one token's embedding, however many it is asked for
    save("session_phi3v_embed_short", [node("Identity", ["one"], "inputs_embeds")],
         [value_info("input_ids", [1, "sequence"], TensorProto.INT64)],
         [value_info("inputs_embeds", [1, 1, 3])], [("one", np.zeros((1, 1, 3), dtype=np.float32))])
    # logits it cannot read, and a vocabulary that is gone by the second token
    save("session_phi3v_decoder_int", [node("MatMul", ["inputs_embeds", "weights"], "weighed"),
                                       node("Cast", ["weighed"], "logits", to=TensorProto.INT32)],
         [value_info("inputs_embeds", [1, "sequence", 3])],
         [value_info("logits", [1, "sequence", 4], TensorProto.INT32)],
         [("weights", np.zeros((3, 4), dtype=np.float32))])
    # the prompt is four tokens: a vocabulary of 5 - tokens is one number, then none
    save("session_phi3v_decoder_gone", [node("MatMul", ["inputs_embeds", "weights"], "weighed"),
                                        node("Shape", ["inputs_embeds"], "shape"),
                                        node("Gather", ["shape", "one"], "tokens"),
                                        node("Sub", ["five", "tokens"], "left"),
                                        node("Slice", ["weighed", "zero", "left", "two"], "logits")],
         [value_info("inputs_embeds", [1, "sequence", 3])],
         [value_info("logits", [1, "sequence", "vocabulary"])],
         [("weights", np.zeros((3, 4), dtype=np.float32)), ("one", ints(1)), ("five", ints(5)),
          ("zero", ints(0)), ("two", ints(2))])
    save("session_phi3v_decoder", [node("MatMul", ["inputs_embeds", "weights"], "weighed"),
                                   node("Add", ["weighed", "bias"], "logits")],
         [value_info("inputs_embeds", [1, "sequence", 3])], [value_info("logits", [1, "sequence", 4])],
         [("weights", np.zeros((3, 4), dtype=np.float32)), ("bias", floats(0, 0, 1, 0))])


def rectangle(size):
    """Nodes that find the white rectangle of a [1, 3, size, size] input scaled to 0..1:
    x1, y1, x2, y2 (each [1, 1]) and 'any', 1 when there is one."""
    backward = ("backward", np.arange(size - 1, -1, -1, dtype=np.int64))
    constants = [backward, ("threshold", floats(0.9)), ("size", ints(size)), ("flat", ints(1, -1))]
    nodes = [
        node("ReduceMin", ["pixels"], "darkest", axes=[1], keepdims=1),
        node("Greater", ["darkest", "threshold"], "is_lit"),
        node("Cast", ["is_lit"], "lit", to=TensorProto.FLOAT),
        node("ReduceMax", ["lit"], "any4", axes=[1, 2, 3], keepdims=0),
        node("ReduceMax", ["lit"], "columns4", axes=[1, 2], keepdims=0),
        node("ReduceMax", ["lit"], "rows4", axes=[1, 3], keepdims=0),
        node("Reshape", ["columns4", "flat"], "columns"),
        node("Reshape", ["rows4", "flat"], "rows"),
        node("Reshape", ["any4", "flat"], "any"),
    ]
    for axis, line, first, past in (("x", "columns", "x1", "x2"), ("y", "rows", "y1", "y2")):
        nodes += [
            node("ArgMax", [line], first + "i", axis=1, keepdims=1),
            node("Gather", [line, "backward"], line + "_back", axis=1),
            node("ArgMax", [line + "_back"], past + "b", axis=1, keepdims=1),
            node("Sub", ["size", past + "b"], past + "i"),
            node("Cast", [first + "i"], first, to=TensorProto.FLOAT),
            node("Cast", [past + "i"], past, to=TensorProto.FLOAT),
        ]
    return nodes, constants


def yolo(name, transposed=False, logits=False, raw=False):
    size = 32
    nodes, constants = rectangle(size)
    nodes[0] = node("ReduceMin", ["images"], "darkest", axes=[1], keepdims=1)
    nodes += [
        node("Add", ["x1", "x2"], "sx"), node("Mul", ["sx", "half"], "cx"),
        node("Add", ["y1", "y2"], "sy"), node("Mul", ["sy", "half"], "cy"),
        node("Sub", ["x2", "x1"], "w"), node("Sub", ["y2", "y1"], "h"),
        node("Add", ["cx", "one"], "cx_next"),
        node("Mul", ["any", "nine"], "p9"), node("Mul", ["any", "eight"], "p8"),
        node("Mul", ["any", "seven"], "p7"), node("Mul", ["any", "zero"], "p0"),
        # candidates as rows: cx, cy, w, h, class 0, class 1
        node("Concat", ["cx", "cy", "w", "h", "p9", "p0"], "c0", axis=1),
        # the same object again, one pixel over: the same class, so it is dropped
        node("Concat", ["cx_next", "cy", "w", "h", "p8", "p0"], "c1", axis=1),
        # the same box for another class: kept unless the description says class_agnostic
        node("Concat", ["cx", "cy", "w", "h", "p0", "p7"], "c2", axis=1),
        node("Concat", ["c0", "c1", "c2", "rest"], "rows_first", axis=0),
        node("Transpose", ["rows_first"], "across", perm=[1, 0]),
        node("Unsqueeze", ["across" if not transposed else "rows_first", "zero_axis"],
             "probabilities" if raw else "output0"),
    ]
    if raw:
        # the same head with each class's score before its sigmoid: a logit, -20 and under
        # for none
        nodes += [
            node("Slice", ["probabilities", "from_box", "to_box", "numbers"], "boxes"),
            node("Slice", ["probabilities", "to_box", "to_scores", "numbers"], "scores"),
            node("Clip", ["scores", "least", "most"], "clipped"),
            node("Sub", ["unit", "clipped"], "rest_of"),
            node("Div", ["clipped", "rest_of"], "odds"),
            node("Log", ["odds"], "logits"),
            node("Concat", ["boxes", "logits"], "output0", axis=1),
        ]
        constants += [("from_box", ints(0)), ("to_box", ints(4)), ("to_scores", ints(6)),
                      ("numbers", ints(1)), ("least", np.array(1e-9, dtype=np.float32)),
                      ("most", np.array(0.999999, dtype=np.float32)), ("unit", np.array(1, dtype=np.float32))]
    high = 3.0 if logits else 0.6
    rest = np.zeros((5, 6), dtype=np.float32)
    # one that reaches below the picture, and is cut to it
    rest[0] = [2, 27, 4, 4, high, 0.0]
    # one wholly in the padding below the picture, which is no box at all
    rest[1] = [16, 30, 4, 2, 0.5, 0.0]
    # one below any threshold the tests use
    rest[2] = [8, 16, 4, 4, 0.0, 0.05]
    constants += [("half", floats(0.5).reshape(1, 1)), ("one", floats(1).reshape(1, 1)),
                  ("nine", floats(0.9).reshape(1, 1)), ("eight", floats(0.8).reshape(1, 1)),
                  ("seven", floats(0.7).reshape(1, 1)), ("zero", floats(0).reshape(1, 1)),
                  ("rest", rest), ("zero_axis", ints(0))]
    shape = [1, 8, 6] if transposed else [1, 6, 8]
    save(name, nodes, [value_info("images", [1, 3, size, size])], [value_info("output0", shape)], constants)


def scrfd(name, outputs=9):
    size = 64
    nodes, constants = rectangle(size)
    nodes[0] = node("ReduceMin", ["input.1"], "darkest", axes=[1], keepdims=1)
    constants += [("eight", floats(8).reshape(1, 1)), ("minus_eight", floats(-8).reshape(1, 1)),
                  ("nine", floats(0.9).reshape(1, 1)), ("six", floats(0.6).reshape(1, 1)),
                  ("one", floats(1).reshape(1, 1)), ("zero_axis", ints(0))]
    nodes += [
        # the first anchor of the finest stride is at (0, 0): its distances reach the rectangle
        node("Div", ["x1", "minus_eight"], "left"), node("Div", ["y1", "minus_eight"], "top"),
        node("Div", ["x2", "eight"], "right"), node("Div", ["y2", "eight"], "bottom"),
        node("Concat", ["left", "top", "right", "bottom"], "box0", axis=1),
        node("Add", ["x1", "one"], "x1n"), node("Add", ["x2", "one"], "x2n"),
        node("Div", ["x1n", "minus_eight"], "left1"), node("Div", ["x2n", "eight"], "right1"),
        node("Concat", ["left1", "top", "right1", "bottom"], "box1", axis=1),
        node("Mul", ["any", "nine"], "score0"), node("Mul", ["any", "six"], "score1"),
        node("Sub", ["x2", "x1"], "w"), node("Sub", ["y2", "y1"], "h"),
    ]
    # five points at fixed places in the rectangle
    points = [(0.25, 0.25), (0.75, 0.25), (0.5, 0.5), (0.25, 0.75), (0.75, 0.75)]
    names = []
    for i, (fx, fy) in enumerate(points):
        constants += [("fx%d" % i, floats(fx).reshape(1, 1)), ("fy%d" % i, floats(fy).reshape(1, 1))]
        for axis, side, low in (("x", "w", "x1"), ("y", "h", "y1")):
            nodes += [
                node("Mul", [side, "f%s%d" % (axis, i)], "o%s%d" % (axis, i)),
                node("Add", [low, "o%s%d" % (axis, i)], "p%s%d" % (axis, i)),
                node("Div", ["p%s%d" % (axis, i), "eight"], "k%s%d" % (axis, i)),
            ]
            names.append("k%s%d" % (axis, i))
    nodes.append(node("Concat", names, "marks", axis=1))

    # strides 16 and 32: nothing but one face at stride 32's cell (0, 1), its box half outside
    scores32 = np.zeros((8, 1), dtype=np.float32)
    boxes32 = np.zeros((8, 4), dtype=np.float32)
    marks32 = np.zeros((8, 10), dtype=np.float32)
    scores32[4] = 0.55
    boxes32[4] = [0.25, 0.25, 0.25, 0.25]
    constants += [("score_rest", np.zeros((126, 1), dtype=np.float32)),
                  ("box_rest", np.zeros((126, 4), dtype=np.float32)),
                  ("mark_rest", np.zeros((126, 10), dtype=np.float32)),
                  ("score16", np.zeros((32, 1), dtype=np.float32)),
                  ("box16", np.zeros((32, 4), dtype=np.float32)),
                  ("mark16", np.zeros((32, 10), dtype=np.float32)),
                  ("score32", scores32), ("box32", boxes32), ("mark32", marks32)]
    nodes += [
        node("Concat", ["score0", "score1", "score_rest"], "score8", axis=0),
        node("Concat", ["box0", "box1", "box_rest"], "box8", axis=0),
        node("Concat", ["marks", "marks", "mark_rest"], "mark8", axis=0),
    ]
    # out of order: the outputs are told apart by their shapes
    made = [("out_box32", "box32", 8, 4), ("out_score8", "score8", 128, 1), ("out_mark16", "mark16", 32, 10),
            ("out_score32", "score32", 8, 1), ("out_box8", "box8", 128, 4), ("out_mark32", "mark32", 8, 10),
            ("out_box16", "box16", 32, 4), ("out_mark8", "mark8", 128, 10), ("out_score16", "score16", 32, 1)]
    made = made[:outputs]
    for out, source, _, _ in made:
        nodes.append(node("Identity", [source], out))
    save(name, nodes, [value_info("input.1", [1, 3, size, size])],
         [value_info(out, [rows, columns]) for out, _, rows, columns in made], constants)


def flat_embedding():
    """face_embed with its row squeezed to a vector, as some exports give one face's."""
    nodes = [
        node("Flatten", ["pixel_values"], "row", axis=1),
        node("Squeeze", ["row", "zero_axis"], "embedding"),
    ]
    save("face_embed_flat", nodes, [value_info("pixel_values", ["batch", 3, 8, 8])],
         [value_info("embedding", ["n"])], [("zero_axis", ints(0))])


def scrfd_rows(name, size, rows):
    """Nine outputs of SCRFD's shapes for a size x size input, all zero: 'rows' for strides 8,
    16 and 32."""
    nodes = [
        node("ReduceMean", ["input.1"], "seen", keepdims=0),
        node("Mul", ["seen", "nothing"], "none"),
    ]
    constants = [("nothing", floats(0).reshape(()))]
    outputs = []
    for stride, count in zip((8, 16, 32), rows):
        for kind, columns in (("score", 1), ("box", 4), ("mark", 10)):
            out = "out_%s%d" % (kind, stride)
            constants.append((out + "_zero", np.zeros((count, columns), dtype=np.float32)))
            nodes.append(node("Add", [out + "_zero", "none"], out))
            outputs.append(value_info(out, [count, columns]))
    save(name, nodes, [value_info("input.1", [1, 3, size, size])], outputs, constants)


def bad_graphs():
    save("bad_two_inputs", [node("Add", ["a", "b"], "y")],
         [value_info("a", [1, 3, 4, 4]), value_info("b", [1, 3, 4, 4])], [value_info("y", [1, 3, 4, 4])])
    identity("bad_one_channel", [1, 1, 4, 4])
    identity("bad_batch", [2, 3, 4, 4])
    identity("fixed", [1, 3, 4, 4])
    save("bad_grid", [node("Identity", ["pixel_values"], "logits")],
         [value_info("pixel_values", [1, 3, 4, 4])], [value_info("logits", [1, 3, 4, 4])])
    save("bad_nan", [node("Flatten", ["pixel_values"], "flat", axis=1), node("Mul", ["flat", "nan"], "logits")],
         [value_info("pixel_values", [1, 3, 4, 4])], [value_info("logits", [1, 48])],
         [("nan", floats(float("nan")))])


# ---------------------------------------------------------------------------- pictures
def png(name, pixels, depth=8):
    """A PNG of [h, w], [h, w, 2] (gray and alpha), [h, w, 3] or [h, w, 4] values; depth 16 for
    two bytes a value."""
    pixels = np.asarray(pixels)
    channels = 1 if pixels.ndim == 2 else pixels.shape[2]
    color = {1: 0, 2: 4, 3: 2, 4: 6}[channels]
    height, width = pixels.shape[:2]
    values = pixels.reshape(height, -1)
    rows = b"".join(b"\0" + values[y].astype(">u2" if depth == 16 else np.uint8).tobytes() for y in range(height))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    with open(path("pictures", name), "wb") as out:
        out.write(b"\x89PNG\r\n\x1a\n")
        out.write(chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, depth, color, 0, 0, 0)))
        out.write(chunk(b"IDAT", zlib.compress(rows, 9)))
        out.write(chunk(b"IEND", b""))


def alpha_pictures():
    """4 x 1 pictures whose transparency goes over white for a vision-language model: a 32-bit BMP
    with an alpha mask and an RGBA TIFF; and two of four bytes a pixel that have none."""
    pixels = [(200, 100, 50, 0), (200, 100, 50, 128), (200, 100, 50, 255), (10, 20, 30, 7)]
    data = b"".join(struct.pack("<BBBB", b, g, r, a) for r, g, b, a in pixels)

    def bmp(name, header_size, compression, masks):
        header = struct.pack("<IiiHHIIiiII", header_size, 4, 1, 1, 32, compression, len(data), 2835, 2835, 0, 0)
        if header_size > 40:
            header += struct.pack("<IIII", *masks) + b"BGRs"
        header += bytes(header_size - len(header))
        offset = 14 + len(header)
        with open(path("pictures", name), "wb") as out:
            out.write(b"BM" + struct.pack("<IHHI", offset + len(data), 0, 0, offset) + header + data)

    bmp("alpha.bmp", 108, 3, (0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000))
    # no mask: the fourth byte of each pixel means nothing
    bmp("rgb32.bmp", 40, 0, None)
    image = Image.new("RGBA", (4, 1))
    image.putdata(pixels)
    image.save(path("pictures", "alpha.tif"))
    # the same, with colors already multiplied by their alpha (ExtraSamples 1)
    multiplied = Image.new("RGBA", (4, 1))
    multiplied.putdata([tuple((c * a + 127) // 255 for c in (r, g, b)) + (a,) for r, g, b, a in pixels])
    out = io.BytesIO()
    multiplied.save(out, "TIFF")
    # (Pillow writes no TIFF of that kind: the tag of the one it writes is changed)
    unassociated = struct.pack("<HHIHH", 338, 3, 1, 2, 0)
    assert out.getvalue().count(unassociated) == 1
    with open(path("pictures", "alpha_multiplied.tif"), "wb") as handle:
        handle.write(out.getvalue().replace(unassociated, struct.pack("<HHIHH", 338, 3, 1, 1, 0)))
    # and stored turned, with the Orientation tag that says so
    for orientation in (3, 6):
        image.save(path("pictures", "alpha_o%d.tif" % orientation), tiffinfo={274: orientation})
    # four samples that are inks, not colors and an alpha
    Image.new("CMYK", (4, 1), (0, 255, 255, 0)).save(path("pictures", "cmyk.tif"))
    gray_alpha_pictures()


def gray_alpha_tiff(name, gray, alpha, associated=False, white_is_zero=False, deflate=False, tile=0,
                    orientation=0):
    """An 8-bit gray TIFF with an alpha, little-endian, written by hand: Pillow writes none of
    most of these kinds. 'deflate' compresses, with the predictor of horizontal differences."""
    height, width = gray.shape
    samples = np.stack([gray, alpha], axis=2).astype(np.uint8)
    if tile:
        whole = np.zeros((-(-height // tile) * tile, -(-width // tile) * tile, 2), dtype=np.uint8)
        whole[:height, :width] = samples
        blocks = [whole[y:y + tile, x:x + tile] for y in range(0, whole.shape[0], tile)
                  for x in range(0, whole.shape[1], tile)]
    else:
        blocks = [samples]

    data = b""
    offsets, counts = [], []
    for block in blocks:
        if deflate:
            stored = block.astype(np.int16)
            stored[:, 1:] -= block[:, :-1].astype(np.int16)
            encoded = zlib.compress((stored & 255).astype(np.uint8).tobytes())
        else:
            encoded = block.tobytes()
        offsets.append(8 + len(data))
        counts.append(len(encoded))
        data += encoded + bytes(len(encoded) % 2)

    def short(tag, value):
        return struct.pack("<HHIHH", tag, 3, 1, value, 0)

    def long(tag, values):
        nonlocal data
        if len(values) == 1:
            return struct.pack("<HHII", tag, 4, 1, values[0])
        at = 8 + len(data)
        data += struct.pack("<%dI" % len(values), *values)
        return struct.pack("<HHII", tag, 4, len(values), at)

    entries = [long(256, [width]), long(257, [height]), struct.pack("<HHIHH", 258, 3, 2, 8, 8),
               short(259, 8 if deflate else 1), short(262, 0 if white_is_zero else 1)]
    if not tile:
        entries.append(long(273, offsets))
    if orientation:
        entries.append(short(274, orientation))
    entries.append(short(277, 2))
    if not tile:
        entries += [long(278, [height]), long(279, counts)]
    entries.append(short(284, 1))
    if deflate:
        entries.append(short(317, 2))
    if tile:
        entries += [short(322, tile), short(323, tile), long(324, offsets), long(325, counts)]
    entries.append(short(338, 1 if associated else 2))

    directory = struct.pack("<H", len(entries)) + b"".join(entries) + struct.pack("<I", 0)
    with open(path("pictures", name), "wb") as out:
        out.write(b"II" + struct.pack("<HI", 42, 8 + len(data)) + data + directory)


def gray_alpha_pictures():
    """4 x 1 gray pictures with an alpha, each of which is 255, 177, 50, 253 over white"""
    gray = np.array([[10, 100, 50, 200]], dtype=np.uint8)
    alpha = np.array([[0, 128, 255, 10]], dtype=np.uint8)
    gray_alpha_tiff("gray_alpha.tif", gray, alpha)
    multiplied = np.array([[0, 50, 50, 8]], dtype=np.uint8)
    gray_alpha_tiff("gray_alpha_multiplied.tif", multiplied, alpha, associated=True)
    gray_alpha_tiff("gray_alpha_white.tif", 255 - gray, alpha, white_is_zero=True)
    gray_alpha_tiff("gray_alpha_deflate.tif", np.concatenate([gray, gray[:, ::-1]]),
                    np.concatenate([alpha, alpha[:, ::-1]]), deflate=True)
    gray_alpha_tiff("gray_alpha_tiles.tif", np.tile(gray, 5), np.tile(alpha, 5), deflate=True, tile=16)
    gray_alpha_tiff("gray_alpha_o6.tif", gray, alpha, orientation=6)


def deep_pictures():
    """16 bits a channel. What Pillow's convert("RGB") makes of them, which is what a Hugging Face
    pipeline feeds a model, depends on the file: it clips a gray one at 255 and takes the high
    byte of one with alpha or color."""
    values = np.array([[0, 4, 200, 255], [256, 1024, 0x80FF, 65535]], dtype=np.uint16)
    alpha = np.full_like(values, 65535)
    png("gray16.png", values, depth=16)
    png("graya16.png", np.stack([values, alpha], axis=2), depth=16)
    png("rgb16.png", np.stack([values, values, values], axis=2), depth=16)
    for name, wanted in (("gray16", [0, 4, 200, 255, 255, 255, 255, 255]),
                         ("graya16", [0, 0, 0, 0, 1, 4, 128, 255]),
                         ("rgb16", [0, 0, 0, 0, 1, 4, 128, 255])):
        got = np.asarray(Image.open(path("pictures", name + ".png")).convert("RGB"))[..., 0]
        assert got.ravel().tolist() == wanted, "Pillow reads %s.png as %s" % (name, got.tolist())
    # deeper than 8 bits and not a PNG, which the library refuses
    Image.fromarray(values).save(path("pictures", "deep.tif"))
    with open(path("pictures", "deep.pgm"), "wb") as out:
        out.write(b"P5 4 2 1023\n" + (values >> 6).astype(">u2").tobytes())


def unloadable(name, side, to):
    """name.onnx, of one image of 'side' by 'side', with its input taken through a tensor of nine
    dimensions: a graph that DirectML cannot build and the CPU can, for the CPU retry."""
    model = onnx.load(path(name + ".onnx"))
    graph = model.graph
    given = graph.input[0].name
    # DirectML builds what has fixed sizes as the session opens, and the rest when it first runs
    for dimension, size in zip(graph.input[0].type.tensor_type.shape.dim, (1, 3, side, side)):
        dimension.dim_value = size
    for old in graph.node:
        old.input[:] = ["narrowed" if i == given else i for i in old.input]
    nodes = [node("Reshape", [given, "widen"], "widened"), node("Relu", ["widened"], "lit_wide"),
             node("Reshape", ["lit_wide", "narrow"], "narrowed")] + list(graph.node)
    del graph.node[:]
    graph.node.extend(nodes)
    graph.initializer.extend([numpy_helper.from_array(ints(0, 0, 0, 0, 1, 1, 1, 1, 1), "widen"),
                              numpy_helper.from_array(ints(0, 0, 0, 0), "narrow")])
    onnx.checker.check_model(model)
    onnx.save(model, path(to + ".onnx"))


def fallbacks():
    for name, side in (("means", 4), ("embed", 4), ("yolo", 32), ("scrfd", 64), ("face_embed", 8)):
        unloadable(name, side, "rank9_" + name)
    # a folder that says everything itself, for a class opened with no setting at all
    unloadable("yolo", 32, os.path.join("rank9", "model"))
    with open(path("yolo.json")) as source:
        description = json.load(source)
    write_json(os.path.join("rank9", "objeck_model.json"), dict(description, model="model.onnx"))


def pictures():
    draw = np.random.RandomState(20261201)
    wide = draw.randint(0, 256, (23, 37, 3)).astype(np.uint8)
    tall = draw.randint(0, 256, (33, 19, 3)).astype(np.uint8)
    small = draw.randint(0, 256, (6, 5, 3)).astype(np.uint8)
    png("wide.png", wide)
    png("tall.png", tall)
    png("small.png", small)

    # white on a dark gray, even edges so that halving it keeps them
    scene = np.full((48, 64, 3), 40, dtype=np.uint8)
    scene[8:32, 12:40] = 255
    png("scene.png", scene)
    png("empty.png", np.full((48, 64, 3), 40, dtype=np.uint8))
    # the scene stored a quarter turn anticlockwise, 48x64, with the EXIF orientation (6) that
    # shows it as scene.png again
    exif = Image.Exif()
    exif[0x0112] = 6
    Image.fromarray(scene).transpose(Image.Transpose.ROTATE_90).save(
        path("pictures", "turned.jpg"), quality=100, subsampling=0, exif=exif)
    # the same as a WebP, whose EXIF OpenCV passes over
    Image.fromarray(scene).transpose(Image.Transpose.ROTATE_90).save(
        path("pictures", "turned.webp"), lossless=True, exif=exif)
    # and as a PNG, whose EXIF is in an eXIf chunk
    Image.fromarray(scene).transpose(Image.Transpose.ROTATE_90).save(
        path("pictures", "turned.png"), exif=exif)
    # a WebP stored 3x2 with each orientation, and as Pillow shows it
    stored = Image.fromarray((np.arange(18) * 14).reshape(2, 3, 3).astype(np.uint8))
    for orientation in range(1, 9):
        exif[0x0112] = orientation
        stored.save(path("pictures", "webp_o%d.webp" % orientation), lossless=True, exif=exif)
        with Image.open(path("pictures", "webp_o%d.webp" % orientation)) as written:
            png("webp_o%d.png" % orientation, np.asarray(ImageOps.exif_transpose(written).convert("RGB")))

    png("red.png", np.tile(np.array([250, 20, 10], dtype=np.uint8), (8, 8, 1)))
    png("gray.png", np.tile((np.arange(16, dtype=np.uint8) * 16).reshape(4, 4), (1, 1)))
    rgba = np.zeros((4, 4, 4), dtype=np.uint8)
    rgba[..., 0] = 200
    rgba[..., 1] = 100
    rgba[..., 2] = 50
    rgba[..., 3] = 7
    png("rgba.png", rgba)
    png("sixteen.png", np.full((4, 4, 3), 0x8040, dtype=np.uint16), depth=16)
    deep_pictures()
    alpha_pictures()
    with open(path("pictures", "broken.png"), "wb") as out:
        out.write(b"\x89PNG\r\n\x1a\nnot a picture")
    return {"wide": wide, "tall": tall, "small": small}


# ---------------------------------------------------------------------------- references
IMAGENET_MEAN = [0.485, 0.456, 0.406]
IMAGENET_STD = [0.229, 0.224, 0.225]

PROCESSORS = {
    "vit": ("ViTImageProcessor", {"size": {"height": 8, "width": 12}, "resample": 2,
                                  "image_mean": [0.5, 0.5, 0.5], "image_std": [0.5, 0.5, 0.5]}),
    "deit": ("DeiTImageProcessor", {"size": {"height": 12, "width": 12}, "resample": 3, "do_center_crop": True,
                                    "crop_size": {"height": 8, "width": 8},
                                    "image_mean": IMAGENET_MEAN, "image_std": IMAGENET_STD}),
    "convnext": ("ConvNextFeatureExtractor", {"size": {"shortest_edge": 14}, "crop_pct": 0.875, "resample": 3,
                                              "image_mean": IMAGENET_MEAN, "image_std": IMAGENET_STD}),
    "convnext_large": ("ConvNextImageProcessor", {"size": {"shortest_edge": 384}, "resample": 3,
                                                  "image_mean": IMAGENET_MEAN, "image_std": IMAGENET_STD}),
    "clip": ("CLIPImageProcessor", {"size": {"shortest_edge": 10}, "resample": 3, "do_center_crop": True,
                                    "crop_size": {"height": 10, "width": 10},
                                    "image_mean": [0.48145466, 0.4578275, 0.40821073],
                                    "image_std": [0.26862954, 0.26130258, 0.27577711]}),
    "mobilevit": ("MobileViTFeatureExtractor", {"size": {"shortest_edge": 12}, "resample": 2,
                                                "do_center_crop": True,
                                                "crop_size": {"height": 8, "width": 8},
                                                "do_flip_channel_order": True}),
}


# written without "resample", or with null: each processor's own filter is the default
SPARSE = {"vit": "vit", "siglip": "vit", "deit": "deit", "convnext": "convnext", "clip": "clip",
          "mobilevit": "mobilevit", "mobilenet": "clip"}
SPARSE_KINDS = {"siglip": "SiglipImageProcessor", "mobilenet": "MobileNetV2ImageProcessor"}
for name, like in SPARSE.items():
    kind, settings = PROCESSORS[like]
    settings = {key: value for key, value in settings.items() if key != "resample"}
    PROCESSORS["sparse_" + name] = (SPARSE_KINDS.get(name, kind), settings)


def processors(images):
    import transformers

    for name, (kind, settings) in PROCESSORS.items():
        written = dict(settings, image_processor_type=kind)
        if name == "sparse_clip":
            written["resample"] = None
        write_json(os.path.join("processors", name, "preprocessor_config.json"), written)
        reference = kind.replace("FeatureExtractor", "ImageProcessor") + "Pil"
        arguments = dict(settings)
        arguments.pop("crop_pct", None)
        if "crop_pct" in settings:
            arguments["crop_pct"] = settings["crop_pct"]
        processor = getattr(transformers, reference)(**arguments)
        # the large ConvNext resizes to 384 by 384: a row of it is kept, not all 442,368 numbers
        for picture in ("wide", "tall", "small"):
            made = processor(images=Image.fromarray(images[picture]), return_tensors="np")["pixel_values"][0]
            if name == "convnext_large":
                made = made[:, 100, :]
            write_numbers(os.path.join("processors", name, picture + ".txt"), made)


def resampled(images):
    """Pillow's filters, on a picture made smaller, larger, and narrower but taller; and on
    one whose height shrinks far more than its width, where Pillow 13 takes the columns first."""
    filters = {"nearest": 0, "lanczos": 1, "bilinear": 2, "bicubic": 3, "box": 4, "hamming": 5}
    for name, number in filters.items():
        for width, height in ((13, 9), (53, 41), (11, 40)):
            made = Image.fromarray(images["wide"]).resize((width, height), resample=number)
            write_numbers(os.path.join("resample", "%s_%dx%d.txt" % (name, width, height)),
                          np.asarray(made, dtype=np.float32))


    for name, number in filters.items():
        made = Image.fromarray(images["tall"]).resize((17, 5), resample=number)
        write_numbers(os.path.join("resample", "tall_%s_17x5.txt" % name), np.asarray(made, dtype=np.float32))


def letterboxed(images):
    """Ultralytics' letterbox, with OpenCV's bilinear resize."""
    import cv2

    for picture in ("wide", "tall"):
        bgr = images[picture][:, :, ::-1]
        height, width = bgr.shape[:2]
        ratio = min(16 / width, 16 / height)
        new_width, new_height = int(round(width * ratio)), int(round(height * ratio))
        small = cv2.resize(bgr, (new_width, new_height), interpolation=cv2.INTER_LINEAR)
        left = int(round((16 - new_width) / 2 - 0.1))
        top = int(round((16 - new_height) / 2 - 0.1))
        boxed = cv2.copyMakeBorder(small, top, 16 - new_height - top, left, 16 - new_width - left,
                                   cv2.BORDER_CONSTANT, value=(114, 114, 114))
        tensor = boxed[:, :, ::-1].astype(np.float32) / 255.0
        write_numbers(os.path.join("letterbox", picture + ".txt"), tensor.transpose(2, 0, 1))


# ---------------------------------------------------------------------------- descriptions
PLAIN = {"color": "rgb", "scale": 1}


def descriptions():
    labels = ["red", "green", "blue", "first", "last"]
    stretched = dict(PLAIN, size=[4, 4], resize="stretch", filter="nearest")

    write_json(os.path.join("means", "config.json"), {"id2label": {str(i): l for i, l in enumerate(labels)}})
    write_json(os.path.join("means", "preprocessor_config.json"),
               {"image_processor_type": "ViTImageProcessor", "size": {"height": 4, "width": 4}, "resample": 2,
                "image_mean": [0.5, 0.5, 0.5], "image_std": [0.5, 0.5, 0.5]})
    with open(path("means", "onnx", "model.onnx"), "wb") as out:
        with open(path("means.onnx"), "rb") as source:
            out.write(source.read())

    base = {"task": "image-classification", "model": "means.onnx", "labels": labels, "activation": "none",
            "image": stretched}
    write_json("described.json", base)
    with open(path("names.txt"), "w", newline="\n") as out:
        out.write("\n".join(labels) + "\n\n")
    write_json("labels_file.json", dict(base, labels="names.txt", activation="sigmoid"))
    write_json("softmax.json", {"model": "means.onnx", "image": stretched})
    write_json("bgr.json", dict(base, image=dict(stretched, color="bgr", scale=0.5, mean=[1, 2, 3], std=[2, 4, 8])))
    write_json("bytes.json", {"model": "bytes.onnx", "activation": "none", "image": stretched})
    write_json("bytes_scaled.json", {"model": "bytes.onnx", "image": dict(stretched, scale=0.5)})
    write_json("identity.json", {"model": "identity.onnx", "activation": "none",
                                 "image": dict(PLAIN, resize="none")})
    # beside a folder's preprocessor_config.json: the graph, and nothing done to its numbers
    write_json("none.json", {"activation": "none"})
    open_image = dict(PLAIN, size=[4, 4], resize="stretch")
    write_json("open.json", {"model": "open.onnx", "activation": "none", "image": open_image})
    write_json("open_nchw.json", {"model": "open.onnx", "activation": "none", "image": dict(open_image, layout="nchw")})
    write_json("open_nhwc.json", {"model": "open.onnx", "activation": "none", "image": dict(open_image, layout="nhwc")})
    write_json("identity_letterbox.json",
               {"model": "identity.onnx", "activation": "none",
                "image": {"size": [16, 16], "resize": "letterbox", "pad": 114, "color": "rgb",
                          "scale": 1.0 / 255.0}})
    for name in ("nearest", "lanczos", "bilinear", "bicubic", "box", "hamming"):
        for width, height in ((13, 9), (53, 41), (11, 40)):
            write_json(os.path.join("resample", "%s_%dx%d.json" % (name, width, height)),
                       {"model": "identity.onnx", "activation": "none",
                        "image": {"size": [width, height], "resize": "stretch", "filter": name, "color": "rgb",
                                  "scale": 1, "layout": "nchw"}})
    # what is refused, and why
    write_json("bad_task.json", dict(base, task="object-detection"))
    write_json("bad_key.json", dict(base, activaton="none"))
    write_json("bad_image_key.json", dict(base, image=dict(stretched, resise="stretch")))
    write_json("bad_labels.json", dict(base, labels=["one", "two"]))
    write_json("bad_labels_file.json", dict(base, labels="nowhere.txt"))
    write_json("bad_activation.json", dict(base, activation="relu"))
    write_json("no_image.json", {"model": "means.onnx"})
    for key in ("color", "scale", "resize", "size"):
        image = dict(stretched)
        del image[key]
        if key == "size":
            write_json("no_size.json", {"model": "identity.onnx", "image": image})
        else:
            write_json("no_%s.json" % key, {"model": "means.onnx", "image": image})
    write_json("no_pad.json", {"model": "means.onnx", "image": dict(stretched, resize="letterbox")})
    write_json("wrong_size.json", {"model": "means.onnx", "image": dict(stretched, size=[8, 8])})
    write_json("shortest.json", {"model": "fixed.onnx",
                                 "image": dict(PLAIN, resize="shortest-edge", shortest_edge=4)})
    for name, settings in (("fp16_over", {"scale": 512}), ("fp16_within", {"scale": 256}),
                           # low end: (0 - 70000) / 1
                           ("fp16_under_mean", {"mean": [70000, 0, 0]})):
        write_json(name + ".json", {"model": "open_fp16.onnx",
                                    "image": dict(stretched, layout="nchw", **settings)})
    write_json("shortest_never.json", {"model": "fixed.onnx",
                                       "image": dict(PLAIN, resize="shortest-edge", shortest_edge=5)})
    write_json("model_outside.json", {"model": "../vision/means.onnx", "image": stretched})
    for graph in ("bad_two_inputs", "bad_one_channel", "bad_batch", "bad_grid", "bad_nan"):
        write_json(graph + ".json", {"model": graph + ".onnx", "image": stretched})
    write_json(os.path.join("unknown", "preprocessor_config.json"),
               {"image_processor_type": "DonutImageProcessor", "size": {"height": 4, "width": 4}})
    write_json(os.path.join("no_std", "preprocessor_config.json"),
               {"image_processor_type": "ViTImageProcessor", "size": 4, "resample": 2,
                "image_mean": [0.5, 0.5, 0.5]})

    write_json("embed.json", {"task": "image-embedding", "model": "embed.onnx", "image": stretched})
    write_json("embed_raw.json", {"model": "embed.onnx", "normalize": False, "image": stretched})
    write_json("embed_hidden.json", {"model": "embed.onnx", "output": "last_hidden_state", "image": stretched})
    for pooling in ("cls", "mean", "max"):
        write_json("embed_%s.json" % pooling,
                   {"model": "embed.onnx", "output": "last_hidden_state", "pooling": pooling,
                    "normalize": False, "image": stretched})
    # a row for each of three patches, one number each: pooled as a wider one is
    constant("embed_narrow", [[[2.0], [4.0], [6.0]]])
    narrow = {"model": "embed_narrow.onnx", "normalize": False, "image": stretched}
    write_json("embed_narrow.json", narrow)
    for pooling in ("cls", "mean"):
        write_json("embed_narrow_%s.json" % pooling, dict(narrow, pooling=pooling))
    # two outputs and "pooling", which of them not said
    for pooling in ("cls", "mean"):
        write_json("embed_unsaid_%s.json" % pooling,
                   {"model": "embed.onnx", "pooling": pooling, "normalize": False, "image": stretched})
    write_json("embed_missing.json", {"model": "embed.onnx", "output": "nothing", "image": stretched})

    scene = dict(PLAIN, scale=1.0 / 255.0, size=[32, 32], resize="letterbox", pad=114)
    detect = {"task": "object-detection", "model": "yolo.onnx", "labels": ["square", "other"],
              "decoder": "yolo-v8", "image": scene}
    write_json("yolo.json", detect)
    write_json("yolo_transposed.json", dict(detect, model="yolo_transposed.onnx"))
    write_json("yolo_agnostic.json", dict(detect, class_agnostic=True))
    write_json("yolo_loose.json", dict(detect, iou=1))
    nameless = dict(detect)
    del nameless["labels"]
    write_json("yolo_nameless.json", nameless)
    write_json("yolo_three.json", dict(detect, labels=["a", "b", "c"]))
    write_json("yolo_logits.json", dict(detect, model="bad_yolo_logits.onnx"))
    raw = dict(detect, model="yolo_raw_logits.onnx")
    write_json("yolo_raw_logits.json", raw)
    write_json("yolo_sigmoid.json", dict(raw, activation="sigmoid"))
    write_json("yolo_bad_activation.json", dict(raw, activation="softmax"))
    write_json("yolo_iou.json", dict(detect, iou=2))
    no_decoder = dict(detect)
    del no_decoder["decoder"]
    write_json("yolo_no_decoder.json", no_decoder)
    write_json("yolo_other_decoder.json", dict(detect, decoder="scrfd"))
    # a switch written as a string is neither true nor false
    write_json("bad_agnostic.json", dict(detect, class_agnostic="true"))
    write_json("bad_normalize.json", {"model": "embed.onnx", "normalize": "false", "image": stretched})
    # nor is null one
    write_json("null_agnostic.json", dict(detect, class_agnostic=None))
    write_json("null_normalize.json", {"model": "embed.onnx", "normalize": None, "image": stretched})

    face_image = {"color": "rgb", "scale": 1.0 / 255.0, "size": [64, 64], "resize": "letterbox", "pad": 114}
    faces = {"task": "face-detection", "model": "scrfd.onnx", "decoder": "scrfd", "image": face_image}
    write_json("scrfd.json", faces)
    write_json("scrfd_short.json", dict(faces, model="bad_scrfd_six.onnx"))

    embedder = {"task": "face-embedding", "model": "face_embed.onnx", "normalize": False,
                "align": [2, 2, 5, 2, 3.5, 4, 2, 6, 5, 6], "image": PLAIN}
    write_json("face.json", embedder)
    write_json("face_unit.json", dict(embedder, normalize=True))
    write_json("face_arcface.json", dict(embedder, align="arcface"))
    write_json("face_short.json", dict(embedder, align=[1, 2, 3]))
    missing = dict(embedder)
    del missing["align"]
    write_json("face_no_align.json", missing)
    write_json("face_resize.json", dict(embedder, image=dict(PLAIN, resize="stretch")))
    write_json("face_flat.json", dict(embedder, model="face_embed_flat.onnx"))
    write_json("face_bad_normalize.json", dict(embedder, normalize=0))
    write_json("face_null_normalize.json", dict(embedder, normalize=None))
    write_json("scrfd_small.json", dict(faces, model="bad_scrfd_small.onnx", image=dict(face_image, size=[24, 24])))
    write_json("scrfd_anchors.json", dict(faces, model="bad_scrfd_anchors.onnx"))
    write_json("shortest_open.json", {"model": "open_width.onnx", "activation": "none",
                                      "image": dict(PLAIN, resize="shortest-edge", shortest_edge=4)})
    # processors of ViT's settings: here one number is all three channels'
    vit = dict(PROCESSORS["vit"][1], image_processor_type="ViTImageProcessor")
    write_json(os.path.join("processors", "one_number", "preprocessor_config.json"),
               dict(vit, image_mean=0.5, image_std=0.5))
    # the name of the class that works with Pillow, as some configs have it
    write_json(os.path.join("processors", "pil_vit", "preprocessor_config.json"),
               dict(vit, image_processor_type="ViTImageProcessorPil"))
    # a null in a processor is the class's default, as transformers reads it
    write_json(os.path.join("processors", "null_switches", "preprocessor_config.json"),
               dict(vit, do_pad=None, do_resize=None, do_rescale=None, do_normalize=None))
    # what is wrong in a processor stays wrong when the description says how to resize
    write_json(os.path.join("processors", "bad_mean", "preprocessor_config.json"), dict(vit, image_mean="0.5"))
    write_json(os.path.join("processors", "bad_resample", "preprocessor_config.json"), dict(vit, resample=9))
    write_json("stands_alone.json", {"activation": "none", "image": dict(PLAIN, size=[4, 4], resize="stretch")})
    write_json(os.path.join("processors", "bad_flag", "preprocessor_config.json"),
               {"image_processor_type": "ViTImageProcessor", "do_resize": "false", "size": 4, "resample": 2,
                "do_normalize": False})


def review_descriptions():
    """What the review of this stage found: one score, scores that all round to one, a resize
    of "none", a resize over a processor's crop, and alignment points that are one point."""
    stretched = dict(PLAIN, size=[4, 4], resize="stretch", filter="nearest")
    write_json("one_logit.json", {"model": "one_logit.onnx", "image": stretched})
    write_json("two_logits.json", {"model": "two_logits.onnx", "activation": "sigmoid", "image": stretched})
    write_json("none_resize.json", {"model": "fixed.onnx", "activation": "none",
                                    "image": dict(PLAIN, resize="none")})
    write_json(os.path.join("processors", "noresize", "preprocessor_config.json"),
               {"image_processor_type": "ViTImageProcessor", "do_resize": False, "do_rescale": False,
                "do_normalize": False})
    write_json(os.path.join("processors", "noresize_crop", "preprocessor_config.json"),
               {"image_processor_type": "CLIPImageProcessor", "do_resize": False, "do_center_crop": True,
                "crop_size": {"height": 4, "width": 4}, "do_rescale": False, "do_normalize": False})
    write_json(os.path.join("processors", "resize_crop", "preprocessor_config.json"),
               {"image_processor_type": "CLIPImageProcessor", "size": {"shortest_edge": 10}, "resample": 2,
                "do_center_crop": True, "crop_size": {"height": 4, "width": 4}, "do_rescale": False,
                "do_normalize": False})
    write_json("over_crop.json", {"activation": "none", "image": {"resize": "stretch", "size": [8, 8]}})
    write_json("yolo_few.json", {"task": "object-detection", "model": "yolo_few.onnx", "decoder": "yolo-v8",
                                 "image": dict(PLAIN, scale=1.0 / 255.0, size=[32, 32], resize="stretch")})
    either = {"task": "object-detection", "model": "yolo_either.onnx", "decoder": "yolo-v8",
              "image": dict(PLAIN, scale=1.0 / 255.0, size=[32, 32], resize="stretch")}
    write_json("yolo_either.json", either)
    write_json("yolo_either_named.json", dict(either, labels=["c%d" % i for i in range(80)]))
    write_json("nan_embed.json", {"model": "bad_nan.onnx", "image": stretched})
    write_json("nan_face.json", {"model": "bad_nan.onnx", "align": [1, 1, 3, 1, 2, 2, 1, 3, 3, 3],
                                 "image": dict(PLAIN, size=[4, 4])})
    write_json("face_one_point.json", {"model": "face_embed.onnx", "align": [4, 4] * 5, "image": PLAIN})


def main():
    constant("one_logit", [[-4.0]])
    constant("two_logits", [[40.0, 50.0]])
    few_candidates()
    either_way()
    typed_identity("open_fp16", TensorProto.FLOAT16)
    typed_identity("open_uint8", TensorProto.UINT8)
    old_sessions()
    old_faces()
    old_segmenter()
    old_pose()
    old_unfinite()
    old_vision()
    old_heads()
    old_wide_heads()
    old_vision_types()
    old_vision_pixels()
    unfinite_detections()
    unfinite_below_threshold()
    suppressed_heads()
    sized_descriptions()
    old_generator()
    review_descriptions()
    identity("identity", ["batch", 3, "height", "width"])
    # as Hugging Face exports them: nothing fixed
    identity("open", ["batch", "channels", "height", "width"])
    means()
    byte_means()
    embed()
    identity("face_embed", ["batch", 3, 8, 8])
    yolo("yolo")
    yolo("yolo_transposed", transposed=True)
    yolo("bad_yolo_logits", logits=True)
    yolo("yolo_raw_logits", raw=True)
    scrfd("scrfd")
    scrfd("bad_scrfd_six", outputs=6)
    # 24x24 makes grids of 3, 2 and 1: not the input over the stride, rounded down
    scrfd_rows("bad_scrfd_small", 24, [18, 8, 2])
    # two anchors a cell at strides 8 and 16, four at 32
    scrfd_rows("bad_scrfd_anchors", 64, [128, 32, 16])
    # a height the graph fixes and a width it leaves open
    identity("open_width", [1, 3, 4, "width"])
    flat_embedding()
    bad_graphs()
    images = pictures()
    descriptions()
    fallbacks()
    processors(images)
    resampled(images)
    letterboxed(images)


if __name__ == "__main__":
    main()
