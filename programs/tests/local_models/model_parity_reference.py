"""Records, for one downloaded model folder, what Hugging Face makes of it, for
model_parity.obs to check TextTokenizer and ChatTemplate against.

    python -I -X utf8 model_parity_reference.py <model folder> <out.json> [--cases 3000] [--seed 1]

Needs transformers and tokenizers; reads only the folder's tokenizer and template files.

- "texts": random and awkward texts with the ids tokenizers' tokenizer.json gives, with and
  without the post-processor's special tokens, and what it decodes a mix of ids back to.
- "chats": conversations with the text and the ids of transformers' apply_chat_template.
"""

import argparse
import json
import random

from tokenizers import Tokenizer
from transformers import AutoTokenizer

WORDS = ["the", "quick", "brown", "Fox", "JUMPS", "over", "17", "23", "1234567", "3.14", "don't", "I'M", "we'll", "they've",
         "you're", "he'd", "it's", "http://example.com/a?b=c&d=%20", "def f(x):", "    return x**2", "\t", "\n", "\n\n",
         "\r\n", "  ", "   ", "\u00a0", "\u3000", "\u2028", "\x1c", "\x85", "caf\u00e9", "cafe\u0301", "A\u030a", "\u212b",
         "\u1100\u1161\u11a8", "\ud55c\uad6d\uc5b4", "\u4e16\u754c", "\u3053\u3093\u306b\u3061\u306f", "\u0645\u0631\u062d\u0628\u0627",
         "\u05e9\u05dc\u05d5\u05dd", "\u041f\u0440\u0438\u0432\u0435\u0442", "\u03a9\u2248\u00e7\u221a", "\U0001F600",
         "\U0001F468\u200d\U0001F469\u200d\U0001F467", "\U0001F1FA\U0001F1F8", "\u0301", "\u0316\u0301a", "q\u0307\u0323",
         "\u1e0b\u0323", "x'\u017f", "x'\u212a", "'S", "'RE", "<0x41>", "\u2581", "\u2581\u2581x", "\u0120", "\u010a", "\u0109",
         "\x00", "\ufffd", "\u200b", "\u00bd", "\u216b", "\u0660\u0661\u0662", "\u09e6", "_", "__init__", "{\"a\": [1, 2]}",
         "<div>", "</s>", "<s>", "<|", "|>", "!!!", "...", "--", "##", "$100", "\u20ac5", "a\u1b35", "\U00011938"]

FIXED = ["", " ", "Hello world", "What is 17 times 23?", "<|user|>\nWhat is 17 times 23?<|end|>\n<|assistant|>\n",
         "a</s> b", "x <|end|>  y",
         "<|im_start|>system\nYou are helpful.<|im_end|>\n<|im_start|>user\nhi<|im_end|>\n<|im_start|>assistant\n",
         "  leading and trailing  ", "\n\n\n", "a \n b \n\n  c   ", "word" * 200, "a" * 3000, " " * 50 + "x", "ab " * 500]

SYSTEM = {"role": "system", "content": "Answer in one sentence."}
QUESTION = {"role": "user", "content": "What is 17 times 23?"}
CONVERSATIONS = [
    [QUESTION],
    [SYSTEM, QUESTION],
    [SYSTEM, QUESTION, {"role": "assistant", "content": "17 times 23 is 391."}, {"role": "user", "content": "And 391 / 17?"}],
    [{"role": "user", "content": "h\u00e9llo \u4e16\u754c \U0001F44D <|end|> </s> {{ x }} <b>&\"'\n\n  padded  "}],
    [{"role": "user", "content": ""}],
    [{"role": "user", "content": "cafe\u0301 1234567 don't\tstop"}],
]


def random_text(rng, pool):
    text = rng.choice(["", " ", " ", " "]).join(rng.choice(pool) for _ in range(rng.randint(1, 14)))
    if rng.random() < 0.3:
        ranges = [(32, 126), (0xa0, 0x24f), (0x300, 0x36f), (0x2000, 0x206f), (0x4e00, 0x4e40), (0x1f300, 0x1f320),
                  (0, 31), (0x900, 0x97f), (0x10d40, 0x10d60)]
        text = "".join(chr(rng.randint(*rng.choice(ranges))) for _ in range(rng.randint(1, 30))) + text
    return text


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("folder")
    parser.add_argument("out")
    parser.add_argument("--cases", type=int, default=3000)
    parser.add_argument("--seed", type=int, default=1)
    args = parser.parse_args()

    tokenizer = Tokenizer.from_file(args.folder + "/tokenizer.json")
    tokenizer.no_truncation()
    tokenizer.no_padding()
    rng = random.Random(args.seed)
    pool = WORDS + [token.content for token in tokenizer.get_added_tokens_decoder().values()][:30]

    texts = list(FIXED)
    while len(texts) < args.cases:
        texts.append(random_text(rng, pool))
    records = []
    for text in texts:
        ids = tokenizer.encode(text, add_special_tokens=False).ids
        mixed = list(ids)
        for _ in range(rng.randint(0, 3)):
            extra = rng.choice([rng.randrange(tokenizer.get_vocab_size()), 0, 1, 2, rng.randrange(200)])
            mixed.insert(rng.randint(0, len(mixed)), extra)
        records.append({"text": text, "ids": ids, "special": tokenizer.encode(text).ids, "mixed": mixed,
                        "decoded": tokenizer.decode(mixed, skip_special_tokens=True),
                        "all": tokenizer.decode(mixed, skip_special_tokens=False)})

    chats = []
    reference = AutoTokenizer.from_pretrained(args.folder, local_files_only=True)
    if reference.chat_template:
        for messages in CONVERSATIONS:
            for add in (False, True):
                text = reference.apply_chat_template(messages, tokenize=False, add_generation_prompt=add)
                ids = reference.apply_chat_template(messages, tokenize=True, add_generation_prompt=add, return_dict=False)
                chats.append({"context": json.dumps({"messages": messages, "add_generation_prompt": add}), "text": text,
                              "ids": ids})

    with open(args.out, "w", encoding="utf-8") as handle:
        json.dump({"texts": records, "chats": chats}, handle, ensure_ascii=False)
    print(f"{len(records)} texts, {len(chats)} chats")


if __name__ == "__main__":
    main()
