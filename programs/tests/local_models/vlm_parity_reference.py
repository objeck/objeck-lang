"""Records, for one downloaded vision-language model folder, the greedy replies of a loop
written here over ONNX Runtime, for vlm_parity.obs to check TextGenerator against.

    python -I -X utf8 vlm_parity_reference.py <model folder> <picture folder> <out.json>
        [--tokens 32] [--cases 0,1,2] [--processor processing_phi3_v.py]

Needs onnxruntime, numpy, Pillow, tokenizers, transformers and jinja2. The folders
understood are the two the check was written on:

  an idefics3 folder (onnx/vision_encoder.onnx, onnx/embed_tokens.onnx,
  onnx/decoder_model_merged.onnx, preprocessor_config.json), such as SmolVLM-256M-Instruct;
  an onnxruntime-genai Phi-3 Vision folder (genai_config.json). Its image transform is
  written here from microsoft/Phi-3-vision-128k-instruct's image_processing_phi3_v.py.

A prompt's ids come from the publisher's own code, not from a formula written here. The
folder's chat template is rendered by transformers. For idefics3, transformers' own
Idefics3Processor writes each picture's marks and tokenizes. For Phi-3 Vision, --processor
names processing_phi3_v.py of microsoft/Phi-3-vision-128k-instruct, and its method that
splits the text at the picture marks and fills in their places is run (that method only,
with numpy where it uses torch). One thing differs there, on purpose: that file tokenizes
each piece of text with the tokenizer's special tokens, so it puts <s> at the start and
after every picture, while onnxruntime-genai, which these ONNX files are exported for, adds
none. TextGenerator follows onnxruntime-genai, so the pieces are tokenized without them.

Only the ONNX files are the same as TextGenerator's. The graphs run on the CPU provider.

A picture is turned as its EXIF orientation says before anything else, as TextGenerator
reads it (and as a person sees it). The publishers' processors leave that to the caller.

Besides the replies, <out.json> holds each prompt's ids, image positions and the shapes of the
vision graph's inputs, and those inputs go to <out.json>.<case>.<picture>.<input>.bin beside it, 8 bytes a number.
"""

import argparse
import ast
import json
import math
import os
import re
import time

import numpy as np
import onnxruntime
from PIL import Image, ImageOps
from tokenizers import Tokenizer

CASES = [
    [("user", "Describe this image in one sentence.", ["dog.jpg"])],
    [("user", "What is the person doing?", ["yoga_pose.jpg"])],
    [("user", "What is in this picture?", ["bar.jpg"])],
    [("user", "What is different between these two pictures?", ["dog.jpg", "bar.jpg"])],
    [("user", "What animal is this?", ["dog.jpg"]), ("assistant", "A dog.", []), ("user", "What color is it?", [])],
    [("user", "What is the capital of France?", [])],
    [("user", "What is this?", ["dog.jpg"]), ("assistant", "A dog.", []), ("user", "And this one?", ["yoga_pose.jpg"])],
]


def open_picture(path):
    """upright, in the file's own mode: what becomes of transparency is the processor's to say"""
    return ImageOps.exif_transpose(Image.open(path))


def session(folder, name):
    return onnxruntime.InferenceSession(os.path.join(folder, name), providers=["CPUExecutionProvider"])


def empty_cache(decoder, heads, size):
    past = {}
    for one in decoder.get_inputs():
        if one.name.startswith("past_key_values."):
            kind = np.float16 if "float16" in one.type else np.float32
            shape = (1, one.shape[1] if isinstance(one.shape[1], int) else heads, 0,
                     one.shape[3] if isinstance(one.shape[3], int) else size)
            past[one.name] = np.zeros(shape, kind)
    return past


def decode(embed, decoder, rows, past, stops, limit):
    """greedy, one token a step after the prompt"""
    declared = {one.name for one in decoder.get_inputs()}
    outputs = ["logits"] + [name.replace("past_key_values.", "present.") for name in past]
    past = dict(past)
    step, total, written = rows, 0, []
    while len(written) < limit:
        total += step.shape[1]
        feed = {"inputs_embeds": step, "attention_mask": np.ones((1, total), np.int64)}
        if "position_ids" in declared:
            feed["position_ids"] = np.arange(total - step.shape[1], total, dtype=np.int64)[None, :]
        feed.update(past)
        results = decoder.run(outputs, feed)
        token = int(np.argmax(results[0][0, -1]))
        for name, value in zip(past, results[1:]):
            past[name] = value
        written.append(token)
        if token in stops:
            break
        step = embed.run(None, {"input_ids": np.array([[token]], np.int64)})[0]
    return written


class Idefics3:
    def __init__(self, folder, source):
        from transformers import AutoTokenizer
        from transformers.models.idefics3.image_processing_pil_idefics3 import Idefics3ImageProcessorPil
        from transformers.models.idefics3.processing_idefics3 import Idefics3Processor
        self.processor = Idefics3ImageProcessorPil.from_pretrained(folder, local_files_only=True)
        with open(os.path.join(folder, "processor_config.json"), encoding="utf-8") as handle:
            length = json.load(handle)["image_seq_len"]
        template = os.path.join(folder, "chat_template.json")
        template = template if os.path.exists(template) else os.path.join(folder, "tokenizer_config.json")
        with open(template, encoding="utf-8") as handle:
            template = json.load(handle)["chat_template"]
        self.publisher = Idefics3Processor(
            image_processor=self.processor, tokenizer=AutoTokenizer.from_pretrained(folder, local_files_only=True),
            image_seq_len=length, chat_template=template)
        with open(os.path.join(folder, "config.json"), encoding="utf-8") as handle:
            config = json.load(handle)
        self.image_id = config["image_token_id"]
        text = config["text_config"]
        self.heads, self.size = text["num_key_value_heads"], text["head_dim"]
        self.tokenizer = Tokenizer.from_file(os.path.join(folder, "tokenizer.json"))
        self.vision = session(folder, "onnx/vision_encoder.onnx")
        self.embed = session(folder, "onnx/embed_tokens.onnx")
        self.decoder = session(folder, "onnx/decoder_model_merged.onnx")
        self.stops = {self.tokenizer.token_to_id("<end_of_utterance>"), self.tokenizer.token_to_id("<|im_end|>")}

    def picture(self, image):
        out = self.processor(images=[image], return_row_col_info=True)
        pixels = np.asarray(out["pixel_values"], dtype=np.float32)
        mask = np.asarray(out["pixel_attention_mask"]).astype(bool)
        rows, columns = out["rows"][0][0], out["cols"][0][0]
        self.inputs.append({"pixel_values": pixels, "pixel_attention_mask": mask})
        features = self.vision.run(None, self.inputs[-1])[0]
        return features.reshape(-1, features.shape[-1])

    def prompt(self, messages, pictures):
        turns, images, features = [], [], []
        self.inputs = []
        for role, content, names in messages:
            turns.append({"role": role, "content": [{"type": "image"} for _ in names] + [{"type": "text", "text": content}]})
            for name in names:
                images.append(open_picture(os.path.join(pictures, name)))
                features.append(self.picture(images[-1]))
        text = self.publisher.apply_chat_template(turns, add_generation_prompt=True, tokenize=False)
        out = self.publisher(text=text, images=images or None, return_tensors="np")
        ids = [int(token) for token in out["input_ids"][0]]
        embeds = self.embed.run(None, {"input_ids": np.array([ids], np.int64)})[0].copy()
        self.at = [i for i, token in enumerate(ids) if token == self.image_id]
        if features:
            at = self.at
            rows = np.concatenate(features)
            assert len(at) == len(rows), (len(at), len(rows))
            embeds[0, at] = rows.astype(embeds.dtype)
        return ids, embeds


def cubic_weights(new, old, a=-0.75):
    """torch's bicubic with align_corners false, no antialiasing"""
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


class Phi3V:
    TILE, CROPS = 336, 16

    def __init__(self, folder, source):
        from transformers import AutoTokenizer
        if not source:
            raise SystemExit("a Phi-3 Vision folder needs --processor processing_phi3_v.py")
        self.publisher = AutoTokenizer.from_pretrained(folder, local_files_only=True, trust_remote_code=False)
        self.fill = publisher_method(source, "_convert_images_texts_to_inputs")
        with open(os.path.join(folder, "genai_config.json"), encoding="utf-8") as handle:
            model = json.load(handle)["model"]
        self.heads = model["decoder"]["num_key_value_heads"]
        self.size = model["decoder"]["head_size"]
        eos = model["eos_token_id"]
        self.stops = set(eos if isinstance(eos, list) else [eos])
        self.tokenizer = Tokenizer.from_file(os.path.join(folder, "tokenizer.json"))
        self.vision = session(folder, model["vision"]["filename"])
        self.embed = session(folder, model["embedding"]["filename"])
        self.decoder = session(folder, model["decoder"]["filename"])

    def picture(self, image):
        # what the publisher's preprocess does first: transformers puts transparency on white
        from transformers.image_transforms import convert_to_rgb
        image = convert_to_rgb(image)
        n = self.TILE
        width, height = image.size
        turned = width < height
        if turned:
            image = image.transpose(Image.TRANSPOSE)
            width, height = image.size
        ratio = width / height
        scale = 1
        while scale * math.ceil(scale / ratio) <= self.CROPS:
            scale += 1
        scale -= 1
        new_width = scale * n
        new_height = int(new_width / ratio)
        image = image.resize((new_width, new_height), Image.BILINEAR)
        target = math.ceil(new_height / n) * n
        padded = Image.new("RGB", (new_width, target), (255, 255, 255))
        padded.paste(image, (0, (target - new_height) // 2))
        if turned:
            padded = padded.transpose(Image.TRANSPOSE)
        mean = np.array([0.48145466, 0.4578275, 0.40821073], np.float32)
        std = np.array([0.26862954, 0.26130258, 0.27577711], np.float32)
        pixels = ((np.asarray(padded, np.float32) / 255.0 - mean) / std).transpose(2, 0, 1)
        channels, height, width = pixels.shape
        wy, wx = cubic_weights(n, height), cubic_weights(n, width)
        whole = np.stack([wy @ pixels[c].astype(np.float64) @ wx.T for c in range(channels)]).astype(np.float32)
        rows, columns = height // n, width // n
        tiles = pixels.reshape(channels, rows, n, columns, n).transpose(1, 3, 0, 2, 4).reshape(-1, channels, n, n)
        views = np.concatenate([whole[None], tiles])
        views = np.concatenate([views, np.zeros((self.CROPS + 1 - len(views), channels, n, n), np.float32)])
        kind = np.float16 if "float16" in self.vision.get_inputs()[0].type else np.float32
        sizes = np.array([[height, width]], np.int64)
        # saved as the processor made them, before a float16 graph's rounding
        self.inputs.append({"pixel_values": views[None], "image_sizes": sizes})
        features = self.vision.run(None, {"pixel_values": views[None].astype(kind), "image_sizes": sizes})[0]
        features = features.reshape(-1, features.shape[-1])
        assert len(features) == (rows * columns + 1) * 144 + 1 + (rows + 1) * 12
        return features

    def prompt(self, messages, pictures):
        turns, features = [], []
        self.inputs = []
        for role, content, names in messages:
            marks = ""
            for name in names:
                features.append(self.picture(open_picture(os.path.join(pictures, name))))
                marks += f"<|image_{len(features)}|>\n"
            turns.append({"role": role, "content": marks + content})
        text = self.publisher.apply_chat_template(turns, add_generation_prompt=True, tokenize=False)

        class Pieces:
            """the publisher's tokenizer without its special tokens, as onnxruntime-genai"""
            def __init__(self, tokenizer):
                self.tokenizer = tokenizer

            def __call__(self, chunk, **ignored):
                return self.tokenizer(chunk, add_special_tokens=False)

        if features:
            owner = type("Processor", (), {"tokenizer": Pieces(self.publisher)})()
            images = {"num_img_tokens": [len(rows) for rows in features], "pixel_values": features, "image_sizes": None}
            filled = [int(token) for token in self.fill(owner, images, text)["input_ids"][0]]
        else:
            filled = self.publisher(text, add_special_tokens=False).input_ids
        # the publisher's placeholders are below zero
        self.at = [i for i, token in enumerate(filled) if token < 0]
        ids = [max(token, 0) for token in filled]
        embeds = self.embed.run(None, {"input_ids": np.array([ids], np.int64)})[0].copy()
        if features:
            embeds[0, self.at] = np.concatenate(features).astype(embeds.dtype)
        return ids, embeds


def publisher_method(path, name):
    """one method of the publisher's processor, compiled with numpy where it uses torch"""
    with open(path, encoding="utf-8") as handle:
        source = handle.read()
    method = next(node for node in ast.walk(ast.parse(source))
                  if isinstance(node, ast.FunctionDef) and node.name == name)

    class Ids(np.ndarray):
        def unsqueeze(self, at):
            return np.expand_dims(self, at).view(Ids)

        def to(self, kind):
            return self.astype(kind)

    class Torch:
        long = np.int64

        @staticmethod
        def tensor(values, dtype):
            return np.array(values, dtype).view(Ids)

    space = {"torch": Torch, "re": re, "BatchFeature": lambda data: data, "List": list, "Optional": None}
    method.returns = None
    for argument in method.args.args:
        argument.annotation = None
    exec(compile(ast.Module(body=[method], type_ignores=[]), path, "exec"), space)
    return space[name]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("folder")
    parser.add_argument("pictures")
    parser.add_argument("out")
    parser.add_argument("--tokens", type=int, default=32)
    parser.add_argument("--cases", default="")
    parser.add_argument("--processor", default="")
    args = parser.parse_args()

    kind = Phi3V if os.path.exists(os.path.join(args.folder, "genai_config.json")) else Idefics3
    model = kind(args.folder, args.processor)
    past = empty_cache(model.decoder, model.heads, model.size)
    chosen = [CASES[int(i)] for i in args.cases.split(",")] if args.cases else CASES

    cases = []
    for number, messages in enumerate(chosen):
        started = time.time()
        ids, embeds = model.prompt(messages, args.pictures)
        written = decode(model.embed, model.decoder, embeds, past, model.stops, args.tokens)
        kept = written[:-1] if written[-1] in model.stops else written
        text = model.tokenizer.decode(kept, skip_special_tokens=True)
        files, shapes = [], []
        for index, inputs in enumerate(model.inputs):
            names = []
            shapes.append([list(np.asarray(value).shape) for value in inputs.values()])
            for name, value in inputs.items():
                names.append(f"{os.path.basename(args.out)}.{number}.{index}.{name}.bin")
                np.asarray(value, np.float64).tofile(os.path.join(os.path.dirname(args.out) or ".", names[-1]))
            files.append(names)
        cases.append({"messages": [{"role": role, "content": content, "pictures": names}
                                   for role, content, names in messages],
                      "input_tokens": len(ids), "written": written, "text": text,
                      "ids": [int(token) for token in ids], "positions": [int(at) for at in model.at], "inputs": files, "shapes": shapes})
        print(number, len(ids), "in,", len(written), "out,", round(time.time() - started, 1), "s:", text, flush=True)

    with open(args.out, "w", encoding="utf-8") as handle:
        json.dump({"tokens": args.tokens, "cases": cases}, handle)


if __name__ == "__main__":
    main()
