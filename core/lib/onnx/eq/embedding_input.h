#pragma once

//
// What a decoder that starts from embeddings needs: a picture's features held on this
// side of the boundary (API.Onnx.FeatureRows), and the embedding graph whose rows the
// features overwrite before the decoder reads them.
//
// Features are never carried to Objeck: a large picture is some thousands of rows of
// some thousands of numbers. Objeck gets their count and width and a handle.
//
// Nothing is compiled in for one model. The vision graph is run on whatever named
// tensors the caller gives, and the embedding graph is read from its own signature:
//
//   input_ids        INT64 [batch, sequence], required
//   image_features   FP32 or FP16 [rows, width], when declared: the graph puts the
//                    features in place itself
//   inputs_embeds    the output, FP32 or FP16 [batch, sequence, width] (or the only one)
//
// Without 'image_features', this code overwrites the embedding rows at the positions
// the caller names with the features, in order.
//
// The models come from a download, so what they declare and what they return are
// checked before they are used.
//
// Included by token_generator.h.
//

#include <cstring>
#include <memory>
#include <string>
#include <vector>

struct FeatureRowsState {
   std::vector<float> values;   // rows * width
   int64_t rows = 0;
   int64_t width = 0;
};

static constexpr HandleTable::Kind FEATURE_KIND = HandleKind("onnx.features");

static void release_feature_rows(size_t native) {
   delete (FeatureRowsState*)native;
}

// the largest block of features or embeddings made, in numbers
static const size_t MOST_EMBEDDING_NUMBERS = (size_t)1 << 28;

static bool is_embedding_type(ONNXTensorElementDataType type) {
   return type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT || type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16;
}

static size_t embedding_element_size(ONNXTensorElementDataType type) {
   return type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16 ? sizeof(uint16_t) : sizeof(float);
}

// 'count' numbers of a graph's FP32 or FP16 output, as floats
static void floats_from(const void* source, ONNXTensorElementDataType type, size_t count, float* target) {
   if(type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
      const uint16_t* from = reinterpret_cast<const uint16_t*>(source);
      for(size_t i = 0; i < count; ++i) {
         target[i] = half_to_float_u16(from[i]);
      }
   }
   else {
      std::memcpy(target, source, count * sizeof(float));
   }
}

// floats written as a graph's FP32 or FP16 input takes them
static void floats_to(const float* source, ONNXTensorElementDataType type, size_t count, void* target) {
   if(type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
      uint16_t* to = reinterpret_cast<uint16_t*>(target);
      for(size_t i = 0; i < count; ++i) {
         to[i] = f32_to_f16(source[i]);   // to the nearest, as numpy and the references round
      }
   }
   else {
      std::memcpy(target, source, count * sizeof(float));
   }
}

// The embedding graph, as its signature describes it
struct EmbedderGraph {
   Ort::Session* session = nullptr;   // retained in the session registry until release
   bool takes_features = false;
   ONNXTensorElementDataType feature_type = ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT;
   int64_t feature_width = 0;          // 0: the graph does not say
   std::string output;
   ONNXTensorElementDataType output_type = ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT;
   int64_t output_width = 0;           // 0: the graph does not say
};

// Reads what the embedding graph wants and gives. An empty result, or why it cannot be run.
static std::string read_embedder_graph(EmbedderGraph& embedder) {
   Ort::Session* session = embedder.session;
   Ort::AllocatorWithDefaultOptions allocator;
   bool has_ids = false;

   const size_t input_count = session->GetInputCount();
   for(size_t i = 0; i < input_count; ++i) {
      const std::string name = session->GetInputNameAllocated(i, allocator).get();
      Ort::TypeInfo info = session->GetInputTypeInfo(i);
      if(info.GetONNXType() != ONNX_TYPE_TENSOR) {
         return "the embedding graph's input '" + name + "' is not a tensor";
      }
      auto tensor = info.GetTensorTypeAndShapeInfo();
      const ONNXTensorElementDataType type = tensor.GetElementType();
      const std::vector<int64_t> shape = tensor.GetShape();
      if(name == "input_ids") {
         if(type != ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64 || shape.size() != 2) {
            return "the embedding graph's 'input_ids' is not INT64 [batch, sequence]";
         }
         if(shape[0] > 0 && shape[0] != 1) {
            return "the embedding graph has a fixed batch of " + std::to_string(shape[0]) + "; one sequence is run at a time";
         }
         has_ids = true;
      }
      else if(name == "image_features") {
         if(!is_embedding_type(type) || shape.size() != 2) {
            return "the embedding graph's 'image_features' is not FP32 or FP16 [rows, width]";
         }
         embedder.takes_features = true;
         embedder.feature_type = type;
         embedder.feature_width = shape[1] > 0 ? shape[1] : 0;
      }
      else {
         return "the embedding graph wants the input '" + name + "', which the generator does not supply";
      }
   }
   if(!has_ids) {
      return "the embedding graph has no 'input_ids' input";
   }

   const size_t output_count = session->GetOutputCount();
   for(size_t i = 0; i < output_count; ++i) {
      const std::string name = session->GetOutputNameAllocated(i, allocator).get();
      if(name == "inputs_embeds" || output_count == 1) {
         Ort::TypeInfo info = session->GetOutputTypeInfo(i);
         if(info.GetONNXType() != ONNX_TYPE_TENSOR) {
            return "the embedding graph's output '" + name + "' is not a tensor";
         }
         auto tensor = info.GetTensorTypeAndShapeInfo();
         if(!is_embedding_type(tensor.GetElementType()) || tensor.GetShape().size() != 3) {
            return "the embedding graph's output '" + name + "' is not FP32 or FP16 [batch, sequence, width]";
         }
         embedder.output = name;
         embedder.output_type = tensor.GetElementType();
         const std::vector<int64_t> shape = tensor.GetShape();
         embedder.output_width = shape[2] > 0 ? shape[2] : 0;
         return std::string();
      }
   }
   return "the embedding graph has no 'inputs_embeds' output";
}

// Runs the embedding graph on ids, and features for a graph that takes them (rows may be 0).
// 'rows' receives ids.size() * width numbers. An empty result, or why it failed.
static std::string run_embedder(const EmbedderGraph& embedder, std::vector<int64_t>& ids, const std::vector<float>& features,
                                int64_t feature_rows, int64_t feature_width, std::vector<float>& rows, int64_t& width) {
   Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);
   const int64_t count = (int64_t)ids.size();
   const int64_t ids_shape[] = { 1, count };

   std::vector<const char*> in_names;
   std::vector<Ort::Value> inputs;
   in_names.push_back("input_ids");
   inputs.push_back(Ort::Value::CreateTensor<int64_t>(memory, ids.data(), ids.size(), ids_shape, 2));

   // the features in the type the graph declares; the block outlives the run
   std::vector<uint8_t> block;
   int64_t features_shape[] = { 0, 0 };
   if(embedder.takes_features) {
      features_shape[0] = feature_rows;
      // with no features and a width the graph leaves open, the rows are as wide as its own:
      // a graph that joins the features to the token rows takes no other
      features_shape[1] = feature_width > 0 ? feature_width : (embedder.feature_width > 0 ? embedder.feature_width :
         (embedder.output_width > 0 ? embedder.output_width : 1));
      const size_t numbers = (size_t)(features_shape[0] * features_shape[1]);
      block.resize(numbers * embedding_element_size(embedder.feature_type));
      if(numbers) {
         floats_to(features.data(), embedder.feature_type, numbers, block.data());
      }
      block.reserve(1);
      in_names.push_back("image_features");
      inputs.push_back(Ort::Value::CreateTensor(memory, block.data(), block.size(), features_shape, 2, embedder.feature_type));
   }

   const char* out_names[] = { embedder.output.c_str() };
   std::vector<Ort::Value> outputs = embedder.session->Run(Ort::RunOptions{ nullptr }, in_names.data(), inputs.data(),
                                                           inputs.size(), out_names, 1);
   if(outputs.size() != 1 || !outputs[0].IsTensor()) {
      return "the embedding graph did not give its output";
   }
   auto info = outputs[0].GetTensorTypeAndShapeInfo();
   const std::vector<int64_t> shape = info.GetShape();
   if(info.GetElementType() != embedder.output_type || shape.size() != 3 || shape[0] != 1 || shape[1] != count ||
      shape[2] < 1 || shape[2] > 1048576 || (size_t)(shape[1] * shape[2]) > MOST_EMBEDDING_NUMBERS) {
      return "the embedding graph's output came back with a shape that is not [1, " + std::to_string(count) + ", width]";
   }
   width = shape[2];
   rows.resize((size_t)(count * width));
   floats_from(outputs[0].GetTensorRawData(), embedder.output_type, rows.size(), rows.data());
   return std::string();
}

// Runs a vision graph on named tensors and keeps one of its outputs, [..., rows, width],
// as features. 'output' empty takes the graph's only output. The input blocks are filled
// as Session->Run fills them.
static std::string run_feature_graph(VMContext& context, Ort::Session* session, const std::vector<std::wstring>& names,
                                     const int64_t* ranks, size_t tensor_count, const int64_t* dims, size_t dim_count,
                                     const double* data, size_t data_count, const std::wstring& output,
                                     FeatureRowsState& features) {
   if(names.size() != tensor_count || !tensor_count) {
      return "the vision graph's inputs and their names differ in number";
   }

   Ort::AllocatorWithDefaultOptions allocator;
   const size_t model_input_count = session->GetInputCount();
   std::vector<std::string> model_input_names(model_input_count);
   for(size_t i = 0; i < model_input_count; ++i) {
      model_input_names[i] = session->GetInputNameAllocated(i, allocator).get();
   }

   std::vector<std::vector<uint8_t>> blocks(tensor_count);
   std::vector<std::vector<int64_t>> shapes(tensor_count);
   std::vector<std::string> input_name_bytes(tensor_count);
   std::vector<Ort::Value> inputs;
   inputs.reserve(tensor_count);
   Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);

   size_t dim_at = 0;
   size_t data_at = 0;
   for(size_t i = 0; i < tensor_count; ++i) {
      input_name_bytes[i] = UnicodeToBytes(names[i]);
      size_t model_index = 0;
      while(model_index < model_input_count && model_input_names[model_index] != input_name_bytes[i]) {
         ++model_index;
      }
      if(model_index == model_input_count) {
         std::string wanted;
         for(size_t m = 0; m < model_input_count; ++m) {
            wanted += (m ? ", " : "") + model_input_names[m];
         }
         return "the vision graph has no input '" + input_name_bytes[i] + "'; it has " + wanted;
      }

      if(ranks[i] < 1 || dim_at + (size_t)ranks[i] > dim_count) {
         return "the vision graph's input '" + input_name_bytes[i] + "' has a shape that does not match";
      }
      size_t count = 1;
      for(int64_t d = 0; d < ranks[i]; ++d) {
         const int64_t extent = dims[dim_at + d];
         if(extent < 1 || (size_t)extent > MOST_EMBEDDING_NUMBERS / count) {
            return "the vision graph's input '" + input_name_bytes[i] + "' has a dimension that is out of range";
         }
         count *= (size_t)extent;
      }
      if(data_at + count > data_count) {
         return "the vision graph's inputs hold fewer numbers than their shapes";
      }

      Ort::TypeInfo info = session->GetInputTypeInfo(model_index);
      if(info.GetONNXType() != ONNX_TYPE_TENSOR) {
         return "the vision graph's input '" + input_name_bytes[i] + "' is not a tensor";
      }
      auto tensor = info.GetTensorTypeAndShapeInfo();
      const ONNXTensorElementDataType type = tensor.GetElementType();
      const std::vector<int64_t> declared = tensor.GetShape();
      bool fits = declared.size() == (size_t)ranks[i];
      for(size_t d = 0; fits && d < declared.size(); ++d) {
         fits = declared[d] <= 0 || declared[d] == dims[dim_at + d];
      }
      if(!fits) {
         std::string wanted;
         std::string given;
         for(size_t d = 0; d < declared.size(); ++d) {
            wanted += (d ? ", " : "") + std::to_string(declared[d]);
         }
         for(int64_t d = 0; d < ranks[i]; ++d) {
            given += (d ? ", " : "") + std::to_string(dims[dim_at + d]);
         }
         return "the vision graph's input '" + input_name_bytes[i] + "' takes [" + wanted + "] and the processor made [" + given + "]";
      }

      bool filled = false;
      {
         APITools_Parked parked(context);
         filled = fill_input_block(blocks[i], type, data + data_at, count, names[i]);
      }
      if(!filled) {
         return "the vision graph's input '" + input_name_bytes[i] + "' has an element type that is not supported";
      }
      shapes[i].assign(dims + dim_at, dims + dim_at + ranks[i]);
      inputs.push_back(Ort::Value::CreateTensor(memory, blocks[i].data(), blocks[i].size(), shapes[i].data(),
                                                shapes[i].size(), type));
      dim_at += (size_t)ranks[i];
      data_at += count;
   }
   if(tensor_count != model_input_count) {
      std::string wanted;
      for(size_t m = 0; m < model_input_count; ++m) {
         wanted += (m ? ", " : "") + model_input_names[m];
      }
      return "the vision graph has the inputs " + wanted + ", and the processor supplies " + std::to_string(tensor_count) + " of them";
   }

   std::string output_name = UnicodeToBytes(output);
   const size_t output_count = session->GetOutputCount();
   if(output_name.empty()) {
      if(output_count != 1) {
         return "the vision graph has more than one output, and none is named as its features";
      }
      output_name = session->GetOutputNameAllocated(0, allocator).get();
   }
   else {
      bool found = false;
      for(size_t i = 0; i < output_count && !found; ++i) {
         found = output_name == session->GetOutputNameAllocated(i, allocator).get();
      }
      if(!found) {
         return "the vision graph has no output '" + output_name + "'";
      }
   }

   std::vector<const char*> input_names(tensor_count);
   for(size_t i = 0; i < tensor_count; ++i) {
      input_names[i] = input_name_bytes[i].c_str();
   }
   const char* out_names[] = { output_name.c_str() };

   APITools_Parked parked(context);
   std::vector<Ort::Value> outputs = session->Run(Ort::RunOptions{ nullptr }, input_names.data(), inputs.data(),
                                                  inputs.size(), out_names, 1);
   if(outputs.size() != 1 || !outputs[0].IsTensor()) {
      return "the vision graph did not give its output";
   }
   auto info = outputs[0].GetTensorTypeAndShapeInfo();
   const std::vector<int64_t> shape = info.GetShape();
   const ONNXTensorElementDataType type = info.GetElementType();
   const size_t numbers = info.GetElementCount();
   if(!is_embedding_type(type)) {
      return "the vision graph's features are neither FP32 nor FP16";
   }
   if(shape.size() < 2 || shape.back() < 1 || !numbers || numbers > MOST_EMBEDDING_NUMBERS) {
      return "the vision graph's features are not [..., rows, width]";
   }
   features.width = shape.back();
   features.rows = (int64_t)(numbers / (size_t)features.width);
   features.values.resize(numbers);
   floats_from(outputs[0].GetTensorRawData(), type, numbers, features.values.data());
   return std::string();
}
