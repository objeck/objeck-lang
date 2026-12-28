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
// So does a session whose attention gives wrong results with a growing cache (DirectML's
// GroupQueryAttention, graph_scan.h).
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
// The model comes from a download, so what it declares and what it returns are checked
// before they are used.
//
// Included by onnx.cpp after common.h.
//

#include "phi3_sampling.h"
#include "embedding_input.h"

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
   bool keep_cache = true;            // false: run the whole sequence for every token

   // with an embedding graph: the decoder's inputs_embeds, and the rows made so far
   EmbedderGraph embedder;
   ONNXTensorElementDataType embeds_type = ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT;
   int64_t embeds_width = 0;          // 0: the graph does not say
   int64_t feature_width = 0;         // of the features the sequence started with, 0: none
   int64_t width = 0;                 // of the rows kept
   std::vector<uint8_t> embeds;       // in the decoder's type, a row for each of 'embedded' tokens
   int64_t embedded = 0;
};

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

      if(embedded && name == "inputs_embeds") {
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

static std::string step_token_generator(TokenGeneratorState& generator, int64_t& token) {
   const size_t cache_count = generator.past_names.size();
   const bool use_cache = cache_count > 0 && generator.keep_cache;
   const bool from_rows = generator.embedder.session != nullptr;
   const int64_t total = (int64_t)generator.tokens.size();
   const int64_t past = use_cache ? generator.cached : 0;
   const int64_t fed = total - past;
   if(fed < 1) {
      return "there is no token to run";
   }
   if(from_rows) {
      const std::string error = embed_new_tokens(generator);
      if(!error.empty()) {
         return error;
      }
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

   const size_t kept = use_cache ? cache_count : 0;
   std::vector<const char*> out_names;
   out_names.push_back("logits");
   for(size_t k = 0; k < kept; ++k) {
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
   for(size_t k = 0; k < kept; ++k) {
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
   for(size_t k = 0; k < kept; ++k) {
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

// The generator of both forms. 'embedder' is nullptr for a decoder that takes input_ids.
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
      // not the caller's choice where the cache would come out wrong
      SessionRecord record;
      keep_cache = keep_cache && !(registry_find(session, record) && record.growing_cache_wrong);
      generator->keep_cache = keep_cache;
      if(!has_seed) {
         std::random_device device;
         seed = (uint64_t)device() & 0xFFFFFFFFULL;
      }
      generator->seed = seed;
      generator->random.seed(seed);

      error = read_generator_graph(*generator, kv_heads, head_size);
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
            const bool use_cache = !generator->past_names.empty() && keep_cache;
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

// Whether the graph's output changes at the image positions of the features in 'group', and
// nowhere else, when those features' numbers change. 'group' 0 is every feature; b is the
// features whose index has bit b - 1. An empty result, or why it failed.
static std::string check_feature_group(const EmbedderGraph& embedder, std::vector<int64_t>& ids,
                                       const std::vector<float>& features, int64_t feature_rows, int64_t feature_width,
                                       const std::vector<int64_t>& positions, const std::vector<float>& rows, int64_t width,
                                       int group) {
   const auto wanted_feature = [group](int64_t i) { return !group || ((i >> (group - 1)) & 1); };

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
   const std::string error = check_feature_group(embedder, ids, features, feature_rows, feature_width, positions, rows,
                                                 width, 0);
   if(!error.empty() || holds_features(embedder, features, feature_width, positions, rows, width)) {
      return error;
   }
   // the graph changes the rows on the way: a run for each bit of a row's index says whose
   // row each position takes
   for(int bit = 0; (feature_rows - 1) >> bit; ++bit) {
      const std::string place = check_feature_group(embedder, ids, features, feature_rows, feature_width, positions, rows,
                                                    width, bit + 1);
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
         generator->cache.clear();
         generator->cached = 0;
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

   if(!error.empty()) {
      generator->started = false;   // the cache may be gone
      generator->cache.clear();
      generator->embeds.clear();
      generator->embedded = 0;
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
