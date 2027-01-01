#!/usr/bin/env python3
"""Writes the tiny models, pictures, descriptions and reference numbers that
local_models_vision_segment_pose.obs runs, under segment_pose/ and pictures/.

As for the other vision tests (gen_tiny_vision.py), a real model is too large for the tree,
so each graph's answer says what it was fed:

    seg.onnx        the input's mean red, green and blue in each cell of a 4x4 grid: the class
                    at a place is the color that is strongest there
    seg_last.onnx   the same, the scores last ([1, 4, 4, 3])
    seg_nhwc.onnx   the same for an input laid out [1, height, width, 3]
    seg_half.onnx   the same in FLOAT16, its output named "out" beside an "aux" one
    seg_narrow.onnx an input [1, 3, 5, 3] laid out channels last, and two classes: its height
                    is 3, so a shape alone does not say which number counts the colors
    seg_ids.onnx    the strongest color of each cell already chosen, [1, 4, 4] whole numbers: a
                    layout only a decoder of the program's own reads
    pose.onnx       a YOLOv8-pose output whose first person is the white rectangle of the
                    picture, the three points its top left corner, bottom right and middle
    pose_edge.onnx  the same with two people at the picture's left edge, who are one box once
                    cut to it, and a third wholly outside it
    pose_square.onnx, pose_turned.onnx  one shape, [1, 15, 14], read the two ways round: two
                    classes and 14 candidates, or 15 candidates of one class
    pose_outside.onnx  a person wholly off the picture who outscores, and covers, one on it
    heat.onnx       three heatmaps: how red, green and blue each 4x4 cell of the input is
    bad_*.onnx      graphs the task classes refuse

The reference numbers come from the code the library has to agree with: torch's interpolate
and Hugging Face's SegFormer and ViTPose processors.

    python gen_tiny_segment_pose.py   # needs onnx, numpy, scipy, pillow, torch, transformers,
                                      # onnxruntime
"""

import json
import os

import numpy as np
import onnx
import onnxruntime
import torch
from onnx import TensorProto, helper, numpy_helper
from PIL import Image

from gen_tiny_vision import floats, ints, node, png, rectangle, unloadable, value_info

HERE = os.path.dirname(os.path.abspath(__file__))
NAMES = ["red", "green", "blue"]


def path(*names):
    full = os.path.join(HERE, "segment_pose", *names)
    os.makedirs(os.path.dirname(full), exist_ok=True)
    return full


def write_json(name, value):
    with open(path(name), "w", newline="\n") as out:
        json.dump(value, out, indent=1)
        out.write("\n")


def save(name, nodes, inputs, outputs, constants=()):
    used = {i for n in nodes for i in n.input}
    graph = helper.make_graph(nodes, os.path.basename(name), inputs, outputs,
                              [numpy_helper.from_array(v, n) for n, v in constants if n in used])
    model = helper.make_model(graph, opset_imports=[helper.make_opsetid("", 17)])
    model.ir_version = 8
    onnx.checker.check_model(model)
    onnx.save(model, path(name + ".onnx"))


# ---------------------------------------------------------------------------- graphs
def pool(source, result):
    return node("AveragePool", [source], result, kernel_shape=[4, 4], strides=[4, 4])


def segmentation_graphs():
    image = value_info("pixel_values", ["batch", 3, 16, 16])
    save("seg", [pool("pixel_values", "logits")], [image], [value_info("logits", ["batch", 3, 4, 4])])
    save("seg_last", [pool("pixel_values", "grid"), node("Transpose", ["grid"], "logits", perm=[0, 2, 3, 1])],
         [image], [value_info("logits", ["batch", 4, 4, 3])])
    save("seg_nhwc", [node("Transpose", ["pixel_values"], "planes", perm=[0, 3, 1, 2]), pool("planes", "grid"),
                      node("Transpose", ["grid"], "logits", perm=[0, 2, 3, 1])],
         [value_info("pixel_values", [1, 16, 16, 3])], [value_info("logits", [1, 4, 4, 3])])
    save("seg_half", [pool("pixel_values", "grid"),
                      node("Cast", ["grid"], "out", to=TensorProto.FLOAT16),
                      node("Identity", ["grid"], "aux")],
         [image], [value_info("out", ["batch", 3, 4, 4], TensorProto.FLOAT16),
                   value_info("aux", ["batch", 3, 4, 4])])
    save("seg_ids", [pool("pixel_values", "grid"), node("ArgMax", ["grid"], "classes", axis=1, keepdims=0)],
         [image], [value_info("classes", ["batch", 4, 4], TensorProto.INT64)])
    save("seg_narrow", [node("Gather", ["pixel_values", "two"], "logits", axis=3)],
         [value_info("pixel_values", [1, 3, 5, 3])], [value_info("logits", [1, 3, 5, 2])],
         [("two", ints(0, 1))])
    save("bad_seg_names", [pool("pixel_values", "a"), node("Identity", ["a"], "b")], [image],
         [value_info("a", ["batch", 3, 4, 4]), value_info("b", ["batch", 3, 4, 4])])
    save("bad_seg_one", [pool("pixel_values", "grid"),
                         node("ReduceMean", ["grid"], "logits", axes=[1], keepdims=1)],
         [image], [value_info("logits", ["batch", 1, 4, 4])])
    save("bad_seg_flat", [pool("pixel_values", "grid"), node("Flatten", ["grid"], "logits", axis=1)],
         [image], [value_info("logits", ["batch", "n"])])
    save("bad_seg_nan", [pool("pixel_values", "grid"), node("Mul", ["grid", "nan"], "logits")],
         [image], [value_info("logits", ["batch", 3, 4, 4])], [("nan", floats(float("nan")))])


def pose(name, transposed=False, logits=False, bad_points=False, edge=False, nan_point=False,
         low=None):
    """candidates as rows: cx, cy, w, h, the person's score, then x, y, score of 3 points"""
    size = 32
    nodes, constants = rectangle(size)
    nodes[0] = node("ReduceMin", ["images"], "darkest", axes=[1], keepdims=1)
    nodes += [
        node("Add", ["x1", "x2"], "sx"), node("Mul", ["sx", "half"], "cx"),
        node("Add", ["y1", "y2"], "sy"), node("Mul", ["sy", "half"], "cy"),
        node("Sub", ["x2", "x1"], "w"), node("Sub", ["y2", "y1"], "h"),
        node("Add", ["cx", "one"], "cx_next"),
        node("Mul", ["any", "nine"], "p9"), node("Mul", ["any", "eight"], "p8"),
        node("Mul", ["any", "tenth"], "p1"),
        node("Concat", ["cx", "cy", "w", "h", "p9",
                        "x1", "y1", "p9", "x2", "y2", "p8", "cx", "cy", "p1"], "c0", axis=1),
        # the same person again, one pixel over: dropped
        node("Concat", ["cx_next", "cy", "w", "h", "p8",
                        "x1", "y1", "p9", "x2", "y2", "p8", "cx", "cy", "p1"], "c1", axis=1),
        node("Concat", ["c0", "c1", "rest"], "rows_first", axis=0),
        node("Transpose", ["rows_first"], "across", perm=[1, 0]),
        node("Unsqueeze", ["rows_first" if transposed else "across", "zero_axis"], "output0"),
    ]
    rest = np.zeros((6, 14), dtype=np.float32)
    # a second person, whose points reach past the picture and are cut to it
    rest[0] = [4, 24, 8, 8, 3.0 if logits else 0.6,
               -5, 24, 0.5, 40, 40, 1.7 if bad_points else 0.4, 4, 24, 0.3]
    # one below any threshold the tests use
    rest[1] = [16, 16, 4, 4, 0.05, 1, 1, 0.1, 2, 2, 0.1, 3, 3, 0.1]
    if edge:
        # x from -30 to 20 and from 0 to 20: the two overlap by 0.4, below the 0.45 that
        # drops one, though cut to the picture they are the same box
        rest[0] = [-5, 25, 50, 6, 0.6, 2, 24, 0.5, 4, 24, 0.4, 6, 24, 0.3]
        rest[1] = [10, 25, 20, 6, 0.55, 2, 24, 0.5, 4, 24, 0.4, 6, 24, 0.3]
        # nothing of this one is on the picture
        rest[2] = [-15, 25, 10, 6, 0.7, 2, 24, 0.5, 4, 24, 0.4, 6, 24, 0.3]
    if nan_point:
        # a point that is sure of itself and nowhere
        rest[0][5] = np.nan
    if low is not None:
        # (column, number) of the candidate that is below any threshold
        rest[1][low[0]] = low[1]
    constants += [("half", floats(0.5).reshape(1, 1)), ("one", floats(1).reshape(1, 1)),
                  ("nine", floats(0.9).reshape(1, 1)), ("eight", floats(0.8).reshape(1, 1)),
                  ("tenth", floats(0.1).reshape(1, 1)), ("rest", rest), ("zero_axis", ints(0))]
    shape = [1, 8, 14] if transposed else [1, 14, 8]
    save(name, nodes, [value_info("images", [1, 3, size, size])], [value_info("output0", shape)], constants)


def fixed(name, rows):
    """a pose graph that answers the same whatever it is shown"""
    value = np.asarray(rows, dtype=np.float32)[None]
    save(name, [node("Identity", ["rows"], "output0")], [value_info("images", [1, 3, 32, 32])],
         [value_info("output0", list(value.shape))], [("rows", value)])


def fixed_poses():
    person = [14, 14, 0.9, 18, 18, 0.8, 16, 16, 0.7]
    nobody = [10, 10, 0.1] * 3
    # features first, as Ultralytics writes them: two classes, so a candidate has 15 numbers,
    # which is more than there are candidates
    candidates = [[16, 16, 8, 8, 0.1, 0.9] + person] + [[16, 16, 4, 4, 0.01, 0.01] + nobody] * 13
    fixed("pose_square", np.transpose(candidates))
    # the same shape the other way round: 15 candidates of one class
    fixed("pose_turned", [[16, 16, 8, 8, 0.9] + person] + [[16, 16, 4, 4, 0.01] + nobody] * 14)
    # the first is x from -80 to 0 of the picture, the second from -80 to 20: they overlap by
    # 0.8, and only the second has anything on the picture
    points = [2, 24, 0.5, 4, 24, 0.4, 6, 24, 0.3]
    rows = [[-20, 25, 40, 6, 0.6] + points, [-15, 25, 50, 6, 0.55] + points]
    rows += [[16, 16, 4, 4, 0.01] + nobody] * 6
    fixed("pose_outside", np.transpose(rows))
    # candidates as rows, two classes: labels that name only the first leave the second unnamed
    fixed("pose_two", [[16, 16, 8, 8, 0.1, 0.9] + person] + [[16, 16, 4, 4, 0.01, 0.01] + nobody] * 15)
    # an export that dropped the overlapping people itself: the box's corners, the score, the
    # class number and the points
    fixed("pose_nms", [[12, 12, 20, 20, 0.9, 0] + person, [2, 2, 6, 8, 0.8, 1] + person])


def heatmap_graphs():
    image = value_info("pixel_values", ["batch", 3, 64, 48])
    save("heat", [pool("pixel_values", "heatmaps")], [image], [value_info("heatmaps", ["batch", 3, 16, 12])])
    save("bad_heat_flat", [pool("pixel_values", "grid"), node("Flatten", ["grid"], "heatmaps", axis=1)],
         [image], [value_info("heatmaps", ["batch", "n"])])
    save("bad_heat_nan", [pool("pixel_values", "grid"), node("Mul", ["grid", "nan"], "heatmaps")],
         [image], [value_info("heatmaps", ["batch", 3, 16, 12])], [("nan", floats(float("nan")))])
    # joints with no positive peak: the green map is nothing but zeros, the blue one under them
    save("heat_missing", [pool("pixel_values", "grid"), node("Mul", ["grid", "some"], "kept"),
                          node("Sub", ["kept", "less"], "heatmaps")],
         [image], [value_info("heatmaps", ["batch", 3, 16, 12])],
         [("some", floats(1, 0, 1).reshape(1, 3, 1, 1)), ("less", floats(0, 0, 10).reshape(1, 3, 1, 1))])


def two_inputs():
    """as a ViTPose++ export is: it takes the number of a dataset beside the picture"""
    dataset = helper.make_tensor_value_info("dataset_index", TensorProto.INT64, ["batch"])
    save("heat_plus", [pool("pixel_values", "heatmaps")],
         [value_info("pixel_values", ["batch", 3, 64, 48]), dataset],
         [value_info("heatmaps", ["batch", 3, 16, 12])])
    # one whose heatmaps are divided by the number plus one, so the points' scores say which
    # number it was given
    save("heat_dataset", [pool("pixel_values", "grid"), node("Cast", ["dataset_index"], "number", to=TensorProto.FLOAT),
                          node("Add", ["number", "one"], "divisor"), node("Unsqueeze", ["divisor", "axes"], "wide"),
                          node("Div", ["grid", "wide"], "heatmaps")],
         [value_info("pixel_values", ["batch", 3, 64, 48]), dataset],
         [value_info("heatmaps", ["batch", 3, 16, 12])],
         [("one", floats(1)), ("axes", np.array([1, 2, 3], dtype=np.int64))])


def narrow_scores():
    """two classes on a grid of two cells, a tie in the first and FP16's next number above it in
    the second: in FP16 what is interpolated between them rounds to the tie up to half way"""
    image = value_info("pixel_values", ["batch", 3, 16, 16])
    for name, kind, number in (("seg_fp16", np.float16, TensorProto.FLOAT16),
                               ("seg_fp32_tie", np.float32, TensorProto.FLOAT)):
        scores = numpy_helper.from_array(np.array([[[[1, 1]], [[1, 1.0009765625]]]], dtype=kind), "scores")
        save(name, [node("Constant", [], "logits", value=scores)], [image],
             [helper.make_tensor_value_info("logits", number, [1, 2, 1, 2])])
    # the same in BF16, whose next number above 1 is 1.0078125. numpy has no BF16, so the
    # tensor is written as the top halves of FP32 numbers
    scores = TensorProto(name="scores", data_type=TensorProto.BFLOAT16, dims=[1, 2, 1, 2])
    scores.raw_data = (np.array([1, 1, 1, 1.0078125], dtype=np.float32).view(np.uint32) >> 16).astype("<u2").tobytes()
    save("seg_bf16", [node("Constant", [], "logits", value=scores)], [image],
         [helper.make_tensor_value_info("logits", TensorProto.BFLOAT16, [1, 2, 1, 2])])


def fallbacks():
    """graphs DirectML cannot build and the CPU can, for the CPU retry"""
    for name, side in (("seg", 16), ("pose", 32)):
        unloadable(os.path.join("segment_pose", name), side, os.path.join("segment_pose", "rank9_" + name))


# ---------------------------------------------------------------------------- pictures
def pictures():
    quadrants = np.zeros((24, 32, 3), dtype=np.uint8)
    quadrants[:, :16] = (220, 20, 20)
    quadrants[:12, 16:] = (20, 220, 20)
    quadrants[12:, 16:] = (20, 20, 220)
    png("quadrants.png", quadrants)
    # all white and 226 wide: a box whose region ends on its last column, where 47 steps of a 48
    # wide input add up to a hair more than 225
    png("edge.png", np.full((240, 226, 3), 255, dtype=np.uint8))

    # 5 wide and 36 high: letterboxed to 16x16 it is resized to 2 pixels wide, where the
    # ratio aimed at says 2.22; and the same lying down
    thin = np.zeros((36, 5, 3), dtype=np.uint8)
    thin[:, :2] = (250, 0, 0)
    thin[:, 2:] = (0, 150, 0)
    png("thin.png", thin)
    png("low.png", thin.transpose(1, 0, 2))

    # a red, a green and a blue spot on black, soft at the edges so a peak has a slope
    y, x = np.mgrid[0:96, 0:80]
    blobs = np.zeros((96, 80, 3), dtype=np.uint8)
    for channel, (cx, cy) in enumerate([(22.3, 20.7), (55.0, 47.5), (30.6, 74.2)]):
        spot = 255 * np.exp(-((x - cx) ** 2 + (y - cy) ** 2) / (2 * 6.0 ** 2))
        blobs[..., channel] = np.round(spot).astype(np.uint8)
    png("blobs.png", blobs)

    # the same picture as a camera held sideways stores it: turned, with the EXIF orientation
    # (6) that says to turn it back
    exif = Image.Exif()
    exif[0x0112] = 6
    Image.fromarray(np.rot90(blobs).copy()).save(os.path.join(HERE, "pictures", "blobs_sideways.jpg"), "JPEG",
                                                 quality=100, subsampling=0, exif=exif)


# ---------------------------------------------------------------------------- descriptions
def model_folder(name, graph):
    with open(path(name, "onnx", "model.onnx"), "wb") as out:
        with open(path(graph + ".onnx"), "rb") as source:
            out.write(source.read())


def descriptions():
    stretched = {"size": [16, 16], "resize": "stretch", "filter": "nearest", "color": "rgb",
                 "scale": 0.00392156862745098}
    seg = {"task": "image-segmentation", "model": "seg.onnx", "labels": NAMES, "image": stretched}
    write_json("seg.json", seg)
    write_json("seg_last.json", dict(seg, model="seg_last.onnx"))
    write_json("seg_nhwc.json", dict(seg, model="seg_nhwc.onnx", image=dict(stretched, layout="nhwc")))
    write_json("seg_half.json", dict(seg, model="seg_half.onnx"))
    write_json("seg_ids.json", dict(seg, model="seg_ids.onnx"))
    write_json("seg_named.json", dict(seg, decoder="class-scores"))
    for name in ("seg_fp16", "seg_bf16", "seg_fp32_tie"):
        write_json(name + ".json", dict(seg, model=name + ".onnx", labels=["low", "high"]))
    write_json("seg_narrow.json", {"task": "image-segmentation", "model": "seg_narrow.onnx",
                                   "image": dict(stretched, size=[5, 3], layout="nhwc")})
    write_json("seg_letterbox.json", dict(seg, image=dict(stretched, resize="letterbox", pad=0)))
    write_json("seg_crop.json", dict(seg, image={"resize": "shortest-edge", "shortest_edge": 16,
                                                 "crop": [16, 16], "filter": "nearest", "color": "rgb",
                                                 "scale": 0.00392156862745098}))
    unnamed = {k: v for k, v in seg.items() if k != "labels"}
    write_json("seg_unnamed.json", unnamed)
    write_json("seg_aux.json", dict(seg, model="seg_half.onnx", output="aux"))
    write_json("bad_seg_names.json", dict(seg, model="bad_seg_names.onnx"))
    write_json("bad_seg_one.json", dict(unnamed, model="bad_seg_one.onnx"))
    write_json("bad_seg_flat.json", dict(seg, model="bad_seg_flat.onnx"))
    write_json("bad_seg_nan.json", dict(seg, model="bad_seg_nan.onnx"))
    write_json("bad_seg_labels.json", dict(seg, labels=["a", "b", "c", "d", "e"]))
    write_json("bad_seg_key.json", dict(seg, decoder="deeplab"))
    write_json("bad_seg_output.json", dict(seg, output="nothing"))

    # a folder as a SegFormer export is
    write_json(os.path.join("segformer", "config.json"), {"id2label": {str(i): n for i, n in enumerate(NAMES)}})
    segformer = {"image_processor_type": "SegformerFeatureExtractor", "size": {"height": 16, "width": 16},
                 "resample": 2, "image_mean": [0.485, 0.456, 0.406], "image_std": [0.229, 0.224, 0.225],
                 "do_reduce_labels": True}
    write_json(os.path.join("segformer", "preprocessor_config.json"), segformer)
    model_folder("segformer", "seg")
    # the same under the name of the class that works with Pillow
    write_json(os.path.join("segformer_pil", "config.json"), {"id2label": {str(i): n for i, n in enumerate(NAMES)}})
    write_json(os.path.join("segformer_pil", "preprocessor_config.json"),
               dict(segformer, image_processor_type="SegformerImageProcessorPil"))
    model_folder("segformer_pil", "seg")

    letterbox = {"size": [32, 32], "resize": "letterbox", "pad": 114, "filter": "nearest", "color": "rgb",
                 "scale": 0.00392156862745098}
    points = ["top_left", "bottom_right", "middle"]
    found = {"task": "pose-estimation", "model": "pose.onnx", "decoder": "yolo-v8-pose", "keypoints": points,
             "skeleton": [[0, 2], [2, 1]], "image": letterbox}
    write_json("pose.json", found)
    write_json("pose_named.json", dict(found, labels=["person"]))
    write_json("pose_transposed.json", dict(found, model="pose_transposed.onnx"))
    write_json("pose_loose.json", dict(found, iou=0.99))
    write_json("pose_edge.json", dict(found, model="pose_edge.onnx"))
    write_json("pose_two.json", dict(found, model="pose_two.onnx", labels=["person"]))
    write_json("pose_nms.json", dict(found, model="pose_nms.onnx"))
    write_json("pose_nms_named.json", dict(found, model="pose_nms.onnx", labels=["person"]))
    for name in ("pose_square", "pose_turned", "pose_outside"):
        write_json(name + ".json", dict(found, model=name + ".onnx"))
    write_json("pose_bad_nan.json", dict(found, model="bad_pose_nan.onnx"))
    write_json("pose_bad_nan_low.json", dict(found, model="bad_pose_nan_low.onnx"))
    write_json("pose_bad_inf_low.json", dict(found, model="bad_pose_inf_low.onnx"))
    write_json("pose_wide_low.json", dict(found, model="pose_wide_low.onnx"))
    write_json("pose_bad_logits.json", dict(found, model="bad_pose_logits.onnx"))
    write_json("pose_bad_points.json", dict(found, model="bad_pose_points.onnx"))
    write_json("pose_bad_count.json", dict(found, keypoints=points + ["a", "b"]))
    write_json("pose_bad_classes.json", dict(found, labels=["a", "b"]))
    write_json("pose_bad_decoder.json", dict(found, decoder="openpose"))
    write_json("pose_no_decoder.json", {k: v for k, v in found.items() if k != "decoder"})
    write_json("pose_no_names.json", {k: v for k, v in found.items() if k not in ("keypoints", "skeleton")})
    write_json("pose_bad_names.json", dict(found, keypoints="names.txt"))
    write_json("pose_bad_skeleton.json", dict(found, skeleton=[[0, 3]]))
    write_json("pose_bad_iou.json", dict(found, iou=2))
    write_json("pose_bad_padding.json", dict(found, box_padding=1.25))

    heat = {"task": "pose-estimation", "model": "heat.onnx", "decoder": "heatmap", "codec": "vitpose",
            "box_padding": 1.25, "keypoints": NAMES,
            "image": {"size": [48, 64], "resize": "stretch", "color": "rgb", "scale": 0.00392156862745098}}
    write_json("heat.json", heat)
    write_json("heat_no_codec.json", {k: v for k, v in heat.items() if k != "codec"})
    write_json("heat_bad_codec.json", dict(heat, codec="msra"))
    write_json("heat_udp.json", dict(heat, codec="udp"))
    write_json("pose_bad_codec.json", dict(found, codec="vitpose"))
    write_json("heat_missing.json", dict(heat, model="heat_missing.onnx"))
    write_json("heat_opencv.json", dict(heat, image=dict(heat["image"], filter="opencv-linear")))
    write_json("heat_bad_count.json", dict(heat, keypoints=["a", "b"]))
    write_json("heat_linear.json", dict(heat, image=dict(heat["image"], filter="bilinear")))
    write_json("heat_bad_filter.json", dict(heat, image=dict(heat["image"], filter="nearest")))
    write_json("heat_letterbox.json", dict(heat, image=dict(heat["image"], resize="letterbox", pad=114)))
    write_json("heat_bad_pad.json", dict(heat, image=dict(heat["image"], pad=114)))
    write_json("heat_bad_crop.json", dict(heat, image={"resize": "shortest-edge", "shortest_edge": 96,
                                                       "crop": [48, 64], "color": "rgb",
                                                       "scale": 0.00392156862745098}))
    write_json("heat_bad_flat.json", dict(heat, model="bad_heat_flat.onnx"))
    write_json("heat_bad_nan.json", dict(heat, model="bad_heat_nan.onnx"))
    write_json("heat_bad_iou.json", dict(heat, iou=0.5))
    write_json("heat_no_padding.json", {k: v for k, v in heat.items() if k != "box_padding"})
    write_json("heat_zero_padding.json", dict(heat, box_padding=0))
    unnamed = {k: v for k, v in heat.items() if k != "keypoints"}
    write_json("heat_unnamed.json", unnamed)
    # lines between points that only the first answer can show to be there or not
    write_json("heat_unnamed_lines.json", dict(unnamed, skeleton=[[0, 2]]))
    write_json("heat_unnamed_past.json", dict(unnamed, skeleton=[[0, 3]]))

    # a folder as a ViTPose export is: no description
    names = {"id2label": {str(i): n for i, n in enumerate(NAMES)}, "edges": [[0, 1], [1, 2]]}
    vitpose = {"image_processor_type": "VitPoseImageProcessor", "size": {"height": 64, "width": 48},
               "do_affine_transform": True, "do_rescale": True, "do_normalize": False,
               "rescale_factor": 0.00392156862745098, "image_mean": [0.485, 0.456, 0.406],
               "image_std": [0.229, 0.224, 0.225], "normalize_factor": 200}
    write_json(os.path.join("vitpose", "config.json"), names)
    write_json(os.path.join("vitpose", "preprocessor_config.json"), vitpose)
    model_folder("vitpose", "heat")
    write_json(os.path.join("vitpose_plus", "config.json"), names)
    write_json(os.path.join("vitpose_plus", "preprocessor_config.json"), vitpose)
    model_folder("vitpose_plus", "heat_plus")
    write_json(os.path.join("vitpose_dataset", "config.json"), names)
    write_json(os.path.join("vitpose_dataset", "preprocessor_config.json"), vitpose)
    write_json(os.path.join("vitpose_dataset", "objeck_model.json"), {"dataset_index": 1})
    write_json(os.path.join("vitpose_dataset", "zero.json"), {"dataset_index": 0})
    write_json(os.path.join("vitpose_dataset", "word.json"), {"dataset_index": "coco"})
    model_folder("vitpose_dataset", "heat_dataset")
    write_json("heat_dataset_none.json", dict(heat, dataset_index=0))
    for name, asked in (("vitpose_no_affine", False), ("vitpose_affine_word", "false")):
        write_json(os.path.join(name, "config.json"), names)
        write_json(os.path.join(name, "preprocessor_config.json"), dict(vitpose, do_affine_transform=asked))
        model_folder(name, "heat")
    write_json(os.path.join("vitpose_pil", "config.json"), names)
    write_json(os.path.join("vitpose_pil", "preprocessor_config.json"),
               dict(vitpose, image_processor_type="VitPoseImageProcessorPil"))
    model_folder("vitpose_pil", "heat")

    # one whose processor config cuts the input after it is made, which a box sampled
    # straight into the input does not allow for
    write_json(os.path.join("vitpose_cropped", "preprocessor_config.json"),
               {"image_processor_type": "VitPoseImageProcessor", "size": {"height": 72, "width": 56},
                "do_center_crop": True, "crop_size": {"height": 64, "width": 48}, "do_rescale": True,
                "do_normalize": False, "rescale_factor": 0.00392156862745098})
    model_folder("vitpose_cropped", "heat")


# ---------------------------------------------------------------------------- references
def picture(name):
    return Image.open(os.path.join(HERE, "pictures", name)).convert("RGB")


def run(graph, tensor):
    session = onnxruntime.InferenceSession(path(graph + ".onnx"), providers=["CPUExecutionProvider"])
    return session.run(None, {session.get_inputs()[0].name: tensor})[0]


def write_map(name, classes):
    with open(path(name), "w", newline="\n") as out:
        for row in classes:
            out.write("".join(str(int(v)) for v in row) + "\n")


def class_maps():
    """What a stretch gives: the scores interpolated to the picture's size, then argmax."""
    for name in ("quadrants", "wide", "tall"):
        image = picture(name + ".png")
        small = np.asarray(image.resize((16, 16), Image.NEAREST), dtype=np.float32) * np.float32(1 / 255)
        scores = torch.from_numpy(run("seg", small.transpose(2, 0, 1)[None]))
        full = torch.nn.functional.interpolate(scores, size=(image.height, image.width), mode="bilinear",
                                               align_corners=False)
        write_map("map_%s.txt" % name, full.argmax(dim=1)[0].numpy())

    from transformers import SegformerImageProcessorPil

    processor = SegformerImageProcessorPil(size={"height": 16, "width": 16}, resample=2,
                                           image_mean=[0.485, 0.456, 0.406], image_std=[0.229, 0.224, 0.225])

    class Outputs:
        pass

    for name in ("wide", "tall"):
        image = picture(name + ".png")
        outputs = Outputs()
        outputs.logits = torch.from_numpy(run("seg", processor(images=image, return_tensors="np")["pixel_values"]))
        classes = processor.post_process_semantic_segmentation(outputs, target_sizes=[(image.height, image.width)])
        write_map("segformer_%s.txt" % name, classes[0].numpy())


def poses():
    """ViTPose's processor on the heatmap graph: the points and scores it reports."""
    from transformers import VitPoseImageProcessorPil

    processor = VitPoseImageProcessorPil(size={"height": 64, "width": 48}, do_normalize=False)
    image = picture("blobs.png")

    class Outputs:
        pass

    # a box of the whole picture, one inside it and one that reaches outside
    boxes = {"whole": [0, 0, 80, 96], "inside": [10.5, 8.0, 55.0, 80.0], "over": [-12.0, 30.0, 70.0, 90.0]}
    for name, box in boxes.items():
        made = processor(images=image, boxes=[[box]], return_tensors="np")["pixel_values"]
        outputs = Outputs()
        outputs.heatmaps = torch.from_numpy(run("heat", np.asarray(made, dtype=np.float32)))
        found = processor.post_process_pose_estimation(outputs, boxes=[[box]])[0][0]
        with open(path("pose_%s.txt" % name), "w", newline="\n") as out:
            for label, point, score in zip(found["labels"], found["keypoints"], found["scores"]):
                out.write("%d %.6f %.6f %.6f\n" % (int(label), point[0], point[1], score))


def main():
    pictures()
    segmentation_graphs()
    pose("pose")
    pose("pose_transposed", transposed=True)
    pose("bad_pose_logits", logits=True)
    pose("bad_pose_points", bad_points=True)
    pose("pose_edge", edge=True)
    pose("bad_pose_nan", nan_point=True)
    # under the threshold: a box or a point that is not a number is refused all the same, and
    # an infinite size is let pass
    pose("bad_pose_nan_low", low=(0, np.nan))
    pose("bad_pose_inf_low", low=(7, -np.inf))
    pose("pose_wide_low", low=(2, np.inf))
    fixed_poses()
    heatmap_graphs()
    two_inputs()
    narrow_scores()
    fallbacks()
    descriptions()
    class_maps()
    poses()


if __name__ == "__main__":
    main()
