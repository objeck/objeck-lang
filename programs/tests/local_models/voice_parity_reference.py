#!/usr/bin/env python3
"""
Makes the reference folder voice_parity.obs compares with: the two Phonon graphs run by ONNX
Runtime, as transformers.js generate() runs them, with the seeded noise of voice_rules.h.

  python -I voice_parity_reference.py <model folder> <reference folder> [<threads>]

It needs numpy, onnxruntime and tokenizers. The audio it writes depends on the ONNX Runtime
version and the thread count, so make it with the ones the library under test uses. It is the
decoder's own, with no fade-in: for a model whose fade_in_duration is not 0 the first samples
differ from the library's. Set
VOICE_ORT_PATH to a folder holding another onnxruntime package to use that one instead.
"""
import sys, os, json, math, time, struct
if os.environ.get("VOICE_ORT_PATH"): sys.path.insert(0, os.environ["VOICE_ORT_PATH"])
import numpy as np, onnxruntime as ort
print("onnxruntime", ort.__version__)
from tokenizers import Tokenizer

# the seeded noise, the same numbers as voice_rules.h gives, in Python doubles
MASK = (1 << 64) - 1
LN2 = 0.6931471805599453
SQRT_HALF = 0.7071067811865476

class VoiceRandom:
    def __init__(self, seed):
        self.state = seed & MASK
    def next_u64(self):
        self.state = (self.state + 0x9E3779B97F4A7C15) & MASK
        z = self.state
        z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & MASK
        z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & MASK
        return z ^ (z >> 31)
    def unit(self):   # (-1, 1), 53 bits
        return (self.next_u64() >> 11) * (1.0 / 9007199254740992.0) * 2.0 - 1.0

def exact_log(x):
    m, e = math.frexp(x)
    if m < SQRT_HALF:
        m *= 2.0; e -= 1
    z = (m - 1.0) / (m + 1.0)
    z2 = z * z
    s = 1.0 / 15.0
    for k in (13.0, 11.0, 9.0, 7.0, 5.0, 3.0, 1.0):
        s = s * z2
        s = s + 1.0 / k
    r = 2.0 * z
    r = r * s
    return e * LN2 + r

def gaussians(rng, count, scale):
    out = []
    while len(out) < count:
        while True:
            u = rng.unit(); v = rng.unit()
            s = u * u; t = v * v; s = s + t
            if 0.0 < s < 1.0: break
        f = -2.0 * exact_log(s)
        f = math.sqrt(f / s)
        a = u * f; b = v * f
        out.append(a * scale)
        if len(out) < count: out.append(b * scale)
    return struct.unpack(f"<{count}f", struct.pack(f"<{count}f", *out))


model_dir, out_dir = sys.argv[1], sys.argv[2]
cfg = json.load(open(f"{model_dir}/config.json")); gen = json.load(open(f"{model_dir}/generation_config.json"))
proc = json.load(open(f"{model_dir}/processor_config.json"))
tok = Tokenizer.from_file(f"{model_dir}/tokenizer.json")
so = ort.SessionOptions()
if len(sys.argv) > 3 and int(sys.argv[3]) > 0: so.intra_op_num_threads = int(sys.argv[3])
flow = ort.InferenceSession(f"{model_dir}/onnx/model.onnx", so, providers=["CPUExecutionProvider"])
mimi = ort.InferenceSession(f"{model_dir}/onnx/mimi_decoder.onnx", so, providers=["CPUExecutionProvider"])
noise_in = [i for i in flow.get_inputs() if i.name == "noise"][0]
BLOCK, LATENT = noise_in.shape[1], noise_in.shape[2]
VOICE_DIM = cfg["audio_prompt_dim"]
kv = [i for i in flow.get_inputs() if i.name.startswith("past_key_values.")]

def speak(text, voice_file, temperature, seed, dump=False):
    raw = np.fromfile(f"{model_dir}/voices/{voice_file}", dtype="<f4")
    voice = raw.reshape(VOICE_DIM, -1).T[None].copy()            # file is [512, frames]; graph wants [1, frames, 512]
    V = voice.shape[1]
    prompt = "<|audio_prompt|>" * V + text.strip() + "<|audio_bos|>"
    ids = tok.encode(prompt, add_special_tokens=False).ids
    text_ids = [i for i in ids if i not in (cfg["audio_prompt_token_id"], cfg["audio_bos_token_id"])]
    assert ids[:V] == [cfg["audio_prompt_token_id"]] * V and ids[-1] == cfg["audio_bos_token_id"] and len(text_ids) == len(ids) - V - 1
    alone = tok.encode(text.strip(), add_special_tokens=False).ids
    words = len(tok.decode(text_ids, skip_special_tokens=True).strip().split())
    tail = proc["frames_after_eos_short_text"] if words <= proc["short_text_max_words"] else proc["frames_after_eos"]
    max_frames = math.ceil((len(text_ids) / 3 + 2) * cfg["frame_rate"])
    cache = {i.name: np.zeros([1] + [d if isinstance(d, int) else 0 for d in i.shape[1:]], np.float32) for i in kv}
    rng = VoiceRandom(seed); scale = math.sqrt(temperature)
    past = 0; frames = 0; stop = None; eos_all = []; latents = None; runs = 0
    t0 = time.perf_counter()
    while frames < min(stop if stop is not None else max_frames, max_frames):
        prefill = frames == 0
        step = BLOCK + (V + len(text_ids) if prefill else 0)
        noise = (np.array(gaussians(rng, BLOCK * LATENT, scale), np.float32).reshape(1, BLOCK, LATENT)
                 if temperature > 0 else np.zeros((1, BLOCK, LATENT), np.float32))
        feeds = dict(cache)
        feeds["input_ids"] = np.array([text_ids if prefill else []], np.int64).reshape(1, -1)
        feeds["audio_prompt_latents"] = voice if prefill else np.zeros((1, 0, VOICE_DIM), np.float32)
        feeds["position_ids"] = np.arange(past, past + step, dtype=np.int64)[None]
        feeds["attention_mask"] = np.ones((1, past + step), np.int64)
        feeds["noise"] = noise
        names = [o.name for o in flow.get_outputs()]
        outs = dict(zip(names, flow.run(names, feeds))); runs += 1
        for n, v in outs.items():
            if n.startswith("present."): cache["past_key_values." + n[len("present."):]] = v
        past += step
        latents = outs["audio_latents"]; eos = outs["eos_logits"][0]; eos_all += eos.tolist()
        if dump and prefill:
            print("   first run:", {n: v.shape for n, v in outs.items() if not n.endswith((".key", ".value"))}, "kv", outs["present.0.key"].shape,
                  "latents==present:", np.array_equal(outs["audio_latents"], outs["present.audio_latents"]))
        if stop is None:
            hit = [i for i, v in enumerate(eos) if frames + i >= gen["min_frames_before_eos"] and v > gen["eos_threshold"]]
            if hit: stop = frames + hit[0] + tail + 1
        frames += BLOCK
    t1 = time.perf_counter()
    frames = min(frames, stop if stop is not None else max_frames, max_frames)
    audio, lengths = mimi.run(["audio_values", "audio_lengths"], {"audio_latents": latents, "num_frames": np.array([frames], np.int64)})
    t2 = time.perf_counter()
    return dict(text=text, voice=voice_file, temperature=temperature, seed=seed, ids=text_ids, alone_same=(alone == text_ids), words=words,
                tail=tail, max_frames=max_frames, frames=frames, stop=stop, runs=runs, eos=eos_all, latents=latents, audio=audio,
                lengths=int(lengths[0]), flow_s=t1 - t0, mimi_s=t2 - t1)

cases = [("hello", "Hello from Objeck.", "default.bin", 0.0, 0),
         ("long", "The quick brown fox jumps over the lazy dog, and then it runs back home before the rain starts.", "default.bin", 0.0, 0),
         ("edwin", "This is a test of local speech output.", "zUCxzrOrugTSis03.bin", 0.0, 0),
         ("seeded", "Seeded noise gives the same audio on every platform.", "0Pak5sD3E4uyVSpb.bin", 0.3, 1234)]
os.makedirs(out_dir, exist_ok=True)
summary = {}
for i, (name, text, voice, temp, seed) in enumerate(cases):
    speak(text, voice, temp, seed) if i == 0 else None   # warm up
    r = speak(text, voice, temp, seed, dump=(i == 0))
    a = r["audio"]
    print(name, "ids", r["ids"], "alone_same", r["alone_same"], "words", r["words"], "tail", r["tail"], "cap", r["max_frames"], "frames", r["frames"],
          "stop", r["stop"], "runs", r["runs"], "audio", a.shape, "lengths", r["lengths"], "peak %.4f" % np.abs(a).max(),
          "flow %.3fs mimi %.3fs" % (r["flow_s"], r["mimi_s"]), "audio %.2fs" % (r["lengths"] / 24000), "rtf %.3f" % ((r["flow_s"] + r["mimi_s"]) / (r["lengths"] / 24000)))
    print("   eos", ["%.2f" % v for v in r["eos"]])
    np.asarray(r["ids"], "<i8").tofile(f"{out_dir}/{name}.ids")
    r["latents"].astype("<f4").tofile(f"{out_dir}/{name}.latents")
    a.astype("<f4").tofile(f"{out_dir}/{name}.f32")
    summary[name] = dict(text=text, voice=voice, temperature=temp, seed=seed, ids=r["ids"], frames=r["frames"], stop=r["stop"], tail=r["tail"],
                         max_frames=r["max_frames"], samples=r["lengths"], latents_shape=list(r["latents"].shape), eos=r["eos"])
json.dump(summary, open(f"{out_dir}/summary.json", "w"), indent=1)
