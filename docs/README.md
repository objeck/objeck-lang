# Objeck documentation

Every page in this directory, grouped by who reads it. **Changing Objeck itself? Start with [DEVELOPING.md](DEVELOPING.md)** (build, test, send a change), then [ARCHITECTURE_MAP.md](ARCHITECTURE_MAP.md) for how the parts fit, then the page for the part you are touching. Pages with a code-level audience point back to the map.

Design records carry a **status**, checked against the code when this index was written:

| Status | Meaning |
|---|---|
| **built** | implemented; the page is kept as the record of why it looks the way it does |
| **partly built** | some of it is in the tree; the page says which |
| **proposed** | not built; a plan or a proposal awaiting a decision |
| **deferred** | the maintainer put it off or changed its shape |
| **snapshot** | a dated measurement or assessment; the code has moved since |
| **working** | a living document that is edited as the work goes |

Reference pages (how the system is today) have no status: they are expected to match the code, and the scripts in `tools/cicd/` (`check_doc_lists.py`, `check_docs_deps.py`, `check_doc_links.py` and others) enforce what can be checked mechanically. If a reference page and the code disagree, the code is right and the page is a bug.

## Reading path for compiler, runtime and research readers

Start with the one-page map, then follow the part you care about. Every page below carries a status and, where the repository has the evidence, how to reproduce what it says.

1. **The whole system:** [ARCHITECTURE_MAP.md](ARCHITECTURE_MAP.md), then [architecture.md](architecture.md) for a diagram per subsystem, [CLASS_MAP.md](CLASS_MAP.md) for the library classes and [NATIVE_BOUNDARY.md](NATIVE_BOUNDARY.md) for what is Objeck and what is C++.
2. **Language and compiler:** [compiler README](../core/compiler/README.md), [optimization_pipeline.md](optimization_pipeline.md), [FEATURES.md](FEATURES.md), and the language design records below.
3. **Virtual machine and collector:** [VM README](../core/vm/README.md), [collector README](../core/vm/arch/README.md), [GC_ROOTS_DESIGN.md](GC_ROOTS_DESIGN.md) (the root model and its invariants), [native_interface.md](native_interface.md).
4. **JIT:** [JIT overview](../core/vm/arch/jit/README.md), [AMD64](../core/vm/arch/jit/amd64/README.md) and [ARM64](../core/vm/arch/jit/arm64/README.md) back-ends, [JIT_CALLING_CONVENTION_DESIGN.md](JIT_CALLING_CONVENTION_DESIGN.md), and the dated [JIT_CODEGEN_ASSESSMENT_2026_09.md](JIT_CODEGEN_ASSESSMENT_2026_09.md).
5. **Trust, testing and assurance:** [SECURITY_MODEL.md](SECURITY_MODEL.md), [TESTING.md](TESTING.md) (how a release is tested and verified: method, who and what tests, platforms, the independent review ledger, case studies, results and limits; detail pages in [testing/](testing/README.md)), and [TESTING_AND_ASSURANCE.md](TESTING_AND_ASSURANCE.md) (every test, fuzzer and gate, and what each cannot find).
6. **Measurements:** [performance.md](performance.md) (with its measurement conditions and limits), [PERF_GATE.md](../perf-results/PERF_GATE.md) and the [2026.10.0 baseline](../perf-results/baseline-2026.10.0/README.md).

## Users

| | |
|---|---|
| [GETTING_STARTED.md](GETTING_STARTED.md) | New here: install, write a program, run it, use a library |
| [guides/](guides/README.md) | Getting-started guides: Query, HTTP, JSON/XML/RegEx, collections, game AI, editor setup, and what is new in [10.3](guides/whats_new_10_3.md) and [11.4](guides/whats_new_11_4.md) |
| [libraries/](libraries/README.md) | One page per standard library: what it is, its `-lib` line and a runnable example |
| [CLASS_MAP.md](CLASS_MAP.md) | **Diagrams of the library classes**: AI providers, agents, local models, web, each class with its source file |
| [NATIVE_BOUNDARY.md](NATIVE_BOUNDARY.md) | Which part of a library is Objeck and which is C++, the files on the way, and who owns the data |
| [FEATURES.md](FEATURES.md) | What the language has |
| [EXAMPLES.md](EXAMPLES.md) | Code examples |
| [cli_options.md](cli_options.md) | `obc` and `obr` command-line options, library groups, and the environment variables they read |
| [editors.md](editors.md) | Editor and IDE support |
| [COLLECTIONS_GUIDE.md](COLLECTIONS_GUIDE.md) | Which collection to use when, what each operation costs, and what each `Remove` returns |
| [AI.md](AI.md) | AI and ML developer guide |
| [MCP_WALKTHROUGH.md](MCP_WALKTHROUGH.md) | Declare, serve and consume MCP tools, end to end |
| [ai_sections/](ai_sections/) | Longer reference pages behind the AI guide: [agents](ai_sections/agent.md), [agent run control](ai_sections/agent_control.md), [actors](ai_sections/actor.md), [MCP](ai_sections/mcp.md), [LLM utilities](ai_sections/llm_util.md), [evaluating LLM output](ai_sections/llm_eval.md), [retrieval](ai_sections/rag.md), [gradient boosting](ai_sections/ml_boost.md), [sparse matrices](ai_sections/ml_sparse.md), [time series](ai_sections/ml_timeseries.md), [ONNX on the GPU](ai_sections/onnx_gpu.md), [telemetry](ai_sections/telemetry.md) |
| [MODELS.md](MODELS.md) | Models the AI bindings expect |
| [opengl.md](opengl.md) | `Game.OpenGL` |
| [performance.md](performance.md) | Benchmarks and where the time goes |
| [third_party_dependencies.md](third_party_dependencies.md) | Where each platform gets mbedTLS, nghttp2, SDL2, OpenCV, ONNX Runtime, and how to read the version a build used |
| [hpc_alderaan.md](hpc_alderaan.md) | Objeck on a Slurm cluster with Singularity and no root (CU Denver Alderaan): portable build, images, the `objeck-slurm` job-array helper, scaling benchmarks, and what is unverified |
| [windows_loopback_sockets.md](windows_loopback_sockets.md) | Windows discards data if you write then immediately close on loopback, and what to do instead |
| [macos_http2_http3.md](macos_http2_http3.md) | Building and testing HTTP/2 and HTTP/3 on macOS |

## Contributors

How the code is organised and what must not be done to it.

| | |
|---|---|
| [DEVELOPING.md](DEVELOPING.md) | **Getting started as a developer**: get the source, build, run the tests, send a change |
| [ARCHITECTURE_MAP.md](ARCHITECTURE_MAP.md) | **The one-page map**: components, directories, inputs and outputs, invariants, and the page that goes deeper |
| [architecture.md](architecture.md) | The long illustrated tour of the same ground, with a diagram per subsystem |
| [CLASS_MAP.md](CLASS_MAP.md) | Class diagrams of the main library families, checked against `lib_src` |
| [NATIVE_BOUNDARY.md](NATIVE_BOUNDARY.md) | Every call path from a library class into C++: native modules and VM traps |
| [native_interface.md](native_interface.md) | Calling C/C++ from Objeck: the whole contract, the collector rules, what a call costs |
| [programs/examples/native/](../programs/examples/native/README.md) | A complete small native library to copy: C++, the Objeck side, build commands for Windows, Linux and macOS; CI builds and runs it |
| [ADDING_AN_INTRINSIC.md](ADDING_AN_INTRINSIC.md) | Every file to touch for a new intrinsic or VM trap, and what breaks when one is missed |
| [optimization_pipeline.md](optimization_pipeline.md) | What the optimizer and the JIT do, and in what order |
| [SECURITY_MODEL.md](SECURITY_MODEL.md) | What the VM trusts: an `.obe` is native code; what the loader and verifier check |
| [ERROR_CONVENTIONS.md](ERROR_CONVENTIONS.md) | How the libraries report failure today, and a proposed single rule (**proposed**) |
| [BACKLOG.md](BACKLOG.md) | Known issues that do not block a release, with workarounds |
| [LIMITS.md](LIMITS.md) | Behaviour that is strict on purpose, not counted in the backlog |
| [OTAB_FORMAT.md](OTAB_FORMAT.md) | The `.otab` table file format, byte by byte |
| [INSTRUCTION_SET.md](INSTRUCTION_SET.md) | The bytecode instruction table |
| [syntax/](syntax/README.md) | Editor syntax definitions and how to install them |
| [TESTING.md](TESTING.md) | How Objeck is tested and a release verified (v2026.11.4): method, who and what tests, platforms, the independent review ledger, case studies, results and limits |
| [testing/](testing/README.md) | Detail pages for TESTING.md: the [release test plan](testing/TEST_PLAN.md), [mechanisms](testing/MECHANISMS.md), [platforms](testing/PLATFORMS.md), [review ledger](testing/REVIEW_LEDGER.md) with [review_ledger.csv](testing/review_ledger.csv), [case studies](testing/CASE_STUDIES.md) |
| [TESTING_AND_ASSURANCE.md](TESTING_AND_ASSURANCE.md) | Every assurance mechanism in the repository: what it checks, its input, where it runs, how to run it locally, and what it cannot find |

Directory READMEs: [compiler](../core/compiler/README.md), [VM](../core/vm/README.md), [collector](../core/vm/arch/README.md), [JIT](../core/vm/arch/jit/README.md), [shared code](../core/shared/README.md), [libraries](../core/lib/README.md), [debugger](../core/debugger/README.md), [REPL](../core/repl/README.md), [CI scripts](../tools/cicd/README.md), [language server](../tools/lsp/README.md), [fuzzers](../tools/fuzz/README.md), [regression suite](../programs/regression/README.md), [other tests](../programs/tests/README.md), [testing overview](../programs/TESTING.md).

## Maintainers and release

| | |
|---|---|
| [CI_CD.md](CI_CD.md) | CI/CD architecture: workflows, secrets, caching, the build matrix |
| [release_process.md](release_process.md) | Cutting a release, and the steps that stay manual |
| [release_integrity.md](release_integrity.md) | What a release verifies today, and the signed manifest that would let `obu` detect a substituted `SHA256SUMS` |
| [UPDATER_DESIGN.md](UPDATER_DESIGN.md) | `obu check`, `update`, `rollback` (**built**; the page's status block records the Windows swap) |
| [DEB_PACKAGE_DESIGN.md](DEB_PACKAGE_DESIGN.md) | The `.deb` packages (**built**, v2026.10.1) |
| [design/PORTABLE_LINUX.md](design/PORTABLE_LINUX.md) | Linux releases that run on every glibc 2.28+ distribution: the build container, what is linked in, the rules and their gates (**built**, v2026.11.4) |
| [DESIGN_GENERIC_CAST_CHECK.md](DESIGN_GENERIC_CAST_CHECK.md) | Run-time check of generic type arguments in casts (**being built**) |
| [DESIGN_OBL_FROM_SOURCE.md](DESIGN_OBL_FROM_SOURCE.md) | Build the standard libraries in CI instead of committing `core/lib/*.obl`: consumers, the Windows `lang.obl` gap, a prototype (**partly built**: stages 1 to 3 of 4 have landed) |
| [design/SIGN_WINDOWS_BINARIES.md](design/SIGN_WINDOWS_BINARIES.md) | Signing the Windows executables, not only the installers (**built**, opt-in) |
| [ROSETTA_HARDENING.md](ROSETTA_HARDENING.md) | Working the Rosetta Code backlog as a hardening vehicle: how to claim a task, what to skip, defects it found (**working**) |
| [PLAN_2026_10_0_HARDENING.md](PLAN_2026_10_0_HARDENING.md) | The compiler, GC and language hardening plan; shipped as v2026.9.5, and what it deferred (**built**, with a deferred list) |

## Design records

Written before the work, and kept afterwards as the record of why it looks the way it does.

AI work for 2026.12.1 (**partly built**; the plan's status line says which stages): the [staged plan](PLAN_AI_2026_12_1.md), [generic models and model management](DESIGN_GENERIC_MODELS.md) and [the AI API](DESIGN_AI_API.md). [Speech](DESIGN_SPEECH.md): the shared interfaces, cloud adapters, local transcription and local speech output are built; parity and platform checks are not complete.

### Language and compiler

| | Status |
|---|---|
| [METHOD_GENERICS_DESIGN.md](METHOD_GENERICS_DESIGN.md): type parameters on methods | **built** (`bad_method_generic_*` tests; `code_doc` keeps method generics in signatures) |
| [NAMED_ARGUMENTS_DESIGN.md](NAMED_ARGUMENTS_DESIGN.md): `Name := value` at call sites, across the `.obl` boundary | **built** (`named_arguments*.obs`) |
| [REFERENCE_PARAMETERS_DESIGN.md](REFERENCE_PARAMETERS_DESIGN.md): `ref` parameters | **built** (`ref_parameters.obs`, `bad_ref_*`) |
| [ARRAY_LITERALS_DESIGN.md](ARRAY_LITERALS_DESIGN.md): array literals with expressions | **built** (`array_literal_expressions.obs`) |
| [design/ASSERT_STATEMENT.md](design/ASSERT_STATEMENT.md): the `assert` statement | **built** (v2026.11.4) |
| [design/USING_BLOCK.md](design/USING_BLOCK.md): the `using` block, which closes a resource on every way out | **built** (v2026.11.4) |
| [design/AGENT_SYNTAX.md](design/AGENT_SYNTAX.md): typed results, prompt literals, agent declarations, scoped limits | **built** (v2026.11.4) |
| [design/PROBABILISTIC_SYNTAX.md](design/PROBABILISTIC_SYNTAX.md): `model`, `sample`, `observe`, `infer` | **built** (`ai_prob.obs`) |
| [JAGGED_ARRAYS_DESIGN.md](JAGGED_ARRAYS_DESIGN.md): rows of different lengths | **built** (`bad_jagged_*`) |
| [RECOVERED_ERRORS_DESIGN.md](RECOVERED_ERRORS_DESIGN.md): reading the error after a `?->` recovers | **built** (`Runtime->GetErrorKind`) |
| [ERROR_HANDLING_DESIGN.md](ERROR_HANDLING_DESIGN.md): error types, typed recovery, `finally`, re-raise | **built** (the page's "Phases 2 to 4, as built"; `error_raise.obs`, `bad_try_*`) |

### Virtual machine, JIT and collector

| | Status |
|---|---|
| [GC_ROOTS_DESIGN.md](GC_ROOTS_DESIGN.md): a precise root model for the interpreter and both JITs | **built**, phases 0 to 6 are merged; read the status block at the top, not the opening paragraph, which predates the work. Open: typing the words no map covers, and the closure capture block's tag |
| [JIT_CALLING_CONVENTION_DESIGN.md](JIT_CALLING_CONVENTION_DESIGN.md): native entries and inline caches (F7) | **built** on AMD64 and ARM64 |
| [JIT_ENTRY_COMPILE_DESIGN.md](JIT_ENTRY_COMPILE_DESIGN.md): compile a method with a loop on its first call | **built** on both backends |
| [JIT_SELECT_TABLES_DESIGN.md](JIT_SELECT_TABLES_DESIGN.md): dense `select` as a jump table (F8) | **built** on both backends |
| [JIT_LOOP_LOCALS_DESIGN.md](JIT_LOOP_LOCALS_DESIGN.md): loop-carried locals in registers (F3) and short-circuit conditions (F6) | **partly built**: AMD64 only |
| [design/JIT_CALL_SITE_PATCHING.md](design/JIT_CALL_SITE_PATCHING.md): patching call sites while other threads run them | **built** (v2026.11.4) |
| [design/OBE_TYPE_VERIFIER.md](design/OBE_TYPE_VERIFIER.md): what the `.obe` verifier checks and what it still trusts | **partly built**: declared classes are in the image (v2026.12.1) |
| [research/thread_fault_isolation.md](research/thread_fault_isolation.md): an uncaught error on one thread does not end the process | **built** |
| [TRY_IN_JIT_DESIGN.md](TRY_IN_JIT_DESIGN.md): `Try()` inside compiled code | **built** |
| [JIT_OPERAND_STACK_DESIGN.md](JIT_OPERAND_STACK_DESIGN.md): how compiled code holds operand-stack values in registers, the rules that keep them safe, and the inline allocator's result | **built**: the working stack on both backends; the allocator change on AMD64 only (ARM64 has no inline allocator) |
| [JIT_ARM64_HANDOFF_2026_09.md](JIT_ARM64_HANDOFF_2026_09.md): the open ARM64 JIT track and the macOS build-and-test loop | **working**: 4a loop locals, 4b float pins, 4c `HasAndOr` narrowing are open |
| [JIT_CODEGEN_ASSESSMENT_2026_09.md](JIT_CODEGEN_ASSESSMENT_2026_09.md): how efficient the emitted code is, measured, with ranked fixes | **snapshot**; the AMD64 fixes are done, ARM64's are not |

### Libraries and tools

| | Status |
|---|---|
| [design/MCP_FIRST_CLASS.md](design/MCP_FIRST_CLASS.md): MCP servers and clients as part of the language and runtime | **built** (stages 1 to 4, v2026.11.4) |
| [PLOT_DESIGN.md](PLOT_DESIGN.md): `System.Plot` | **built** (`plot.obs`, `plot_sdl.obs`) |
| [Let Cord](../programs/examples/let_cord/DESIGN.md): the design of the tennis game in `programs/examples` | **built** |
| [QUERY_DESIGN.md](QUERY_DESIGN.md): `Query.Structured`, a columnar in-memory engine over pluggable sources | **built** (its "As built" section onward is the record) |
| [INCREMENTAL_ANALYSIS_DESIGN.md](INCREMENTAL_ANALYSIS_DESIGN.md): incremental analysis for the language server | **partly built**: phases 0 to 2 are built (2026-11-02); 3 and 4 are open |
| [web_server_design.md](web_server_design.md): `Web.Server` over `Web.HTTP.Server` | **built** (#682); a `getsockname` trap for `GetLocalAddress` is open |
| [NLP_DESIGN.md](NLP_DESIGN.md): `System.NLP` as a usable toolkit | **built** (tokenizer, Porter stemmer and VADER-style sentiment are in `nlp.obs`) |
| [ML_KERNELS_DESIGN.md](ML_KERNELS_DESIGN.md): kernel SVMs | **built** (`ml_svm.obs`) |
| [ML_OUTLIERS_DESIGN.md](ML_OUTLIERS_DESIGN.md): `System.ML` anomaly detection | **built** (`ml_outlier.obs`) |
| [ML_LAB_SUPPORT_DESIGN.md](ML_LAB_SUPPORT_DESIGN.md): `System.ML.Lab` splits, resampling, sweep runner | **built** (`ml_lab.obs`) |
| [ML_BERT_DESIGN.md](ML_BERT_DESIGN.md): BERT embeddings and a trainable head | **built** (`local_models_bert.obs`) |
| [ML_API_CONVENTIONS.md](ML_API_CONVENTIONS.md): a review of `System.ML`, `System.Stats`, `System.NLP`, `System.NLP.Topics` and `System.ML.Cnn` for consistency, with conventions, small interfaces, a results-aggregation and report builder, and a plan | **proposed** (review of 2026-11-19; the four newer libraries were read from open pull requests #1627, #1628, #1630, #1631) |
| [AI_FOUNDATION_DESIGN.md](AI_FOUNDATION_DESIGN.md): tensors, autograd, `nn`, a Hugging Face hub cache, task pipelines | **partly built**: `TextClassifier`, the hub client and byte-level BPE; the training foundation is not started |
| [INFERENCE_ENGINES_PLAN.md](INFERENCE_ENGINES_PLAN.md): one `Engine` over ONNX and inference servers | **partly built**: P1 built, P3 (TF Lite) dropped, the rest proposed |
| [ONNX_CUDA_PLAN.md](ONNX_CUDA_PLAN.md): a CUDA execution provider for ONNX | **partly built**; no release ships CUDA |

## Website sources and research notes

| | |
|---|---|
| `site/` | Markdown sources of the [objeck.org](https://www.objeck.org) pages: [start](site/start.md), [learn](site/learn.md), [agents](site/agents.md), [probabilistic programs](site/probabilistic.md), [community](site/community.md). `tools/docs/guides_to_html.py` renders them |
| [web/README.md](web/README.md) | How the published site is laid out |
| [site_design_notes.md](../tools/docs/site_design_notes.md) | What three language sites do well, read while designing the site |
| [thesis_design_note.md](../tools/research/notes/thesis_design_note.md), [literature_review.md](../tools/research/notes/literature_review.md) | Research drafts on an AI-native managed runtime, with the measurements in [`tools/research`](../tools/research) |

## What is not documentation

Several things in this directory are **build inputs or shipped artifacts**, not pages to read here. GitHub renders `.html` as source, so opening them in the file browser shows markup rather than a page: they are not broken, they are simply not meant to be read on GitHub.

> **Looking for the release notes?** Read **[CHANGELOG.md](../CHANGELOG.md)** in the repository root. `readme.html` and `readme.txt` in this directory are *generated forms of the same content*, for the website and the installer.

| | |
|---|---|
| `readme.html`, `readme.txt` | The release notes, rendered for shipping. `deploy_windows.cmd` copies `readme.html` into the install tree, where `style/` sits beside it and it displays properly. The source of truth is [CHANGELOG.md](../CHANGELOG.md) |
| `web/` | The **published site**. This is what GitHub Pages builds: see `.github/workflows/jekyll-gh-pages.yml`, which sets `source: ./docs/web`. Nothing else in this directory is published |
| `style/`, `images/`, `syntax/` | Assets for the above, and editor syntax definitions |
| `api.zip` | Generated API docs (gitignored; the release build makes it, `tools/cicd/gen_api_docs.sh`), unpacked into the install tree by every deploy except Windows x64, which runs `code_doc` itself |
| `eula.rtf` | Licence text for the installer |

If you want the rendered documentation rather than the sources, use the published site rather than this directory.
