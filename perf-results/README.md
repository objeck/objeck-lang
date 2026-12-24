# perf-results/

Benchmark scripts and recorded results. For the published numbers and how they were measured, read [docs/performance.md](../docs/performance.md); for the benchmark programs themselves, see [`programs/tests/`](../programs/tests/README.md).

| Path | What it is |
|---|---|
| [`PERF_GATE.md`](PERF_GATE.md) | The check that fails a change when Objeck gets slower relative to Java and LuaJIT on the same machine |
| [`check_perf_gate.py`](check_perf_gate.py), [`perf_baseline.json`](perf_baseline.json) | The gate and its committed baseline ratios |
| [`cross-lang/`](cross-lang/) | `run_native.sh` compiles and times the same benchmarks in Objeck and its peers |
| [`docker/`](docker/) | The container used for the cross-language comparison |
| [`run_benchmarks.sh`](run_benchmarks.sh) | Times the Objeck benchmarks against one deploy tree |
| [`baseline-2026.10.0/`](baseline-2026.10.0/README.md), [`libs/`](libs/README.md), [`runs/`](runs/) | Dated measurements |

To time the benchmarks against a tree you built:

```text
cd perf-results
./run_benchmarks.sh ../core/release/deploy-x64 ./baseline 10
```
