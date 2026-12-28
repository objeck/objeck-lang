"""Records, for one downloaded model folder, the greedy replies of a loop written here over
ONNX Runtime, for generator_parity.obs to check TextGenerator against.

    python -I -X utf8 generator_parity_reference.py <model folder> <out.json>
        [--model onnx/model_q4.onnx] [--penalty 1.0] [--tokens 48]
        [--provider cpu|dml] [--kv-buffer 0] [--limits 0]

Needs onnxruntime, numpy and transformers, and torch for a penalty other than 1. The prompt
is transformers' apply_chat_template and tokenizer, the next token transformers' repetition
penalty and the largest logit; only the ONNX file is the same as TextGenerator's.

--kv-buffer N runs a graph built for a KV buffer written in place (genai_config.json's
past_present_share_buffer) that way: each past input and its present output are bound to one
buffer of N tokens. With --provider dml (the onnxruntime-directml package) the buffers are
DirectML's, the graph is given fixed shapes through onnxruntime-genai's dimension names, and
it is run one token at a time: what TextGenerator does there. On DirectML these graphs write
wrong text with a cache that grows, so --provider dml needs --kv-buffer.

--limits N also records what kv_buffer_limits.obs checks at the end of a KV buffer of N
tokens: the 9 tokens after a prompt of N - 8, and the one after a prompt of N. Run it on the
CPU without --kv-buffer, on the graph kv_buffer_limits.obs runs: the tokens are then from a
cache that grows, with nothing of a buffer written in place or a mask of fixed length in
them. A prompt of thousands of tokens takes the CPU minutes.
"""

import argparse
import json
import os
import time

import numpy as np
import onnxruntime
from transformers import AutoTokenizer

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
# kv_buffer_limits.obs builds its long prompt from this sentence
SENTENCE = "The quick brown fox jumps over the lazy dog, and the dog, who has seen it all before, does not look up. "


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


def choose(row, tokens, process):
    """The largest logit, after transformers' repetition penalty where there is one."""
    if process is None:
        return int(np.argmax(np.asarray(row, np.float32)))
    import torch
    scores = torch.from_numpy(np.asarray(row, np.float32).copy())[None, :]
    scores = process(torch.tensor([tokens], dtype=torch.long), scores)
    return int(torch.argmax(scores[0]))


def penalty_process(penalty):
    if penalty == 1.0:
        return None
    from transformers.generation.logits_process import RepetitionPenaltyLogitsProcessor
    return RepetitionPenaltyLogitsProcessor(penalty)


def generate_in_place(session, empty, stops, prompt, penalty, limit, rows, device):
    """The KV buffer written in place: each past and its present are one buffer of 'rows' tokens."""
    declared = {one.name: one for one in session.get_inputs()}
    one_token = declared["input_ids"].shape[1] == 1
    fixed_mask = "attention_mask" in declared and isinstance(declared["attention_mask"].shape[1], int)
    process = penalty_process(penalty)
    buffers = {}
    for name, value in empty.items():
        shape = [1, value.shape[1], rows, value.shape[3]]
        if device == "dml":
            buffers[name] = onnxruntime.OrtValue.ortvalue_from_shape_and_type(shape, value.dtype, "dml", 0)
        else:
            buffers[name] = onnxruntime.OrtValue.ortvalue_from_numpy(np.zeros(shape, value.dtype))
    tokens = list(prompt)
    cached = 0
    written = []
    while len(written) < limit:
        held = cached + 1 if one_token else len(tokens)
        if held > rows:
            raise SystemExit(f"the KV buffer holds {rows} tokens and the sequence has reached {held}")
        binding = session.io_binding()
        binding.bind_cpu_input("input_ids", np.array([tokens[cached:held]], np.int64))
        if "attention_mask" in declared:
            mask = np.zeros((1, rows if fixed_mask else held), np.int64)
            mask[0, :held] = 1
            binding.bind_cpu_input("attention_mask", mask)
        if "position_ids" in declared:
            binding.bind_cpu_input("position_ids", np.arange(cached, held, dtype=np.int64)[None, :])
        binding.bind_output("logits", "cpu")
        for name, buffer in buffers.items():
            binding.bind_ortvalue_input(name, buffer)
            binding.bind_ortvalue_output(name.replace("past_key_values.", "present."), buffer)
        session.run_with_iobinding(binding)
        cached = held
        if cached < len(tokens):
            continue
        token = choose(binding.get_outputs()[0].numpy()[0, -1], tokens, process)
        written.append(token)
        tokens.append(token)
        if token in stops:
            break
    return written


def generate(session, empty, stops, prompt, penalty, limit):
    declared = {one.name for one in session.get_inputs()}
    outputs = ["logits"] + [name.replace("past_key_values.", "present.") for name in empty]
    process = penalty_process(penalty)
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
        token = choose(results[0][0, -1], tokens, process)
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
    parser.add_argument("--provider", choices=("cpu", "dml"), default="cpu")
    parser.add_argument("--kv-buffer", type=int, default=0)
    parser.add_argument("--limits", type=int, default=0)
    args = parser.parse_args()
    if args.provider == "dml" and args.kv_buffer < 1:
        parser.error("--provider dml needs --kv-buffer")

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
    options = onnxruntime.SessionOptions()
    providers = ["CPUExecutionProvider"]
    if args.provider == "dml":
        providers = ["DmlExecutionProvider"]
        options.enable_mem_pattern = False
        for name, value in (("batch_size", 1), ("sequence_length", 1), ("past_sequence_length", args.kv_buffer),
                            ("total_sequence_length", args.kv_buffer)):
            options.add_free_dimension_override_by_name(name, value)
    session = onnxruntime.InferenceSession(os.path.join(args.folder, graph), options, providers=providers)
    if session.get_providers()[0] != providers[0]:
        raise SystemExit(f"the session is not on {providers[0]}: {session.get_providers()}")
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
        if args.kv_buffer > 0:
            written = generate_in_place(session, empty, stops, case["ids"], args.penalty, args.tokens, args.kv_buffer,
                                        args.provider)
        else:
            written = generate(session, empty, stops, case["ids"], args.penalty, args.tokens)
        kept = written[:-1] if written[-1] in stops else written
        case["written"] = written
        case["text"] = tokenizer.decode(kept, skip_special_tokens=True, clean_up_tokenization_spaces=False)
        case["reason"] = "end" if written[-1] in stops else "length"
        count += len(written)

    record = {"graph": graph, "penalty": args.penalty, "tokens": args.tokens, "provider": args.provider,
              "kv_buffer": args.kv_buffer, "runtime": onnxruntime.__version__, "cases": cases}
    if args.limits > 0:
        text = ""
        source = []
        while len(source) < args.limits + 1:
            text += SENTENCE
            source = tokenizer.encode(text)

        def after(prompt, limit):
            # no stop tokens: kv_buffer_limits.obs runs TokenGenerator, which has none
            if args.kv_buffer > 0:
                return generate_in_place(session, empty, set(), prompt, 1.0, limit, args.kv_buffer, args.provider)
            return generate(session, empty, set(), prompt, 1.0, limit)

        record["limits"] = {"rows": args.limits, "source": source[:args.limits + 1],
                            "last": after(source[:args.limits - 8], 9), "full": after(source[:args.limits], 1)}
        print(f"limits at {args.limits} tokens: {time.time() - started:.1f} s")
    with open(args.out, "w", encoding="utf-8") as handle:
        json.dump(record, handle)
    print(f"{len(cases)} cases, {count} tokens, {time.time() - started:.1f} s, stop ids {sorted(stops)}")


if __name__ == "__main__":
    main()
