"""Makes the small tokenizers and the expected ids for local_models_tokenizer.obs.

    python -I -X utf8 gen_tokenizers.py

Needs tokenizers. Each folder's tokenizer.json is a BPE tokenizer trained here, on the text
below only, so nothing in it is another model's; it has the normalizer, word splitting,
post-processor and decoder of one family of published models. The unigram folders hold
Unigram tokenizers whose pieces and scores are counted here from the same text, one with the
kinds of clean-up steps a speech model's has. cases.json holds what tokenizers itself makes
of each text, and patterns.json what its Replace normalizer makes of texts with regular
expressions of the kinds TextTokenizer runs.
"""

import json
import math
import os
import random

import tokenizers
from tokenizers import Tokenizer, decoders, models, normalizers, pre_tokenizers, processors, trainers
from tokenizers import Regex

HERE = os.path.dirname(os.path.abspath(__file__))

CORPUS = """The quick brown fox jumps over the lazy dog. The dog didn't mind, it's a friendly dog.
What is 17 times 23? The answer is 391. In 2026 we measured 1234567 tokens per 3.14 seconds.
We'll see what they've done; you're right, I'm sure he'd agree. THE END. the end. The end!
def square(x):\n    return x * x\n\nif square(3) > 8:\n\tprint("nine")  # a comment
Un caf\u00e9 cr\u00e8me, s'il vous pla\u00eet. Na\u00efve fa\u00e7ade, co\u00f6perate. \u00c5ngstr\u00f6m.
\u4f60\u597d\u4e16\u754c\u3002\u3053\u3093\u306b\u3061\u306f\u3002\ud55c\uad6d\uc5b4. \u041f\u0440\u0438\u0432\u0435\u0442, \u043c\u0438\u0440! \u03a3\u03bf\u03c6\u03af\u03b1.
http://example.com/path?query=1&other=%20 <div class="x">{"key": [1, 2.5, null]}</div>
Hello world, hello there, hello again. Tokenizers split text into pieces, and pieces into ids.
""" * 3

# texts every folder is checked with, besides random ones
TEXTS = [
    "", " ", "  ", "a", "Hello world", "hello  world ", "  leading", "trailing   ", "\n\n\n", "a \n b \n\n  c\t\td",
    "The quick brown fox jumps over the lazy dog.", "What is 17 times 23?", "1234567 3.14 00 \u0660\u0661\u0662 \u00bd \u216b",
    "don't DON'T it'S we'll they've you're I'm he'd x'\u017f", "def f(x):\n    return x ** 2\n",
    "caf\u00e9 cafe\u0301 A\u030a \u212b \u1100\u1161\u11a8 q\u0307\u0323 \u1e0b\u0323 \u0316\u0301a a\u1b35 \u0301",
    "\u4f60\u597d \U0001F600 \U0001F468\u200d\U0001F469\u200d\U0001F467 \U0001F1FA\U0001F1F8 \U00011938 \U00010D40",
    "\u00a0\u3000\u2028\x1c\x85\x0b\x0c\r\n \x00 \ufffd \u200b",
    "<s> a</s> b <|end|>   c   <|user|>  d <|pad|> e <tool> f", "<|end|><|end|> <|end|>", "<|im_start|>user\nhi<|im_end|>\n",
    "<0x41> \u2581 \u2581\u2581x \u0120 \u010a", "<| |> !!! ... -- ## $100 \u20ac5 __init__ {\"a\": [1, 2]}",
    "word" * 100, "a" * 500, " " * 30 + "x", "ab " * 100,
    "<tool>call <tool>cal <to <too <tol>c ol>call <tool>callx<tool><to",
]

QWEN = r"(?i:'s|'t|'re|'ve|'m|'ll|'d)|[^\r\n\p{L}\p{N}]?\p{L}+|\p{N}| ?[^\s\p{L}\p{N}]+[\r\n]*|\s*[\r\n]+|\s+(?!\S)|\s+"
LLAMA = r"(?i:'s|'t|'re|'ve|'m|'ll|'d)|[^\r\n\p{L}\p{N}]?\p{L}+|\p{N}{1,3}| ?[^\s\p{L}\p{N}]+[\r\n]*|\s*[\r\n]+|\s+(?!\S)|\s+"


def added(token_id, content, lstrip=False, rstrip=False, normalized=False, special=True):
    return {"id": token_id, "content": content, "single_word": False, "lstrip": lstrip, "rstrip": rstrip,
            "normalized": normalized, "special": special}


def trained(pre_tokenizer, normalizer, special, size, alphabet):
    tokenizer = Tokenizer(models.BPE())
    if normalizer is not None:
        tokenizer.normalizer = normalizer
    if pre_tokenizer is not None:
        tokenizer.pre_tokenizer = pre_tokenizer
    trainer = trainers.BpeTrainer(vocab_size=size, special_tokens=special, initial_alphabet=alphabet,
                                  show_progress=False)
    tokenizer.train_from_iterator([CORPUS], trainer=trainer)
    return json.loads(tokenizer.to_str())


def extend(data, extra):
    """Appends tokens to the vocabulary and lists them as added tokens."""
    vocabulary = data["model"]["vocab"]
    for content, options in extra:
        vocabulary[content] = len(vocabulary)
        data["added_tokens"].append(added(vocabulary[content], content, **options))


def byte_level(pattern, config, pairs, post):
    splitter = pre_tokenizers.Sequence([
        pre_tokenizers.Split(Regex(pattern), behavior="isolated"),
        pre_tokenizers.ByteLevel(add_prefix_space=False, use_regex=False)])
    data = trained(splitter, normalizers.NFC() if config == "qwen" else None, ["<|endoftext|>", "<|im_start|>", "<|im_end|>"], 700,
                   pre_tokenizers.ByteLevel.alphabet())
    data["decoder"] = {"type": "ByteLevel", "add_prefix_space": False, "trim_offsets": False, "use_regex": False}
    data["post_processor"] = post
    extend(data, [("<tool>", {"special": False}), ("<|pad|>", {"lstrip": True, "rstrip": True})])
    # added tokens that begin or overlap one another: the leftmost wins, and of those the longest
    extend(data, [("<to", {"special": False}), ("<tool>call", {"special": False}), ("ol>c", {"special": False})])
    merges = [m if isinstance(m, list) else m.split(" ") for m in data["model"]["merges"]]
    data["model"]["merges"] = merges if pairs else [" ".join(m) for m in merges]
    return data


def make_qwen():
    post = {"type": "ByteLevel", "add_prefix_space": False, "trim_offsets": False, "use_regex": False}
    return byte_level(QWEN, "qwen", False, post), {"eos_token": "<|im_end|>", "bos_token": None}


def make_llama():
    post = {"type": "Sequence", "processors": [
        {"type": "ByteLevel", "add_prefix_space": True, "trim_offsets": False, "use_regex": True},
        {"type": "TemplateProcessing",
         "single": [{"SpecialToken": {"id": "<|im_start|>", "type_id": 0}}, {"Sequence": {"id": "A", "type_id": 0}},
                    {"SpecialToken": {"id": "<|endoftext|>", "type_id": 0}}],
         "pair": [{"Sequence": {"id": "A", "type_id": 0}}, {"Sequence": {"id": "B", "type_id": 1}}],
         "special_tokens": {"<|im_start|>": {"id": "<|im_start|>", "ids": [1], "tokens": ["<|im_start|>"]},
                            "<|endoftext|>": {"id": "<|endoftext|>", "ids": [0], "tokens": ["<|endoftext|>"]}}}]}
    return byte_level(LLAMA, "llama", True, post), {"eos_token": {"content": "<|endoftext|>"}, "bos_token": "<|im_start|>"}


def make_smol():
    splitter = pre_tokenizers.Sequence([pre_tokenizers.Digits(individual_digits=True),
                                        pre_tokenizers.ByteLevel(add_prefix_space=False, use_regex=True)])
    data = trained(splitter, None, ["<|endoftext|>", "<|im_start|>", "<|im_end|>"], 700, pre_tokenizers.ByteLevel.alphabet())
    data["decoder"] = {"type": "ByteLevel", "add_prefix_space": True, "trim_offsets": True, "use_regex": True}
    data["post_processor"] = None
    extend(data, [("<tool>", {"special": False}), ("<|pad|>", {"lstrip": True, "rstrip": True})])
    return data, {"eos_token": "<|im_end|>"}


def make_metaspace():
    byte_tokens = ["<0x%02X>" % b for b in range(256)]
    normalizer = normalizers.Sequence([normalizers.Prepend("\u2581"), normalizers.Replace(" ", "\u2581")])
    data = trained(None, normalizer, ["<unk>", "<s>", "</s>"] + byte_tokens, 800, [])
    data["added_tokens"] = [t for t in data["added_tokens"] if t["content"] not in byte_tokens]
    data["model"]["unk_token"] = "<unk>"
    data["model"]["fuse_unk"] = True
    data["model"]["byte_fallback"] = True
    extend(data, [("<|end|>", {"rstrip": True}), ("<|user|>", {"rstrip": True}), ("<|pad|>", {"lstrip": True}),
                  ("<tool>", {"normalized": True, "special": False})])
    data["decoder"] = {"type": "Sequence", "decoders": [
        {"type": "Replace", "pattern": {"String": "\u2581"}, "content": " "},
        {"type": "ByteFallback"}, {"type": "Fuse"}, {"type": "Strip", "content": " ", "start": 1, "stop": 0}]}
    data["post_processor"] = {"type": "TemplateProcessing",
                              "single": [{"SpecialToken": {"id": "<s>", "type_id": 0}}, {"Sequence": {"id": "A", "type_id": 0}}],
                              "pair": [{"Sequence": {"id": "A", "type_id": 0}}, {"Sequence": {"id": "B", "type_id": 1}}],
                              "special_tokens": {"<s>": {"id": "<s>", "ids": [1], "tokens": ["<s>"]}}}
    return data, {"eos_token": "</s>", "bos_token": "<s>"}


def pieces():
    """A Unigram vocabulary counted from the corpus: many pieces share a score, so that the
    order equal paths are taken in shows."""
    counts = {}
    for word in CORPUS.split():
        word = "\u2581" + word
        for start in range(len(word)):
            for end in range(start + 1, min(len(word), start + 6) + 1):
                counts[word[start:end]] = counts.get(word[start:end], 0) + 1
    kept = sorted(counts, key=lambda piece: (-counts[piece], piece))[:420]
    total = sum(counts[piece] for piece in kept)
    vocabulary = [["<unk>", 0.0], ["<s>", 0.0], ["</s>", 0.0]] + [["<0x%02X>" % b, 0.0] for b in range(256)]
    # a character of the corpus is always a piece; a few are left out, to be unknown
    for piece in sorted(set(kept) | set("\u2581abcdefghijklmnopqrstuvwxyz.,'?!") | {"\u2581\u2581", "..", "\u2581.", "ab"}):
        if piece not in ("q", "z"):
            score = -round(math.log(total / counts.get(piece, 1)), 1) - 0.5 * len(piece)
            vocabulary.append([piece, score])
    return vocabulary


def clean_up():
    """Steps of each kind a speech model's normalizer has."""
    def regex(pattern, content):
        return normalizers.Replace(Regex(pattern), content)
    steps = [
        regex("[\u00ab\u00bb\u201c\u201d]", '"'), regex("[\u2018\u2019`]", "'"),
        normalizers.Replace("\u2082", "2"),
        regex("[\u2013*\\[\\]{}\u2022\U0001F600-\U0001F64F\ufe0f\\p{Cc}\\s]+", " "),
        normalizers.Replace("\u2026", "."),
        regex("(?<!\\S):|:(?!\\S)|[;()]", ", "),
        regex("(?:\\s|[!*,\\-./:;<=>?\\[\\\\\\]^_|~]|(?<![0-9])\\$)+(?=[.,])", ""),
        regex("\\s+", " "), normalizers.Strip(), regex('"+$', ""), regex("(?<=[.!?,;])'$", ""), normalizers.Strip(),
    ]
    steps += [regex("^" + small, large) for small, large in [("a", "A"), ("t", "T"), ("w", "W"), ("\u00e9", "\u00c9")]]
    steps += [regex("(?<=[\\p{Alphabetic}\\p{N}])$", "."), normalizers.Prepend("\u2581")]
    return normalizers.Sequence(steps)


def make_unigram(plain):
    """plain: no normalizer, no byte fallback, and no delimiter put in front or split on."""
    vocabulary = pieces()
    tokenizer = Tokenizer(models.Unigram([tuple(piece) for piece in vocabulary], unk_id=0, byte_fallback=not plain))
    if not plain:
        tokenizer.normalizer = clean_up()
    tokenizer.pre_tokenizer = pre_tokenizers.Metaspace(prepend_scheme="never" if plain else "always", split=not plain)
    parts = [decoders.Metaspace(prepend_scheme="never" if plain else "always")]
    tokenizer.decoder = decoders.Sequence(parts + [decoders.ByteFallback(), decoders.Fuse()])
    data = json.loads(tokenizer.to_str())
    for content, token_id in [("<unk>", 0), ("<s>", 1), ("</s>", 2)]:
        data["added_tokens"].append(added(token_id, content))
    for content, options in [("<|end|>", {"rstrip": True}), ("<|pad|>", {"lstrip": True}), ("<tool>", {"special": False})]:
        data["added_tokens"].append(added(len(vocabulary) + len(data["added_tokens"]) - 3, content, **options))
    data["post_processor"] = None if plain else {
        "type": "TemplateProcessing",
        "single": [{"SpecialToken": {"id": "<s>", "type_id": 0}}, {"Sequence": {"id": "A", "type_id": 0}}],
        "pair": [{"Sequence": {"id": "A", "type_id": 0}}, {"Sequence": {"id": "B", "type_id": 1}}],
        "special_tokens": {"<s>": {"id": "<s>", "ids": [1], "tokens": ["<s>"]}}}
    return data, {"eos_token": "</s>", "bos_token": "<s>"}


# what the clean-up steps are for, checked with the unigram folders only
SPEECH_TEXTS = [
    '"', "'", "...", ". . .", "\u2026", "wait!.", "a :b : c: d", "(yes); no", "$.", "5$.", "5 $ .", "a $.", "- - -,",
    'he said "no."', "she said 'yes.'", "it\u2019s \u201chere\u201d", "H\u2082O", "x[1] {2} *3*", "\U0001F600 hi \U0001F600",
    "\u00e9t\u00e9", "Already done.", "\u216b", "e\u0345", "\x00\x01 a \x7f", "<s>a", "a<s>", "<0x41> ab", "qz qqzz",
    "!" * 300, ". " * 200 + "a", "a" * 300, "- " * 100 + "x",
]

PATTERNS = [
    "a+", "[a-c]+", "\\s+", "\\S+", "\\p{Cc}", "\\p{N}+", "\\p{Alphabetic}+", "^a", "a$", "^", "$", "^$", "(?=a)",
    "(?!a)", "(?<=a)", "(?<!a)", "(?<=a)$", "(?<!\\S):|:(?!\\S)|[;()]", "(?:ab)+", "(?:a|ab)b", "(?:ab|a)b",
    "(?:a|b)+b", "(?:[a-b]+,)+a", "a+(?=,)", "(?:\\s|[.,]|(?<![0-9])\\$)+(?=[.,])", "(?:\\s|$)(?:^)|x+",
    "(?:a+)+b", "(?:a|a)+\\$", "$a", "a^", "[\\p{N}\\-]+$", "\\n+^a",
]


def pattern_cases():
    """Random patterns of the supported kinds, besides the ones above, over short texts."""
    rng = random.Random(20261228)
    alphabet = ["a", "a", "b", "b", "1", ".", ",", " ", " ", "\n", "\t", ";", ":", "$", "-", "]", "\u00e9", "\u0345",
                "\u216b", "\x07", "\x85", "\xa0", "\U0001F600", "x"]
    literals = ["a", "b", "1", "\\.", ",", " ", "\\n", "\\$", "\\-", "\\]", "\\[", "\\\\", "\\^", "\u00e9", "x"]
    classes = ["\\s", "\\S", "\\p{Cc}", "\\p{N}", "\\p{Alphabetic}"]

    def one():
        k = rng.random()
        if k < 0.45:
            return rng.choice(literals)
        if k < 0.75:
            return "[" + "".join(rng.choice(literals + classes + ["a-c", "0-9", "\U0001F600-\U0001F606"])
                                 for _ in range(rng.randint(1, 4))) + "]"
        return rng.choice(classes)

    def atom(depth):
        k = rng.random()
        if k < 0.08:
            return rng.choice(["^", "$"]), True
        if k < 0.18:
            return rng.choice(["(?=", "(?!", "(?<=", "(?<!"]) + one() + ")", True
        if k < 0.35 and depth < 2:
            branches = [sequence(depth + 1) for _ in range(rng.randint(1, 3))]
            text, empty = "(?:" + "|".join(b[0] for b in branches) + ")", any(b[1] for b in branches)
        else:
            text, empty = one(), False
        if not empty and rng.random() < 0.3:
            text += "+"
        return text, empty

    def sequence(depth):
        items = [atom(depth) for _ in range(rng.randint(1, 3))]
        return "".join(i[0] for i in items), all(i[1] for i in items)

    patterns = PATTERNS + ["|".join(sequence(0)[0] for _ in range(rng.choice([1, 1, 2, 3]))) for _ in range(170)]
    cases = []
    for pattern in patterns:
        content = rng.choice(["_", "", "<>"])
        normalizer = normalizers.Replace(Regex(pattern), content)
        texts = ["", "aaab", "a, b.\n", "ab\n\nab"]
        texts += ["".join(rng.choice(alphabet) for _ in range(rng.randint(1, 14))) for _ in range(10)]
        cases.append([pattern, content, [[text, normalizer.normalize_str(text)] for text in texts]])
    return cases


def random_texts(rng, count, specials):
    words = ["the", "quick", "Hello", "17", "23", "1234567", "don't", "'RE", " ", "  ", "\n", "\t", ".", ",", "!", "?", "(", ")",
             "caf\u00e9", "e\u0301", "\u4e16", "\U0001F600", "\u0301", "\u00a0", "\u2028", "_", "\x00", "<", ">", "|",
             "\u2581", "\u0120", "A\u030a", "\u1100\u1161"] + specials
    texts = []
    for _ in range(count):
        text = rng.choice(["", " ", " "]).join(rng.choice(words) for _ in range(rng.randint(1, 12)))
        if rng.random() < 0.3:
            ranges = [(0, 126), (0xa0, 0x24f), (0x300, 0x36f), (0x2000, 0x206f), (0x4e00, 0x4e40), (0x1f300, 0x1f320),
                      (0x900, 0x97f)]
            text += "".join(chr(rng.randint(*rng.choice(ranges))) for _ in range(rng.randint(1, 12)))
        texts.append(text)
    return texts


def main():
    cases = {}
    for name, make in [("qwen", make_qwen), ("llama", make_llama), ("smol", make_smol), ("metaspace", make_metaspace),
                       ("unigram", lambda: make_unigram(False)), ("unigram_plain", lambda: make_unigram(True))]:
        data, config = make()
        folder = os.path.join(HERE, name)
        os.makedirs(folder, exist_ok=True)
        text = json.dumps(data, ensure_ascii=False, separators=(",", ":"))
        with open(os.path.join(folder, "tokenizer.json"), "w", encoding="utf-8", newline="\n") as handle:
            handle.write(text + "\n")
        with open(os.path.join(folder, "tokenizer_config.json"), "w", encoding="utf-8", newline="\n") as handle:
            handle.write(json.dumps(config) + "\n")

        tokenizer = Tokenizer.from_str(text)
        rng = random.Random(len(name))
        specials = [token["content"] for token in data["added_tokens"] if not token["content"].startswith("<0x")]
        size = tokenizer.get_vocab_size()
        records = []
        extra = SPEECH_TEXTS if name.startswith("unigram") else []
        for sample in TEXTS + extra + random_texts(rng, 120, specials):
            ids = tokenizer.encode(sample, add_special_tokens=False).ids
            mixed = list(ids)
            for _ in range(rng.randint(0, 3)):
                mixed.insert(rng.randint(0, len(mixed)), rng.choice([rng.randrange(size), 0, 1, 2, rng.randrange(200)]))
            records.append([sample, ids, tokenizer.encode(sample).ids, mixed,
                            tokenizer.decode(mixed, skip_special_tokens=True),
                            tokenizer.decode(mixed, skip_special_tokens=False)])
        cases[name] = {"size": size, "cases": records}
        print(name, size, "tokens")

    patterns = pattern_cases()
    with open(os.path.join(HERE, "patterns.json"), "w", encoding="utf-8", newline="\n") as handle:
        json.dump(patterns, handle, ensure_ascii=True, separators=(",", ":"))
        handle.write("\n")

    cases["made_by"] = f"gen_tokenizers.py with tokenizers {tokenizers.__version__}"
    with open(os.path.join(HERE, "cases.json"), "w", encoding="utf-8", newline="\n") as handle:
        json.dump(cases, handle, ensure_ascii=False, separators=(",", ":"))
        handle.write("\n")


if __name__ == "__main__":
    main()
