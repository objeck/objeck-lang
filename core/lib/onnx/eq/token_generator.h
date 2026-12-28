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
//                                      present.<name> output for each
//   logits                             FP32 or FP16 [1, n, vocabulary] or, for a graph that
//                                      gives the last position only, [1, 1, vocabulary]; required
//
// Any other input is refused by name. A graph with no past_key_values inputs has the
// whole sequence run again for each token.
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
//     setting that fixes it (kv_buffer.h). A session told that its graph needs the buffer
//     (kv_share_required) and given none (kv_share_buffer 0) is refused there too.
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

#include <cstdint>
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
};

// the most tokens a KV buffer written in place is ever made for
static constexpr int64_t MOST_SHARED_ROWS = 1 << 22;

static constexpr HandleTable::Kind GENERATOR_KIND = HandleKind("onnx.generator");

static void release_token_generator(size_t native) {
   TokenGeneratorState* generator = (TokenGeneratorState*)native;
   Ort::Session* session = generator->session;
   delete generator;   // the cache goes first: its memory is the session's
   registry_release(session);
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

   const size_t input_count = session->GetInputCount();
   for(size_t i = 0; i < input_count; ++i) {
      const std::string name = session->GetInputNameAllocated(i, allocator).get();
      Ort::TypeInfo info = session->GetInputTypeInfo(i);
      ONNXTensorElementDataType type;
      std::vector<int64_t> shape;
      if(!tensor_signature(info, type, shape)) {
         return "the graph's input '" + name + "' is not a tensor";
      }

      if(name == "input_ids" || name == "attention_mask" || name == "position_ids") {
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
      else {
         return "the graph wants the input '" + name + "', which the generator does not supply";
      }
   }
   if(!has_ids) {
      return "the graph has no 'input_ids' input, so it is not a text decoder this generator runs";
   }
   if(generator.past_names.empty()) {
      generator.shared = false;   // there is no cache to write in place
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

// Makes the buffers of a KV cache written in place, each of [1, heads, rows, size]. An empty
// result, or why not. Nothing of the generator is changed.
static std::string make_shared_buffers(TokenGeneratorState& generator, int64_t rows, std::vector<SharedKvTensor>& made) {
   const size_t count = generator.past_names.size();
   // on DirectML a cache that grows is no way out: such a graph writes wrong tokens with one
   const std::string no_memory = "there is no memory for a KV buffer of " + std::to_string(rows) + " tokens; " +
      (generator.on_device ? "ask for fewer with the session's kv_share_buffer setting"
                           : "set the session's kv_share_buffer to 0 for a cache that grows");
   std::vector<SharedKvTensor> buffers(count);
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
   if(!generator.buffers.empty() && (generator.fixed_length > 0 ? generator.rows == wanted : generator.rows >= wanted)) {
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

// The logits of the last position of a run that was fed so many tokens. An empty result, or
// why they are not what a decoder gives.
static std::string read_last_logits(Ort::Value& value, int64_t fed, std::vector<float>& logits) {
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
   const size_t offset = (size_t)(shape[1] - 1) * vocabulary;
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

// Whether a run wrote outside a buffer: empty, or which. The buffers are then given up, so
// that the next sequence starts on new ones instead of failing on this damage again.
static std::string shared_overrun(TokenGeneratorState& generator) {
   for(size_t k = 0; k < generator.buffers.size(); ++k) {
      if(!generator.buffers[k].guards_whole()) {
         const std::string error = "the graph wrote outside the KV buffer of '" + generator.past_names[k] + "'";
         generator.buffers.clear();
         generator.rows = 0;
         generator.cached = 0;
         return error;
      }
   }
   return std::string();
}

// One run of a graph whose KV cache is written in place: the tokens [first, first + count)
// of the sequence, after which the buffers hold first + count tokens. The caller has made
// sure that many fit. An empty result and the last position's logits, or why it failed.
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

   // The guard bytes are read after every run, one that failed too: a run can write and then
   // fail. Buffers written past are not used again, and neither is their memory.
   std::string failed;
   try {
      generator.session->Run(Ort::RunOptions{ nullptr }, binding);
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

// step_token_generator for a KV cache written in place
static std::string step_shared(TokenGeneratorState& generator, int64_t& token) {
   const int64_t total = (int64_t)generator.tokens.size();
   if(total - generator.cached < 1) {
      return "there is no token to run";
   }

   std::vector<float> logits;
   while(generator.cached < total) {
      const int64_t count = generator.one_token ? 1 : total - generator.cached;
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

   token = choose_token(logits, generator.tokens, generator.sampling, generator.random);
   if(token < 0) {
      return "the model gave no logit that is a number";
   }
   generator.tokens.push_back(token);
   return std::string();
}

// One forward pass over what the cache does not hold yet, and the token chosen from
// its last logits. An empty result, or why it failed. Touches nothing of the VM's, so
// the calling thread can be parked.
static std::string step_token_generator(TokenGeneratorState& generator, int64_t& token) {
   if(generator.shared) {
      return step_shared(generator, token);
   }
   const size_t cache_count = generator.past_names.size();
   const bool use_cache = cache_count > 0;
   const int64_t total = (int64_t)generator.tokens.size();
   const int64_t past = use_cache ? generator.cached : 0;
   const int64_t fed = total - past;
   if(fed < 1) {
      return "there is no token to run";
   }

   Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);

   std::vector<int64_t> ids(generator.tokens.begin() + (size_t)past, generator.tokens.end());
   std::vector<int64_t> mask;
   std::vector<int64_t> positions;
   bool branch = past > 0;
   const int64_t ids_shape[] = { 1, fed };
   const int64_t mask_shape[] = { 1, total };
   const int64_t branch_shape[] = { 1 };

   std::vector<const char*> in_names;
   std::vector<Ort::Value> inputs;
   in_names.push_back("input_ids");
   inputs.push_back(Ort::Value::CreateTensor<int64_t>(memory, ids.data(), ids.size(), ids_shape, 2));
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
   for(size_t k = 0; k < cache_count; ++k) {
      in_names.push_back(generator.past_names[k].c_str());
      if(past > 0) {
         inputs.push_back(std::move(generator.cache[k]));
      }
      else {
         const int64_t empty_shape[] = { 1, generator.past_heads[k], 0, generator.past_sizes[k] };
         inputs.push_back(Ort::Value::CreateTensor(memory, (void*)nullptr, 0, empty_shape, 4, generator.past_types[k]));
      }
   }

   std::vector<const char*> out_names;
   out_names.push_back("logits");
   for(size_t k = 0; k < cache_count; ++k) {
      out_names.push_back(generator.present_names[k].c_str());
   }

   std::vector<Ort::Value> outputs = generator.session->Run(Ort::RunOptions{ nullptr }, in_names.data(), inputs.data(),
                                                            inputs.size(), out_names.data(), out_names.size());
   if(outputs.size() != out_names.size()) {
      return "the graph did not give its outputs";
   }

   // the logits of the last position
   std::vector<float> logits;
   const std::string unread = read_last_logits(outputs[0], fed, logits);
   if(!unread.empty()) {
      return unread;
   }

   // the cache for the next pass
   for(size_t k = 0; k < cache_count; ++k) {
      Ort::Value& value = outputs[k + 1];
      if(!value.IsTensor()) {
         return "the graph's output '" + generator.present_names[k] + "' is not a tensor";
      }
      auto present = value.GetTensorTypeAndShapeInfo();
      const std::vector<int64_t> present_shape = present.GetShape();
      if(present.GetElementType() != generator.past_types[k] || present_shape.size() != 4 || present_shape[0] != 1 ||
         present_shape[1] != generator.past_heads[k] || present_shape[2] != total ||
         present_shape[3] != generator.past_sizes[k]) {
         return "the graph's output '" + generator.present_names[k] + "' does not hold the cache of " +
            std::to_string(total) + " tokens";
      }
   }
   generator.cache.clear();
   for(size_t k = 0; k < cache_count; ++k) {
      generator.cache.push_back(std::move(outputs[k + 1]));
   }
   generator.cached = use_cache ? total : 0;

   token = choose_token(logits, generator.tokens, generator.sampling, generator.random);
   if(token < 0) {
      return "the model gave no logit that is a number";
   }
   generator.tokens.push_back(token);
   return std::string();
}

static void generator_error(VMContext& context, const std::string& message) {
   APITools_SetStringValue(context, 1, BytesToUnicode(message));
}

// context: [0]=out handle (0 on failure), [1]=out error, [2]=session, [3]=kv_heads,
// [4]=head_size, [5]=temperature, [6]=top_k, [7]=top_p, [8]=repetition_penalty,
// [9]=seed, [10]=whether [9] is set, [11]=out the seed used, [12]=out 1 with a KV cache,
// [13]=out 1 when that cache is written in place
static void generator_new(VMContext& context) {
   APITools_SetIntValue(context, 0, 0);

   APITOOLS_ARG(Ort::Session, session, SESSION_KIND, 2);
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
      if(!has_seed) {
         std::random_device device;
         seed = (uint64_t)device() & 0xFFFFFFFFULL;
      }
      generator->seed = seed;
      generator->random.seed(seed);

      // whether the session was opened for a KV buffer written in place
      SessionRecord record;
      const bool known = registry_find(session, record);
      if(known && record.kv_share_buffer > 0) {
         generator->shared = true;
         generator->on_device = record.ep == "dml";
         generator->device_id = record.device_id;
      }

      // A graph said to need its KV buffer written in place (kv_share_required) is not run
      // with a cache that grows on DirectML: it would write wrong tokens and report nothing.
      if(known && record.kv_share_required && record.ep == "dml" && !generator->shared) {
         error = "the graph needs its KV buffer written in place (genai_config.json's past_present_share_buffer), "
            "and on DirectML a cache that grows gives it wrong tokens: a kv_share_buffer of 0 is for the \"cpu\" "
            "provider only. Set kv_share_buffer to the tokens the buffer holds; a model folder's own decoder is "
            "given its context length when the setting is left out";
      }
      else {
         error = read_generator_graph(*generator, kv_heads, head_size);
      }
      if(error.empty()) {
         if(!registry_retain(session)) {
            error = "the session is closing";
         }
         else {
            const bool use_cache = !generator->past_names.empty();
            const bool shared = generator->shared;
            const size_t handle = APITools_OpenHandle(GENERATOR_KIND, generator.release(), release_token_generator);
            APITools_SetIntValue(context, 0, handle);
            APITools_SetIntValue(context, 11, (size_t)seed);
            APITools_SetIntValue(context, 12, use_cache ? 1 : 0);
            APITools_SetIntValue(context, 13, shared ? 1 : 0);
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
         generator->cache.clear();
         generator->cached = 0;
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

   if(!error.empty()) {
      generator->started = false;   // the cache may be gone
      generator->cache.clear();
      generator_error(context, error);
      return;
   }
   APITools_SetIntValue(context, 0, (size_t)token);
}

// context: [0]=generator
static void generator_close(VMContext& context) {
   const size_t word = APITools_GetIntValue(context, 0);
   APITOOLS_ARGS_OK;
   APITools_CloseHandle(context, GENERATOR_KIND, word);
}
