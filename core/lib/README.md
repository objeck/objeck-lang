# Objeck Libraries

Native libraries and frameworks that extend Objeck's capabilities. Most libraries are written in Objeck alone (.obs); the rest pair an Objeck interface with a C++ native module (.cpp) that interfaces with external libraries like mbedTLS, SDL2, OpenCV, and ONNX Runtime.

**Looking for how to use a library?** Each one has a page with its `-lib` line and a runnable example: [library pages](../../docs/libraries/README.md). The source of every library is in [`core/compiler/lib_src/`](../compiler/lib_src/README.md).

## What is in this folder

The `*.obl` files here are the compiled libraries that `obc -lib` names. The subfolders hold the native C++ modules behind some of them, mostly third-party code and per-platform project files. You do not need to open them to use a library.

| Folder | Native module for | To use it |
|---|---|---|
| [`code_doc/`](code_doc/) | the generator of the [API reference](https://www.objeck.org/api/latest/) (Objeck source and HTML templates) | run by `tools/cicd/gen_api_docs.sh` |
| [`crypto/`](crypto/README.md) | `-lib cipher` and TLS (mbedTLS) | [Encryption](../../docs/libraries/cipher.md) |
| [`diags/`](diags/) | `-lib diags`, the analysis behind the language server | [Editor setup](../../docs/guides/language_server.md) |
| [`lame/`](lame/) | `-lib lame`, MP3 encoding with LAME | [`lame.obs`](../compiler/lib_src/lame.obs) |
| [`matrix/`](matrix/) | the native kernels of `-lib ml` and `ml_cnn` (vendored Eigen) | [Machine learning](../../docs/libraries/ml.md) |
| [`odbc/`](odbc/) | `-lib odbc` | [SQL and ODBC](../../docs/libraries/odbc.md) |
| [`onnx/`](onnx/README.md) | `-lib onnx` (ONNX Runtime) | [ONNX](../../docs/libraries/onnx.md) |
| [`opencv/`](opencv/) | `-lib opencv` | [OpenCV](../../docs/libraries/opencv.md) |
| [`openssl/`](openssl/) | prebuilt mbedTLS and nghttp2 libraries and headers for the Windows build (the folder name is historical) | not a library of its own |
| [`sdl/`](sdl/) | `-lib sdl2`, `sdl_game`, `sdl_gl` | [2D with SDL](../../docs/libraries/sdl.md), [OpenGL](../../docs/opengl.md) |
| [`zlib/`](zlib/README.md) | prebuilt zlib for the Windows build | used by the compiler and VM |

## Library Structure

Each library typically consists of:
- **Objeck source code** (.obs) - High-level API in Objeck
- **C++ native module** (.cpp/.h), when needed - Native code interfacing with external libraries
- **Compiled library** (.obl) - Precompiled Objeck bytecode
- **External dependencies** - Third-party libraries (mbedTLS, SDL2, etc.)

## Categories

### AI & Machine Learning
- **openai.obs** - OpenAI API integration (GPT-4, GPT-5, DALL-E, Whisper, Realtime API)
- **gemini.obs** - Google's own Gemini services (`API.Google.Gemini`): models and token counts, files, context caches, batches, File Search stores, webhooks and stored interactions; a model is asked with `GeminiModel` or `GeminiInteractionModel` of `ai_api`
- **llm_util.obs** - LLM utilities (`API.LlmUtil`), pure Objeck: `PromptTemplate` and `PromptBuilder`, `TokenEstimator` and `ContextWindow`, `JsonSchema` validation with JSON-pointer errors, `JsonExtractor` and `JsonRepair` for chatty or damaged replies (`StructuredCall`, which uses them, is in `ai_api`). Its own library, `llm_util.obl`, which needs `gen_collect`, `json` and `regex`; it links no client
- **ai_api.obs** - One way to ask any model (`API.AI`, `ai_api.obl`): `AiModel` with `Generate(request)`, `AiRequest`, `AiReply` (a failed call is a reply with a kind, never `Nil`), `AiEndpoint` (address, key, certificate, headers, timeout, retries; `http` or `https`), the adapters `AnthropicModel` (the whole Messages API, with streaming), `OpenAIChatModel`, `GeminiModel` and `OllamaModel`, `AiStream` (a reply in pieces), the offline `ScriptedModel`, the embedders `OpenAIEmbedder`, `GeminiEmbedder` and `OllamaEmbedder` (`AiEmbedder`), `StructuredCall` and `AiReply->GetJson` for JSON that fits a schema, `AiLog` (record and replay, for a model alone or an agent's run), speech (`ai_speech.obs`: `AiAudio`, `AiTranscriber` and `AiSynthesizer` with the OpenAI, Gemini and Ollama adapters), and `Redactor`; needs `llm_util,regex,net,json,cipher,misc`
- **agent.obs** - Provider-neutral tool-use loop over an `AiModel`: `AgentTool`, `ToolRegistry`, `AgentBudget` and `Agent` (`API.Agent`); runs offline against `ScriptedModel`; needs `ai_api,llm_util,regex,net,json,cipher,misc`
- **mcp.obs** - Model Context Protocol (revision 2025-11-25): a server for tools, resources and prompts over stdio or streamable HTTP, a client, and a bridge that gives a server's tools to the OpenAI and Gemini clients
- **mcp_agent.obs** - hands MCP tools to an `API.Agent` agent: `McpAgentTools->FromSpec` (a function declared with `McpToolSpec`) and `FromClient`/`AddAll` (the tools of a server, with their effect hints); needs `gen_collect,json,net,net_server,cipher,misc,mcp,agent,ai_api,llm_util,regex`
- **agent_json.obs** - typed answers from an agent's model for a `class Name : json` class: `AgentAsk->Value(agent, prompt, schema)` (StructuredCall over the agent's model, with repair and retry); needs `gen_collect,json,regex,llm_util,net,cipher,misc,agent,ai_api`
- **ollama.obs** - Ollama server management (`API.Ollama`): models, pull and create, decisions and Ollama Cloud services; asking a model is `OllamaModel` of `ai_api.obs`, and speech `OllamaTranscriber` and `OllamaSynthesizer`. Needs `ai_api,llm_util,regex,net,json,cipher,misc`
- **rag.obs** - Retrieval-augmented generation kit (`System.ML.Rag`): `RagChunker` (size, paragraph, sentence), a hashing toy embedder (an `AiEmbedder`) and a stand-in model (an `AiModel`) for offline use, `RagIndex` (a `VectorIndex` with source and offset, `Store`/`Load`), grounded prompts that cite sources as [n], and `RagPipeline`. Needs `ml_vector` and `ai_api` with what it links (`-lib "rag,ml_vector,@ai_api"`)
- **ai_api_local.obs** - `LocalTextModel` (`API.AI`): a text model on this machine as an `AiModel`, over `local_models`' `TextGenerator`, and `LocalSynthesizer`: a voice model as an `AiSynthesizer`, over its `VoiceSynthesizer`; a library of its own so that `ai_api` links no ONNX Runtime (`-lib "@ai_api_local"`)
- **rag_adapters.obs** - BERT and CLIP image embedders for the RAG kit, as `AiEmbedder`s that run a model in the program (`rag_adapters.obl`, after the libraries it links)
- **opencv.obs** - OpenCV computer vision library
- **models.obs** - Backend-neutral inference types shared by `onnx` and `inference`: `Tensor`, `TensorSpec`, `EndPoint`, `Engine` (`API.Models`)
- **onnx.obs** - ONNX Runtime for cross-platform ML inference (`API.Onnx`); build order puts `models` before it
- **inference.obs** - Client for model servers over HTTP (KServe v2 / Triton, TensorFlow Serving) (`API.Inference`)
- **ml_core.obs** - ML core: NeuralNetwork, DenseNetwork, Matrix2D, Random, MatrixReader
- **ml_sparse.obs** - Sparse matrices (`System.ML.SparseMatrix`): native CSR (float64 values, int32 columns) with slicing, transpose, sparse x dense products, row normalisation and column sums; part of `ml.obl`, kernels in `core/lib/matrix/sparse.h`
- **ml_linear.obs** - Linear models: LinearRegression, Ridge, Lasso, ElasticNet, LogisticRegression, Perceptron, SVM
- **ml_tree.obs** - Tree models: DecisionTree, RandomForest, AdaBoost, RegressionTree, GradientBoostedTrees
- **ml_bayes.obs** - Bayesian classifiers: NaiveBayes, GaussianNaiveBayes
- **ml_neighbors.obs** - Nearest neighbors: KNearestNeighbors, KDTree
- **ml_cluster.obs** - Clustering: KMeans, DBSCAN, GaussianMixture
- **ml_data.obs** - Data utilities: FeatureScaler, Metrics, ConfusionMatrix, CrossValidation, PCA
- **ml_svm.obs** - Kernel support vector machines: KernelSVM (linear, RBF, polynomial, sigmoid) and OneClassSVM on a LIBSVM-style SMO solver
- **ml_outlier.obs** - Anomaly detection: OutlierDetector, ZScoreDetector, IsolationForest, LocalOutlierFactor, EllipticEnvelope, DbscanDetector, AutoencoderDetector, OneClassSvmDetector, SensitivitySweep
- **ml_embed.obs** - `EmbeddingClassifier`, a trainable head over fixed-size embeddings
- **ml_lab.obs** - Experiment support for parameter sweeps (`System.ML.Lab`): splits, resampling, sweep runner, result tables, SVG charts. Its own library, `ml_lab.obl`
- **ml_boost.obs** - Gradient boosting (`System.ML.Boost`): `GradientBoostingRegressor` (squared, absolute and Huber loss) and `GradientBoostingClassifier` (binary logistic, multiclass softmax); XGBoost-style second-order trees with L2 leaf regularization, shrinkage, row and column subsampling, early stopping, gain and split-count importances, staged predictions, an optional histogram split finder, NaN routing, `Store`/`Load`/`Export`/`Import`. Its own library, `ml_boost.obl`, which links `ml`
- **ml_vector.obs** - Local vector index (`System.ML.VectorSearch`): `VectorIndex` with exact cosine, dot and L2 top-k search, `Store`/`Load`. Its own library, `ml_vector.obl`, which needs only `gen_collect`
- **ml_report.obs** - Replicates and reports (`System.ML.Report`): `Replicates` (per-seed values of named metrics: count, mean, sample standard deviation, range, t interval, paired and Welch tests via `System.Stats`), `ResultTables` (adapters between `System.ML.Lab` `ResultTable` and replicates, OLS fits, t-tests and grids of text), and `Report` (numbered sections, tables, figures, code and notes written as Markdown or one self-contained, printable HTML file). Its own library, `ml_report.obl`, built against `ml_lab`, `stats` and `plot`; pure Objeck, no natives
- **ml_verify.obs** - Verification metrics (`System.ML.Verification`): `Verification->Evaluate` turns similarity scores and same / different labels into the whole FAR / FRR curve, the equal error rate and its threshold, accuracy at a threshold, the best-accuracy threshold, FRR at a FAR budget and ROC and DET point lists; `Similarity` has cosine similarity and `Normalize`. Its own library, `ml_verify.obl`, which needs only `gen_collect`
- **ml_timeseries.obs, ml_timeseries_models.obs, ml_timeseries_arima.obs, ml_timeseries_eval.obs** - Time series forecasting (`System.ML.TimeSeries`), one library, `ml_timeseries.obl`, pure Objeck, needs only `gen_collect`: a `TimeSeries` container (timestamps, regular step, missing-value policies), transforms (differencing and its inverse, Box-Cox, rolling mean / std, classical seasonal decomposition, lag matrix), `Acf` / partial / Ljung-Box, an ADF `Stationarity` test, baselines (naive, seasonal naive, drift, mean, moving average), `ExponentialSmoothing` (simple, Holt with damping, Holt-Winters additive / multiplicative), `ArimaModel` (conditional least squares, optional seasonal differencing), `AutoArima` / `AutoEts`, `ForecastMetrics` (MAE, RMSE, MAPE, sMAPE, MASE, interval coverage) and rolling-origin cross-validation (`Evaluation->RollingOrigin`). Every model is a `Forecaster` (Fit, Forecast with prediction intervals, GetFitted, Copy).
- **stats.obs** - Statistics (`System.Stats`): descriptive statistics, Student t / normal / chi-square / F distributions, `TTest` (one-sample, Student, Welch, paired) with confidence intervals, Cohen's d and Hedges' g, `Correlation->Pearson` with a p-value, and `OLS` with a full summary (standard errors, t, p, confidence intervals, F, R-squared, AIC, BIC) plus `Design` helpers for an intercept and dummy columns. Its own library, `stats.obl`, which needs only `gen_collect`
- **telemetry.obs** - Inference telemetry (`System.Telemetry`): `Telemetry->Start(model, device, tag)` handles and `Time` over a function reference on the runtime's monotonic nanosecond clock, `SeriesStats` (count, min, max, mean, standard deviation, exact quantiles for small series and p50/p95/p99/p99.9 from a `LatencySketch`, a log-bucketed histogram with a stated relative error, a warm-up discard and a `SampleRing` of the last raw samples), `RuntimeSampler` (host memory, CPU, threads and the collector's counts and pauses from the runtime's monitors), an optional `GpuSampler` over nvidia-smi, `EnergyEstimator`, `ProfileStore` (aggregate by model, device and batch, JSON and CSV files, merge, `Predict`) and `ContentionRunner`. Its own library, `telemetry.obl`, pure Objeck over `gen_collect` and `json`
- **nlp_topics_text.obs, nlp_topics_lda.obs, nlp_topics_metrics.obs, nlp_topics_viz.obs** - Topic modeling (`System.NLP.Topics`): `BsonReader` for MongoDB .bson dumps, `TopicStopwords`, `TopicTokenizer`, `TokenDictionary` (Gensim-style `FilterExtremes`), `TopicCorpus`, `Lda` (online variational Bayes), `TopicMetrics` (u_mass, c_npmi, c_v coherence, diversity, overlap, stability) and `TopicPlots` (static SVG intertopic map and salient terms). One library, `nlp_topics.obl`, which needs `gen_collect`, `json` and `plot`
- **plot.obs** - Plotting (`System.Plot`): `Figure` and `Axes` with scatter (colored and sized by columns), histogram, line, bar, log axes and subplots, written as standalone deterministic SVG. Its own library, `plot.obl`, which needs only `gen_collect` and no display
- **plot_sdl.obs** - SDL2 backend of `System.Plot` (`System.Plot.SDL`): `PlotWindow` (zoom, pan, hover) and `PlotPng` (PNG export on a software surface, no display needed). Its own library, `plot_sdl.obl`, built against `plot` and `sdl2`; not for the web playground
- **ml_cnn.obs** - Convolutional networks (`System.ML.Cnn`): `CnnModel` (Conv, MaxPool, ReLU, Flatten, Dense, Dropout layers with backward passes, Adam and SGD, binary cross-entropy; the layers are native, in `libobjk_ml`), `ImageDataset` with a seeded train/validation/test split, `Augmentation`, `CnnTrainer` and `TrainingHistory`. Its own library, `ml_cnn.obl`, which needs `ml`, `ml_lab` and `opencv`. An optional CUDA backend (`matrix/cuda/`, built by hand, not shipped and not in CI) runs the same model on an NVIDIA GPU: `CnnModel->SetDevice("cuda")`
- **ai_search.obs** - Graph search: Dijkstra, A*, BFS, DFS
- **ai_game.obs** - Adversarial game search: Minimax, Monte Carlo Tree Search
- **ai_optimize.obs** - Optimization: GeneticAlgorithm, SimulatedAnnealing, HillClimbing
- **ai_rl.obs** - Reinforcement learning: QLearning, Sarsa, MDP value iteration
- **ai_prob.obs** - Probabilistic programs (`System.AI`): distributions, `ProbModel`, inference by importance sampling, rejection sampling or exact enumeration
- **nlp.obs** - Natural language processing: tokenizers (WordPiece, byte-level BPE), TF-IDF, sentiment, similarity
- **ml_clip.obs** - CLIP image embeddings (`System.ML.Clip`): `ClipPreprocessor` (CLIPImageProcessor's resize, crop and normalisation, bit-exact with Pillow's bicubic), `ClipEncoder` (an exported CLIP image tower on ONNX Runtime: single, batch and L2-normalised embeddings, cosine scoring of pairs), `FacePairs` (LFW pair lists); links `onnx`, `opencv` and `ml_verify`
- **local_models_bert.obs, local_models_store.obs** - Models that run on your machine (`API.LocalModels`, `local_models.obl`): text embeddings and classification from BERT-family ONNX models (`BertEmbedder`, `TextClassifier`), a lock file for a project's models (`ModelStore`) and the model cache (`ModelCache`); links `nlp`, `onnx` and `ai_hub`
- **ai_hub.obs** - Hugging Face Hub downloads into a verified local model cache (`HubClient`)

### Web & Networking
- **net_secure.obs** - HTTPS client and secure WebSockets (TLS via mbedTLS)
- **net_common.obs** - Common networking utilities: URLs, cookies, downloads, server-sent events
- **net.obs** - HTTP/1.1 client (`HttpClient`) and WebSocket client (`Web.HTTP`)
- **net_h2.obs** - HTTP/2 client (`Http2Client`)
- **net_quic.obs** - HTTP/3 client over QUIC (`Http3Client`)
- **net_server.obs** - HTTP server framework: `WebServer` routes, query and multipart parsing, OAuth token exchange, and an MCP server (`Web.HTTP.Server`)
- **web_server.obs** - Lightweight embedded web server with typed requests and responses (`Web.Server`)
- **json_rpc.obs** - JSON-RPC server and client (`Data.JSON.RPC`)
- **rss.obs** - RSS feed parser

### Data Processing
- **json.obs** - JSON hierarchical parser
- **json_stream.obs** - Streaming JSON parser for large files
- **xml.obs** - XML DOM parser
- **csv.obs** - CSV file reader/writer
- **query.obs** - In-memory SQL-like queries; `query_server.obs` (read-only SQL endpoint over HTTP), `query_ml.obs` (System.ML results as tables), `query_vision.obs` (a folder of images and detector output as tables), `query_vision_local.obs` (`ModelDetector`, a model folder's detector for those tables) and `query_odbc.obs` (ODBC tables) extend it, each its own library

### Data Storage
- **odbc.obs** - ODBC database connectivity (SQL Server, PostgreSQL, MySQL, etc.)
- **gen_collect.obs** - Generic collections (Map, List, Vector, Hash, etc.)

### Cryptography & Security
- **cipher.obs** - AES-256 encryption/decryption, SHA/MD5/RIPEMD-160 hashing and Base64, via mbedTLS

### Utilities
- **regex.obs** - Regular expression support
- **concurrent.obs** - Structured concurrency (`TaskScope`, `Task`) and a runtime `Monitor` (`System.Concurrency`)
- **actor.obs** - Actors with supervision (`System.Actor`): `Mailbox` (bounded, two overflow policies), `Actor`, monitors and links, `Call` with a timeout, `Supervisor` (one-for-one, one-for-all, rest-for-one, restart intensity); needs `gen_collect,concurrent`
- **actor_agents.obs** - `API.Agent` agents as supervised actors (`AgentActorFactory`, `AgentBuilder`); needs `gen_collect,concurrent,actor,agent,ai_api,llm_util,regex,net,json,cipher,misc`
- **math.obs** - Exact arithmetic: `BigInt`, `Rational`, `Complex` (`System.Math`)
- **misc.obs** - Miscellaneous utilities
- **lang.obs** - Core language runtime support

### Gaming & Multimedia
- **sdl_game.obs** - 2D game framework (SDL2-based)
- **sdl_gl.obs** - 3D framework: OpenGL 3.3 core over SDL2 (`Game.OpenGL`)
- **sdl2.obs** - SDL2 bindings for graphics, audio, input
- **lame.obs** - MP3 audio encoding (LAME)

### Diagnostics
- **diags.obs** - Static analysis and language-server support (diagnostics, symbols, completions)

Several `.obs` files are compiled together into one library: `ml.obl` holds `ml_core`, `ml_sparse`, `ml_linear`, `ml_tree`, `ml_bayes`, `ml_neighbors`, `ml_cluster`, `ml_data`, `ml_svm`, `ml_outlier` and `ml_embed`; `ai.obl` holds `ai_search`, `ai_game`, `ai_optimize`, `ai_rl` and `ai_prob`; `net.obl` holds `net_common`, `net` and `net_secure`. The exact recipe, with each library's dependencies, is `core/compiler/build_libs.sh`.

## Building Libraries

Libraries are built alongside the compiler. Native modules are compiled into shared libraries:

### Windows
```bash
# Libraries are built with Visual Studio projects
# See core/lib/<library>/vs/*.vcxproj
```

### Linux
```bash
# Each native module has a build script; core/release/deploy_posix.sh runs them all
cd core/lib/<library>
./build_linux.sh <library>  # ONNX: cd core/lib/onnx/eq && ./build.sh cpu
```

### macOS
`core/release/deploy_macos_arm64.sh` builds each native module from its Xcode
project under `core/lib/<library>/macos`; OpenCV and ONNX build with CMake from
`core/lib/opencv/macos/CMakeLists.txt`.

## Using Libraries

Only `lang` and `gen_collect` are linked by default; name any other library with `-lib` when compiling. `obc` does not pull in a library's own dependencies, so each [library page](../../docs/libraries/README.md) states the whole list.

```ruby
use Data.JSON;
use Collection;

class MyApp {
  function : Main(args : String[]) ~ Nil {
    json := JsonParser->TextToElement("{\"name\":\"Objeck\"}");

    map := Map->New()<String, IntRef>;
    map->Insert("answer", 42);

    name := json->Get("name")->GetString();
    answer := map->Find("answer")->Get();
    "{$name}: {$answer}"->PrintLine();
  }
}
```

```text
$ obc -src my_app.obs -lib json
$ obr my_app.obe
Objeck: 42
```

## Adding New Libraries

To add a new library:

1. Create Objeck source in `compiler/lib_src/<name>.obs`
2. Create native module in `lib/<name>/<name>.cpp` (if needed)
3. Add build configuration for the native module (a `build_linux.sh`, a VS project, the macOS project)
4. Add the library to `core/compiler/build_libs.sh`, which compiles each library's `.obl`, and to the doc-build lists that `tools/cicd/check_doc_lists.py` checks

## External Dependencies

Some libraries require external dependencies:
- **mbedTLS** - Used by net_secure (TLS, built into the VM) and cipher
- **SDL2** - Used by sdl_game, sdl_gl, sdl2
- **OpenGL** - Used by sdl_gl (3.3 core; a system framework on macOS,
  opengl32 on Windows, the driver's libGL on Linux)
- **OpenCV** - Used by opencv
- **ONNX Runtime** - Used by onnx
- **ODBC** - Platform ODBC drivers
- **LAME** - Used by lame for MP3 encoding

## See Also

- [Main README](../../README.md) - Project overview
- [Compiler](../compiler/README.md) - Building and linking libraries
- [API Documentation](https://www.objeck.org) - Complete library reference
- [Library Source](../compiler/lib_src/README.md) - Objeck library source code
- [Library pages](../../docs/libraries/README.md) - one page per library, each with a runnable example