"""Records, for one downloaded model folder, the greedy replies of a loop written here over
ONNX Runtime, for generator_parity.obs to check TextGenerator against.

    python -I -X utf8 generator_parity_reference.py <model folder> <out.json>
        [--model onnx/model_q4.onnx] [--penalty 1.0] [--tokens 48]

Needs onnxruntime, numpy, torch and transformers. The prompt is transformers'
apply_chat_template and tokenizer, the next token transformers' repetition penalty and the
largest logit; only the ONNX file is the same as TextGenerator's.
"""

import argparse
import json
import os
import time

import numpy as np
import onnxruntime
import torch
from transformers import AutoTokenizer
from transformers.generation.logits_process import RepetitionPenaltyLogitsProcessor

QUESTION = {"role": "user", "content": "What is 17 times 23?"}
CHATS = [
    [QUESTION],
    [{"role": "system", "content": "Answer in one short sentence."}, {"role": "user", "content": "What is the capital of France?"}],
    [QUESTION, {"role": "assistant", "content": "17 times 23 is 391."}, {"role": "user", "content": "And 391 divided by 17?"}],
    [{"role": "user", "content": "Reply with exactly these characters: caf\u00e9 \u4e16\u754c \U0001F600 \U0001F1EB\U0001F1F7"}],
    [{"role": "user", "content": "Say hello in Japanese, Korean and Greek, with three emoji."}],
    [{"role": "user", "content": "Write a Python function that returns the square of a number."}],
    [{"role": "user", "content": "Count from 1 to 30, separated by commas."}],
]
COMPLETIONS = ["The capital of France is", "def fibonacci(n):\n", "\u3053\u3093\u306b\u3061\u306f"]


def cache_shapes(session, folder):
    with open(os.path.join(folder, "config.json"), encoding="utf-8") as handle:
        config = json.load(handle)
    heads = config.get("num_key_value_heads", config.get("num_attention_heads"))
    size = config.get("head_dim") or config["hidden_size"] // config["num_attention_heads"]
    shapes = {}
    for one in session.get_inputs():
        if one.name.startswith("past_key_values."):
            kind = np.float16 if "float16" in one.type else np.float32
            shape = (1, one.shape[1] if isinstance(one.shape[1], int) else heads, 0,
                     one.shape[3] if isinstance(one.shape[3], int) else size)
            shapes[one.name] = np.zeros(shape, kind)
    return shapes


def stop_ids(folder, tokenizer):
    ids = {tokenizer.eos_token_id}
    for name, path in (("generation_config.json", ("eos_token_id",)), ("genai_config.json", ("model", "eos_token_id"))):
        file = os.path.join(folder, name)
        if os.path.exists(file):
            with open(file, encoding="utf-8") as handle:
                value = json.load(handle)
            for key in path:
                value = value.get(key) if value is not None else None
            if value is not None:
                ids.update(value if isinstance(value, list) else [value])
    return ids


def generate(session, empty, stops, prompt, penalty, limit):
    declared = {one.name for one in session.get_inputs()}
    outputs = ["logits"] + [name.replace("past_key_values.", "present.") for name in empty]
    process = RepetitionPenaltyLogitsProcessor(penalty) if penalty != 1.0 else None
    past = dict(empty)
    tokens = list(prompt)
    feed_ids = list(prompt)
    written = []
    while len(written) < limit:
        total = len(tokens)
        feed = {"input_ids": np.array([feed_ids], np.int64)}
        if "attention_mask" in declared:
            feed["attention_mask"] = np.ones((1, total), np.int64)
        if "position_ids" in declared:
            feed["position_ids"] = np.arange(total - len(feed_ids), total, dtype=np.int64)[None, :]
        feed.update(past)
        results = session.run(outputs, feed)
        scores = torch.from_numpy(np.asarray(results[0][0, -1], np.float32).copy())[None, :]
        if process is not None:
            scores = process(torch.tensor([tokens], dtype=torch.long), scores)
        token = int(torch.argmax(scores[0]))
        for name, value in zip(empty, results[1:]):
            past[name] = value
        written.append(token)
        tokens.append(token)
        feed_ids = [token]
        if token in stops:
            break
    return written


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("folder")
    parser.add_argument("out")
    parser.add_argument("--model", default="")
    parser.add_argument("--penalty", type=float, default=1.0)
    parser.add_argument("--tokens", type=int, default=48)
    args = parser.parse_args()

    graph = args.model
    if not graph:
        for name in ("model.onnx", "onnx/model.onnx"):
            if os.path.exists(os.path.join(args.folder, name)):
                graph = name
                break
    if not graph:
        with open(os.path.join(args.folder, "genai_config.json"), encoding="utf-8") as handle:
            graph = json.load(handle)["model"]["decoder"]["filename"]

    tokenizer = AutoTokenizer.from_pretrained(args.folder, local_files_only=True, trust_remote_code=False)
    session = onnxruntime.InferenceSession(os.path.join(args.folder, graph), providers=["CPUExecutionProvider"])
    empty = cache_shapes(session, args.folder)
    stops = stop_ids(args.folder, tokenizer)

    cases = []
    started = time.time()
    for messages in CHATS:
        text = tokenizer.apply_chat_template(messages, tokenize=False, add_generation_prompt=True)
        cases.append({"messages": messages, "prompt": text, "ids": tokenizer.encode(text, add_special_tokens=False)})
    for text in COMPLETIONS:
        cases.append({"prompt": text, "ids": tokenizer.encode(text)})

    count = 0
    for case in cases:
        written = generate(session, empty, stops, case["ids"], args.penalty, args.tokens)
        kept = written[:-1] if written[-1] in stops else written
        case["written"] = written
        case["text"] = tokenizer.decode(kept, skip_special_tokens=True, clean_up_tokenization_spaces=False)
        case["reason"] = "end" if written[-1] in stops else "length"
        count += len(written)

    with open(args.out, "w", encoding="utf-8") as handle:
        json.dump({"graph": graph, "penalty": args.penalty, "tokens": args.tokens, "cases": cases}, handle)
    print(f"{len(cases)} cases, {count} tokens, {time.time() - started:.1f} s, stop ids {sorted(stops)}")


if __name__ == "__main__":
    main()
