# tools/

Tools that build, test, package and measure Objeck. None of them is needed to write or run a program: the compiler, VM, debugger and REPL are under [`core/`](../core/).

## Using Objeck

| Folder | What it is | Start with |
|---|---|---|
| [`lsp/`](lsp/README.md) | Language server and debugger clients for VS Code, Sublime, Kate, Neovim, Emacs and Helix | [Editor setup guide](../docs/guides/language_server.md) |
| [`llm_eval/`](llm_eval/README.md) | Measures how well a model writes Objeck, by compiling and running its answers | its README |
| [`mcp/`](mcp/) | `mcp_stubs.obs`, which writes a typed Objeck client for an MCP server | the header of [`mcp_stubs.obs`](mcp/mcp_stubs.obs), [MCP walkthrough](../docs/MCP_WALKTHROUGH.md) |
| `install_deps.sh` | Installs the system libraries a Linux distribution of Objeck needs | `./install_deps.sh --check` |

`mcp_stubs` is one program; build it and point it at a server:

```text
obc -src mcp_stubs.obs -lib gen_collect,json,net,net_server,cipher,misc,mcp -dest mcp_stubs.obe
obr mcp_stubs.obe --cmd "obr server.obe --stdio" --class Weather --out weather_client.obs
```

## Building and releasing

| Folder | What it is |
|---|---|
| [`cicd/`](cicd/README.md) | The checks and release scripts CI runs. `python tools/cicd/local_ci.py` runs the build-free checks |
| [`deps/`](deps/) | Scripts that build the third-party libraries the Linux and macOS packages carry (QUIC and HTTP/2, OpenCV, ONNX Runtime, mbedTLS). Each script's header says what it builds |
| [`packaging/`](packaging/) | The portable Linux build and the `.deb` packages ([design](../docs/DEB_PACKAGE_DESIGN.md), [portable Linux](../docs/design/PORTABLE_LINUX.md)) |
| [`docs/`](docs/) | Renders the objeck.org pages from the Markdown in this repository (`guides_to_html.py`) and tests the editor grammars |
| [`release-stats/`](release-stats/README.md) | Snapshots release download counts |

## Testing and hardening

| Folder | What it is |
|---|---|
| [`fuzz/`](fuzz/README.md) | Differential and loader fuzzers |
| [`gc_roots/`](gc_roots/README.md) | Generated programs that stress the JIT's garbage collector roots |
| [`tsan/`](tsan/README.md) | ThreadSanitizer runs of the VM |
| [`security/`](security/) | Hostile-request checks for `Web.HTTP.Server`: `run_web_server_checks.sh`, from a built tree |
| [`soak/`](soak/) | Long-running leak and stability workload: `soak.sh <hours> <outdir>` |

## Measuring, reference data and research

| Folder | What it is |
|---|---|
| [`perf/`](perf/) | `bench_cmp.py` compares two builds; `instr_profile_report.py` summarizes opcode profiles |
| [`ml/`](ml/), [`stats/`](stats/), [`report/`](report/), [`nlp/`](nlp/) | Python scripts that compute the reference values the ML, statistics, report and tokenizer tests are checked against, with independent libraries |
| [`otab/`](otab/) | `otab_dump.py FILE` prints an `.otab` table file byte by byte ([format](../docs/OTAB_FORMAT.md)) |
| [`hpc/alderaan/`](hpc/alderaan/README.md) | Objeck on a Slurm cluster without root |
| [`research/`](research/) | Harnesses and results for [cross-runtime baselines](research/baselines/README.md) and [fault injection](research/faults/README.md) |
