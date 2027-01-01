/**
 * API.LocalModels' vision run: an image file's bytes to a model's outputs in one call.
 * The pixels and the input tensor never pass through the VM's memory, and the input is
 * made by the code libobjk_opencv uses for ImagePreprocessor (image_input.h), so the two
 * give the same numbers.
 */

#ifndef __VISION_RUN_H__
#define __VISION_RUN_H__

#include "../../opencv/image_input.h"

// The model's input made of 'pixels' (already placed: image_place), converted to the type the
// graph declares. An FP32 graph gets the tensor directly; the others by way of doubles, as
// Session->Run converts them.
static bool image_fill_block(std::vector<uint8_t>& block, const cv::Mat& pixels, const ImagePlan& plan,
                             ONNXTensorElementDataType elem_type, const std::wstring& name) {
   const size_t count = (size_t)pixels.rows * (size_t)pixels.cols * 3;
   if(elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
      block.resize(count * sizeof(float));
      image_tensor(pixels, plan.rgb, plan.planar, plan.scale, plan.mean, plan.deviation,
                   reinterpret_cast<float*>(block.data()));
      return true;
   }

   std::vector<double> numbers(count);
   image_tensor(pixels, plan.rgb, plan.planar, plan.scale, plan.mean, plan.deviation, numbers.data());
   return fill_input_block(block, elem_type, numbers.data(), count, name);
}

// Run a model on an image file's bytes.
//
//   0: out     API.Onnx.RunResult, or Nil
//   1: in      session      : Int
//   2: in      image        : Byte[]
//   3: in      settings     : Int[14]     the ImagePlan
//   4: in      factors      : Float[7]    scale, mean, std
//   5: in      alignment    : Float[]     empty; or ten numbers of where the model wants five
//                                         points, then ten per face of where they are
//   6: in      input_name   : String
//   7: in      output_names : String[]    empty => every output
//   8: in/out  placed       : Float[9]    the status (ImageStatus), then the geometry
//   9: in/out  region       : Float[6]    Nil, or the person whose part of the picture the model
//                                         is shown (image_person_region), of align_width x
//                                         align_height pixels
//  10: in      dataset      : Int         the dataset_index of a ViTPose++ graph, which takes
//                                         one beside the picture; or -1
//
// With alignment points the model is run once for each face, and the outputs, each of one
// row, are stacked: face by row.
static void image_run(VMContext& context) {
   APITools_SetObjectValue(context, 0, nullptr);

   APITOOLS_ARG(Ort::Session, session, SESSION_KIND, 1);
   APITOOLS_ARRAY(image_array, 2, APITOOLS_BYTE_ARRAY);
   APITOOLS_ARRAY(settings_array, 3, APITOOLS_INT_ARRAY);
   APITOOLS_ARRAY(factors_array, 4, APITOOLS_FLOAT_ARRAY);
   APITOOLS_ARRAY(alignment_array, 5, APITOOLS_FLOAT_ARRAY);
   APITOOLS_ARRAY(placed_array, 8, APITOOLS_FLOAT_ARRAY);
   APITOOLS_ARRAY(region_array, 9, APITOOLS_FLOAT_ARRAY);
   const wchar_t* name_arg = APITools_GetStringValue(context, 6);
   const std::vector<std::wstring> wanted_output_names = APITools_GetStringsValues(context, 7);
   const long long dataset = (long long)APITools_GetIntValue(context, 10);
   APITOOLS_ARGS_OK;

   if(!session) {
      std::wcerr << L">>> ONNX: run on a session that is not open. <<<" << std::endl;
      return;
   }
   if(!image_array || !settings_array || !factors_array || !placed_array || !name_arg ||
      APITools_GetArraySize(settings_array) != IMAGE_SETTINGS ||
      APITools_GetArraySize(factors_array) != IMAGE_FACTORS ||
      APITools_GetArraySize(placed_array) != IMAGE_PLACED) {
      std::wcerr << L">>> ONNX: an image run is short of an argument. <<<" << std::endl;
      return;
   }

   // Everything the VM holds is read before the thread parks. Arrays do not move; the
   // strings are copied.
   ImagePlan plan = {};
   image_read_plan(reinterpret_cast<const long long*>(settings_array + ARRAY_HEADER_OFFSET),
                   reinterpret_cast<const double*>(factors_array + ARRAY_HEADER_OFFSET), plan);
   std::vector<double> alignment;
   if(alignment_array) {
      const double* values = reinterpret_cast<const double*>(alignment_array + ARRAY_HEADER_OFFSET);
      alignment.assign(values, values + APITools_GetArraySize(alignment_array));
   }
   const size_t face_count = alignment.size() < 20 ? 0 : alignment.size() / 10 - 1;
   if(!alignment.empty() && (face_count == 0 || alignment.size() % 10 != 0 ||
      !image_size_ok(plan.align_width, plan.align_height))) {
      std::wcerr << L">>> ONNX: an image run's alignment points are not tens. <<<" << std::endl;
      return;
   }
   double region[IMAGE_REGION] = {};
   double* out_region = nullptr;
   if(region_array) {
      if(!alignment.empty() || APITools_GetArraySize(region_array) != IMAGE_REGION ||
         plan.align_width < 2 || plan.align_height < 2 || !image_size_ok(plan.align_width, plan.align_height)) {
         std::wcerr << L">>> ONNX: an image run's region is not one. <<<" << std::endl;
         return;
      }
      out_region = reinterpret_cast<double*>(region_array + ARRAY_HEADER_OFFSET);
      std::copy(out_region, out_region + IMAGE_REGION, region);
   }
   const std::wstring input_name = name_arg;
   const unsigned char* bytes = (const unsigned char*)APITools_GetArray(image_array);
   const size_t byte_count = APITools_GetArraySize(image_array);
   double* out_placed = reinterpret_cast<double*>(placed_array + ARRAY_HEADER_OFFSET);

   ImagePlaced placed = {};
   std::vector<std::wstring> out_names, out_types;
   std::vector<std::vector<int64_t>> out_shapes;
   std::vector<std::vector<double>> out_data;

   try {
      Ort::AllocatorWithDefaultOptions allocator;
      const std::string input_bytes = UnicodeToBytes(input_name);

      // the type the graph declares for its input
      const size_t model_input_count = session->GetInputCount();
      size_t model_index = model_input_count;
      for(size_t i = 0; i < model_input_count && model_index == model_input_count; ++i) {
         Ort::AllocatedStringPtr name = session->GetInputNameAllocated(i, allocator);
         if(input_bytes == name.get()) {
            model_index = i;
         }
      }
      if(model_index == model_input_count) {
         std::wcerr << L">>> ONNX: the model has no input named '" << input_name << L"'. <<<" << std::endl;
         return;
      }
      Ort::TypeInfo type_info = session->GetInputTypeInfo(model_index);
      if(type_info.GetONNXType() != ONNX_TYPE_TENSOR) {
         std::wcerr << L">>> ONNX: input '" << input_name << L"' is not a tensor. <<<" << std::endl;
         return;
      }
      const ONNXTensorElementDataType elem_type = type_info.GetTensorTypeAndShapeInfo().GetElementType();

      // whether the dataset's number is fed too
      bool numbered = false;
      for(size_t i = 0; i < model_input_count && dataset >= 0 && !numbered; ++i) {
         Ort::AllocatedStringPtr name = session->GetInputNameAllocated(i, allocator);
         numbered = std::string(name.get()) == "dataset_index";
      }

      std::vector<std::string> output_name_bytes;
      if(wanted_output_names.empty()) {
         const size_t model_output_count = session->GetOutputCount();
         for(size_t i = 0; i < model_output_count; ++i) {
            Ort::AllocatedStringPtr name = session->GetOutputNameAllocated(i, allocator);
            output_name_bytes.push_back(name.get());
         }
      }
      else {
         for(size_t i = 0; i < wanted_output_names.size(); ++i) {
            output_name_bytes.push_back(UnicodeToBytes(wanted_output_names[i]));
         }
      }
      if(output_name_bytes.empty()) {
         std::wcerr << L">>> ONNX: the model reports no outputs. <<<" << std::endl;
         return;
      }
      std::vector<const char*> output_name_ptrs(output_name_bytes.size());
      for(size_t i = 0; i < output_name_bytes.size(); ++i) {
         output_name_ptrs[i] = output_name_bytes[i].c_str();
         out_names.push_back(BytesToUnicode(output_name_bytes[i]));
      }
      const char* input_name_ptr = input_bytes.c_str();
      out_types.resize(output_name_bytes.size());
      out_shapes.resize(output_name_bytes.size());
      out_data.resize(output_name_bytes.size());

      {
         // Nothing the VM manages is touched in here (APITools_Parked): the image's bytes
         // are an array, which does not move, and everything else is native.
         APITools_Parked parked(context);

         cv::Mat decoded = image_decode(bytes, byte_count);
         if(decoded.empty()) {
            placed.status = IMAGE_NOT_READ;
         }

         if(out_region && placed.status == IMAGE_OK) {
            // the person's part of the picture is the picture the input is made of
            image_person_region(region, decoded.cols, decoded.rows, plan.align_width, plan.align_height);
            cv::Mat sampled;
            if(sample_region(decoded, sampled, region[0], region[1], region[2], region[3], (int)plan.align_width,
                             (int)plan.align_height)) {
               decoded = sampled;
            }
            else {
               placed.status = IMAGE_NOT_SAMPLED;
            }
         }

         Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);
         const size_t runs = face_count == 0 ? 1 : face_count;
         std::vector<uint8_t> block;
         for(size_t run = 0; run < runs && placed.status == IMAGE_OK; ++run) {
            cv::Mat pixels = decoded;
            if(face_count > 0) {
               cv::Mat aligned;
               if(!align_points(decoded, alignment.data() + 10 * (run + 1), alignment.data(), 5,
                                (int)plan.align_width, (int)plan.align_height, aligned)) {
                  placed.status = IMAGE_NOT_ALIGNED;
                  break;
               }
               pixels = aligned;
            }
            image_place(pixels, plan, placed);
            if(placed.status != IMAGE_OK) {
               break;
            }
            if(!image_fill_block(block, pixels, plan, elem_type, input_name)) {
               placed.status = IMAGE_NO_TENSOR;
               break;
            }

            std::vector<int64_t> shape = { 1, 3, placed.height, placed.width };
            if(!plan.planar) {
               shape = { 1, placed.height, placed.width, 3 };
            }
            Ort::Value input = Ort::Value::CreateTensor(memory, block.data(), block.size(), shape.data(),
                                                        shape.size(), elem_type);
            std::vector<Ort::Value> outputs;
            if(numbered) {
               int64_t number = dataset;
               const int64_t one = 1;
               const char* names[] = { input_name_ptr, "dataset_index" };
               Ort::Value inputs[] = { std::move(input), Ort::Value::CreateTensor<int64_t>(memory, &number, 1, &one, 1) };
               outputs = session->Run(Ort::RunOptions{ nullptr }, names, inputs, 2, output_name_ptrs.data(),
                                      output_name_ptrs.size());
            }
            else {
               outputs = session->Run(Ort::RunOptions{ nullptr }, &input_name_ptr, &input, 1, output_name_ptrs.data(),
                                      output_name_ptrs.size());
            }

            for(size_t i = 0; i < outputs.size() && placed.status == IMAGE_OK; ++i) {
               if(!outputs[i].IsTensor()) {
                  std::wcerr << L">>> ONNX: output '" << out_names[i] << L"' is not a tensor. <<<" << std::endl;
                  placed.status = IMAGE_NOT_RUN;
                  break;
               }
               const Ort::TensorTypeAndShapeInfo info = outputs[i].GetTensorTypeAndShapeInfo();
               std::vector<int64_t> made = info.GetShape();
               const size_t count = info.GetElementCount();
               if(face_count > 0) {
                  // a vector with no batch dimension is one row
                  if(made.size() == 1) {
                     made.insert(made.begin(), 1);
                  }
                  // one row a face, stacked
                  if(made.empty() || made[0] != 1 || (run > 0 && (made.size() != out_shapes[i].size() ||
                     !std::equal(made.begin() + 1, made.end(), out_shapes[i].begin() + 1)))) {
                     std::wcerr << L">>> ONNX: output '" << out_names[i]
                                << L"' is not one row for one image. <<<" << std::endl;
                     placed.status = IMAGE_NOT_RUN;
                     break;
                  }
                  made[0] = (int64_t)(run + 1);
               }
               out_types[i] = elem_type_name(info.GetElementType());
               out_shapes[i] = std::move(made);
               const size_t at = out_data[i].size();
               out_data[i].resize(at + count);
               if(!read_output_block(outputs[i], info.GetElementType(), out_data[i].data() + at, count, out_names[i])) {
                  placed.status = IMAGE_NOT_RUN;
               }
            }
         }
      }
   }
   catch(const std::exception& e) {
      std::wcerr << L">>> ONNX: run failed: " << BytesToUnicode(e.what()) << L" <<<" << std::endl;
      placed.status = IMAGE_NOT_RUN;
   }

   image_write_placed(placed, out_placed);
   if(placed.status != IMAGE_OK) {
      return;
   }
   if(out_region) {
      std::copy(region, region + IMAGE_REGION, out_region);
   }

   std::vector<int64_t> out_ranks, out_dims;
   size_t total = 0;
   for(size_t i = 0; i < out_shapes.size(); ++i) {
      out_ranks.push_back((int64_t)out_shapes[i].size());
      out_dims.insert(out_dims.end(), out_shapes[i].begin(), out_shapes[i].end());
      total += out_data[i].size();
   }

   size_t* data_array = APITools_MakeFloatArray(context, total);
   double* data = reinterpret_cast<double*>(data_array + ARRAY_HEADER_OFFSET);
   for(size_t i = 0; i < out_data.size(); ++i) {
      if(!out_data[i].empty()) {
         std::memcpy(data, out_data[i].data(), out_data[i].size() * sizeof(double));
         data += out_data[i].size();
      }
   }

   size_t* names_array = make_string_array(context, out_names);
   size_t* types_array = make_string_array(context, out_types);
   size_t* ranks_array = make_int_array(context, out_ranks);
   size_t* dims_array = make_int_array(context, out_dims);

   size_t* result_obj = APITools_CreateObject(context, L"API.Onnx.RunResult");
   result_obj[0] = (size_t)names_array;
   result_obj[1] = (size_t)types_array;
   result_obj[2] = (size_t)ranks_array;
   result_obj[3] = (size_t)dims_array;
   result_obj[4] = (size_t)data_array;

   APITools_SetObjectValue(context, 0, result_obj);
}

#endif
