#pragma once

//
// Session options and the GPU providers' option sets.
//
// The config map a program hands a Session is one flat String-to-String map. Before this
// file, every key but "ep" went to the execution provider as one of its options, and a
// session had no way to say how many threads the CPU side may use or how aggressively the
// graph is optimized. Now the keys fall into four groups:
//
//   ep                              which provider (consumed by onnx.cpp)
//   intra_op_threads, inter_op_threads, graph_optimization, execution_mode,
//   mem_pattern, cpu_mem_arena      options of the SESSION, whichever provider runs it
//   free_dimension.<name>           fixes a dimension the graph leaves open, by its name there
//                                   (free_dimension.batch_size=1)
//   kv_share_buffer                 how many tokens a text decoder's KV buffer holds when it is
//                                   written in place; 0 for a cache that grows (see below)
//   prompt_chunk                    the most tokens of a prompt a text decoder is fed in one run
//                                   (token_generator.h); 0 for the whole prompt at once
//   session_config.<key>            a raw ONNX Runtime session config entry, <key> verbatim
//                                   (session_config.session.disable_prepacking, ...)
//   everything else                 an option of the provider chosen by "ep"
//
// A session option or a raw entry is checked HERE and refused with a message when its
// value is not one it understands, exactly as a provider ONNX Runtime does not know is
// refused; a provider option ONNX Runtime does not know is refused by ONNX Runtime
// ("Unknown provider option"), never dropped. A session option's name is read without regard
// to case; one given under two spellings is refused.
//
// kv_share_buffer is for a decoder whose graph is built to read its past KV cache from, and
// write its present one to, the same buffer (com.microsoft GroupQueryAttention, as
// onnxruntime-genai's model builder writes it, with past_present_share_buffer in the folder's
// genai_config.json). The generic generator (token_generator.h) then gives such a graph one
// buffer for both. It takes effect on cpu and dml; on any other provider the cache grows, as
// without it. On cpu the buffer grows as the sequence does and the number is only "on". On
// dml the graph is also given fixed shapes of one token a run and that many tokens of KV
// buffer and attention mask, through onnxruntime-genai's dimension names (batch_size,
// sequence_length, past_sequence_length, total_sequence_length): DirectML compiles a graph of
// fixed shapes once, and runs one of open shapes a node at a time, far slower. A
// free_dimension.<name> of the program's own for one of those names wins. Every length has to
// come out fixed there, the attention mask's at the KV buffer's: a graph that names a
// dimension otherwise is refused when a generator is made on it, with the free_dimension.<name>
// setting that fixes it.
//
// Without the buffer, on dml, a decoder with GroupQueryAttention is run with no KV cache at all
// (graph_scan.h): a cache that grows gives it wrong logits there. On cpu the cache that grows
// is right.
//
// ep=tensorrt is described in append_tensorrt below.
//
// Plain C++11; compiles and behaves the same with no CUDA or TensorRT present.
//

#include <unordered_map>
#include <string>
#include <utility>
#include <vector>
#include <cstdlib>
#include <stdexcept>
#include <memory>

struct SessionTuning {
   bool has_intra;
   int intra;
   bool has_inter;
   int inter;
   int graph_optimization;     // -1 unset, 0 disable, 1 basic, 2 extended, 3 all
   int execution_mode;         // -1 unset, 0 sequential, 1 parallel
   int mem_pattern;            // -1 unset, 0 off, 1 on
   int cpu_mem_arena;          // -1 unset, 0 off, 1 on
   int kv_share_buffer;        // 0 unset or off; else the tokens a KV buffer written in place holds
   int prompt_chunk;           // -1 unset (the generator's default), 0 no chunking, else tokens a run
   std::vector<std::pair<std::string, std::string> > config_entries;
   std::vector<std::pair<std::string, int> > free_dimensions;

   SessionTuning() : has_intra(false), intra(0), has_inter(false), inter(0), graph_optimization(-1),
                     execution_mode(-1), mem_pattern(-1), cpu_mem_arena(-1), kv_share_buffer(0), prompt_chunk(-1) {}
};

static std::string fold_key(const std::string& key) {
   std::string folded = key;
   for(size_t i = 0; i < folded.size(); ++i) {
      folded[i] = (char)tolower((unsigned char)folded[i]);
   }
   return folded;
}

// "0", "1", "true", "false", "on", "off", "yes", "no"
static bool parse_flag(const std::string& value, int& out) {
   const std::string v = fold_key(value);
   if(v == "1" || v == "true" || v == "on" || v == "yes") {
      out = 1;
      return true;
   }
   if(v == "0" || v == "false" || v == "off" || v == "no") {
      out = 0;
      return true;
   }
   return false;
}

static bool parse_count(const std::string& value, int& out, size_t most_digits = 6) {
   if(value.empty() || value.size() > most_digits) {
      return false;
   }
   int total = 0;
   for(size_t i = 0; i < value.size(); ++i) {
      if(value[i] < '0' || value[i] > '9') {
         return false;
      }
      total = total * 10 + (value[i] - '0');
   }
   out = total;
   return true;
}

static void refuse_option(const std::string& key, const std::string& value, const char* wanted) {
   std::wcerr << L">>> ONNX: the session option '" << BytesToUnicode(key) << L"' cannot be '"
              << BytesToUnicode(value) << L"': " << BytesToUnicode(wanted) << L". No session was created. <<<" << std::endl;
}

// ONNX Runtime's session config entries that are switches: it compares each with "1" (or "0")
// and takes any other value, "true" among them, as if the entry were not there.
static bool is_switch(const std::string& entry) {
   static const char* const SWITCHES[] = {
      "ep.context_embed_mode", "ep.context_enable", "ep.share_ep_contexts", "ep.stop_share_ep_contexts",
      "mlas.enable_gemm_fastmath_arm64_bfloat16", "optimization.enable_gelu_approximation",
      "session.allow_released_opsets_only", "session.disable_aot_function_inlining",
      "session.disable_cpu_ep_fallback", "session.disable_double_qdq_remover", "session.disable_model_compile",
      "session.disable_prepacking", "session.disable_quant_qdq", "session.enable_quant_qdq_cleanup",
      "session.force_spinning_stop", "session.inter_op.allow_spinning", "session.intra_op.allow_spinning",
      "session.qdqisint8allowed", "session.set_denormal_as_zero", "session.strict_shape_type_inference",
      "session.use_device_allocator_for_initializers", "session.use_env_allocators",
      "session.use_ort_model_bytes_directly", "session.use_ort_model_bytes_for_initializers"
   };
   for(size_t i = 0; i < sizeof(SWITCHES) / sizeof(SWITCHES[0]); ++i) {
      if(entry == SWITCHES[i]) {
         return true;
      }
   }
   return false;
}

// The session config keys of ONNX Runtime 1.22 (onnxruntime_session_options_config_keys.h):
// the switches above and these.
// ONNX Runtime passes over an entry whose key it does not know, so one that is not here is
// warned about, not refused: another build of ONNX Runtime may know more. Keys beginning "ep."
// are the providers' own and are left to them.
static bool is_known_entry(const std::string& entry) {
   static const char* const ENTRIES[] = {
      "optimization.disable_specified_optimizers", "optimization.enable_memory_probe_recompute_config",
      "optimization.memory_optimizer_config", "optimization.minimal_build_optimizations",
      "session.collect_node_memory_stats_to_file", "session.debug_layout_transformation",
      "session.dynamic_block_base", "session.intra_op_thread_affinities", "session.load_model_format",
      "session.model_external_initializers_file_folder_path", "session.node_partition_config_file",
      "session.optimized_model_external_initializers_file_name",
      "session.optimized_model_external_initializers_min_size_in_bytes",
      "session.qdq_matmulnbits_accuracy_level", "session.resource_cuda_partitioning_settings",
      "session.save_external_prepacked_constant_initializers", "session.save_model_format",
      "session.x64quantprecision"
   };
   if(is_switch(entry) || entry.compare(0, 3, "ep.") == 0) {
      return true;
   }
   for(size_t i = 0; i < sizeof(ENTRIES) / sizeof(ENTRIES[0]); ++i) {
      if(entry == ENTRIES[i]) {
         return true;
      }
   }
   return false;
}

// Moves the session-level keys out of the option map into tuning. False, after saying why,
// when one of them has a value it does not understand: the session is then refused rather
// than opened with an option quietly dropped.
static bool extract_session_options(std::unordered_map<std::string, std::string>& options, SessionTuning& tuning) {
   static const char* const PREFIX = "session_config.";
   const size_t prefix_size = std::string(PREFIX).size();
   static const char* const DIMENSION = "free_dimension.";
   const size_t dimension_size = std::string(DIMENSION).size();

   std::vector<std::string> consumed;
   for(const auto& option : options) {
      const std::string& key = option.first;
      const std::string& value = option.second;
      const std::string folded = fold_key(key);

      if(folded.compare(0, prefix_size, PREFIX) == 0) {
         if(key.size() == prefix_size) {
            refuse_option(key, value, "name the ONNX Runtime key after session_config., for example session_config.session.disable_prepacking");
            return false;
         }
         if(is_switch(key.substr(prefix_size)) && value != "0" && value != "1") {
            refuse_option(key, value, "\"0\" or \"1\", which is all ONNX Runtime reads for this switch");
            return false;
         }
         if(!is_known_entry(key.substr(prefix_size))) {
            std::wcerr << L">>> ONNX: warning: '" << BytesToUnicode(key.substr(prefix_size))
                       << L"' is not a session config key this library knows; ONNX Runtime passes over one it "
                       << L"does not know, so check its spelling. <<<" << std::endl;
         }
         tuning.config_entries.push_back(std::make_pair(key.substr(prefix_size), value));
         consumed.push_back(key);
      }
      else if(folded.compare(0, dimension_size, DIMENSION) == 0) {
         int count = 0;
         if(key.size() == dimension_size) {
            refuse_option(key, value, "name the graph's dimension after free_dimension., for example free_dimension.batch_size");
            return false;
         }
         if(!parse_count(value, count) || count < 1) {
            refuse_option(key, value, "a whole number, 1 or more");
            return false;
         }
         tuning.free_dimensions.push_back(std::make_pair(key.substr(dimension_size), count));
         consumed.push_back(key);
      }
      else if(folded == "kv_share_buffer") {
         // to the most tokens a buffer is ever made for (token_generator.h's MOST_SHARED_ROWS)
         if(!parse_count(value, tuning.kv_share_buffer, 7) || tuning.kv_share_buffer > (1 << 22)) {
            refuse_option(key, value, "a whole number of tokens up to 4194304, 0 for a KV cache that grows");
            return false;
         }
         consumed.push_back(key);
      }
      else if(folded == "prompt_chunk") {
         if(!parse_count(value, tuning.prompt_chunk, 7) || tuning.prompt_chunk > (1 << 22)) {
            refuse_option(key, value, "a whole number of tokens up to 4194304, 0 to feed a prompt in one run");
            return false;
         }
         consumed.push_back(key);
      }
      else if(folded == "intra_op_threads") {
         if(!parse_count(value, tuning.intra)) {
            refuse_option(key, value, "a whole number of threads, 0 for ONNX Runtime's own choice");
            return false;
         }
         tuning.has_intra = true;
         consumed.push_back(key);
      }
      else if(folded == "inter_op_threads") {
         if(!parse_count(value, tuning.inter)) {
            refuse_option(key, value, "a whole number of threads, 0 for ONNX Runtime's own choice");
            return false;
         }
         tuning.has_inter = true;
         consumed.push_back(key);
      }
      else if(folded == "graph_optimization") {
         const std::string v = fold_key(value);
         if(v == "disable" || v == "none" || v == "off") {
            tuning.graph_optimization = 0;
         }
         else if(v == "basic") {
            tuning.graph_optimization = 1;
         }
         else if(v == "extended") {
            tuning.graph_optimization = 2;
         }
         else if(v == "all" || v == "on") {
            tuning.graph_optimization = 3;
         }
         else {
            refuse_option(key, value, "one of disable, basic, extended, all");
            return false;
         }
         consumed.push_back(key);
      }
      else if(folded == "execution_mode") {
         const std::string v = fold_key(value);
         if(v == "sequential") {
            tuning.execution_mode = 0;
         }
         else if(v == "parallel") {
            tuning.execution_mode = 1;
         }
         else {
            refuse_option(key, value, "sequential or parallel");
            return false;
         }
         consumed.push_back(key);
      }
      else if(folded == "mem_pattern") {
         if(!parse_flag(value, tuning.mem_pattern)) {
            refuse_option(key, value, "0 or 1");
            return false;
         }
         consumed.push_back(key);
      }
      else if(folded == "cpu_mem_arena") {
         if(!parse_flag(value, tuning.cpu_mem_arena)) {
            refuse_option(key, value, "0 or 1");
            return false;
         }
         consumed.push_back(key);
      }
   }

   // One setting under two spellings ("kv_share_buffer" and "KV_Share_Buffer") is refused: which
   // of the two values was read last would depend on the order of a hash table. The name after
   // session_config. or free_dimension. is ONNX Runtime's or the graph's own, where case tells
   // two apart.
   const auto setting = [&](const std::string& key) {
      std::string name = fold_key(key);
      const size_t prefix = name.compare(0, prefix_size, PREFIX) == 0 ? prefix_size :
         name.compare(0, dimension_size, DIMENSION) == 0 ? dimension_size : 0;
      if(prefix) {
         name.replace(prefix, std::string::npos, key, prefix, std::string::npos);
      }
      return name;
   };
   for(size_t i = 0; i < consumed.size(); ++i) {
      for(size_t k = i + 1; k < consumed.size(); ++k) {
         if(setting(consumed[i]) == setting(consumed[k])) {
            refuse_option(consumed[k], options[consumed[k]], ("given once; '" + consumed[i] + "' is the same setting").c_str());
            return false;
         }
      }
   }
   for(size_t i = 0; i < consumed.size(); ++i) {
      options.erase(consumed[i]);
   }
   return true;
}

// Applied AFTER the provider's own defaults, so what a program asked for wins.
static void apply_session_options(Ort::SessionOptions& session_options, const SessionTuning& tuning) {
   if(tuning.has_intra) {
      session_options.SetIntraOpNumThreads(tuning.intra);
   }
   if(tuning.has_inter) {
      session_options.SetInterOpNumThreads(tuning.inter);
   }
   if(tuning.graph_optimization == 0) {
      session_options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_DISABLE_ALL);
   }
   else if(tuning.graph_optimization == 1) {
      session_options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_BASIC);
   }
   else if(tuning.graph_optimization == 2) {
      session_options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_EXTENDED);
   }
   else if(tuning.graph_optimization == 3) {
      session_options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
   }
   if(tuning.execution_mode == 0) {
      session_options.SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);
   }
   else if(tuning.execution_mode == 1) {
      session_options.SetExecutionMode(ExecutionMode::ORT_PARALLEL);
   }
   if(tuning.mem_pattern == 1) {
      session_options.EnableMemPattern();
   }
   else if(tuning.mem_pattern == 0) {
      session_options.DisableMemPattern();
   }
   if(tuning.cpu_mem_arena == 1) {
      session_options.EnableCpuMemArena();
   }
   else if(tuning.cpu_mem_arena == 0) {
      session_options.DisableCpuMemArena();
   }
   for(size_t i = 0; i < tuning.config_entries.size(); ++i) {
      session_options.AddConfigEntry(tuning.config_entries[i].first.c_str(), tuning.config_entries[i].second.c_str());
   }
}

// Whether a KV buffer written in place is given on this provider (see the top of the file)
static bool shares_kv_buffer(const std::string& ep, const SessionTuning& tuning) {
   return tuning.kv_share_buffer > 0 && (ep == "cpu" || ep == "dml");
}

// The dimensions the session is opened with: the program's own, and on DirectML with a KV
// buffer written in place, the fixed shapes of a graph by onnxruntime-genai's model builder.
// A name the graph does not have changes nothing.
static void apply_free_dimensions(Ort::SessionOptions& session_options, const std::string& ep, const SessionTuning& tuning) {
   std::vector<std::pair<std::string, int> > dimensions = tuning.free_dimensions;
   if(ep == "dml" && shares_kv_buffer(ep, tuning)) {
      const std::pair<std::string, int> fixed[] = {
         std::make_pair(std::string("batch_size"), 1),
         std::make_pair(std::string("sequence_length"), 1),
         std::make_pair(std::string("past_sequence_length"), tuning.kv_share_buffer),
         std::make_pair(std::string("total_sequence_length"), tuning.kv_share_buffer)
      };
      for(size_t i = 0; i < sizeof(fixed) / sizeof(fixed[0]); ++i) {
         bool given = false;
         for(size_t k = 0; k < tuning.free_dimensions.size(); ++k) {
            given = given || tuning.free_dimensions[k].first == fixed[i].first;
         }
         if(!given) {
            dimensions.push_back(fixed[i]);
         }
      }
   }
   for(size_t i = 0; i < dimensions.size(); ++i) {
      Ort::ThrowOnError(Ort::GetApi().AddFreeDimensionOverrideByName(session_options, dimensions[i].first.c_str(),
                                                                     (int64_t)dimensions[i].second));
   }
}

//
// The CUDA provider, from its option map. The GENERIC string form of AppendExecutionProvider
// does not accept "CUDA", so this is the V2 entry point; its UpdateCUDAProviderOptions
// refuses a key it does not know. Options worth knowing: device_id, gpu_mem_limit (bytes),
// arena_extend_strategy (kNextPowerOfTwo, kSameAsRequested), cudnn_conv_algo_search
// (EXHAUSTIVE, HEURISTIC, DEFAULT), cudnn_conv_use_max_workspace, use_tf32, enable_cuda_graph,
// do_copy_in_default_stream, tunable_op_enable.
//
static void append_cuda(Ort::SessionOptions& session_options, std::unordered_map<std::string, std::string> options) {
   if(options.find("device_id") == options.end()) {
      options["device_id"] = "0";
   }
   const OrtApi& ort_api = Ort::GetApi();
   OrtCUDAProviderOptionsV2* raw_cuda_options = nullptr;
   Ort::ThrowOnError(ort_api.CreateCUDAProviderOptions(&raw_cuda_options));
   std::unique_ptr<OrtCUDAProviderOptionsV2, decltype(ort_api.ReleaseCUDAProviderOptions)>
      cuda_options(raw_cuda_options, ort_api.ReleaseCUDAProviderOptions);
   std::vector<const char*> cuda_keys, cuda_values;
   for(const auto& option : options) {
      cuda_keys.push_back(option.first.c_str());
      cuda_values.push_back(option.second.c_str());
   }
   Ort::ThrowOnError(ort_api.UpdateCUDAProviderOptions(cuda_options.get(), cuda_keys.data(), cuda_values.data(), cuda_keys.size()));
   session_options.AppendExecutionProvider_CUDA_V2(*cuda_options);
}

// A per-user directory for TensorRT engines, created on demand; empty when none can be made.
static std::string tensorrt_cache_dir() {
   std::string base;
#ifdef _WIN32
   char local[1024] = {0};
   size_t local_len = 0;
   if(getenv_s(&local_len, local, sizeof(local), "LOCALAPPDATA") == 0 && local_len > 1) {
      base = std::string(local) + "/objeck-onnx/tensorrt_cache";
   }
#elif defined(__APPLE__)
   const char* home = getenv("HOME");
   if(home && *home) {
      base = std::string(home) + "/Library/Caches/objeck-onnx/tensorrt_cache";
   }
#else
   const char* xdg = getenv("XDG_CACHE_HOME");
   const char* home = getenv("HOME");
   if(xdg && *xdg) {
      base = std::string(xdg) + "/objeck-onnx/tensorrt_cache";
   }
   else if(home && *home) {
      base = std::string(home) + "/.cache/objeck-onnx/tensorrt_cache";
   }
#endif
   if(!base.empty()) {
      std::error_code ec;
      std::filesystem::create_directories(base, ec);
      if(!ec) {
         return base;
      }
   }
   return std::string();
}

//
// ep=tensorrt.
//
// TensorRT compiles the model, or the parts of it it supports, into an engine for this GPU,
// which takes from seconds to minutes the first time and is then reused: so the engine
// cache is ON by default, in a per-user directory, and the timing cache with it. A program
// that does not want it passes engine_cache=0.
//
// Short names for the options a program reaches for, then anything beginning trt_ goes to
// ONNX Runtime unchanged (the full list is in the ONNX Runtime TensorRT provider documentation):
//
//   fp16=1               trt_fp16_enable            half precision kernels where TensorRT can
//   int8=1               trt_int8_enable            8-bit kernels; the model must be QDQ-quantized
//                                                   (or trt_int8_calibration_table_name given)
//   engine_cache=0|1     trt_engine_cache_enable    default 1
//   engine_cache_path=   trt_engine_cache_path      default: a per-user cache directory
//   timing_cache=0|1     trt_timing_cache_enable    default 1 when the engine cache is on
//   workspace_mb=n       trt_max_workspace_size     in megabytes
//   opt_level=0..5       trt_builder_optimization_level
//   cuda_graph=1         trt_cuda_graph_enable      replay the captured kernels; bind tensors with
//                                                   BoundSession and keep their addresses
//   device_id=n          device_id
//
// TensorRT takes the parts of the model it supports; the rest would fall to the CPU. So the
// CUDA provider is appended after it (cuda_fallback=0 to leave it out) and runs what
// TensorRT cannot, on the same GPU; keys beginning cuda. are that provider's options
// (cuda.gpu_mem_limit=...). Only a node neither provider has runs on the CPU.
//
static void append_tensorrt(Ort::SessionOptions& session_options, const std::unordered_map<std::string, std::string>& given,
                            bool cuda_available, bool& used_cuda_fallback, std::string& cache_note) {
   static const struct { const char* alias; const char* name; } ALIASES[] = {
      { "fp16", "trt_fp16_enable" },
      { "int8", "trt_int8_enable" },
      { "engine_cache", "trt_engine_cache_enable" },
      { "engine_cache_path", "trt_engine_cache_path" },
      { "timing_cache", "trt_timing_cache_enable" },
      { "workspace_mb", "trt_max_workspace_size" },
      { "opt_level", "trt_builder_optimization_level" },
      { "cuda_graph", "trt_cuda_graph_enable" }
   };

   std::unordered_map<std::string, std::string> trt;
   std::unordered_map<std::string, std::string> cuda;
   bool want_fallback = true;

   for(const auto& option : given) {
      const std::string key = fold_key(option.first);
      const std::string& value = option.second;

      if(key == "cuda_fallback") {
         int flag = 1;
         if(!parse_flag(value, flag)) {
            throw std::runtime_error("cuda_fallback must be 0 or 1");
         }
         want_fallback = flag != 0;
         continue;
      }
      if(key.compare(0, 5, "cuda.") == 0) {
         cuda[option.first.substr(5)] = value;
         continue;
      }

      std::string name = option.first;
      for(size_t i = 0; i < sizeof(ALIASES) / sizeof(ALIASES[0]); ++i) {
         if(key == ALIASES[i].alias) {
            name = ALIASES[i].name;
            break;
         }
      }
      if(name == "trt_max_workspace_size" && key == "workspace_mb") {
         int megabytes = 0;
         if(!parse_count(value, megabytes)) {
            throw std::runtime_error("workspace_mb must be a whole number of megabytes");
         }
         trt[name] = std::to_string((unsigned long long)megabytes * 1024ULL * 1024ULL);
      }
      else {
         trt[name] = value;
      }
   }

   if(trt.find("device_id") == trt.end()) {
      trt["device_id"] = "0";
   }
   if(cuda.find("device_id") == cuda.end()) {
      cuda["device_id"] = trt["device_id"];
   }

   // the engine cache: on, in a per-user directory, unless the program said otherwise
   int cache_on = 1;
   const auto cache_flag = trt.find("trt_engine_cache_enable");
   if(cache_flag != trt.end() && !parse_flag(cache_flag->second, cache_on)) {
      throw std::runtime_error("engine_cache must be 0 or 1");
   }
   if(cache_flag == trt.end()) {
      trt["trt_engine_cache_enable"] = "1";
   }
   if(cache_on) {
      if(trt.find("trt_engine_cache_path") == trt.end()) {
         // One subdirectory per precision setting: an engine built for FP32 must never be
         // found and reused for fp16=1 or int8=1 (ONNX Runtime keys its files on the model
         // and the GPU, not on those flags).
         std::string dir = tensorrt_cache_dir();
         if(!dir.empty()) {
            std::string precision = "fp16-";
            precision += (trt.find("trt_fp16_enable") != trt.end() && trt["trt_fp16_enable"] == "1") ? "1" : "0";
            precision += "_int8-";
            precision += (trt.find("trt_int8_enable") != trt.end() && trt["trt_int8_enable"] == "1") ? "1" : "0";
            if(trt.find("trt_builder_optimization_level") != trt.end()) {
               precision += "_opt-" + trt["trt_builder_optimization_level"];
            }
            std::error_code ec;
            std::filesystem::create_directories(dir + "/" + precision, ec);
            dir = ec ? std::string() : dir + "/" + precision;
         }
         if(dir.empty()) {
            trt["trt_engine_cache_enable"] = "0";
            cache_note = "no per-user cache directory could be created, so the TensorRT engine cache is off (pass engine_cache_path)";
         }
         else {
            trt["trt_engine_cache_path"] = std::move(dir);
         }
      }
      if(trt["trt_engine_cache_enable"] == "1") {
         if(trt.find("trt_timing_cache_enable") == trt.end()) {
            trt["trt_timing_cache_enable"] = "1";
         }
         if(trt.find("trt_timing_cache_path") == trt.end() && trt.find("trt_engine_cache_path") != trt.end()) {
            trt["trt_timing_cache_path"] = trt["trt_engine_cache_path"];
         }
      }
   }

   const OrtApi& ort_api = Ort::GetApi();
   OrtTensorRTProviderOptionsV2* raw_options = nullptr;
   Ort::ThrowOnError(ort_api.CreateTensorRTProviderOptions(&raw_options));
   std::unique_ptr<OrtTensorRTProviderOptionsV2, decltype(ort_api.ReleaseTensorRTProviderOptions)>
      options(raw_options, ort_api.ReleaseTensorRTProviderOptions);
   std::vector<const char*> keys, values;
   for(const auto& option : trt) {
      keys.push_back(option.first.c_str());
      values.push_back(option.second.c_str());
   }
   Ort::ThrowOnError(ort_api.UpdateTensorRTProviderOptions(options.get(), keys.data(), values.data(), keys.size()));
   session_options.AppendExecutionProvider_TensorRT_V2(*options);

   used_cuda_fallback = false;
   if(want_fallback && cuda_available) {
      append_cuda(session_options, std::move(cuda));
      used_cuda_fallback = true;
   }
}
