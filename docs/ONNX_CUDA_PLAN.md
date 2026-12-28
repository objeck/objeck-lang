# CUDA execution provider for ONNX — design

> **Status: provider selection IMPLEMENTED (2026-11-18); CUDA is not shipped.**
> Written as a plan for review before any code; the sections below the status
> block are the original reasoning and corrections, kept as history.
>
> **Delivered** in `core/lib/onnx/eq/onnx.cpp`, the one source every shipped
> `libobjk_onnx` is built from:
>
> - `ep` selects the provider **per session**: `cpu`, `cuda`, `dml`, `qnn`,
>   `vitisai` or `coreml` (case-insensitive; ORT's own `CUDAExecutionProvider`
>   spelling is accepted). The `ONNX_EP_*` define is now only the **default**,
>   used when a program names none.
> - The requested provider is checked against `Ort::GetAvailableProviders()` of
>   the runtime that is actually loaded. One that is absent is refused with an
>   error listing what is available, and the session does not open. There is no
>   implicit fallback and no `ep_fallback` key. (The one fallback left is macOS
>   with no `ep` at all, where a CoreML failure is announced and uses the CPU;
>   `ep=coreml` is strict.)
> - CUDA uses the V2 provider options, so `device_id`, `gpu_mem_limit`,
>   `cudnn_conv_algo_search` and the rest reach the provider; an unknown option
>   is an error, not silently dropped.
> - `OnnxRuntime->GetProviders()` (already there), plus new
>   `OnnxRuntime->HasProvider(name)` and `OnnxRuntime->GetDefaultProvider()`.
> - The per-provider copies of the source (`eq/dml`, `eq/cuda/onnx_cuda.cpp`,
>   `eq/qnn`, `eq/vitis`), including the one that appended `"DML"` under a CUDA
>   name (`onnx_cuda.cpp:67`), are removed. The vendored runtimes and headers under those directories
>   stay where the deploy scripts read them; the directories are **not renamed**.
> - Earlier: the typed CUDA entry point and the refusal when CUDA is absent
>   (01b30f2f8e, 1f187887f1); `ep` no longer forwarded to ORT as a provider
>   option (f8d4735c76).
>
> **Not changed:** what any release packages. The vendored Linux runtime is
> CPU-only, the Linux and MSYS2 deploys build `./build.sh cpu`, Windows x64
> ships DirectML, and no release ships CUDA, cuDNN or a GPU `onnxruntime`.
>
> **Still open:** open question 1 below (does the CUDA provider avoid the
> DirectML GroupQueryAttention bug that keeps `use_kv_cache = false` in the
> Phi-3-V path?) has no recorded experiment: no Phi-3 model was at hand. A
> Linux runtime swap needs a rebuild (below). A `Release-CUDA|x64` Windows
> configuration exists in `vs/vs.vcxproj` and now builds, but links DirectML's
> import library by default and is not built by any release script.
>
> ## Verified on an RTX 4090 (2026-11-18)
>
> Hardware: NVIDIA GeForce RTX 4090 24 GB, driver 621.24, CUDA UMD 13.5, Windows
> 11 and WSL2 Ubuntu 24.04 with the same GPU. Runtime: `Microsoft.ML.OnnxRuntime.Gpu`
> 1.24.4 (Windows) and 1.24.2 (Linux), CUDA 12 and cuDNN 9 libraries. Model: a
> fine-tuned YOLO11 (768x768, 40 MB) through `YoloSession`, one 1080p photo,
> 40 timed runs after a warm-up, `ep=cpu` against `ep=cuda`:
>
> | | Windows x64 | Linux x64 (WSL2) |
> |---|---|---|
> | providers the runtime reports | `Tensorrt, CUDA, CPU` | `Tensorrt, CUDA, CPU` |
> | `ep=cpu`, mean per image | 463-499 ms (min 373-411) | 342-512 ms |
> | `ep=cuda`, mean per image | 41.5-43.6 ms (min 36.2-36.6) | 44.2 ms |
> | `ep=cuda`, first image (cuDNN/kernel warm-up) | 2.1-2.2 s | 1.4 s |
> | `ep=dml` (the Windows default), mean per image | 28.0-28.3 ms (min 26.7), first image 0.04 s | n/a |
> | detections, top box | same (truck, conf 0.56548 CPU / 0.56536 CUDA and DML) | same |
>
> On this model DirectML was faster than the CUDA provider (28 ms against 42 ms,
> with a 2 s warm-up the DML session does not have; `cudnn_conv_algo_search=HEURISTIC`
> gave 37 ms). The plan assumed CUDA would be materially faster on NVIDIA parts; for
> this YOLO that does not hold, so the case for CUDA rests on the KV-cache question
> and on hardware that has no DirectML, not on speed. DirectML ran on the adapter
> `device_id=0` picked on this machine, which was not recorded.
>
> The timing includes JPEG decode, preprocessing and result decoding, which stay
> on the CPU. During a run `nvidia-smi` listed `obr.exe` as a compute process and
> GPU memory rose from 3.0 to 3.7 GiB. The detections agree to about 1e-4 in
> confidence and one pixel in the boxes, the usual CPU/GPU float difference.
>
> What was exercised, all with no model download (the GPU runtime and CUDA
> libraries were already in the local NuGet cache and the machine's CUDA install):
>
> - `ep=cuda` against a CUDA runtime: opens, runs on the GPU.
> - `ep=cuda`, `ep=dml`, `ep=vitisai` against a runtime without them: refused,
>   session closed, message lists the providers present. `ep=dml` against the CUDA
>   runtime, and a DirectML-default build against the CUDA runtime with no `ep`,
>   are refused the same way: no CPU fallback.
> - Failures of a provider the runtime does carry are loud and specific: a missing
>   `cudnn64_9.dll` ("depends on cudnn64_9.dll which is missing"), `device_id=7`
>   ("Invalid device ID"), an unknown option name ("Unknown provider option").
> - `cudnn_conv_algo_search=HEURISTIC` reaches the provider and works.
> - A `Release-CUDA|x64` build makes `cuda` the default provider; against the CUDA
>   runtime a session with no `ep` runs on the GPU, against the DirectML runtime
>   it is refused.
>
> ### Linux: a runtime swap needs a rebuild
>
> `libobjk_onnx.so` is linked against the vendored 1.22.1 runtime and records its
> ELF symbol version, so a newer `libonnxruntime.so.1` on `LD_LIBRARY_PATH` is
> refused by the loader (`version 'VERS_1.22.1' not found`). To use CUDA on Linux,
> rebuild against your runtime with `ORT_ROOT=<dir holding libonnxruntime.so>
> ./build.sh cpu`, as was done for the numbers above. A 1.22.1 GPU runtime would
> load without a rebuild; none was tried here. The runtime rebuilt against must be
> 1.22 or later, the age of the vendored headers.
>
> ### Not tested
>
> `ep=dml`, the provider the shipped demos pass, has no automated coverage on a
> runner without a display adapter: `onnx_provider_select.obs` deliberately does
> not assert it (a CI runner cannot open a DirectML session). It was exercised by
> hand on this machine.
>
> Windows ARM64 (QNN), Linux ARM64 and macOS (CoreML): the QNN, VitisAI and
> CoreML branches compile (`-fsyntax-only` with each `ONNX_EP_*` on Linux) but
> never ran. The shipped QNN, VitisAI and CoreML defaults skip the new
> availability pre-check, so their behaviour is as before. Any DirectML
> adapter other than the one `device_id=0` selected here (question 4 is
> unanswered: which adapter DirectML used was not recorded). TensorRT is listed by
> the GPU runtime but is not a provider this library requests.

> **CORRECTION (same day, before review).** Two premises below were wrong and
> are struck through in place. Verify claims against the tree, not against
> this doc:
>
> 1. **`core/lib/onnx/eq/cuda` ALREADY EXISTS** — `onnx_cuda.cpp` plus a
>    `build_linux.sh`. What is missing is only a **Windows project**; the
>    variant itself does not need creating. CUDA is therefore buildable on
>    Linux today and the Windows gap is far smaller than stated below.
> 2. **KV cache is NOT globally disabled on DML.** `common.h:1836` computes
>    `use_kv_cache = has_kv && present_kv_consistent()` for the text path —
>    cache is ON. The hardcoded `use_kv_cache = false` with the GQA comment is
>    at `common.h:2413`, inside the **Phi-3-V vision decoder** path only.
>    So the "capability the DML path cannot have" argument applies to
>    multimodal decode, not to Phi-3 text inference.
>
> Net effect: the case for CUDA is **weaker and cheaper** than written — less
> to build, and a narrower correctness argument. Re-scope before acting.

> **CORRECTION 2 — how the EP is actually chosen, and why CUDA does not exist.**
>
> There are TWO selection mechanisms and they do not agree:
>
> - `core/lib/onnx/eq/onnx.cpp` uses the compile-time
>   `#if ONNX_EP_DML / #elif ONNX_EP_CUDA / ...` chain. `vs/vs.vcxproj` defines
>   all four, so DML wins by ordering.
> - The **per-EP variant files** — `eq/dml/onnx_dml.cpp`, `eq/cuda/onnx_cuda.cpp`,
>   `eq/qnn`, `eq/vitis` — do **not** use those macros at all. Each hardcodes
>   its provider with a literal `AppendExecutionProvider("...")`.
>
> **The shipped DLL comes from the variant, not the macro chain**:
> `deploy_windows.cmd` copies `x64\Release-DML\libobjk_onnx.dll`. So the EP is
> chosen by *which source file you build*.
>
> And the decisive part: **`eq/cuda/onnx_cuda.cpp:67` appends `"DML"`** (line 64 when this correction was first written; 67 on `master` before the file was removed), under a
> comment reading *"Create session options with DML execution provider"*. It is
> an unconverted copy of the DML variant. **CUDA is not implemented anywhere in
> the tree** — correction 1 above was itself too generous.
>
> Consequence for scope: shipping CUDA/cuDNN DLLs now would ship a dependency
> for a provider that does not exist — the same "documented but dead" pattern
> as Http3Client-on-Windows. **Implement and verify the provider first; ship
> its DLLs only once `OnnxRuntime->GetProviders()` actually reports CUDA.**

## Why

GPU inference already works — via **DirectML**, verified at runtime:

```
available execution providers (2):
  DmlExecutionProvider
  CPUExecutionProvider
```

Two reasons to want CUDA anyway on NVIDIA hardware (this box has an RTX 5080):

1. **Speed.** ORT's CUDA EP is materially faster than DML on NVIDIA parts.
2. **A correctness workaround disappears.** `core/lib/onnx/eq/common.h:2413`:
   ```cpp
   bool use_kv_cache = false; // DML GQA decode bug produces garbage with KV cache; use full recompute
   ```
   Phi-3 decode currently recomputes the full context per token because KV
   caching is broken under DML's GroupQueryAttention. That is a large,
   ongoing cost, and it is **DML-specific**.

Point 2 is arguably the stronger one: it is not a speed preference, it is a
capability the DML path cannot currently have.

## The blocker: provider choice is compile-time and exclusive

`core/lib/onnx/eq/onnx.cpp`:

```cpp
#if   defined(ONNX_EP_DML)   ... AppendExecutionProvider("DML",  ...)
#elif defined(ONNX_EP_CUDA)  ... AppendExecutionProvider("CUDA", ...)
#elif defined(ONNX_EP_QNN)   ...
#elif defined(ONNX_EP_VITIS) ...
#endif
```

`core/lib/onnx/vs/vs.vcxproj` defines **all four**, so DML always wins by
ordering. The shipped `libobjk_onnx.dll` is built from the per-EP variant tree:

```
core/lib/onnx/eq/dml/     onnx_dml.cpp   + onnx_dml.sln + packages/   <- shipped
core/lib/onnx/eq/qnn/
core/lib/onnx/eq/vitis/
core/lib/onnx/eq/cuda/    <- DOES NOT EXIST
```

`deploy_windows.cmd` builds `onnx.sln` and copies
`x64\Release-DML\libobjk_onnx.dll`. So **DML and CUDA cannot coexist in one
binary as written** — this is the central design question, not an
implementation detail.

## What is missing

| piece | state |
| --- | --- |
| `ONNX_EP_CUDA` source path | exists, unused |
| `eq/cuda` project variant | **absent** — must mirror `eq/dml` |
| `Microsoft.ML.OnnxRuntime.Gpu` nuget | **not vendored** (only `.DirectML` is) |
| CUDA Toolkit + cuDNN runtime DLLs | **absent** (~2-3 GB redistributables) |
| Deploy wiring | absent |
| Provider reporting | `OnnxRuntime->GetProviders()` already exists and would show it |

## Options

### A — a second DLL, selected at load time

Build `libobjk_onnx_cuda.dll` alongside the DML one; the Objeck side probes
for CUDA and falls back to DML, then CPU.

*For:* no change to the existing DML build, so the working path cannot
regress. Matches the existing per-EP variant structure.
*Against:* two DLLs to build, deploy and version; the probe logic is new
surface; doubles the ONNX build time in CI.

### B — one DLL, runtime EP selection

Remove the `#if/#elif` exclusivity, link an ORT that carries both providers,
and choose at session creation from config (`"ep"->"cuda"`).

*For:* one artifact, and `onnx.obs:2119` already documents an `ep` config key,
so the API surface exists.
*Against:* requires an ORT build carrying both DML and CUDA — the stock nuget
packages are one or the other. Likely means building ORT from source, which is
a far bigger commitment than the whole rest of this plan.

### C — CUDA-only build for NVIDIA users, DML remains default

Ship DML as today; provide the CUDA variant as an opt-in build documented for
people with NVIDIA hardware.

*For:* smallest change; no runtime probing; no redistributable bloat in the
default install.
*Against:* users must rebuild to get it, so in practice almost nobody will.

**Recommendation: A**, with C as the fallback if the redistributable size
proves unacceptable. B should be rejected unless a reviewer can show a stock
ORT package carrying both EPs — its cost is dominated by building ORT from
source.

## Open questions for review

1. **Does ORT's CUDA EP actually avoid the GQA/KV-cache bug?** This is the
   load-bearing question. If CUDA has an equivalent defect, the main
   justification collapses and only the speed argument remains. **Verify
   before building anything** — a single Phi-3 decode with `use_kv_cache = true`
   under CUDA answers it.
2. **Vendor CUDA/cuDNN, or require the user to install the CUDA Toolkit?**
   Vendoring adds gigabytes to the installer; requiring it adds a setup step
   and a support burden. What do the Windows users actually have?
3. **Does CI build this?** The ONNX build is already the slowest part of the
   Windows leg. A second EP variant may need to be off by default in CI and
   built only on release.
4. **Which GPU wins when there are two?** This box has an RTX 5080 *and* an
   AMD 890M. `device_id = 0` is hardcoded (`onnx.cpp:76`); on a hybrid laptop
   device 0 is not reliably the discrete GPU.
5. **Version coupling.** The DirectML downgrade (#625) was caused by shipping
   a pinned redistributable older than the OS. CUDA has the same hazard shape
   with a much larger surface — the plan must say explicitly how cuDNN/CUDA
   versions are pinned and checked.

## What must not happen

- The working DML path regressing. It is the only GPU path most users have.
- Shipping a pinned CUDA/cuDNN older than what the user's driver provides —
  see #625.
- Claiming GPU support that silently falls back to CPU. `runtime.feature.*`
  and `OnnxRuntime->GetProviders()` exist precisely so this is detectable;
  the CUDA path must be visible in `GetProviders()` or it does not count.
- Enabling `use_kv_cache` for CUDA without proving decode correctness against
  a known-good CPU transcript.

## Phasing

1. **Answer question 1 first**, with the smallest possible experiment: a stock
   ORT GPU package, one Phi-3 decode, KV cache on, compared against the CPU
   transcript. If CUDA has the same GQA bug, stop and reconsider.
2. Create `eq/cuda` mirroring `eq/dml`; build `libobjk_onnx_cuda.dll` locally.
3. Objeck-side probe with an explicit, reportable fallback chain.
4. Deploy wiring, with the version-pinning rule from question 5.
5. CI decision per question 3.

## Recommended design: name the provider at runtime (added after review of the existing plumbing)

The plumbing is already ~90% present. `core/lib/onnx/eq/dml/onnx_dml.cpp:55`
already accepts an `ep` key from Objeck config:

```cpp
if(key == "ep" && value == "cpu") { use_cpu = true; }
else { provider_options[key] = value; }
```

Config already flows Objeck -> native. It is just a hardcoded **binary** switch
(CPU vs DML) instead of a provider **name**.

### The change

1. **Treat `ep` as a provider name** — `"cuda"`, `"dml"`, `"cpu"`, `"coreml"`.
   The Objeck API, the key and the pass-through already exist; only the `if`
   changes.
2. **Validate against `Ort::GetAvailableProviders()`.** This is the crux, and
   it is why a config file does not help: a given `onnxruntime.dll` contains
   only certain providers (the DirectML build has DML+CPU, the GPU build has
   CUDA+CPU). No config file changes what is linked in; ORT reports the truth
   at runtime, and `OnnxRuntime->GetProviders()` already surfaces it.
3. **Fail loudly if the requested provider is absent**, listing what is
   available. A request for `cuda` that silently runs on CPU is
   Http3Client-on-Windows again.
4. **Explicit opt-in fallback only** — e.g. `"ep_fallback"->"cuda,dml,cpu"`.
   Never implicit.

### Why not a config file

It adds a file to locate, parse, ship and version; it cannot override what is
compiled into ORT; and per-session beats per-process, since different models
may want different providers. For a global default, an env var
(`OBJECK_ONNX_EP`) costs one line and no new format.

### The larger payoff

This makes the per-EP variant sources **largely unnecessary**.
`onnx_dml.cpp` / `onnx_cuda.cpp` / `onnx_qnn.cpp` differ almost only in one
hardcoded string — which is precisely how `onnx_cuda.cpp` came to append
`"DML"` without anyone noticing. One source that appends whatever the caller
names, validated against what is actually available, removes that whole class
of copy-paste bug. Choosing an ORT package per vendor becomes a *packaging*
decision rather than a *code* fork.

### Renaming

Yes, but **last**. Once the source is provider-agnostic, `eq/dml/` is a worse
lie than the filename — a directory named for one provider holding code for
all of them. Suggested end state: one `eq/onnx_provider.cpp` (or keep
`eq/onnx.cpp`) and retire `eq/{dml,cuda,qnn,vitis}` as sources, keeping only
whatever per-vendor packaging is genuinely needed.

Sequence it so a rename and a semantic change never land in the same commit:

1. make the provider runtime-selectable and validated, in place;
2. prove `GetProviders()` reports the requested EP and that an absent one
   errors rather than downgrades;
3. collapse the variants;
4. rename, updating `vs.vcxproj`, the `.sln`, `build_linux.sh` and the
   `Release-DML` configuration name that `deploy_windows.cmd` copies from.

