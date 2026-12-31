"""What the reference code makes of real segmentation and pose models, for
segment_pose_parity.obs to check ImageSegmenter and PoseEstimator against. Both run the same
ONNX file.

    python -I segment_pose_reference.py segformer <model folder> <out folder> <pictures...>
    python -I segment_pose_reference.py mobilevit <model folder> <out folder> <pictures...>
    python -I segment_pose_reference.py fcn       <model folder> <out folder> <pictures...>
    python -I segment_pose_reference.py yolo-pose <model folder> <out folder> <pictures...>
    python -I segment_pose_reference.py vitpose   <model folder> <out folder> <boxes.txt> <pictures...>

Give lossless pictures (PNG): two JPEG decoders need not agree.

- segformer, mobilevit: Hugging Face's image processor (Pillow backend) and its
  post_process_semantic_segmentation. For a centre crop, transformers lays the cropped input's
  scores over the whole picture; here they go back where the crop was taken from, which is
  what the library does, and the script refuses a picture whose crop does not fall on whole
  pixels. "mobilevit-stretched" writes transformers' own answer, to see how much that is.
- fcn: torchvision's FCN transforms (shortest edge 520, ImageNet normalization), the scores
  interpolated back to the picture.
- yolo-pose: Ultralytics' letterbox, non-maximum suppression and scaling. It writes
  <out>/yolo-pose.txt, a line a person: picture, box (x y width height), score, then x y score
  for each point, and "<picture> none" for a picture with nobody in it. Those boxes serve as
  vitpose's boxes.txt.
- vitpose: Hugging Face's VitPoseImageProcessor (Pillow backend) and its
  post_process_pose_estimation, for each box of boxes.txt. It writes <out>/vitpose.txt in the
  same form.
"""

import os
import sys

import numpy as np
import onnxruntime
import torch
from PIL import Image, ImageOps


def session(folder, name="onnx/model.onnx"):
    return onnxruntime.InferenceSession(os.path.join(folder, name), providers=["CPUExecutionProvider"])


def run(model, tensor):
    # an FP16 export takes FP16, as the library gives it
    if model.get_inputs()[0].type == "tensor(float16)":
        tensor = tensor.astype(np.float16)
    return model.run(None, {model.get_inputs()[0].name: tensor})[0]


def stem(path):
    return os.path.splitext(os.path.basename(path))[0]


def distinct(pictures):
    """References are named by picture file name, so two pictures of one name would share one:
    the second would overwrite the first's, which could then pass falsely."""
    seen = {}
    for picture in pictures:
        # (without regard to case, as the files of Windows and macOS are named)
        name = stem(picture).lower()
        if name in seen:
            raise SystemExit("%s and %s: give the pictures distinct names" % (seen[name], picture))
        seen[name] = picture


def upright(picture):
    """The picture as it is meant to be seen, turned as its EXIF orientation says: what the
    library decodes, and what cv2.imread gives."""
    return ImageOps.exif_transpose(Image.open(picture)).convert("RGB")


def write_map(path, classes):
    with open(path, "w", newline="\n") as out:
        out.write("%d %d\n" % (classes.shape[1], classes.shape[0]))
        for row in classes:
            out.write(" ".join(str(int(v)) for v in row) + "\n")


class Outputs:
    pass


def huggingface_maps(kind, folder, out, pictures, stretched=False):
    import transformers

    kinds = {"segformer": "SegformerImageProcessorPil", "mobilevit": "MobileViTImageProcessorPil"}
    processor = getattr(transformers, kinds[kind]).from_pretrained(folder)
    model = session(folder)
    for picture in pictures:
        image = upright(picture)
        made = processor(images=image, return_tensors="np")["pixel_values"]
        outputs = Outputs()
        outputs.logits = torch.from_numpy(run(model, np.asarray(made, dtype=np.float32)))
        width, height = image.size
        target = (height, width)
        left = top = 0
        if kind == "mobilevit" and not stretched:
            # where the crop was taken from, in the picture's pixels
            edge = processor.size["shortest_edge"]
            short, long = min(width, height), max(width, height)
            resized = (edge, int(edge * long / short))
            resized = resized if width <= height else resized[::-1]
            crop = processor.crop_size
            parts = [(width, resized[0], crop["width"]), (height, resized[1], crop["height"])]
            sizes, offsets = [], []
            for original, size, kept in parts:
                # (below zero where the crop is the larger, and the picture is padded into it,
                # as transformers' center_crop places it)
                offset = (size - kept) // 2
                if (kept * original) % size or (offset * original) % size:
                    raise SystemExit("%s: the crop does not fall on whole pixels" % picture)
                sizes.append(kept * original // size)
                offsets.append(offset * original // size)
            left, top = offsets
            target = (sizes[1], sizes[0])
        found = processor.post_process_semantic_segmentation(outputs, target_sizes=[target])[0].numpy()
        classes = np.full((height, width), -1, dtype=np.int64)
        # what was scored of the padding around a picture smaller than the crop is left out
        kept = found[max(-top, 0):, max(-left, 0):][:height - max(top, 0), :width - max(left, 0)]
        classes[max(top, 0):max(top, 0) + kept.shape[0], max(left, 0):max(left, 0) + kept.shape[1]] = kept
        write_map(os.path.join(out, "%s.map" % stem(picture)), classes)


def torchvision_maps(folder, out, pictures):
    model = session(folder, "fcn-resnet50-12.onnx")
    mean = np.array([0.485, 0.456, 0.406], dtype=np.float32)
    std = np.array([0.229, 0.224, 0.225], dtype=np.float32)
    for picture in pictures:
        image = upright(picture)
        width, height = image.size
        if width <= height:
            size = (520, int(520 * height / width))
        else:
            size = (int(520 * width / height), 520)
        small = np.asarray(image.resize(size, Image.BILINEAR), dtype=np.float32) / 255.0
        tensor = ((small - mean) / std).transpose(2, 0, 1)[None].astype(np.float32)
        scores = torch.from_numpy(run(model, tensor))
        full = torch.nn.functional.interpolate(scores, size=(height, width), mode="bilinear", align_corners=False)
        write_map(os.path.join(out, "%s.map" % stem(picture)), full.argmax(dim=1)[0].numpy())


def person(picture, box, score, points):
    numbers = [box[0], box[1], box[2], box[3], score]
    for x, y, s in points:
        numbers += [x, y, s]
    return stem(picture) + " " + " ".join("%.5f" % n for n in numbers) + "\n"


def yolo_poses(folder, out, pictures, threshold=0.25):
    import cv2
    from ultralytics.data.augment import LetterBox
    from ultralytics.utils import ops
    from ultralytics.utils.nms import non_max_suppression

    model = session(folder)
    with open(os.path.join(out, "yolo-pose.txt"), "w", newline="\n") as lines:
        for picture in pictures:
            image = cv2.imread(picture, cv2.IMREAD_COLOR)
            boxed = LetterBox((640, 640), auto=False, stride=32)(image=image)
            tensor = boxed[:, :, ::-1].transpose(2, 0, 1)[None].astype(np.float32) / 255.0
            raw = torch.from_numpy(run(model, np.ascontiguousarray(tensor)))
            found = non_max_suppression(raw, threshold, 0.45, nc=1)[0]
            boxes = ops.scale_boxes((640, 640), found[:, :4].clone(), image.shape[:2])
            points = ops.scale_coords((640, 640), found[:, 6:].clone().view(len(found), 17, 3), image.shape[:2])
            if not len(found):
                lines.write(stem(picture) + " none\n")
            for row, box, person_points in zip(found, boxes.numpy(), points.numpy()):
                box = [box[0], box[1], box[2] - box[0], box[3] - box[1]]
                lines.write(person(picture, box, float(row[4]), person_points))


def vit_poses(folder, out, boxes_file, pictures):
    from transformers import VitPoseImageProcessorPil

    processor = VitPoseImageProcessorPil.from_pretrained(folder)
    model = session(folder)
    wanted = [line.split() for line in open(boxes_file) if line.strip()]
    with open(os.path.join(out, "vitpose.txt"), "w", newline="\n") as lines:
        for picture in pictures:
            image = upright(picture)
            for row in wanted:
                if row[0] != stem(picture) or row[1] == "none":
                    continue
                box = [float(v) for v in row[1:5]]
                made = processor(images=image, boxes=[[box]], return_tensors="np")["pixel_values"]
                outputs = Outputs()
                outputs.heatmaps = torch.from_numpy(run(model, np.asarray(made, dtype=np.float32)))
                found = processor.post_process_pose_estimation(outputs, boxes=[[box]])[0][0]
                points = [(p[0], p[1], s) for p, s in
                          zip(found["keypoints"].tolist(), found["scores"].tolist())]
                score = sum(p[2] for p in points) / len(points)
                lines.write(person(picture, box, score, points))


def main():
    if len(sys.argv) < 5:
        raise SystemExit(__doc__)
    kind, folder, out = sys.argv[1], sys.argv[2], sys.argv[3]
    distinct(sys.argv[5:] if kind == "vitpose" else sys.argv[4:])
    os.makedirs(out, exist_ok=True)
    if kind in ("segformer", "mobilevit"):
        huggingface_maps(kind, folder, out, sys.argv[4:])
    elif kind == "mobilevit-stretched":
        huggingface_maps("mobilevit", folder, out, sys.argv[4:], stretched=True)
    elif kind == "fcn":
        torchvision_maps(folder, out, sys.argv[4:])
    elif kind == "yolo-pose":
        yolo_poses(folder, out, sys.argv[4:])
    elif kind == "vitpose":
        vit_poses(folder, out, sys.argv[4], sys.argv[5:])
    else:
        raise SystemExit(__doc__)


if __name__ == "__main__":
    main()
