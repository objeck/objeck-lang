#!/usr/bin/env python3
"""Writes audio_goldens.h and whisper_goldens.h, the reference values of test_audio_input.cpp
and test_whisper_rules.cpp.

None of these numbers comes from the code under test. Each is what the library that the
C++ restates gives for an input both sides can build exactly:

    mel filters   transformers.audio_utils.mel_filter_bank, called as WhisperFeatureExtractor
                  calls it
    features      WhisperFeatureExtractor._np_extract_fbank_features, its float64 path. With
                  torch installed the extractor takes a float32 path instead, which is within
                  2e-5 of this one
    resampling    torchaudio.functional.resample on float64 input, with its defaults
    rules         SuppressTokensAtBeginLogitsProcessor, SuppressTokensLogitsProcessor and
                  WhisperTimeStampLogitsProcessor, in the order Whisper's generate applies them

The inputs are whole numbers from one small generator (lcg below, repeated in the tests), so
no sine or random library has to agree between Python and C++.

    python gen_goldens.py      # needs numpy, torch, torchaudio and transformers

Written with transformers 5.23.0, torch 2.16.0 and torchaudio 2.11.1.
"""

import os

import numpy as np
import torch
import torchaudio
import transformers
from transformers import GenerationConfig, WhisperFeatureExtractor
from transformers.audio_utils import mel_filter_bank
from transformers.generation.logits_process import (SuppressTokensAtBeginLogitsProcessor,
                                                    SuppressTokensLogitsProcessor,
                                                    WhisperTimeStampLogitsProcessor)

HERE = os.path.dirname(os.path.abspath(__file__))


def lcg(seed, count):
    """count whole numbers in -32768..32767"""
    values = np.empty(count, np.int64)
    state = seed
    for index in range(count):
        state = (state * 1103515245 + 12345) & 0x7FFFFFFF
        values[index] = ((state >> 8) & 0xFFFF) - 32768
    return values


def number(value):
    return repr(float(value))


def header(name, about):
    return [f"// Written by gen_goldens.py: do not edit. {about}",
            f"// transformers {transformers.__version__}, torch {torch.__version__}, torchaudio {torchaudio.__version__}",
            "", f"#ifndef __{name}__", f"#define __{name}__", "", "#include <cstddef>", "#include <cstdint>", ""]


def write(name, lines):
    with open(os.path.join(HERE, name), "w", encoding="ascii", newline="\n") as handle:
        handle.write("\n".join(lines) + "\n")
    print(name, os.path.getsize(os.path.join(HERE, name)), "bytes")


# ---- the audio ----

RESAMPLE_CASES = [(44100, 600), (48000, 300), (8000, 100), (22050, 200), (11025, 150), (96000, 700), (16000, 50),
                  (12345, 160), (44100, 1)]
RESAMPLE_LONG = [(44100, 30000), (48000, 13000), (8000, 4500), (22050, 12000)]
FEATURE_SAMPLES = 500000
FEATURE_FIRSTS = [0, 12345, 470000]
FEATURE_FRAMES = [0, 1, 2, 640, 1250, 1900, 2100, 2998, 2999]
FEATURE_FRAME_SUMS = [(80, 12345), (128, 470000)]   # the windows whose every frame has its sum here


def feature_signal():
    """loud, quiet, silent, then loud to the end, so that both floors and both mirrored edges show"""
    values = lcg(1, FEATURE_SAMPLES)
    values[:200000] >>= 2
    values[200000:300000] >>= 9
    values[300000:380000] = 0
    values[380000:] >>= 1
    return (values / 32768.0).astype(np.float32)


def audio():
    lines = header("AUDIO_GOLDENS_H", "Reference values from transformers and torchaudio.")
    lines += ["struct MelGolden { int mel; int bin; double weight; };",
              "struct FeatureGolden { int mel; int frame; double value; };", ""]

    for mels in (80, 128):
        table = mel_filter_bank(201, mels, 0.0, 8000.0, 16000, norm="slaney", mel_scale="slaney").T
        kept = [(mel, frequency) for mel in range(mels) for frequency in range(201) if table[mel, frequency] > 0]
        lines.append(f"static const double MEL_{mels}_SUM = {number(table.sum())};")
        lines.append(f"static const size_t MEL_{mels}_KEPT = {len(kept)};")
        lines.append(f"static const MelGolden MEL_{mels}[] = {{")
        lines += [f"   {{ {mel}, {frequency}, {number(table[mel, frequency])} }}," for mel, frequency in kept[::23]]
        lines += ["};", ""]

    lines.append(f"static const size_t FEATURE_SAMPLES = {FEATURE_SAMPLES};")
    signal = feature_signal()
    for mels in (80, 128):
        extractor = WhisperFeatureExtractor(feature_size=mels)
        for first in FEATURE_FIRSTS:
            window = np.zeros(480000, np.float32)
            part = signal[first:first + 480000]
            window[:len(part)] = part
            features = extractor._np_extract_fbank_features(window[None], "cpu")[0]
            assert features.shape == (mels, 3000)
            lines.append(f"static const double FEATURES_{mels}_AT_{first}_SUM = {number(features.astype(np.float64).sum())};")
            lines.append(f"static const FeatureGolden FEATURES_{mels}_AT_{first}[] = {{")
            for mel in (0, 1, mels // 2, mels - 2, mels - 1):
                lines.append("   " + " ".join(f"{{ {mel}, {frame}, {number(features[mel, frame])} }}," for frame in FEATURE_FRAMES))
            lines += ["};", ""]
            # the sum of each row, and for two windows of each frame: a value in the wrong place,
            # which the sum of all of them cannot show, changes two of these
            sums = [("ROWS", features.astype(np.float64).sum(axis=1))]
            if (mels, first) in FEATURE_FRAME_SUMS:
                sums.append(("FRAMES", features.astype(np.float64).sum(axis=0)))
            for kind, values in sums:
                lines.append(f"static const double FEATURES_{mels}_AT_{first}_{kind}[] = {{")
                for start in range(0, len(values), 8):
                    lines.append("   " + " ".join(f"{value:.10g}," for value in values[start:start + 8]))
                lines += ["};", ""]

    for rate, count in RESAMPLE_CASES:
        signal = torch.from_numpy(lcg(rate, count) / 32768.0)
        resampled = torchaudio.functional.resample(signal, rate, 16000).numpy()
        lines.append(f"static const double RESAMPLED_{rate}_{count}[] = {{")
        for start in range(0, len(resampled), 4):
            lines.append("   " + " ".join(number(value) + "," for value in resampled[start:start + 4]))
        lines += ["};", ""]
    # Longer than the 4096 samples the resampler makes at a time: the samples on each side of
    # each block's edge, and the sum of every 16, so that one wrong sample anywhere fails.
    lines.append("struct ResampleLong { uint32_t rate; size_t frames; size_t count; size_t edge_first; const double* edge; "
                 "size_t edge_count; const double* sums; size_t sum_count; };")
    longs = []
    for rate, count in RESAMPLE_LONG:
        signal = torch.from_numpy(lcg(rate + 1, count) / 32768.0)
        resampled = torchaudio.functional.resample(signal, rate, 16000).numpy()
        assert len(resampled) > 4096 + 64
        name = f"RESAMPLED_LONG_{rate}"
        edge = resampled[4096 - 16:4096 + 16]
        lines.append(f"static const double {name}_EDGE[] = {{")
        for start in range(0, len(edge), 4):
            lines.append("   " + " ".join(number(value) + "," for value in edge[start:start + 4]))
        lines += ["};", f"static const double {name}_SUMS[] = {{"]
        sums = [resampled[start:start + 16].sum() for start in range(0, len(resampled), 16)]
        for start in range(0, len(sums), 6):
            lines.append("   " + " ".join(f"{value:.12g}," for value in sums[start:start + 6]))
        lines += ["};", ""]
        longs.append(f"   {{ {rate}, {count}, {len(resampled)}, {4096 - 16}, {name}_EDGE, {len(edge)}, {name}_SUMS, {len(sums)} }},")
    lines += ["static const ResampleLong RESAMPLED_LONG[] = {"] + longs + ["};", ""]
    lines.append("struct ResampleGolden { uint32_t rate; size_t frames; const double* samples; size_t count; };")
    lines.append("static const ResampleGolden RESAMPLED[] = {")
    for rate, count in RESAMPLE_CASES:
        name = f"RESAMPLED_{rate}_{count}"
        lines.append(f"   {{ {rate}, {count}, {name}, sizeof({name}) / sizeof({name}[0]) }},")
    lines += ["};", "", "#endif"]
    write("audio_goldens.h", lines)


# ---- the rules ----

VOCABULARY = 48
END = 30
NO_TIMESTAMPS = 36
TIMESTAMP_BEGIN = NO_TIMESTAMPS + 1
RULE_CASES = 400
RULE_TIES = 300
RULE_MASSES = 150


def rule_scores(case, style):
    """the scores of a case: whole numbers from lcg over 100, then a push by style"""
    scores = lcg(1000 + case, VOCABULARY) % 2001
    scores = (scores - 1000) / 100.0
    if style == 1:
        scores[TIMESTAMP_BEGIN:] += 6.0      # the timestamps together outweigh the text
    elif style == 2:
        scores[(case * 7) % END] += 25.0     # one text token far ahead
    elif style == 3:
        scores[TIMESTAMP_BEGIN:] -= 30.0     # timestamps all but impossible
    return scores.astype(np.float32)


def level_in_floats(scores, begin, lanes, nudge):
    """Whether the timestamps (from `begin`) are ahead of the text, by transformers' steps in 32
    bit floats: log_softmax, then logsumexp of the timestamps. torch adds log_softmax's sum in
    as many lanes as the processor's vectors are wide (16 with AVX-512, 8 with AVX2, 4 with
    NEON) and logsumexp's sum in pairs; its exp is its own. `lanes` is the first, and `nudge`
    moves each exp one step of a float up or down. exp and log are the nearest float to the
    exact value, as whisper_rules.h takes them. (The two logs are not moved: a step of either
    is a step of the result, which decides any case that is level to within a step.)"""
    single = np.float32

    def in_lanes(values):
        if len(values) < lanes:
            return in_turn(values)
        sums = values[:lanes].copy()
        whole = len(values) - len(values) % lanes
        for start in range(lanes, whole, lanes):
            sums = (sums + values[start:start + lanes]).astype(single)
        return in_turn(list(sums) + list(values[whole:]))

    def in_turn(values):
        result = single(0)
        for value in values:
            result = single(result + value)
        return result

    def in_pairs(values):
        if len(values) <= 8:
            return in_turn(values)
        half = len(values) // 2
        return single(in_pairs(values[:half]) + in_pairs(values[half:]))

    def exp(values):
        result = np.exp(values.astype(np.float64)).astype(single)
        if nudge:
            moved = np.nextafter(result, single(np.inf * nudge), dtype=single)
            result = np.where((values != 0) & np.isfinite(values), moved, result)
        return result

    def log(value):
        return single(np.log(np.float64(value)))

    with np.errstate(all="ignore"):
        apart = scores - scores.max()
        log_probabilities = apart - log(in_lanes(exp(apart)))
        times = log_probabilities[begin:]
        return bool(single(log(in_pairs(exp(times - times.max()))) + times.max()) > log_probabilities[:begin].max())


def robust(scores, begin, ahead):
    """torch's answer does not hang on its vector width or its exp"""
    return {level_in_floats(scores, begin, lanes, nudge) for lanes in (4, 8, 16) for nudge in (0, 1, -1)} == {ahead}


def rules():
    lines = header("WHISPER_GOLDENS_H", "What transformers' logits processors suppress.")
    lines += [f"static const int RULE_VOCABULARY = {VOCABULARY};", f"static const int RULE_END = {END};",
              f"static const int RULE_NO_TIMESTAMPS = {NO_TIMESTAMPS};", "",
              "// ids, suppress and begin_suppress end with -1; mask has an 'x' for each token suppressed",
              "struct RuleGolden {", "   int prompt;", "   int max_initial_timestamp;", "   bool timestamps;", "   int style;",
              "   int64_t ids[16];", "   int64_t suppress[8];", "   int64_t begin_suppress[8];", "   const char* mask;", "};", "",
              "static const RuleGolden RULE_GOLDENS[] = {"]
    random = np.random.default_rng(20261228)
    for case in range(RULE_CASES):
        prompt = int(random.choice([1, 3, 4]))
        ids = [31] + [int(token) for token in random.choice([32, 33, 34, 35, NO_TIMESTAMPS], prompt - 1)]
        if case % 9 == 0:
            ids = ids[:int(random.integers(1, prompt + 1))]      # the prompt is not whole yet
            generated = 0
        else:
            generated = int(random.choice([0, 0, 1, 1, 2, 2, 3, 4, 6, 10]))
        for _ in range(generated):
            if random.random() < 0.5:
                ids.append(int(random.integers(TIMESTAMP_BEGIN, VOCABULARY)))
            else:
                ids.append(int(random.integers(0, END)))
        maximum = [None, 0, 2, 5][int(random.integers(0, 4))]
        timestamps = bool(random.random() < 0.8)
        style = int(random.integers(0, 4))
        suppress = sorted({int(token) for token in random.integers(0, VOCABULARY, int(random.integers(0, 6)))})
        begin_suppress = sorted({END} | {int(token) for token in random.integers(0, VOCABULARY, int(random.integers(0, 3)))})
        if case % 5 == 0:
            begin_suppress = []

        scores = torch.from_numpy(rule_scores(case, style))[None]
        sequence = torch.tensor([ids], dtype=torch.long)
        processed = scores
        if begin_suppress:
            processed = SuppressTokensAtBeginLogitsProcessor(begin_suppress, begin_index=prompt)(sequence, processed)
        if suppress:
            processed = SuppressTokensLogitsProcessor(suppress)(sequence, processed)
        if timestamps:
            config = GenerationConfig(eos_token_id=END, no_timestamps_token_id=NO_TIMESTAMPS)
            if maximum is not None:
                config.max_initial_timestamp_index = maximum
            processed = WhisperTimeStampLogitsProcessor(config, begin_index=prompt)(sequence, processed)
        processed = processed[0].numpy()
        gone = np.isneginf(processed)
        assert (processed[~gone] == scores[0].numpy()[~gone]).all()
        mask = "".join("x" if flag else "." for flag in gone)

        def listed(values):
            return "{ " + ", ".join(str(value) for value in list(values) + [-1]) + " }"

        lines.append(f"   {{ {prompt}, {-1 if maximum is None else maximum}, {'true' if timestamps else 'false'}, {style}, "
                     f"{listed(ids)}, {listed(suppress)}, {listed(begin_suppress)},\n     \"{mask}\" }},")
    lines += ["};", ""]

    # The timestamps together against the likeliest text token, where they are level:
    # transformers compares 32 bit log probabilities, in which a difference that exact
    # arithmetic has can round away. After <|0.00|> and a text token, with `several`
    # timestamps at one score and the likeliest text at that score + log(several), moved a
    # few steps of a float either way. The two scores are given bit for bit; every other
    # score is minus infinity, or -30 for the tokens below the timestamps when `filled`.
    #
    # torch's own answer this close to level depends on the machine: on the order its vector
    # width adds in, and on its exp. Only the cases are kept whose answer does not: where
    # level_in_floats says what torch says for sums in 4, 8 and 16 lanes and with each exp a
    # step up or down. About one in eight is dropped. Among those kept are cases that
    # exact arithmetic decides the other way, which is what these are for.
    lines += ["// level and text are the bits of 32 bit floats; timestamps has bit i set for token 38 + i;",
              "// the tokens before these scores are 31, 37, 5 with a prompt of 1",
              "struct RuleTie {", "   uint32_t level;", "   uint32_t text;", "   int text_token;", "   uint32_t timestamps;",
              "   bool filled;", "   const char* mask;", "};", "", "static const RuleTie RULE_TIES[] = {"]
    config = GenerationConfig(eos_token_id=END, no_timestamps_token_id=NO_TIMESTAMPS)
    processor = WhisperTimeStampLogitsProcessor(config, begin_index=1)
    sequence = torch.tensor([[31, TIMESTAMP_BEGIN, 5]], dtype=torch.long)
    text_chosen = exact_differs = case = tried = 0
    while case < RULE_TIES:
        tried += 1
        several = int(random.integers(2, 11))
        level = np.float32(random.uniform(-5.0, 5.0))
        scores = np.full(VOCABULARY, -np.inf, np.float32)
        chosen = random.choice(np.arange(TIMESTAMP_BEGIN + 1, VOCABULARY), several, replace=False)
        scores[chosen] = level
        text = np.float32(np.float64(level) + np.log(several))
        steps = int(random.integers(-3, 4))
        for _ in range(abs(steps)):
            text = np.nextafter(text, np.float32(np.inf if steps > 0 else -np.inf), dtype=np.float32)
        filled = bool(random.random() < 0.5)
        if filled:
            scores[:TIMESTAMP_BEGIN] = -30.0
        text_token = int(random.integers(0, END))
        scores[text_token] = text
        processed = processor(sequence, torch.from_numpy(scores)[None])[0].numpy()
        mask = "".join("x" if flag else "." for flag in np.isneginf(processed))
        given = scores.copy()
        given[NO_TIMESTAMPS] = given[TIMESTAMP_BEGIN] = -np.inf     # what the rules before this one suppress
        ahead = "." not in mask[:END]
        if not robust(given, TIMESTAMP_BEGIN, ahead):
            continue
        exact = given.astype(np.float64)
        weight = exact[chosen[0]] + np.log(several)
        exact_differs += bool(weight > exact[:TIMESTAMP_BEGIN].max()) != ahead
        case += 1
        text_chosen += "." in mask[:END]
        bits = sum(1 << int(token - TIMESTAMP_BEGIN - 1) for token in chosen)
        lines.append(f"   {{ 0x{level.view(np.uint32):08x}u, 0x{text.view(np.uint32):08x}u, {text_token}, 0x{bits:03x}u, "
                     f"{'true' if filled else 'false'}, \"{mask}\" }},")
    assert RULE_TIES // 4 < text_chosen < RULE_TIES * 3 // 4, text_chosen
    assert exact_differs >= 8, exact_differs
    print(exact_differs, "of the level cases are decided the other way by exact arithmetic;", tried, "tried for", case)
    lines += ["};", ""]

    # A real model's 1501 timestamps, one of them likely and 1500 far behind it: what the
    # 1500 weigh together decides, and each alone is below a float's step of the sum, so a
    # sum taken one after another in 32 bit floats loses all of them. The vocabulary is the
    # tiny Whisper model's: text below 256, the end 256, <|notimestamps|> 265.
    mass_vocabulary, mass_end, mass_no_timestamps = 1767, 256, 265
    mass_begin = mass_no_timestamps + 1
    lines += [f"static const int MASS_VOCABULARY = {mass_vocabulary};", f"static const int MASS_END = {mass_end};",
              f"static const int MASS_NO_TIMESTAMPS = {mass_no_timestamps};", "",
              "// The scores: <|0.00|> 0, each later timestamp `low`, the token `text_token` `text` (both the",
              "// bits of 32 bit floats), every other token minus infinity or, when `filled`, -25. The tokens",
              "// before them are 257, 5 with a prompt of 1. `ahead`: the timestamps win, and text is suppressed.",
              "struct RuleMass {", "   uint32_t low;", "   uint32_t text;", "   int text_token;", "   bool filled;",
              "   bool ahead;", "};", "", "static const RuleMass RULE_MASSES[] = {"]
    config = GenerationConfig(eos_token_id=mass_end, no_timestamps_token_id=mass_no_timestamps)
    processor = WhisperTimeStampLogitsProcessor(config, begin_index=1)
    sequence = torch.tensor([[257, 5]], dtype=torch.long)
    case = serial_differs = wins = tried = 0
    while case < RULE_MASSES:
        tried += 1
        scores = np.full(mass_vocabulary, -np.inf, np.float32)
        filled = bool(random.random() < 0.5)
        if filled:
            scores[:mass_begin] = -25.0
        low = np.float32(random.uniform(-19.0, -9.0))
        scores[mass_begin] = 0.0
        scores[mass_begin + 1:] = low
        weight = np.log(np.sum(np.exp(scores[mass_begin:].astype(np.float64))))
        # from well behind the timestamps to well ahead, and often between the first alone and all
        text = np.float32(weight * random.uniform(0.02, 1.9))
        text_token = int(random.integers(0, mass_end))
        scores[text_token] = text
        processed = processor(sequence, torch.from_numpy(scores)[None])[0].numpy()
        ahead = bool(np.isneginf(processed[text_token]))
        given = scores.copy()
        given[mass_no_timestamps] = -np.inf
        if not robust(given, mass_begin, ahead):
            continue
        # one after another, the 1500 are lost and the timestamps weigh what the first does: 0
        serial_differs += ahead and float(text) > 0.0
        wins += ahead
        case += 1
        lines.append(f"   {{ 0x{low.view(np.uint32):08x}u, 0x{text.view(np.uint32):08x}u, {text_token}, "
                     f"{'true' if filled else 'false'}, {'true' if ahead else 'false'} }},")
    assert serial_differs >= 20 and RULE_MASSES // 4 < wins < RULE_MASSES * 3 // 4, (serial_differs, wins)
    print(serial_differs, "of the cases of many small timestamps are lost by a sum taken one after another;", tried, "tried for", case)
    lines += ["};", "", "#endif"]
    write("whisper_goldens.h", lines)


if __name__ == "__main__":
    audio()
    rules()
