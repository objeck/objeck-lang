#pragma once

//
// The generic generator: a text decoder run one token at a time (API.Onnx.TokenGenerator).
//
// Four entry points: create (a session, the KV cache's dimensions where the graph does
// not say them, the sampling settings), start (the prompt's ids), next (one token id)
// and close. The KV cache stays here: Session->Run carries every tensor as Float[], and
// a cache is far too large for that.
//
// Nothing is compiled in for one model. What is fed is what the graph declares:
//
//   input_ids                          INT64 [1, n], required
//   attention_mask                     INT64 [1, total], when declared
//   position_ids                       INT64 [1, n], when declared
//   use_cache_branch                   BOOL  [1], when declared: true once there is a cache
//   past_key_values.<name>             FP32 or FP16 [1, heads, past, size], with a
//                                      present.<name> output for each, or for none
//   encoder_hidden_states              FP32 or FP16 [1, rows, width]: a decoder with
//                                      cross attention, such as Whisper's (below)
//   logits                             FP32 or FP16 [1, n, vocabulary] or, for a graph that
//                                      gives the last position only, [1, 1, vocabulary]; required
//
// Any other input is refused by name. A graph with no past_key_values inputs has the
// whole sequence run again for each token, and so has one that gives no present output
// at all, its past fed empty each time.
// So does a session whose attention gives wrong results with a growing cache (DirectML's
// GroupQueryAttention, graph_scan.h).
//
// A prompt longer than the session's prompt_chunk setting (session_options.h) is fed in
// runs of that many tokens, each writing its part of the KV cache, and the next token is
// chosen from the last run's logits, as one run of the whole prompt gives them. A run's
// working memory grows with the tokens fed times the tokens held, so one run of a long
// prompt takes far more than the cache does. A sequence with no KV cache is run whole,
// and so is a decoder with cross attention, whose prompts are short. A model whose rotary
// embeddings depend on the length (LongRoPE, prompt_runs.h) is fed a first run longer than
// the length they switch at, so that a long prompt reads as it does in one run.
//
// A decoder with cross attention reads an encoder's output, the rows of a FeatureRows
// that the sequence is started with. Only the merged decoder of Optimum's layout is run:
// use_cache_branch, a cache for the decoder's own tokens and one for the encoder's values
// (the past_key_values names with ".encoder." in them). The encoder's cache is taken from
// the first pass and after that only fed: what a cached pass gives for it, an empty tensor
// or the same values again, is not asked for. The probabilities the first pass gave at the
// sequence's first position can be read (Whisper's language and no-speech tokens).
//
// With an embedding graph (a vision-language model) the decoder takes, in place of
// input_ids,
//
//   inputs_embeds                      FP32 or FP16 [1, n, width]
//
// which the embedding graph makes from the ids, with a picture's features in place
// (embedding_input.h). The rows are kept here, so a token is embedded once. A KV cache
// can be turned off, and then every row is run again for each token.
//
// The KV cache is kept in one of two ways. As a rule it grows: each run's present tensors
// are the next run's past. For a session opened with kv_share_buffer (session_options.h),
// on the CPU or DirectML, it is written in place instead: each past input and its present
// output are bound to ONE buffer of [1, heads, rows, size], which the graph (com.microsoft
// GroupQueryAttention) reads up to the tokens the attention mask counts and writes after
// them. That is what onnxruntime-genai calls past_present_share_buffer, and what
// Microsoft's Phi-3 DirectML graphs need: run with a cache that grows they write wrong
// text and report nothing. The rules of the buffer written in place:
//
//   - A run is made only when the tokens the cache will hold after it fit the buffer's
//     rows; nothing is left to the graph or to ONNX Runtime to catch.
//   - A graph whose KV length is fixed (free dimension overrides, as a DirectML session
//     is given) has a buffer of exactly that length, in the provider's memory, and a
//     sequence that would pass it fails. Where the graph also fixes input_ids at [1, 1]
//     the prompt is run a token at a time, and where it fixes attention_mask at the
//     buffer's length the mask is ones for the tokens held and zeros after them.
//   - On DirectML every length has to be fixed, the mask's at the buffer's: a graph with
//     one still open is refused when the generator is made, with the free_dimension.<name>
//     setting that fixes it (kv_buffer.h).
//   - A decoder that an embedding graph feeds is not run this way, and is refused.
//   - A graph whose KV length is open, on the CPU, has a buffer that starts a little
//     longer than the prompt and doubles, the rows held being copied over. Each buffer
//     has guard bytes at both ends that are checked after every run, one that failed
//     too; buffers written past are given up, and the next sequence gets new ones.
//   - On DirectML the KV length has to be fixed: the provider's memory cannot be copied
//     from here, so that buffer cannot grow.
//
// The model comes from a download, so what it declares and what it returns are checked
// before they are used.
//
// Included by onnx.cpp after common.h.
//

#include "kv_buffer.h"
#include "phi3_sampling.h"
#include "prompt_runs.h"
#include "embedding_input.h"
#include "whisper_rules.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

// One tensor of a KV cache written in place: the past input and the present output of a
// run are both bound to it. On the CPU the memory is ours, zeroed, with guard bytes before
// and after it (kv_buffer.h); on a device it is the provider's.
struct SharedKvTensor {
   GuardedBytes guarded;        // no memory on a device
   Ort::Value value{ nullptr };   // declared after the memory it points into: it goes first
   size_t bytes = 0;            // the tensor's

   SharedKvTensor() = default;
   SharedKvTensor(const SharedKvTensor&) = delete;
   SharedKvTensor& operator=(const SharedKvTensor&) = delete;
   SharedKvTensor(SharedKvTensor&& other) noexcept
      : guarded(std::move(other.guarded)), value(std::move(other.value)), bytes(other.bytes) {
      other.bytes = 0;
   }
   SharedKvTensor& operator=(SharedKvTensor&& other) noexcept {
      if(this != &other) {
         value = std::move(other.value);   // the tensor that pointed into the memory goes first
         guarded = std::move(other.guarded);
         bytes = other.bytes;
         other.bytes = 0;
      }
      return *this;
   }

   unsigned char* data() const {
      return guarded.data();
   }

   bool guards_whole() const {
      return guarded.whole();
   }
};

struct TokenGeneratorState {
   Ort::Session* session = nullptr;   // retained in the session registry until release
   std::mutex lock;

   // the graph
   bool has_mask = false;
   bool has_positions = false;
   bool has_branch = false;
   std::vector<std::string> past_names;
   std::vector<std::string> present_names;
   std::vector<ONNXTensorElementDataType> past_types;
   std::vector<int64_t> past_heads;
   std::vector<int64_t> past_sizes;
   int64_t vocabulary = 0;            // 0: the graph does not say

   // the settings
   SamplingSettings sampling;
   uint64_t seed = 0;
   std::mt19937_64 random;

   // the sequence
   std::vector<int64_t> tokens;       // the prompt and what was generated
   int64_t cached = 0;                // how many of them the KV cache holds
   std::vector<Ort::Value> cache;     // the present tensors, in the order of past_names
   bool started = false;
   size_t prompt_length = 0;          // of 'tokens': what Start was given

   // a Whisper decoder's rules, applied to the scores before a token is chosen; Nil: none
   std::unique_ptr<whisper_rules::Rules> whisper;

   // the KV cache written in place (see the top of the file); `cache` is then not used
   bool shared = false;
   bool on_device = false;            // DirectML: the buffers are the provider's memory
   int device_id = 0;
   int64_t fixed_length = 0;          // the graph's own KV length; 0 when it leaves it open
   bool fixed_mask = false;           // attention_mask is declared with that length
   bool one_token = false;            // input_ids is declared [1, 1]: one token a run
   int64_t rows = 0;                  // the tokens the buffers hold room for
   // the allocator is declared before the buffers, so that they are freed into it
   std::unique_ptr<Ort::Allocator> device_allocator;
   std::vector<SharedKvTensor> buffers;   // in the order of past_names; empty until a start
   // for tests, from the environment when the generator was made (see run_shared)
   bool damage_guard = false;         // OBJECK_ONNX_DAMAGE_KV_GUARD
   bool trace_runs = false;           // OBJECK_ONNX_TRACE_KV

   bool keep_cache = true;            // false: run the whole sequence for every token
   int64_t prompt_chunk = DEFAULT_PROMPT_CHUNK;   // the most tokens a run feeds; 0: all that wait
   PromptRule prompt_rule;            // what the model says of feeding a long prompt in pieces
   bool shrink_arena = true;          // ask for the CPU arena back after a run of many tokens

   // a decoder with cross attention (see the top of the file)
   bool reads_encoder = false;
   ONNXTensorElementDataType encoder_type = ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT;
   int64_t encoder_width = 0;         // of encoder_hidden_states; 0 when the graph does not say
   std::vector<char> past_cross;      // in the order of past_names: 1 for a tensor of the encoder's cache
   std::vector<uint8_t> encoded;      // the encoder's rows of this sequence, in encoder_type
   int64_t encoded_rows = 0;
   int64_t encoded_width = 0;
   std::vector<float> opening;        // the first pass's logits at the sequence's first position

   // what the last token was chosen from, after the penalty and the rules
   std::vector<float> chosen_from;
   int64_t chosen = -1;

   // with an embedding graph: the decoder's inputs_embeds, and the rows made so far
   EmbedderGraph embedder;
   ONNXTensorElementDataType embeds_type = ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT;
   int64_t embeds_width = 0;          // 0: the graph does not say
   int64_t feature_width = 0;         // of the features the sequence started with, 0: none
   int64_t width = 0;                 // of the rows kept
   std::vector<uint8_t> embeds;       // in the decoder's type, a row for each of 'embedded' tokens
   int64_t embedded = 0;
};

// the most tokens a KV buffer written in place is ever made for
static constexpr int64_t MOST_SHARED_ROWS = 1 << 22;

static constexpr HandleTable::Kind GENERATOR_KIND = HandleKind("onnx.generator");

static void release_token_generator(size_t native) {
   TokenGeneratorState* generator = (TokenGeneratorState*)native;
   Ort::Session* session = generator->session;
   Ort::Session* embedder = generator->embedder.session;
   delete generator;   // the cache goes first: its memory is the session's
   registry_release(session);
   if(embedder) {
      registry_release(embedder);
   }
}

// a tensor's type and shape; false when the value is not a tensor
static bool tensor_signature(Ort::TypeInfo& info, ONNXTensorElementDataType& type, std::vector<int64_t>& shape) {
   if(info.GetONNXType() != ONNX_TYPE_TENSOR) {
      return false;
   }
   auto tensor = info.GetTensorTypeAndShapeInfo();
   type = tensor.GetElementType();
   shape = tensor.GetShape();
   return true;
}

// the graph's name for a dimension it leaves open; empty for a fixed one or one with no name
static std::string dimension_name(Ort::TypeInfo& info, size_t index) {
   auto tensor = info.GetTensorTypeAndShapeInfo();
   const size_t count = tensor.GetDimensionsCount();
   if(index >= count) {
      return std::string();
   }
   std::vector<const char*> names(count, nullptr);
   tensor.GetSymbolicDimensions(names.data(), count);
   return names[index] ? std::string(names[index]) : std::string();
}

static bool is_cache_type(ONNXTensorElementDataType type) {
   return type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT || type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16;
}

// Reads what the graph wants and gives. An empty result, or why it cannot be run.
// kv_heads and head_size fill dimensions the graph leaves open; 0 is "not known".
static std::string read_generator_graph(TokenGeneratorState& generator, int64_t kv_heads, int64_t head_size) {
   static const std::string PAST = "past_key_values.";
   static const std::string PRESENT = "present.";
   static const size_t MOST_CACHE_TENSORS = 4096;

   Ort::Session* session = generator.session;
   Ort::AllocatorWithDefaultOptions allocator;
   bool has_ids = false;
   // with a KV buffer written in place, the lengths the graph fixes; 0 for one left open
   SharedKvShape lengths;
   lengths.on_device = generator.on_device;
   bool open_past = false;
   const bool embedded = generator.embedder.session != nullptr;

   const size_t input_count = session->GetInputCount();
   for(size_t i = 0; i < input_count; ++i) {
      const std::string name = session->GetInputNameAllocated(i, allocator).get();
      Ort::TypeInfo info = session->GetInputTypeInfo(i);
      ONNXTensorElementDataType type;
      std::vector<int64_t> shape;
      if(!tensor_signature(info, type, shape)) {
         return "the graph's input '" + name + "' is not a tensor";
      }

      if(name == "encoder_hidden_states") {
         if(!is_cache_type(type) || shape.size() != 3) {
            return "the graph's 'encoder_hidden_states' is not FP32 or FP16 [batch, sequence, width]";
         }
         if(shape[0] > 0 && shape[0] != 1) {
            return "the graph's 'encoder_hidden_states' has a fixed batch of " + std::to_string(shape[0]) +
               "; one sequence is run at a time";
         }
         generator.reads_encoder = true;
         generator.encoder_type = type;
         generator.encoder_width = shape[2] > 0 ? shape[2] : 0;
      }
      else if(embedded && name == "inputs_embeds") {
         if(!is_cache_type(type) || shape.size() != 3) {
            return "the graph's 'inputs_embeds' is not FP32 or FP16 [batch, sequence, width]";
         }
         if(shape[0] > 0 && shape[0] != 1) {
            return "the graph's 'inputs_embeds' has a fixed batch of " + std::to_string(shape[0]) + "; one sequence is run at a time";
         }
         generator.embeds_type = type;
         generator.embeds_width = shape[2] > 0 ? shape[2] : 0;
         has_ids = true;
      }
      else if((name == "input_ids" && !embedded) || name == "attention_mask" || name == "position_ids") {
         if(type != ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64) {
            return "the graph's input '" + name + "' is not INT64";
         }
         if(name == "position_ids" && shape.size() == 3) {
            return "the graph wants three-dimensional position_ids, which are not supported";
         }
         if(shape.size() != 2) {
            return "the graph's input '" + name + "' does not have the shape [batch, sequence]";
         }
         if(shape[0] > 0 && shape[0] != 1) {
            return "the graph's input '" + name + "' has a fixed batch of " + std::to_string(shape[0]) +
               "; one sequence is run at a time";
         }
         const int64_t length = generator.shared && shape[1] > 0 ? shape[1] : 0;
         if(name == "input_ids") {
            has_ids = true;
            lengths.ids_length = length;
            lengths.ids_dimension = dimension_name(info, 1);
         }
         else if(name == "attention_mask") {
            generator.has_mask = true;
            lengths.has_mask = true;
            lengths.mask_length = length;
            lengths.mask_dimension = dimension_name(info, 1);
         }
         else {
            generator.has_positions = true;
            lengths.has_positions = true;
            lengths.positions_length = length;
         }
      }
      else if(name == "use_cache_branch") {
         if(type != ONNX_TENSOR_ELEMENT_DATA_TYPE_BOOL || shape.size() != 1) {
            return "the graph's input 'use_cache_branch' is not a BOOL of one dimension";
         }
         generator.has_branch = true;
      }
      else if(name.compare(0, PAST.size(), PAST) == 0 && name.size() > PAST.size()) {
         if(!is_cache_type(type)) {
            return "the graph's KV cache '" + name + "' is neither FP32 nor FP16";
         }
         if(shape.size() != 4) {
            return "the graph's KV cache '" + name + "' does not have the shape [batch, heads, past, size]";
         }
         if(shape[0] > 1) {
            return "the graph's KV cache '" + name + "' has a fixed batch size above 1";
         }
         if(shape[2] > 0) {
            if(!generator.shared) {
               return "the graph's KV cache '" + name + "' has a fixed length, which is not supported";
            }
            if(shape[2] > MOST_SHARED_ROWS) {
               return "the graph's KV cache '" + name + "' has a fixed length of " + std::to_string(shape[2]) +
                  " tokens, which is more than is run";
            }
            if(open_past || (generator.fixed_length > 0 && generator.fixed_length != shape[2])) {
               return "the graph's KV cache '" + name + "' does not have the length of the ones before it";
            }
            generator.fixed_length = shape[2];
         }
         else if(generator.fixed_length > 0) {
            return "the graph's KV cache '" + name + "' does not have the length of the ones before it";
         }
         else {
            open_past = true;
            if(lengths.kv_dimension.empty()) {
               lengths.kv_dimension = dimension_name(info, 2);
            }
         }
         const int64_t heads = shape[1] > 0 ? shape[1] : kv_heads;
         const int64_t size = shape[3] > 0 ? shape[3] : head_size;
         if(heads <= 0 || heads > 1024) {
            return "the KV cache's head count is in neither the graph ('" + name + "') nor the model folder";
         }
         if(size <= 0 || size > 65536) {
            return "the KV cache's head size is in neither the graph ('" + name + "') nor the model folder";
         }
         if(generator.past_names.size() >= MOST_CACHE_TENSORS) {
            return "the graph has too many KV cache inputs";
         }
         generator.past_names.push_back(name);
         generator.present_names.push_back(PRESENT + name.substr(PAST.size()));
         generator.past_types.push_back(type);
         generator.past_heads.push_back(heads);
         generator.past_sizes.push_back(size);
      }
      else if(embedded && name == "input_ids") {
         return "the graph takes 'input_ids'; a decoder that an embedding graph feeds takes 'inputs_embeds'";
      }
      else {
         return "the graph wants the input '" + name + "', which the generator does not supply";
      }
   }
   if(!has_ids) {
      return embedded ? "the graph has no 'inputs_embeds' input, so it is not a decoder an embedding graph feeds" :
         "the graph has no 'input_ids' input, so it is not a text decoder this generator runs";
   }
   if(generator.past_names.empty()) {
      generator.shared = false;   // there is no cache to write in place
   }

   // cross attention: only Optimum's merged decoder
   size_t cross = 0;
   for(const std::string& name : generator.past_names) {
      const bool from_encoder = name.find(".encoder.") != std::string::npos;
      generator.past_cross.push_back(from_encoder ? 1 : 0);
      cross += from_encoder ? 1 : 0;
   }
   if(!generator.reads_encoder) {
      // a decoder that has no encoder's output cannot fill a cache of it (decoder_with_past)
      if(cross) {
         return "the graph has a cache of an encoder's values and no 'encoder_hidden_states' to make it from: "
            "a merged decoder is run, not a decoder_with_past";
      }
   }
   else {
      if(embedded) {
         return "a decoder with cross attention is not fed by an embedding graph";
      }
      if(generator.shared) {
         return "a decoder with cross attention is not run with a KV buffer written in place: open its session "
            "without kv_share_buffer";
      }
      if(!generator.has_branch || !cross || cross == generator.past_names.size()) {
         return "the graph reads 'encoder_hidden_states' and is not the merged decoder of Optimum's layout: it needs "
            "use_cache_branch and past_key_values for the decoder and for the encoder";
      }
   }

   if(generator.shared) {
      // what may be fixed and, on DirectML, what has to be: kv_buffer.h
      lengths.kv_length = generator.fixed_length;
      const std::string refused = check_shared_kv_shape(lengths, generator.one_token, generator.fixed_mask);
      if(!refused.empty()) {
         return refused;
      }
   }

   bool has_logits = false;
   std::vector<char> present(generator.present_names.size(), 0);
   const size_t output_count = session->GetOutputCount();
   for(size_t i = 0; i < output_count; ++i) {
      const std::string name = session->GetOutputNameAllocated(i, allocator).get();
      Ort::TypeInfo info = session->GetOutputTypeInfo(i);
      ONNXTensorElementDataType type;
      std::vector<int64_t> shape;

      if(name == "logits") {
         if(!tensor_signature(info, type, shape) || !is_cache_type(type)) {
            return "the graph's 'logits' output is neither FP32 nor FP16";
         }
         if(shape.size() != 3) {
            return "the graph's 'logits' output does not have the shape [batch, sequence, vocabulary]";
         }
         generator.vocabulary = shape[2] > 0 ? shape[2] : 0;
         has_logits = true;
         continue;
      }
      for(size_t k = 0; k < generator.present_names.size(); ++k) {
         if(name == generator.present_names[k]) {
            if(!tensor_signature(info, type, shape) || type != generator.past_types[k]) {
               return "the graph's output '" + name + "' does not have the type of its past input";
            }
            // an empty shape is a rank the graph does not say; what comes out is checked
            if(!shape.empty() && shape.size() != 4) {
               return "the graph's output '" + name + "' does not have the shape [batch, heads, past, size]";
            }
            present[k] = 1;
            break;
         }
      }
   }
   if(!has_logits) {
      return "the graph has no 'logits' output";
   }
   // A graph that gives no present output at all has no cache to hand on: it is run as with
   // the cache turned off, the whole sequence for every token and its past inputs empty
   bool any_present = false;
   for(const char given : present) {
      any_present = any_present || given;
   }
   if(!any_present && !present.empty() && !generator.shared && !generator.reads_encoder) {
      generator.keep_cache = false;
      return std::string();
   }
   for(size_t k = 0; k < present.size(); ++k) {
      if(!present[k]) {
         return "the graph has the input '" + generator.past_names[k] + "' and no output '" +
            generator.present_names[k] + "'";
      }
   }
   return std::string();
}

// The bytes of one tensor of a KV buffer of so many rows; 0 when that is not a size
static size_t shared_tensor_bytes(const TokenGeneratorState& generator, size_t k, int64_t rows) {
   if(rows < 1 || rows > MOST_SHARED_ROWS) {
      return 0;
   }
   // heads <= 1024, size <= 65536 and rows <= 2^22: no more than 2^50
   const uint64_t element = generator.past_types[k] == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16 ? 2 : 4;
   const uint64_t bytes = (uint64_t)generator.past_heads[k] * (uint64_t)rows * (uint64_t)generator.past_sizes[k] * element;
   if(bytes > (uint64_t)(SIZE_MAX - 2 * GuardedBytes::GUARD)) {
      return 0;
   }
   return (size_t)bytes;
}

// whether the environment has the setting, whatever it says
static bool environment_has(const char* name) {
#ifdef _WIN32
   size_t set = 0;
   return getenv_s(&set, nullptr, 0, name) == 0 && set > 0;
#else
   return std::getenv(name) != nullptr;
#endif
}

// Makes the buffers of a KV cache written in place, each of [1, heads, rows, size]. An empty
// result, or why not. Nothing of the generator is changed.
static std::string make_shared_buffers(TokenGeneratorState& generator, int64_t rows, std::vector<SharedKvTensor>& made) {
   const size_t count = generator.past_names.size();
   // on DirectML a cache that grows is no way out: without the buffer a graph made for one is
   // run with no cache at all
   const std::string no_memory = "there is no memory for a KV buffer of " + std::to_string(rows) + " tokens; " +
      (generator.on_device ? "each open generator has its own: close one, or ask for fewer with the session's "
                             "kv_share_buffer setting, or 0 to run without the buffer"
                           : "set the session's kv_share_buffer to 0 for a cache that grows");
   std::vector<SharedKvTensor> buffers(count);
   // for tests (kv_buffer_directml.obs): as though there were no memory
   if(environment_has("OBJECK_ONNX_NO_KV_MEMORY")) {
      return no_memory;
   }
   try {
      Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);
      for(size_t k = 0; k < count; ++k) {
         const size_t bytes = shared_tensor_bytes(generator, k, rows);
         if(!bytes) {
            return no_memory;
         }
         const int64_t shape[] = { 1, generator.past_heads[k], rows, generator.past_sizes[k] };
         SharedKvTensor& buffer = buffers[k];
         buffer.bytes = bytes;
         if(generator.on_device) {
            buffer.value = Ort::Value::CreateTensor(*generator.device_allocator, shape, 4, generator.past_types[k]);
         }
         else {
            if(!buffer.guarded.make(bytes)) {
               return no_memory;
            }
            buffer.value = Ort::Value::CreateTensor(memory, buffer.data(), bytes, shape, 4, generator.past_types[k]);
         }
      }
   }
   catch(const std::exception& e) {
      return no_memory + " (" + e.what() + ")";
   }
   made = std::move(buffers);
   return std::string();
}

// Room for a sequence about to start: the graph's own length where it fixes one, else a
// little more than the prompt. Buffers already long enough are kept: what they hold past
// the tokens cached is never read.
static std::string start_shared_buffers(TokenGeneratorState& generator, int64_t prompt) {
   if(generator.fixed_length > 0 && prompt > generator.fixed_length) {
      return "the prompt has " + std::to_string(prompt) + " tokens and the KV buffer holds " +
         std::to_string(generator.fixed_length);
   }
   if(prompt > MOST_SHARED_ROWS - 16) {
      return "the prompt has " + std::to_string(prompt) + " tokens, which is more than is run";
   }
   const int64_t wanted = generator.fixed_length > 0 ? generator.fixed_length : prompt + 16;
   if(keeps_shared_buffers(generator.buffers.empty(), generator.fixed_length > 0, generator.rows, wanted)) {
      return std::string();
   }
   if(generator.on_device && !generator.device_allocator) {
      Ort::MemoryInfo device("DML", OrtDeviceAllocator, generator.device_id, OrtMemTypeDefault);
      generator.device_allocator.reset(new Ort::Allocator(*generator.session, device));
   }
   std::vector<SharedKvTensor> made;
   const std::string error = make_shared_buffers(generator, wanted, made);
   if(!error.empty()) {
      return error;
   }
   generator.buffers = std::move(made);
   generator.rows = wanted;
   return std::string();
}

// Longer buffers for a KV length the graph leaves open, on the CPU: the rows held are
// copied, head by head. An empty result, or why not; the buffers are then as they were.
static std::string grow_shared_buffers(TokenGeneratorState& generator, int64_t needed) {
   if(generator.fixed_length > 0 || generator.on_device || needed > MOST_SHARED_ROWS || generator.rows < 1 ||
      generator.cached > generator.rows || generator.buffers.size() != generator.past_names.size()) {
      return "the KV buffer holds " + std::to_string(generator.rows) + " tokens and the sequence has reached " +
         std::to_string(needed);
   }
   const int64_t rows = std::min<int64_t>(MOST_SHARED_ROWS, std::max<int64_t>(needed, generator.rows * 2));
   std::vector<SharedKvTensor> made;
   const std::string error = make_shared_buffers(generator, rows, made);
   if(!error.empty()) {
      return error;
   }
   for(size_t k = 0; k < made.size(); ++k) {
      const size_t heads = (size_t)generator.past_heads[k];
      const size_t old_head = generator.buffers[k].bytes / heads;   // the bytes of one head's rows
      const size_t new_head = made[k].bytes / heads;
      const size_t held = old_head / (size_t)generator.rows * (size_t)generator.cached;
      for(size_t head = 0; head < heads; ++head) {
         std::memcpy(made[k].data() + head * new_head, generator.buffers[k].data() + head * old_head, held);
      }
   }
   generator.buffers = std::move(made);
   generator.rows = rows;
   return std::string();
}

// The logits of one position of a run that was fed so many tokens: the last one, or with
// 'first' the first, which a graph that gives the last position only does not give. An empty
// result, or why they are not what a decoder gives.
static std::string read_position_logits(Ort::Value& value, int64_t fed, bool first, std::vector<float>& logits) {
   if(!value.IsTensor()) {
      return "the graph did not give its outputs";
   }
   auto info = value.GetTensorTypeAndShapeInfo();
   const std::vector<int64_t> shape = info.GetShape();
   const ONNXTensorElementDataType type = info.GetElementType();
   if(shape.size() != 3 || shape[0] != 1 || (shape[1] != fed && shape[1] != 1) || shape[2] < 1 ||
      shape[2] > (int64_t)INT32_MAX) {
      return "the graph's 'logits' came back with a shape that is not [1, sequence, vocabulary] or [1, 1, vocabulary]";
   }
   const size_t vocabulary = (size_t)shape[2];
   if(first && shape[1] != fed) {
      logits.clear();
      return std::string();
   }
   const size_t offset = first ? 0 : (size_t)(shape[1] - 1) * vocabulary;
   logits.resize(vocabulary);
   if(type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
      const float* data = value.GetTensorData<float>() + offset;
      std::copy(data, data + vocabulary, logits.begin());
   }
   else if(type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
      const uint16_t* data = reinterpret_cast<const uint16_t*>(value.GetTensorRawData()) + offset;
      for(size_t i = 0; i < vocabulary; ++i) {
         logits[i] = half_to_float_u16(data[i]);
      }
   }
   else {
      return "the graph's 'logits' came back as neither FP32 nor FP16";
   }
   return std::string();
}

static std::string read_last_logits(Ort::Value& value, int64_t fed, std::vector<float>& logits) {
   return read_position_logits(value, fed, false, logits);
}

// Whether a run wrote outside a buffer: empty, or which. The buffers are then given up, so
// that the next sequence starts on new ones instead of failing on this damage again.
static std::string shared_overrun(TokenGeneratorState& generator) {
   const int64_t damaged = give_up_damaged(generator.buffers, generator.rows, generator.cached);
   if(damaged < 0) {
      return std::string();
   }
   return "the graph wrote outside the KV buffer of '" + generator.past_names[(size_t)damaged] + "'";
}

// One run of a graph whose KV cache is written in place: the tokens [first, first + count)
// of the sequence, after which the buffers hold first + count tokens. The caller has made
// sure that many fit. An empty result and the last position's logits, or why it failed.
// Runs the decoder for a run that feeds 'fed' tokens. A run of many, a prompt's, leaves its
// working memory in ONNX Runtime's CPU arena, where a following run of another size does not
// always fit: with the prompt fed in pieces the arena would keep several of them. It is asked
// to hand that back after such a run. A session with no CPU arena refuses to be asked, before
// it runs anything, and is not asked again.
template<typename Run>
static auto run_decoder(TokenGeneratorState& generator, int64_t fed, Run run) -> decltype(run(Ort::RunOptions{ nullptr })) {
   if(fed > 1 && generator.shrink_arena) {
      try {
         Ort::RunOptions options;
         options.AddConfigEntry("memory.enable_memory_arena_shrinkage", "cpu:0");
         return run(options);
      }
      catch(const Ort::Exception& e) {
         if(std::string(e.what()).find("arena based allocator") == std::string::npos) {
            throw;
         }
         generator.shrink_arena = false;
      }
   }
   return run(Ort::RunOptions{ nullptr });
}

static std::string run_shared(TokenGeneratorState& generator, int64_t first, int64_t count, std::vector<float>& logits) {
   const int64_t held = first + count;
   if(first < 0 || count < 1 || held > generator.rows || held > (int64_t)generator.tokens.size() ||
      generator.buffers.size() != generator.past_names.size()) {
      return "the KV buffer holds " + std::to_string(generator.rows) + " tokens and the sequence has reached " +
         std::to_string(held);
   }

   Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);
   std::vector<int64_t> ids(generator.tokens.begin() + (size_t)first, generator.tokens.begin() + (size_t)held);
   std::vector<int64_t> mask;
   std::vector<int64_t> positions;
   bool branch = first > 0;
   const int64_t ids_shape[] = { 1, count };
   const int64_t branch_shape[] = { 1 };
   // a mask of the buffer's length where the graph fixes it: ones for the tokens held
   if(generator.has_mask && !fill_shared_mask(mask, generator.fixed_mask, generator.rows, held)) {
      return "the KV buffer holds " + std::to_string(generator.rows) + " tokens and the sequence has reached " +
         std::to_string(held);
   }

   Ort::IoBinding binding(*generator.session);
   binding.BindOutput("logits", memory);
   Ort::Value ids_value = Ort::Value::CreateTensor<int64_t>(memory, ids.data(), ids.size(), ids_shape, 2);
   binding.BindInput("input_ids", ids_value);
   Ort::Value mask_value{ nullptr };
   if(generator.has_mask) {
      const int64_t mask_shape[] = { 1, (int64_t)mask.size() };
      mask_value = Ort::Value::CreateTensor<int64_t>(memory, mask.data(), mask.size(), mask_shape, 2);
      binding.BindInput("attention_mask", mask_value);
   }
   Ort::Value positions_value{ nullptr };
   if(generator.has_positions) {
      positions.resize((size_t)count);
      for(int64_t i = 0; i < count; ++i) {
         positions[(size_t)i] = first + i;
      }
      positions_value = Ort::Value::CreateTensor<int64_t>(memory, positions.data(), positions.size(), ids_shape, 2);
      binding.BindInput("position_ids", positions_value);
   }
   Ort::Value branch_value{ nullptr };
   if(generator.has_branch) {
      branch_value = Ort::Value::CreateTensor(memory, &branch, sizeof(branch), branch_shape, 1,
                                              ONNX_TENSOR_ELEMENT_DATA_TYPE_BOOL);
      binding.BindInput("use_cache_branch", branch_value);
   }
   // ONNX Runtime holds a bound output to the buffer's own shape: a graph that would give a
   // cache of another length fails the run instead of writing it
   for(size_t k = 0; k < generator.buffers.size(); ++k) {
      binding.BindInput(generator.past_names[k].c_str(), generator.buffers[k].value);
      binding.BindOutput(generator.present_names[k].c_str(), generator.buffers[k].value);
   }

   // for tests: as though the run had written past a buffer, on the CPU, where they are ours
   if(generator.damage_guard && !generator.on_device && !generator.buffers.empty()) {
      generator.buffers[0].data()[generator.buffers[0].bytes] ^= 0xFF;
   }
   // for tests: which memory each run is bound to
   if(generator.trace_runs && !generator.buffers.empty()) {
      std::fprintf(stderr, "kv run: %lld rows at %p\n", (long long)generator.rows,
                   generator.buffers[0].value.GetTensorRawData());
   }

   // The guard bytes are read after every run, one that failed too: a run can write and then
   // fail. Buffers written past are not used again, and neither is their memory.
   std::string failed;
   try {
      run_decoder(generator, count, [&](const Ort::RunOptions& options) { generator.session->Run(options, binding); });
      binding.SynchronizeOutputs();
   }
   catch(const std::exception& e) {
      failed = e.what();
      if(failed.empty()) {
         failed = "the run failed";
      }
   }
   const std::string overrun = shared_overrun(generator);
   if(!overrun.empty()) {
      return failed.empty() ? overrun : overrun + "; the run then failed: " + failed;
   }
   if(!failed.empty()) {
      return failed;
   }
   std::vector<Ort::Value> outputs = binding.GetOutputValues();
   if(outputs.size() != generator.buffers.size() + 1) {
      return "the graph did not give its outputs";
   }
   return read_last_logits(outputs[0], count, logits);
}

// The next token, from the last position's logits: -1 when there is none to choose, with
// the reason in 'error' where it is not the logits'. The logits are changed.
static int64_t pick_token(TokenGeneratorState& generator, std::vector<float>& logits, std::string& error) {
   if(!generator.whisper) {
      return choose_token(logits, generator.tokens, generator.sampling, generator.random);
   }

   // transformers' order: the repetition penalty, then the rules, then the draw
   penalize_repeats(logits, generator.tokens, generator.sampling.repetition_penalty);
   // a graph may leave its vocabulary open: the logits say it
   if(!whisper_rules::check(*generator.whisper, (int64_t)logits.size(), error)) {
      return -1;
   }
   whisper_rules::apply(*generator.whisper, generator.tokens.data(), generator.tokens.size(), generator.prompt_length,
                        logits.data(), logits.size());
   SamplingSettings sampling = generator.sampling;
   sampling.repetition_penalty = 1.0;
   return choose_token(logits, generator.tokens, sampling, generator.random);
}

// The token chosen from a pass's last logits, added to the sequence. An empty result, or why
// there is none. Both kinds of KV cache end here
static std::string take_token(TokenGeneratorState& generator, std::vector<float>& logits, int64_t& token) {
   const auto spoiled = [&logits] {
      return std::any_of(logits.begin(), logits.end(),
                         [](float logit) { return std::isnan(logit) || (std::isinf(logit) && logit > 0.0f); });
   };
   // the graph's own scores, before Whisper's rules write over the ones they suppress
   const bool given = spoiled();
   std::string unpicked;
   token = pick_token(generator, logits, unpicked);
   if(token < 0) {
      return unpicked.empty() ? std::string("the model gave no logit that is a number") : std::move(unpicked);
   }
   // a graph or provider that has gone wrong: the token chosen among the scores that are left
   // means nothing, and a stop token would end an empty reply as if it were finished
   // +Inf is such a score too: it would be taken over every other, so a stop token with it
   // ends an empty reply. -Inf is a token that is masked off
   // and what is left after the penalty and the rules
   if(given || spoiled()) {
      return "the model gave a logit that is not a number (NaN or +Inf)";
   }
   generator.tokens.push_back(token);
   generator.chosen = token;
   generator.chosen_from.swap(logits);
   return std::string();
}

// step_token_generator for a KV cache written in place
static std::string step_shared(TokenGeneratorState& generator, int64_t& token) {
   const int64_t total = (int64_t)generator.tokens.size();
   if(total - generator.cached < 1) {
      return "there is no token to run";
   }

   std::vector<float> logits;
   while(generator.cached < total) {
      const int64_t count = generator.one_token ? 1 :
         run_length(total, generator.cached, generator.prompt_chunk, generator.prompt_rule);
      const int64_t held = generator.cached + count;
      if(held > generator.rows) {
         const std::string full = grow_shared_buffers(generator, held);
         if(!full.empty()) {
            return full;
         }
      }
      const std::string error = run_shared(generator, generator.cached, count, logits);
      if(!error.empty()) {
         return error;
      }
      generator.cached = held;
   }

   return take_token(generator, logits, token);
}

// The rows of the tokens not yet embedded, appended to those kept. An empty result, or why it failed.
static std::string embed_new_tokens(TokenGeneratorState& generator) {
   const int64_t total = (int64_t)generator.tokens.size();
   if(generator.embedded >= total) {
      return std::string();
   }
   std::vector<int64_t> ids(generator.tokens.begin() + (size_t)generator.embedded, generator.tokens.end());
   std::vector<float> rows;
   int64_t width = 0;
   const std::string error = run_embedder(generator.embedder, ids, std::vector<float>(), 0, generator.feature_width, rows,
                                          width);
   if(!error.empty()) {
      return error;
   }
   if(width != generator.width) {
      return "the embedding graph's rows changed width, from " + std::to_string(generator.width) + " to " + std::to_string(width);
   }
   const size_t element = embedding_element_size(generator.embeds_type);
   if((size_t)(total * width) > MOST_EMBEDDING_NUMBERS) {
      return "the sequence's embeddings are too many to hold";
   }
   const size_t before = generator.embeds.size();
   generator.embeds.resize(before + rows.size() * element);
   floats_to(rows.data(), generator.embeds_type, rows.size(), generator.embeds.data() + before);
   generator.embedded = total;
   return std::string();
}

// One run of a graph whose KV cache grows, or that is run without one: the sequence's first
// `total` tokens, of which the cache holds the first generator.cached. An empty result and
// the last position's logits, the cache then holding `total` tokens, or why it failed.
static std::string run_growing(TokenGeneratorState& generator, int64_t total, std::vector<float>& logits) {
   const size_t cache_count = generator.past_names.size();
   const bool use_cache = cache_count > 0 && generator.keep_cache;
   const bool from_rows = generator.embedder.session != nullptr;
   const int64_t past = use_cache ? generator.cached : 0;
   const int64_t fed = total - past;
   if(fed < 1 || total > (int64_t)generator.tokens.size()) {
      return "there is no token to run";
   }

   Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);

   std::vector<int64_t> ids(generator.tokens.begin() + (size_t)past, generator.tokens.begin() + (size_t)total);
   std::vector<int64_t> mask;
   std::vector<int64_t> positions;
   bool branch = past > 0;
   const int64_t ids_shape[] = { 1, fed };
   const int64_t mask_shape[] = { 1, total };
   const int64_t branch_shape[] = { 1 };

   std::vector<const char*> in_names;
   std::vector<Ort::Value> inputs;
   const int64_t embeds_shape[] = { 1, fed, generator.width };
   if(from_rows) {
      const size_t element = embedding_element_size(generator.embeds_type);
      const size_t row = (size_t)generator.width * element;
      in_names.push_back("inputs_embeds");
      inputs.push_back(Ort::Value::CreateTensor(memory, generator.embeds.data() + (size_t)past * row, (size_t)fed * row,
                                                embeds_shape, 3, generator.embeds_type));
   }
   else {
      in_names.push_back("input_ids");
      inputs.push_back(Ort::Value::CreateTensor<int64_t>(memory, ids.data(), ids.size(), ids_shape, 2));
   }
   if(generator.has_mask) {
      mask.assign((size_t)total, 1);
      in_names.push_back("attention_mask");
      inputs.push_back(Ort::Value::CreateTensor<int64_t>(memory, mask.data(), mask.size(), mask_shape, 2));
   }
   if(generator.has_positions) {
      positions.resize((size_t)fed);
      for(int64_t i = 0; i < fed; ++i) {
         positions[(size_t)i] = past + i;
      }
      in_names.push_back("position_ids");
      inputs.push_back(Ort::Value::CreateTensor<int64_t>(memory, positions.data(), positions.size(), ids_shape, 2));
   }
   if(generator.has_branch) {
      in_names.push_back("use_cache_branch");
      inputs.push_back(Ort::Value::CreateTensor(memory, &branch, sizeof(branch), branch_shape, 1,
                                                ONNX_TENSOR_ELEMENT_DATA_TYPE_BOOL));
   }
   const int64_t encoded_shape[] = { 1, generator.encoded_rows, generator.encoded_width };
   if(generator.reads_encoder) {
      in_names.push_back("encoder_hidden_states");
      inputs.push_back(Ort::Value::CreateTensor(memory, generator.encoded.data(), generator.encoded.size(), encoded_shape,
                                                3, generator.encoder_type));
   }
   for(size_t k = 0; k < cache_count; ++k) {
      in_names.push_back(generator.past_names[k].c_str());
      if(past > 0 && generator.past_cross[k]) {
         // the encoder's cache is made by the first pass and only fed after it: a view of it
         Ort::Value& held = generator.cache[k];
         const std::vector<int64_t> held_shape = held.GetTensorTypeAndShapeInfo().GetShape();
         const size_t element = generator.past_types[k] == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16 ? 2 : 4;
         inputs.push_back(Ort::Value::CreateTensor(memory, held.GetTensorMutableRawData(),
                                                   held.GetTensorTypeAndShapeInfo().GetElementCount() * element,
                                                   held_shape.data(), held_shape.size(), generator.past_types[k]));
      }
      else if(past > 0) {
         inputs.push_back(std::move(generator.cache[k]));
      }
      else {
         const int64_t empty_shape[] = { 1, generator.past_heads[k], 0, generator.past_sizes[k] };
         inputs.push_back(Ort::Value::CreateTensor(memory, (void*)nullptr, 0, empty_shape, 4, generator.past_types[k]));
      }
   }

   const size_t kept = use_cache ? cache_count : 0;
   std::vector<size_t> asked;   // the caches this run gives
   for(size_t k = 0; k < kept; ++k) {
      if(past == 0 || !generator.past_cross[k]) {
         asked.push_back(k);
      }
   }
   std::vector<const char*> out_names;
   out_names.push_back("logits");
   for(const size_t k : asked) {
      out_names.push_back(generator.present_names[k].c_str());
   }

   // with no cache every run is the whole sequence, and hands nothing back
   std::vector<Ort::Value> outputs = run_decoder(generator, use_cache ? fed : 1, [&](const Ort::RunOptions& options) {
      return generator.session->Run(options, in_names.data(), inputs.data(), inputs.size(), out_names.data(), out_names.size());
   });
   if(outputs.size() != out_names.size()) {
      return "the graph did not give its outputs";
   }

   // the logits of the last position
   const std::string unread = read_last_logits(outputs[0], fed, logits);
   if(!unread.empty()) {
      return unread;
   }

   // what the first position of the sequence was given, for the probabilities read from it
   if(generator.reads_encoder && past == 0 && generator.opening.empty()) {
      const std::string refused = read_position_logits(outputs[0], fed, true, generator.opening);
      if(!refused.empty()) {
         return refused;
      }
   }

   // the cache for the next pass
   for(size_t i = 0; i < asked.size(); ++i) {
      const size_t k = asked[i];
      Ort::Value& value = outputs[i + 1];
      const int64_t length = generator.past_cross.empty() || !generator.past_cross[k] ? total : generator.encoded_rows;
      if(!value.IsTensor()) {
         return "the graph's output '" + generator.present_names[k] + "' is not a tensor";
      }
      auto present = value.GetTensorTypeAndShapeInfo();
      const std::vector<int64_t> present_shape = present.GetShape();
      if(present.GetElementType() != generator.past_types[k] || present_shape.size() != 4 || present_shape[0] != 1 ||
         present_shape[1] != generator.past_heads[k] || present_shape[2] != length ||
         present_shape[3] != generator.past_sizes[k]) {
         return "the graph's output '" + generator.present_names[k] + "' does not hold the cache of " +
            std::to_string(length) + (length == total ? " tokens" : " of the encoder's rows");
      }
   }
   if(past == 0) {
      generator.cache.clear();
      for(size_t k = 0; k < kept; ++k) {
         generator.cache.push_back(std::move(outputs[k + 1]));
      }
   }
   else {
      for(size_t i = 0; i < asked.size(); ++i) {
         generator.cache[asked[i]] = std::move(outputs[i + 1]);
      }
   }
   generator.cached = use_cache ? total : 0;
   return std::string();
}

// One forward pass over what the cache does not hold yet, in runs of prompt_chunk tokens,
// and the token chosen from the last one's logits. An empty result, or why it failed.
// Touches nothing of the VM's, so the calling thread can be parked.
static std::string step_token_generator(TokenGeneratorState& generator, int64_t& token) {
   if(generator.shared) {
      return step_shared(generator, token);
   }
   if(generator.reads_encoder && generator.encoded.empty()) {
      return "the sequence was not started with an encoder's output";
   }
   const bool use_cache = !generator.past_names.empty() && generator.keep_cache;
   const int64_t total = (int64_t)generator.tokens.size();
   if(total - (use_cache ? generator.cached : 0) < 1) {
      return "there is no token to run";
   }
   if(generator.embedder.session) {
      const std::string error = embed_new_tokens(generator);
      if(!error.empty()) {
         return error;
      }
   }

   std::vector<float> logits;
   // with no cache every run is the whole sequence
   while(use_cache && !generator.reads_encoder) {
      const int64_t count = run_length(total, generator.cached, generator.prompt_chunk, generator.prompt_rule);
      if(count >= total - generator.cached) {
         break;
      }
      const std::string error = run_growing(generator, generator.cached + count, logits);
      if(!error.empty()) {
         return error;
      }
   }
   const std::string error = run_growing(generator, total, logits);
   if(!error.empty()) {
      return error;
   }
   return take_token(generator, logits, token);
}

static void generator_error(VMContext& context, const std::string& message) {
   APITools_SetStringValue(context, 1, BytesToUnicode(message));
}

// The generator of both forms. 'embedder' is nullptr for a decoder that takes input_ids.
//
// context: [0]=out handle (0 on failure), [1]=out error, [2]=session, [3]=kv_heads,
// [4]=head_size, [5]=temperature, [6]=top_k, [7]=top_p, [8]=repetition_penalty,
// [9]=seed, [10]=whether [9] is set, [11]=out the seed used, [12]=out 1 with a KV cache,
// and without an embedder [13]=out 1 when that cache is written in place
static void make_generator(VMContext& context, Ort::Session* session, Ort::Session* embedder, bool keep_cache) {
   const int64_t kv_heads = (int64_t)APITools_GetIntValue(context, 3);
   const int64_t head_size = (int64_t)APITools_GetIntValue(context, 4);
   SamplingSettings sampling;
   sampling.temperature = APITools_GetFloatValue(context, 5);
   sampling.top_k = (int64_t)APITools_GetIntValue(context, 6);
   sampling.top_p = APITools_GetFloatValue(context, 7);
   sampling.repetition_penalty = APITools_GetFloatValue(context, 8);
   uint64_t seed = (uint64_t)APITools_GetIntValue(context, 9);
   const bool has_seed = APITools_GetIntValue(context, 10) != 0;
   APITOOLS_ARGS_OK;

   if(!session) {
      generator_error(context, "the session is not open");
      return;
   }
   const char* refused = check_sampling(sampling);
   if(refused) {
      generator_error(context, refused);
      return;
   }

   std::string error;
   try {
      std::unique_ptr<TokenGeneratorState> generator(new TokenGeneratorState);
      generator->session = session;
      generator->sampling = sampling;
      generator->embedder.session = embedder;
      // whether the session was opened for a KV buffer written in place
      SessionRecord record;
      const bool known = registry_find(session, record);
      if(known && record.kv_share_buffer > 0) {
         generator->shared = true;
         generator->on_device = record.ep == "dml";
         generator->device_id = record.device_id;
         generator->damage_guard = environment_has("OBJECK_ONNX_DAMAGE_KV_GUARD");
         generator->trace_runs = environment_has("OBJECK_ONNX_TRACE_KV");
      }
      // not the caller's choice where a cache that grows would come out wrong; one written in
      // place does not grow
      generator->keep_cache = generator->shared || (keep_cache && !(known && record.growing_cache_wrong));
      if(known && record.prompt_chunk >= 0) {
         generator->prompt_chunk = record.prompt_chunk;
      }
      if(known) {
         generator->prompt_rule = record.prompt_rule;
      }
      if(!has_seed) {
         std::random_device device;
         seed = (uint64_t)device() & 0xFFFFFFFFULL;
      }
      generator->seed = seed;
      generator->random.seed(seed);

      if(generator->shared && embedder) {
         // the buffer written in place is fed input_ids only, and so is its session's shapes
         error = "a decoder that an embedding graph feeds is not run with a KV buffer written in place: open its "
            "sessions without kv_share_buffer";
      }
      else {
         error = read_generator_graph(*generator, kv_heads, head_size);
      }
      if(error.empty() && embedder) {
         error = read_embedder_graph(generator->embedder);
      }
      // widths the two graphs declare that could never fit, found before anything is run
      if(error.empty() && embedder && generator->embeds_width > 0 && generator->embedder.output_width > 0 &&
         generator->embeds_width != generator->embedder.output_width) {
         error = "the embedding graph gives rows " + std::to_string(generator->embedder.output_width) +
            " wide and the decoder takes " + std::to_string(generator->embeds_width);
      }
      // where the embedding graph does not say how wide its rows are, the decoder does
      if(embedder && !generator->embedder.output_width) {
         generator->embedder.output_width = generator->embeds_width;
      }
      if(error.empty()) {
         if(!registry_retain(session)) {
            error = "the session is closing";
         }
         else if(embedder && !registry_retain(embedder)) {
            registry_release(session);
            error = "the embedding session is closing";
         }
         else {
            const bool use_cache = !generator->past_names.empty() && generator->keep_cache;
            const bool shared = generator->shared;
            size_t handle;
            try {
               // a refused handle releases the generator and both sessions itself
               handle = APITools_OpenHandle(GENERATOR_KIND, generator.get(), release_token_generator);
            }
            catch(...) {
               // no room for the table's next entries: nothing else will release them
               generator.reset();   // the cache goes first: its memory is the session's
               if(embedder) {
                  registry_release(embedder);
               }
               registry_release(session);
               throw;
            }
            generator.release();   // after it, so a throw leaves it owned here
            APITools_SetIntValue(context, 0, handle);
            APITools_SetIntValue(context, 11, (size_t)seed);
            APITools_SetIntValue(context, 12, use_cache ? 1 : 0);
            if(!embedder) {
               APITools_SetIntValue(context, 13, shared ? 1 : 0);   // with one, [13] is its handle
            }
            if(!handle) {
               error = "too many generators are open";
            }
         }
      }
   }
   catch(const std::exception& e) {
      error = e.what();
   }

   if(!error.empty()) {
      generator_error(context, error);
   }
}

// context: as above, and [2]=the decoder
static void generator_new(VMContext& context) {
   APITools_SetIntValue(context, 0, 0);

   APITOOLS_ARG(Ort::Session, session, SESSION_KIND, 2);
   make_generator(context, session, nullptr, true);
}

// context: as above, and [13]=the embedding graph, [14]=whether to keep a KV cache
static void generator_new_embedded(VMContext& context) {
   APITools_SetIntValue(context, 0, 0);

   APITOOLS_ARG(Ort::Session, session, SESSION_KIND, 2);
   APITOOLS_ARG(Ort::Session, embedder, SESSION_KIND, 13);
   const bool keep_cache = APITools_GetIntValue(context, 14) != 0;
   APITOOLS_ARGS_OK;
   if(!embedder) {
      generator_error(context, "the embedding session is not open");
      return;
   }
   make_generator(context, session, embedder, keep_cache);
}

// what a new sequence starts without
static void clear_sequence(TokenGeneratorState& generator) {
   generator.cache.clear();
   generator.cached = 0;
   generator.encoded.clear();
   generator.encoded_rows = 0;
   generator.encoded_width = 0;
   generator.opening.clear();
   generator.chosen_from.clear();
   generator.chosen = -1;
}

// context: [0]=out 1 when started, [1]=out error, [2]=generator, [3]=the prompt's ids
static void generator_start(VMContext& context) {
   APITools_SetIntValue(context, 0, 0);

   APITOOLS_ARG(TokenGeneratorState, generator, GENERATOR_KIND, 2);
   APITOOLS_ARRAY(id_array, 3, APITOOLS_INT_ARRAY);
   if(!generator) {
      generator_error(context, "the generator is not open");
      return;
   }
   std::unique_lock<std::mutex> guard(generator->lock, std::try_to_lock);
   if(!guard.owns_lock()) {
      generator_error(context, "the generator is in use by another thread");
      return;
   }

   generator->started = false;
   if(generator->embedder.session) {
      generator_error(context, "the generator takes embeddings: start it with its image features and their positions");
      return;
   }
   if(generator->reads_encoder) {
      generator_error(context, "the decoder reads an encoder's output: start it with the encoder's rows");
      return;
   }
   const size_t count = id_array ? APITools_GetArraySize(id_array) : 0;
   if(!count) {
      generator_error(context, "the prompt has no tokens");
      return;
   }

   std::string error;
   try {
      const int64_t* ids = reinterpret_cast<const int64_t*>(id_array + ARRAY_HEADER_OFFSET);
      for(size_t i = 0; i < count && error.empty(); ++i) {
         // a negative index would read from the end of a table instead of failing
         if(ids[i] < 0 || (generator->vocabulary > 0 && ids[i] >= generator->vocabulary)) {
            error = "the prompt has the token id " + std::to_string(ids[i]) + ", which the model does not have";
         }
      }
      if(error.empty() && generator->shared) {
         generator->cached = 0;   // nothing of the buffers is the new sequence's
         error = start_shared_buffers(*generator, (int64_t)count);
      }
      if(error.empty()) {
         generator->tokens.assign(ids, ids + count);
         generator->prompt_length = count;
         clear_sequence(*generator);
         generator->random.seed(generator->seed);
         generator->started = true;
         APITools_SetIntValue(context, 0, 1);
      }
   }
   catch(const std::exception& e) {
      error = e.what();
   }

   if(!error.empty()) {
      generator_error(context, error);
   }
}

// One code for each of 'count' feature rows, each with the same number of bits set, so no
// code's bits are all among another's: of any two rows, there is a bit that the first has
// and the second does not, whichever is the first. 'bits' is how many bits they are written
// in: the fewest that give enough codes
static std::vector<uint64_t> feature_codes(int64_t count, int& bits) {
   bits = 0;
   // 'ways' is how many of 'bits' bits, taken half at a time, there are
   for(int64_t ways = 1; ways < count;) {
      ++bits;
      ways = bits % 2 ? ways * bits / ((bits + 1) / 2) : ways * 2;
   }
   std::vector<uint64_t> codes((size_t)count);
   uint64_t code = (1ULL << (bits / 2)) - 1;
   for(int64_t i = 0; i < count; ++i) {
      codes[(size_t)i] = code;
      if(i + 1 < count) {
         // the next number with as many bits set
         const uint64_t low = code & (~code + 1);
         const uint64_t high = code + low;
         code = (((high ^ code) >> 2) / low) | high;
      }
   }
   return codes;
}

// Whether the graph's output changes at the image positions of the features in 'group', and
// nowhere else, when those features' numbers change. 'group' 0 is every feature; b is the
// features whose code has bit b - 1. An empty result, or why it failed.
static std::string check_feature_group(const EmbedderGraph& embedder, std::vector<int64_t>& ids,
                                       const std::vector<float>& features, int64_t feature_rows, int64_t feature_width,
                                       const std::vector<int64_t>& positions, const std::vector<float>& rows, int64_t width,
                                       const std::vector<uint64_t>& codes, int group) {
   const auto wanted_feature = [&codes, group](int64_t i) { return !group || ((codes[(size_t)i] >> (group - 1)) & 1); };

   std::vector<float> other(features);
   for(int64_t i = 0; i < feature_rows; ++i) {
      if(wanted_feature(i)) {
         for(int64_t j = 0; j < feature_width; ++j) {
            float& value = other[(size_t)(i * feature_width + j)];
            value = value > 0.0f ? -value - 1.0f : 1.0f - value;
         }
      }
   }
   std::vector<float> second;
   int64_t second_width = 0;
   const std::string error = run_embedder(embedder, ids, other, feature_rows, feature_width, second, second_width);
   if(!error.empty()) {
      return error;
   }

   size_t next = 0;
   for(size_t at = 0; at < ids.size(); ++at) {
      const bool changed = second_width != width ||
         std::memcmp(rows.data() + at * (size_t)width, second.data() + at * (size_t)width, (size_t)width * sizeof(float)) != 0;
      bool wanted = false;
      if(next < positions.size() && positions[next] == (int64_t)at) {
         wanted = wanted_feature((int64_t)next);
         ++next;
      }
      if(changed != wanted) {
         if(group) {
            return "the embedding graph does not put the image features at the image positions in the pictures' order: "
               "position " + std::to_string(at) + " does not take the row the prompt has there";
         }
         return "the embedding graph puts the image features at places of its own, its image token's, and they are not the "
            "image positions given: they differ at position " + std::to_string(at);
      }
   }
   return std::string();
}

// Whether each image position holds its own feature row, number for number, as a graph that
// only places the features leaves it
static bool holds_features(const EmbedderGraph& embedder, const std::vector<float>& features, int64_t feature_width,
                           const std::vector<int64_t>& positions, const std::vector<float>& rows, int64_t width) {
   if(feature_width != width) {
      return false;
   }
   const size_t numbers = (size_t)width;
   std::vector<uint8_t> block(numbers * sizeof(float));
   std::vector<float> expected(numbers);
   for(size_t i = 0; i < positions.size(); ++i) {
      // the row as it is after the types it goes through
      floats_to(features.data() + i * numbers, embedder.feature_type, numbers, block.data());
      floats_from(block.data(), embedder.feature_type, numbers, expected.data());
      floats_to(expected.data(), embedder.output_type, numbers, block.data());
      floats_from(block.data(), embedder.output_type, numbers, expected.data());
      if(std::memcmp(rows.data() + (size_t)positions[i] * numbers, expected.data(), numbers * sizeof(float)) != 0) {
         return false;
      }
   }
   return true;
}

// A graph that takes the features places them itself, so where they went is checked: each
// feature row has to end at its own image position. 'rows' is the graph's output for the
// features. An empty result, or why it failed.
static std::string check_feature_places(const EmbedderGraph& embedder, std::vector<int64_t>& ids,
                                        const std::vector<float>& features, int64_t feature_rows, int64_t feature_width,
                                        const std::vector<int64_t>& positions, const std::vector<float>& rows, int64_t width) {
   int bits = 0;
   const std::vector<uint64_t> codes = feature_codes(feature_rows, bits);
   const std::string error = check_feature_group(embedder, ids, features, feature_rows, feature_width, positions, rows,
                                                 width, codes, 0);
   if(!error.empty() || holds_features(embedder, features, feature_width, positions, rows, width)) {
      return error;
   }
   // the graph changes the rows on the way: a run for each bit of the rows' codes says whose
   // row each position takes, and that it takes no part of another's
   for(int bit = 0; bit < bits; ++bit) {
      const std::string place = check_feature_group(embedder, ids, features, feature_rows, feature_width, positions, rows,
                                                    width, codes, bit + 1);
      if(!place.empty()) {
         return place;
      }
   }
   return std::string();
}

// The prompt's ids, embedded, with the features in the rows at 'positions'. An empty
// result, or why it failed. Touches nothing of the VM's.
static std::string embed_prompt(TokenGeneratorState& generator, const std::vector<int64_t>& prompt,
                                const std::vector<float>& features, int64_t feature_rows, int64_t feature_width,
                                const std::vector<int64_t>& positions) {
   EmbedderGraph& embedder = generator.embedder;
   std::vector<int64_t> ids(prompt);
   std::vector<float> rows;
   int64_t width = 0;
   const std::string error = run_embedder(embedder, ids, embedder.takes_features ? features : std::vector<float>(),
                                          embedder.takes_features ? feature_rows : 0, feature_width, rows, width);
   if(!error.empty()) {
      return error;
   }
   if(generator.embeds_width > 0 && width != generator.embeds_width) {
      return "the embedding graph gives rows " + std::to_string(width) + " wide and the decoder takes " +
         std::to_string(generator.embeds_width);
   }
   if(embedder.takes_features && feature_rows > 0) {
      const std::string places = check_feature_places(embedder, ids, features, feature_rows, feature_width, positions,
                                                      rows, width);
      if(!places.empty()) {
         return places;
      }
   }
   else if(feature_rows > 0) {
      if(feature_width != width) {
         return "the image features are " + std::to_string(feature_width) + " wide and the embeddings " + std::to_string(width);
      }
      for(int64_t i = 0; i < feature_rows; ++i) {
         std::memcpy(rows.data() + (size_t)(positions[(size_t)i] * width), features.data() + (size_t)(i * width),
                     (size_t)width * sizeof(float));
      }
   }
   generator.width = width;
   generator.feature_width = feature_width;
   generator.embeds.resize(rows.size() * embedding_element_size(generator.embeds_type));
   floats_to(rows.data(), generator.embeds_type, rows.size(), generator.embeds.data());
   generator.embedded = (int64_t)prompt.size();
   return std::string();
}

// context: [0]=out 1 when started, [1]=out error, [2]=generator, [3]=the prompt's ids,
// [4]=the feature handles in the order of the pictures, [5]=the prompt's positions the
// features' rows belong to, increasing
static void generator_start_embedded(VMContext& context) {
   APITools_SetIntValue(context, 0, 0);

   APITOOLS_ARG(TokenGeneratorState, generator, GENERATOR_KIND, 2);
   APITOOLS_ARRAY(id_array, 3, APITOOLS_INT_ARRAY);
   APITOOLS_ARRAY(feature_array, 4, APITOOLS_INT_ARRAY);
   APITOOLS_ARRAY(position_array, 5, APITOOLS_INT_ARRAY);
   if(!generator) {
      generator_error(context, "the generator is not open");
      return;
   }
   std::unique_lock<std::mutex> guard(generator->lock, std::try_to_lock);
   if(!guard.owns_lock()) {
      generator_error(context, "the generator is in use by another thread");
      return;
   }

   generator->started = false;
   if(!generator->embedder.session) {
      generator_error(context, "the generator has no embedding graph");
      return;
   }
   const size_t count = id_array ? APITools_GetArraySize(id_array) : 0;
   if(!count) {
      generator_error(context, "the prompt has no tokens");
      return;
   }

   std::string error;
   try {
      const int64_t* ids = reinterpret_cast<const int64_t*>(id_array + ARRAY_HEADER_OFFSET);
      std::vector<int64_t> prompt(ids, ids + count);
      for(size_t i = 0; i < count && error.empty(); ++i) {
         if(prompt[i] < 0 || (generator->vocabulary > 0 && prompt[i] >= generator->vocabulary)) {
            error = "the prompt has the token id " + std::to_string(prompt[i]) + ", which the model does not have";
         }
      }

      // the features, gathered
      std::vector<float> features;
      int64_t feature_rows = 0;
      int64_t feature_width = 0;
      const size_t pictures = feature_array ? APITools_GetArraySize(feature_array) : 0;
      for(size_t i = 0; i < pictures && error.empty(); ++i) {
         APITools_Handle<FeatureRowsState> handle(context, FEATURE_KIND, feature_array[ARRAY_HEADER_OFFSET + i]);
         if(handle.Invalid() || !handle.Get()) {
            error = "the image features are not open";
            break;
         }
         const FeatureRowsState* rows = handle.Get();
         if(feature_width && rows->width != feature_width) {
            error = "the images' features differ in width, " + std::to_string(feature_width) + " and " + std::to_string(rows->width);
            break;
         }
         feature_width = rows->width;
         feature_rows += rows->rows;
         if((size_t)(feature_rows * feature_width) > MOST_EMBEDDING_NUMBERS) {
            error = "the images' features are too many to hold";
            break;
         }
         features.insert(features.end(), rows->values.begin(), rows->values.end());
      }

      std::vector<int64_t> positions;
      const size_t position_count = position_array ? APITools_GetArraySize(position_array) : 0;
      if(error.empty() && (int64_t)position_count != feature_rows) {
         error = "the prompt has " + std::to_string(position_count) + " image positions and the features are " +
            std::to_string(feature_rows) + " rows";
      }
      for(size_t i = 0; i < position_count && error.empty(); ++i) {
         const int64_t at = (int64_t)position_array[ARRAY_HEADER_OFFSET + i];
         if(at < 0 || at >= (int64_t)count || (!positions.empty() && at <= positions.back())) {
            error = "the image positions are not increasing positions of the prompt";
         }
         positions.push_back(at);
      }

      if(error.empty()) {
         generator->tokens = prompt;
         generator->prompt_length = prompt.size();
         clear_sequence(*generator);
         generator->embeds.clear();
         generator->embedded = 0;
         generator->random.seed(generator->seed);
         {
            APITools_Parked parked(context);
            error = embed_prompt(*generator, prompt, features, feature_rows, feature_width, positions);
         }
         if(error.empty()) {
            generator->started = true;
            APITools_SetIntValue(context, 0, 1);
         }
      }
   }
   catch(const std::exception& e) {
      error = e.what();
   }

   if(!error.empty()) {
      generator_error(context, error);
   }
}

// context: [0]=out handle (0 on failure), [1]=out error, [2]=vision session, [3]=input names,
// [4]=ranks, [5]=dimensions, [6]=data, [7]=the output to keep (empty: the only one),
// [8]=out rows, [9]=out width
static void features_new(VMContext& context) {
   APITools_SetIntValue(context, 0, 0);

   APITOOLS_ARG(Ort::Session, session, SESSION_KIND, 2);
   const std::vector<std::wstring> names = APITools_GetStringsValues(context, 3);
   size_t* ranks_array = arg_array(context, 4, APITOOLS_INT_ARRAY);
   size_t* dims_array = arg_array(context, 5, APITOOLS_INT_ARRAY);
   size_t* data_array = arg_array(context, 6, APITOOLS_FLOAT_ARRAY);
   const wchar_t* output_arg = APITools_GetStringValue(context, 7);
   APITOOLS_ARGS_OK;

   if(!session) {
      generator_error(context, "the vision session is not open");
      return;
   }
   if(!ranks_array || !dims_array || !data_array) {
      generator_error(context, "the vision graph's inputs need ranks, dimensions and data");
      return;
   }

   std::string error;
   try {
      std::unique_ptr<FeatureRowsState> features(new FeatureRowsState);
      error = run_feature_graph(context, session, names,
                                reinterpret_cast<const int64_t*>(ranks_array + ARRAY_HEADER_OFFSET),
                                APITools_GetArraySize(ranks_array),
                                reinterpret_cast<const int64_t*>(dims_array + ARRAY_HEADER_OFFSET),
                                APITools_GetArraySize(dims_array),
                                reinterpret_cast<const double*>(data_array + ARRAY_HEADER_OFFSET),
                                APITools_GetArraySize(data_array), output_arg ? std::wstring(output_arg) : std::wstring(),
                                *features);
      if(error.empty()) {
         const int64_t rows = features->rows;
         const int64_t width = features->width;
         // still owned here should the table's own allocation throw; once it returns, the
         // table has the features, or has freed them
         const size_t handle = APITools_OpenHandle(FEATURE_KIND, features.get(), release_feature_rows);
         features.release();
         APITools_SetIntValue(context, 0, handle);
         APITools_SetIntValue(context, 8, (size_t)rows);
         APITools_SetIntValue(context, 9, (size_t)width);
         if(!handle) {
            error = "too many image features are open";
         }
      }
   }
   catch(const std::exception& e) {
      error = e.what();
   }

   if(!error.empty()) {
      generator_error(context, error);
   }
}

// context: [0]=features
static void features_close(VMContext& context) {
   const size_t word = APITools_GetIntValue(context, 0);
   APITOOLS_ARGS_OK;
   APITools_CloseHandle(context, FEATURE_KIND, word);
}

// context: [0]=out the token id (-1 on failure), [1]=out error, [2]=generator
static void generator_next(VMContext& context) {
   APITools_SetIntValue(context, 0, (size_t)-1);

   APITOOLS_ARG(TokenGeneratorState, generator, GENERATOR_KIND, 2);
   if(!generator) {
      generator_error(context, "the generator is not open");
      return;
   }
   // not a wait: a thread blocked here would hold up a collection, which the thread
   // running the model may itself be waiting for
   std::unique_lock<std::mutex> guard(generator->lock, std::try_to_lock);
   if(!guard.owns_lock()) {
      generator_error(context, "the generator is in use by another thread");
      return;
   }
   if(!generator->started) {
      generator_error(context, "the generator was not started, or its last step failed");
      return;
   }

   std::string error;
   int64_t token = -1;
   try {
      APITools_Parked parked(context);
      error = step_token_generator(*generator, token);
   }
   catch(const std::exception& e) {
      error = e.what();
   }

   // never hand back the -1 it started as, even when what failed had nothing to say
   if(error.empty() && token < 0) {
      error = "no token was made";
   }

   if(!error.empty()) {
      generator->started = false;   // the cache may be gone
      clear_sequence(*generator);
      generator->embeds.clear();
      generator->embedded = 0;
      generator_error(context, error);
      return;
   }
   APITools_SetIntValue(context, 0, (size_t)token);
}

// context: [0]=out 1 when the rules are set, [1]=out error, [2]=generator,
// [3]=suppress_tokens, [4]=begin_suppress_tokens, [5]=eos_token_id,
// [6]=no_timestamps_token_id (-1: none), [7]=max_initial_timestamp_index (-1: no limit),
// [8]=1 when timestamps are asked for
static void generator_whisper_rules(VMContext& context) {
   APITools_SetIntValue(context, 0, 0);

   APITOOLS_ARG(TokenGeneratorState, generator, GENERATOR_KIND, 2);
   APITOOLS_ARRAY(suppress_array, 3, APITOOLS_INT_ARRAY);
   APITOOLS_ARRAY(begin_array, 4, APITOOLS_INT_ARRAY);
   const int64_t eos = (int64_t)APITools_GetIntValue(context, 5);
   const int64_t no_timestamps = (int64_t)APITools_GetIntValue(context, 6);
   const int64_t max_initial = (int64_t)APITools_GetIntValue(context, 7);
   const bool timestamps = APITools_GetIntValue(context, 8) != 0;
   APITOOLS_ARGS_OK;
   if(!generator) {
      generator_error(context, "the generator is not open");
      return;
   }
   std::unique_lock<std::mutex> guard(generator->lock, std::try_to_lock);
   if(!guard.owns_lock()) {
      generator_error(context, "the generator is in use by another thread");
      return;
   }

   std::string error;
   try {
      std::unique_ptr<whisper_rules::Rules> rules(new whisper_rules::Rules);
      rules->eos = eos;
      rules->no_timestamps = no_timestamps;
      rules->max_initial_timestamp = max_initial;
      rules->timestamps = timestamps;
      // far more than any model's vocabulary
      const size_t most = 1 << 20;
      for(int which = 0; which < 2 && error.empty(); ++which) {
         size_t* const array = which ? begin_array : suppress_array;
         const size_t count = array ? APITools_GetArraySize(array) : 0;
         if(count > most) {
            error = "a list of suppressed tokens has " + std::to_string(count) + " entries";
         }
         else if(count) {
            const int64_t* ids = reinterpret_cast<const int64_t*>(array + ARRAY_HEADER_OFFSET);
            (which ? rules->begin_suppress : rules->suppress).assign(ids, ids + count);
         }
      }
      // a graph that leaves its vocabulary open is checked again against its logits
      const int64_t vocabulary = generator->vocabulary > 0 ? generator->vocabulary : INT64_MAX;
      if(error.empty() && whisper_rules::check(*rules, vocabulary, error)) {
         generator->whisper = std::move(rules);
         APITools_SetIntValue(context, 0, 1);
      }
   }
   catch(const std::exception& e) {
      error = e.what();
   }

   if(!error.empty()) {
      generator_error(context, error);
   }
}

// context: [0]=out 1 when started, [1]=out error, [2]=generator, [3]=the prompt's ids,
// [4]=the encoder's rows, a features handle
static void generator_start_encoded(VMContext& context) {
   APITools_SetIntValue(context, 0, 0);

   APITOOLS_ARG(TokenGeneratorState, generator, GENERATOR_KIND, 2);
   APITOOLS_ARRAY(id_array, 3, APITOOLS_INT_ARRAY);
   APITOOLS_ARG(FeatureRowsState, encoded, FEATURE_KIND, 4);
   if(!generator) {
      generator_error(context, "the generator is not open");
      return;
   }
   std::unique_lock<std::mutex> guard(generator->lock, std::try_to_lock);
   if(!guard.owns_lock()) {
      generator_error(context, "the generator is in use by another thread");
      return;
   }

   generator->started = false;
   if(!generator->reads_encoder) {
      generator_error(context, "the decoder does not read an encoder's output");
      return;
   }
   if(!encoded || encoded->rows < 1 || encoded->width < 1) {
      generator_error(context, "the encoder's rows are not open");
      return;
   }
   if(generator->encoder_width > 0 && encoded->width != generator->encoder_width) {
      generator_error(context, "the encoder's rows are " + std::to_string(encoded->width) + " wide and the decoder takes " +
                      std::to_string(generator->encoder_width));
      return;
   }
   const size_t count = id_array ? APITools_GetArraySize(id_array) : 0;
   if(!count) {
      generator_error(context, "the prompt has no tokens");
      return;
   }

   std::string error;
   try {
      const int64_t* ids = reinterpret_cast<const int64_t*>(id_array + ARRAY_HEADER_OFFSET);
      for(size_t i = 0; i < count && error.empty(); ++i) {
         if(ids[i] < 0 || (generator->vocabulary > 0 && ids[i] >= generator->vocabulary)) {
            error = "the prompt has the token id " + std::to_string(ids[i]) + ", which the model does not have";
         }
      }
      if(error.empty()) {
         generator->tokens.assign(ids, ids + count);
         generator->prompt_length = count;
         clear_sequence(*generator);
         generator->encoded.resize(encoded->values.size() * embedding_element_size(generator->encoder_type));
         floats_to(encoded->values.data(), generator->encoder_type, encoded->values.size(), generator->encoded.data());
         generator->encoded_rows = encoded->rows;
         generator->encoded_width = encoded->width;
         generator->random.seed(generator->seed);
         generator->started = true;
         APITools_SetIntValue(context, 0, 1);
      }
   }
   catch(const std::exception& e) {
      error = e.what();
   }

   if(!error.empty()) {
      generator_error(context, error);
   }
}

// context: [0]=out the log probability, [1]=out error, [2]=generator
static void generator_log_probability(VMContext& context) {
   APITools_SetFloatValue(context, 0, 0.0);

   APITOOLS_ARG(TokenGeneratorState, generator, GENERATOR_KIND, 2);
   if(!generator) {
      generator_error(context, "the generator is not open");
      return;
   }
   std::unique_lock<std::mutex> guard(generator->lock, std::try_to_lock);
   if(!guard.owns_lock()) {
      generator_error(context, "the generator is in use by another thread");
      return;
   }
   if(generator->chosen < 0 || (size_t)generator->chosen >= generator->chosen_from.size()) {
      generator_error(context, "no token has been chosen since the sequence started");
      return;
   }

   // log softmax of the chosen token, over the scores it was chosen from
   const std::vector<float>& scores = generator->chosen_from;
   double largest = -std::numeric_limits<double>::infinity();
   for(const float score : scores) {
      largest = std::max(largest, (double)score);
   }
   double sum = 0.0;
   for(const float score : scores) {
      sum += std::exp((double)score - largest);
   }
   APITools_SetFloatValue(context, 0, (double)scores[(size_t)generator->chosen] - largest - std::log(sum));
}

// context: [0]=out the probabilities (a FloatArrayRef; Nil inside on failure), [1]=out error,
// [2]=generator, [3]=token ids
static void generator_prompt_probabilities(VMContext& context) {
   APITOOLS_ARRAY_HOLDER(result_holder, 0, APITOOLS_FLOAT_ARRAY);
   result_holder[0] = 0;

   APITOOLS_ARG(TokenGeneratorState, generator, GENERATOR_KIND, 2);
   APITOOLS_ARRAY(id_array, 3, APITOOLS_INT_ARRAY);
   APITOOLS_ARGS_OK;
   if(!generator) {
      generator_error(context, "the generator is not open");
      return;
   }
   std::unique_lock<std::mutex> guard(generator->lock, std::try_to_lock);
   if(!guard.owns_lock()) {
      generator_error(context, "the generator is in use by another thread");
      return;
   }
   if(generator->opening.empty()) {
      generator_error(context, "there are no scores of the first position: only a decoder with cross attention keeps "
                      "them, from the first pass of a graph that gives every position");
      return;
   }
   const size_t count = id_array ? APITools_GetArraySize(id_array) : 0;
   if(!count) {
      generator_error(context, "no token ids were asked about");
      return;
   }

   const std::vector<float>& scores = generator->opening;
   double largest = -std::numeric_limits<double>::infinity();
   for(const float score : scores) {
      if(std::isnan(score) || score == std::numeric_limits<float>::infinity()) {
         generator_error(context, "the model gave a logit that is not a number (NaN or +Inf)");
         return;
      }
      largest = std::max(largest, (double)score);
   }
   if(!std::isfinite(largest)) {
      generator_error(context, "the model gave no logit that is a number");
      return;
   }
   double sum = 0.0;
   for(const float score : scores) {
      sum += std::exp((double)score - largest);
   }
   std::vector<double> probabilities(count);
   const int64_t* ids = reinterpret_cast<const int64_t*>(id_array + ARRAY_HEADER_OFFSET);
   for(size_t i = 0; i < count; ++i) {
      if(ids[i] < 0 || ids[i] >= (int64_t)scores.size()) {
         generator_error(context, "the token id " + std::to_string(ids[i]) + " is not one the model has");
         return;
      }
      probabilities[i] = std::exp((double)scores[(size_t)ids[i]] - largest) / sum;
   }

   size_t* const output = APITools_MakeFloatArray(context, count);
   // the holder is read again: a collection may have moved it
   size_t* const holder = APITools_GetValueHolder(context, 0, APITOOLS_FLOAT_ARRAY);
   if(!output || !holder) {
      generator_error(context, "no memory for the probabilities");
      return;
   }
   std::memcpy(output + ARRAY_HEADER_OFFSET, probabilities.data(), count * sizeof(double));
   holder[0] = (size_t)output;
}

// context: [0]=generator
static void generator_close(VMContext& context) {
   const size_t word = APITools_GetIntValue(context, 0);
   APITOOLS_ARGS_OK;
   APITools_CloseHandle(context, GENERATOR_KIND, word);
}
