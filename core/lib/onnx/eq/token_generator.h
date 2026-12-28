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
// The model comes from a download, so what it declares and what it returns are checked
// before they are used.
//
// Included by onnx.cpp after common.h.
//

#include "phi3_sampling.h"

#include <memory>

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
};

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
         if(name == "input_ids") {
            has_ids = true;
         }
         else if(name == "attention_mask") {
            generator.has_mask = true;
         }
         else {
            generator.has_positions = true;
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
            return "the graph's KV cache '" + name + "' has a fixed length, which is not supported";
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

// One forward pass over what the cache does not hold yet, and the token chosen from
// its last logits. An empty result, or why it failed. Touches nothing of the VM's, so
// the calling thread can be parked.
static std::string step_token_generator(TokenGeneratorState& generator, int64_t& token) {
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
   if(outputs.size() != out_names.size() || !outputs[0].IsTensor()) {
      return "the graph did not give its outputs";
   }

   // the logits of the last position
   auto info = outputs[0].GetTensorTypeAndShapeInfo();
   const std::vector<int64_t> shape = info.GetShape();
   const ONNXTensorElementDataType type = info.GetElementType();
   if(shape.size() != 3 || shape[0] != 1 || (shape[1] != fed && shape[1] != 1) || shape[2] < 1 ||
      shape[2] > (int64_t)INT32_MAX) {
      return "the graph's 'logits' came back with a shape that is not [1, sequence, vocabulary] or [1, 1, vocabulary]";
   }
   const size_t vocabulary = (size_t)shape[2];
   const size_t offset = (size_t)(shape[1] - 1) * vocabulary;
   std::vector<float> logits(vocabulary);
   if(type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
      const float* data = outputs[0].GetTensorData<float>() + offset;
      std::copy(data, data + vocabulary, logits.begin());
   }
   else if(type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
      const uint16_t* data = reinterpret_cast<const uint16_t*>(outputs[0].GetTensorRawData()) + offset;
      for(size_t i = 0; i < vocabulary; ++i) {
         logits[i] = half_to_float_u16(data[i]);
      }
   }
   else {
      return "the graph's 'logits' came back as neither FP32 nor FP16";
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
   // a graph or provider that has gone wrong: the token chosen among the scores that are left
   // means nothing, and a stop token would end an empty reply as if it were finished
   // +Inf is such a score too: it would be taken over every other, so a stop token with it
   // ends an empty reply. -Inf is a token that is masked off
   if(std::any_of(logits.begin(), logits.end(), [](float logit) { return std::isnan(logit) || (std::isinf(logit) && logit > 0.0f); })) {
      return "the model gave a logit that is not a number (NaN or +Inf)";
   }
   generator.tokens.push_back(token);
   return std::string();
}

static void generator_error(VMContext& context, const std::string& message) {
   APITools_SetStringValue(context, 1, BytesToUnicode(message));
}

// context: [0]=out handle (0 on failure), [1]=out error, [2]=session, [3]=kv_heads,
// [4]=head_size, [5]=temperature, [6]=top_k, [7]=top_p, [8]=repetition_penalty,
// [9]=seed, [10]=whether [9] is set, [11]=out the seed used, [12]=out 1 with a KV cache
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

      error = read_generator_graph(*generator, kv_heads, head_size);
      if(error.empty()) {
         if(!registry_retain(session)) {
            error = "the session is closing";
         }
         else {
            const bool use_cache = !generator->past_names.empty();
            const size_t handle = APITools_OpenHandle(GENERATOR_KIND, generator.release(), release_token_generator);
            APITools_SetIntValue(context, 0, handle);
            APITools_SetIntValue(context, 11, (size_t)seed);
            APITools_SetIntValue(context, 12, use_cache ? 1 : 0);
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
