#pragma once

#include "../../../vm/lib_api.h"

#if _WIN32
#define NOMINMAX
#endif 

#include <iostream>
#include <fstream>
#include <random>
#include <filesystem>
#include <cmath>
#include <algorithm>
#include <numeric>
#include <iomanip>
#include <sstream>
#include <mutex>
#include <limits>
#include <cstdlib>
#include <string>

#include <opencv2/opencv.hpp>

// OpenCV 5 split geometry out of imgproc/calib3d into opencv2/geometry/{2d,3d}.hpp,
// and opencv.hpp does NOT pull either in. approxPolyDP and contourArea live in
// 2d.hpp; estimateAffinePartial2D and the LMEDS enum in 3d.hpp.
//
// Nothing was renamed and nothing left namespace cv -- the CHANGELOG entry for
// #804 says these "moved out of cv::", which is not what happened; two headers
// simply stopped being included by the umbrella one. That matters, because the
// response at the time was to pin Homebrew to opencv@4 on CI and in
// release-build, and the actual fix is this include. MSYS2 has no opencv@4 to
// pin to, which is how it surfaced again.
#if defined(CV_VERSION_MAJOR) && CV_VERSION_MAJOR >= 5
#include <opencv2/geometry/2d.hpp>
#include <opencv2/geometry/3d.hpp>
#endif
#include <onnxruntime_cxx_api.h>

#include "scrfd_decode.h"
#include "../../opencv/image_input.h"
#include "session_registry.h"

// ONNX Runtime's global state -- its thread pools, its logging manager, and on
// macOS the CoreML provider's hooks into the Objective-C runtime -- is owned by
// Ort::Env. A std::unique_ptr here ran that teardown from a static destructor,
// i.e. after main returned and while every other image in the process was
// finalizing too. On macOS that aborts:
//
//   libc++abi: terminating due to uncaught exception of type
//   std::system_error: mutex lock failed: Invalid argument
//
// The abort lands after the program has printed its output and returned 0, so
// it reads as a passing run that nevertheless exits 134 -- which is exactly how
// onnx_runtime_test failed on macos-arm64 while passing on linux-x64.
//
// A raw pointer has no static destructor, so the Env is simply leaked at
// process exit. The process is being torn down anyway; nothing is reclaimed
// that the kernel would not reclaim.
//
// The Env is created lazily by get_env() under a mutex: Objeck threads may race
// to create the first session, and a bare check-then-new would build two Envs
// and leak one. It is NEVER deleted, not even by unload_lib: Ort::Session objects
// the VM still holds reference it, and freeing it underneath them is a
// use-after-free. A later load_lib simply reuses the same Env.
static Ort::Env* env = nullptr;
static std::mutex env_mutex;

// Official ONNX Runtime builds can send telemetry to Microsoft, on by default (1.30, which
// the macOS package takes from Homebrew, uploads over HTTPS and has aborted at exit doing
// it). A program that runs a local model has not asked for that, so it is turned off;
// ORT_DISABLE_TELEMETRY=0 in the environment keeps it. The variable has to be set before
// the Env is made, and child processes started later inherit it.
static bool telemetry_off() {
#ifdef _WIN32
   // getenv is an error in the Windows ARM64 build. The size counts the terminator, and is 0
   // when the variable is not set; a value too long for the buffer is not "0".
   char asked[8] = {};
   size_t size = 0;
   getenv_s(&size, asked, sizeof(asked), "ORT_DISABLE_TELEMETRY");
   if(size > 0) {
      return std::string(asked) != "0";
   }
   _putenv_s("ORT_DISABLE_TELEMETRY", "1");
#else
   const char* asked = std::getenv("ORT_DISABLE_TELEMETRY");
   if(asked) {
      return std::string(asked) != "0";
   }
   setenv("ORT_DISABLE_TELEMETRY", "1", 0);
#endif
   return true;
}

static Ort::Env* get_env() {
   std::lock_guard<std::mutex> guard(env_mutex);
   if(!env) {
      const bool off = telemetry_off();
      env = new Ort::Env(ORT_LOGGING_LEVEL_WARNING, "onnx");
      if(off) {
         env->DisableTelemetryEvents();
      }
   }
   return env;
}

//
// Reporting utilities
//

// Formats a tokens/second rate. Kept in a local stream because std::fixed and
// std::setprecision are sticky: applied to a shared stream they would outlive
// this call and leave every float printed afterwards in fixed notation at one
// decimal. Nothing on the Objeck side clears that -- StdOutFloatPer sets the
// stream's precision but never its floatfield.
static inline std::wstring format_rate(double value) {
   std::wostringstream buffer;
   buffer << std::fixed << std::setprecision(1) << value;
   return buffer.str();
}

//
// FP16 conversion utilities
//

// Converts a double to a small IEEE-style binary float (1 sign bit, ebits exponent
// bits, mbits mantissa bits), rounding to nearest, ties to even, straight from the
// double: going through a float first would round twice. This is the one routine for
// IEEE binary16 (5, 10) and bfloat16 (8, 7).
//
//   - overflow, including a value that rounds up past the largest finite one, is
//     infinity with the sign kept (65520 is the first double that becomes +Inf in
//     binary16; 65519.99 is still 65504),
//   - a result below the normal range is a subnormal, rounded the same way, and one
//     below half the smallest subnormal is a signed zero (so -0.0 stays -0.0),
//   - a NaN stays a NaN: the top payload bits are kept and the quiet bit is set, so
//     it can never collapse to an infinity.
//
// The result carries bits in the low (1 + ebits + mbits) bits.
static inline uint32_t double_to_small_float(double d, int ebits, int mbits) {
   const int bias = (1 << (ebits - 1)) - 1;
   const uint32_t emax = (1u << ebits) - 1;

   uint64_t x;
   std::memcpy(&x, &d, sizeof(x));
   const uint32_t sign = (uint32_t)(x >> 63) << (ebits + mbits);
   const int exp64 = (int)((x >> 52) & 0x7FF);
   const uint64_t mant = x & 0xFFFFFFFFFFFFFULL;

   if(exp64 == 0x7FF) {
      if(mant) {
         const uint32_t payload = (uint32_t)(mant >> (52 - mbits)) | (1u << (mbits - 1));
         return sign | (emax << mbits) | payload;
      }
      return sign | (emax << mbits);
   }
   if(exp64 == 0) {
      return sign;   // zero, or a double subnormal: far below the smallest of either format
   }

   const int e = exp64 - 1023 + bias;
   if(e >= (int)emax) {
      return sign | (emax << mbits);
   }

   // the 53-bit significand with its implicit bit, shifted down to mbits (+ 1 implicit)
   const uint64_t significand = mant | (1ULL << 52);
   int shift = 52 - mbits;
   uint64_t base_exponent = 0;
   if(e > 0) {
      base_exponent = (uint64_t)(e - 1);   // the implicit bit of q below adds the missing one
   }
   else {
      shift += 1 - e;
      if(shift > 63) {
         return sign;
      }
   }

   uint64_t q = significand >> shift;
   const uint64_t remainder = significand & ((1ULL << shift) - 1);
   const uint64_t halfway = 1ULL << (shift - 1);
   if(remainder > halfway || (remainder == halfway && (q & 1))) {
      q++;
   }

   const uint64_t bits = (base_exponent << mbits) + q;
   if(bits >= ((uint64_t)emax << mbits)) {
      return sign | (emax << mbits);
   }
   return sign | (uint32_t)bits;
}

// IEEE-754 binary16 from a double or a float, round-to-nearest-even
static inline uint16_t f64_to_f16(double d) {
   return (uint16_t)double_to_small_float(d, 5, 10);
}

static inline uint16_t f32_to_f16(float f) {
   return f64_to_f16((double)f);
}

// bfloat16 (the top half of a float32, with its own rounding) from a double
static inline uint16_t f64_to_bf16(double d) {
   return (uint16_t)double_to_small_float(d, 8, 7);
}

static inline float bf16_to_float_u16(uint16_t b) {
   const uint32_t x = (uint32_t)b << 16;
   float out;
   std::memcpy(&out, &x, sizeof(out));
   return out;
}

// IEEE 754 half-precision float16 -> float32 converter
static inline float half_to_float_u16(uint16_t h) {
   uint32_t sign = (uint32_t)(h & 0x8000u) << 16;
   uint32_t exp  = (uint32_t)(h & 0x7C00u) >> 10;
   uint32_t mant = (uint32_t)(h & 0x03FFu);

   uint32_t f;
   if(exp == 0) {
      if(mant == 0) {
         f = sign; // zero
      }
      else {
         // Subnormal: shift the mantissa up until the implicit bit appears,
         // dropping the exponent once per shift. Signed because the smallest
         // half (mant == 1) needs ten shifts and lands at -9; the unsigned
         // wraparound this replaces reached the same bits modulo 2^32, but
         // only by relying on that wrap.
         int32_t sub_exp = 1;
         while((mant & 0x0400u) == 0) { mant <<= 1; sub_exp--; }
         mant &= 0x03FFu;
         uint32_t exp_f = (uint32_t)(sub_exp + (127 - 15)) << 23;
         uint32_t mant_f = mant << 13;
         f = sign | exp_f | mant_f;
      }
   }
   else if(exp == 0x1F) {
      // Inf/NaN
      uint32_t exp_f = 0xFFu << 23;
      uint32_t mant_f = mant ? (mant << 13) : 0;
      f = sign | exp_f | mant_f;
   }
   else {
      uint32_t exp_f = (exp + (127 - 15)) << 23;
      uint32_t mant_f = mant << 13;
      f = sign | exp_f | mant_f;
   }

   float out;
   std::memcpy(&out, &f, sizeof(out));
   return out;
}

// The deprecated sessions refuse an output by throwing this, which each of them reports
static Ort::Exception output_refused(const char* reason) {
   return Ort::Exception(std::string(reason), ORT_INVALID_ARGUMENT);
}

// Refuses numbers no working export gives. NaN and +Infinity would be read as a class, a place or an
// embedding that means nothing. -Infinity is let pass where the numbers are logits or heatmap values
// ('negative_infinity'), which softmax and a maximum read as 'never'.
static void require_numbers(const float* data, size_t count, bool negative_infinity) {
   for(size_t i = 0; i < count; ++i) {
      if(std::isfinite(data[i]) || (negative_infinity && std::isinf(data[i]) && data[i] < 0.0f)) {
         continue;
      }
      throw output_refused("the model's output holds NaN or infinite numbers: a numerically broken export");
   }
}

// An output's numbers, for the deprecated sessions: FP32 where they are, FP16 widened into
// 'widened'. Any other type is refused, as a tensor read as another type than its own gives
// garbage or runs past its end, and so is an empty tensor, which has no first number
static const float* output_floats(const Ort::Value& value, std::vector<float>& widened) {
   const auto info = value.GetTensorTypeAndShapeInfo();
   const ONNXTensorElementDataType type = info.GetElementType();
   const size_t count = info.GetElementCount();
   if(count < 1) {
      throw output_refused("the model's output is empty");
   }
   if(type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
      return value.GetTensorData<float>();
   }
   if(type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
      const uint16_t* half = value.GetTensorData<uint16_t>();
      widened.resize(count);
      for(size_t i = 0; i < count; ++i) {
         widened[i] = half_to_float_u16(half[i]);
      }
      return widened.data();
   }
   throw output_refused("the model's output is neither FP32 nor FP16");
}
//
// DeepLab utilities
//

// model specification
struct DeepLabSpec {
   bool nchw = true; // NCHW vs NHWC
   bool input_is_float = true; // true: float32, false: uint8
   
   // ImageNet mean/std (used when input_is_float==true)
   float mean[3] = { 0.485f, 0.456f, 0.406f };
   float stdd[3] = { 0.229f, 0.224f, 0.225f };
};

// Extract simplified polygons for a specific class id (e.g., road/crosswalk)
static std::vector<std::vector<cv::Point>> extract_polygons(const cv::Mat& class_map_src, int target_class_id, double epsilon_px = 2.0) {
   cv::Mat mask = (class_map_src == target_class_id);
   std::vector<std::vector<cv::Point>> contours;
   std::vector<cv::Vec4i> hierarchy;
   cv::findContours(mask, contours, hierarchy, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);

   // simplify
   std::vector<std::vector<cv::Point>> polys;
   polys.reserve(contours.size());
   for(auto& c : contours) {
      std::vector<cv::Point> poly;
      if(c.size() >= 3) {
         cv::approxPolyDP(c, poly, epsilon_px, true);
         if(poly.size() >= 3) polys.push_back(std::move(poly));
      }
   }
   return polys;
}

struct DeepLabSummary {
   cv::Mat class_map_src; // CV_8U at source size, ids in [0..C-1]
   std::vector<size_t> class_ids; // unique ids present (sorted ascending)
   std::vector<double> coverage; // same length as class_ids, fraction 0..1
};

static cv::Vec3b class_to_color(int id) {
   static const cv::Vec3b table[] = {
     {  0,  0,  0}, {  0,  0,128}, {  0,128,  0}, {128,  0,  0},
     {128,128,  0}, {  0,128,128}, {128,  0,128}, {128,128,128}
   };

   return table[id % (int)(sizeof(table) / sizeof(table[0]))];
}

static cv::Mat build_logits_tensor(const float* logits, const std::vector<int64_t>& shape) {
   // Supports common DeepLab outputs:
   //   - NCHW: [1, C, H, W]
   //   - NHWC: [1, H, W, C]
   // Returns CV_8U class-id map (H x W), where each pixel is argmax over classes.

   int C = 0, H = 0, W = 0;
   bool nchw = true;

   if(shape.size() == 4) {
      // pick the smallest dim among {1,2,3} as channels (classes)
      int c_dim = 1;
      int64_t c_min = shape[1];
      for(int i = 2; i <= 3; ++i) {
         if(shape[i] < c_min) { c_min = shape[i]; c_dim = i; }
      }
      nchw = (c_dim == 1);

      if(nchw) {
         C = (int)shape[1]; H = (int)shape[2]; W = (int)shape[3];
      }
      else {
         // treat as NHWC
         H = (int)shape[1]; W = (int)shape[2]; C = (int)shape[3];
      }
   }

   if(C <= 0 || H <= 0 || W <= 0) {
      return cv::Mat();
   }

   cv::Mat cm(H, W, CV_8U);

   if(nchw) {
      const int HW = H * W;
      for(int y = 0; y < H; ++y) {
         uint8_t* row = cm.ptr<uint8_t>(y);
         for(int x = 0; x < W; ++x) {
            int idx = y * W + x;
            int best_c = 0;
            float best_v = logits[0 * HW + idx];
            for(int c = 1; c < C; ++c) {
               float v = logits[c * HW + idx];
               if(v > best_v) { best_v = v; best_c = c; }
            }
            row[x] = static_cast<uint8_t>(best_c);
         }
      }
   }
   else {
      // NHWC contiguous: logits[((y * W + x) * C) + c]
      for(int y = 0; y < H; ++y) {
         uint8_t* row = cm.ptr<uint8_t>(y);
         for(int x = 0; x < W; ++x) {
            const int base = (y * W + x) * C;
            int best_c = 0;
            float best_v = logits[base + 0];
            for(int c = 1; c < C; ++c) {
               float v = logits[base + c];
               if(v > best_v) { best_v = v; best_c = c; }
            }
            row[x] = static_cast<uint8_t>(best_c);
         }
      }
   }

   return cm;
}

static DeepLabSummary summarize_segmentation(const cv::Mat& class_map_src, int C) {
   std::vector<uint64_t> hist(C, 0);
   for(int y = 0; y < class_map_src.rows; ++y) {
      const uint8_t* r = class_map_src.ptr<uint8_t>(y);
      for(int x = 0; x < class_map_src.cols; ++x) {
         uint8_t id = r[x];
         if(id < C) hist[id]++;
      }
   }

   DeepLabSummary out;
   out.class_map_src = class_map_src;
   const double total = static_cast<double>(class_map_src.total());
   for(int cid = 0; cid < C; ++cid) {
      if(hist[cid] > 0) {
         out.class_ids.push_back(cid);
         out.coverage.push_back(hist[cid] / total);
      }
   }
   
   return out;
}

// 'logits' are the numbers of the output of 'shape', which is [1, C, H, W] or [1, H, W, C]
static DeepLabSummary process_deeplab_output(const float* logits_ptr, const std::vector<int64_t>& shape, const cv::Size& src_size) {
   // Build class-id map at model resolution, then upsample to source resolution.
   cv::Mat class_map_model = build_logits_tensor(logits_ptr, shape);
   if(class_map_model.empty()) {
      throw output_refused("no class map could be made of the model's output");
   }

   // C is needed for sanitization + summary histogram.
   // For NCHW it's shape[1], for NHWC it's shape[3]. build_logits_tensor picks layout,
   // but we still need a safe upper bound here.
   int C = (int)std::max<int64_t>(shape[1], shape[3]);

   cv::Mat class_map_src;
   cv::resize(class_map_model, class_map_src, src_size, 0, 0, cv::INTER_NEAREST);

   // Safety clamp (should be unnecessary with nearest, but protects against bad data).
   for(int y = 0; y < class_map_src.rows; ++y) {
      uint8_t* r = class_map_src.ptr<uint8_t>(y);
      for(int x = 0; x < class_map_src.cols; ++x) {
         if(r[x] >= C) r[x] = 0;
      }
   }

   return summarize_segmentation(class_map_src, C);
}

static std::vector<float> deeplab_preprocess(const cv::Mat& img, int height, int width, std::vector<int64_t>& shape) {
   const DeepLabSpec spec;
   std::vector<float> input_tensor_values;

   cv::Mat resized; 
   cv::resize(img, resized, cv::Size(width, height));

   cv::Mat rgb; 
   cv::cvtColor(resized, rgb, cv::COLOR_BGR2RGB);

   rgb.convertTo(rgb, CV_32F, 1.0 / 255.0);
   shape = spec.nchw ? std::vector<int64_t>{1, 3, height, width} : std::vector<int64_t>{ 1,height,width,3 };
   input_tensor_values.resize((size_t)height * width * 3);

   if(spec.nchw) {
      std::vector<cv::Mat> ch; cv::split(rgb, ch);
      // normalize channel-wise
      for(int c = 0; c < 3; ++c) {
         ch[c] = (ch[c] - spec.mean[c]) / spec.stdd[c];
      }
      size_t cstride = (size_t)height * width;
      std::memcpy(input_tensor_values.data() + 0 * cstride, ch[0].ptr<float>(), cstride * sizeof(float));
      std::memcpy(input_tensor_values.data() + 1 * cstride, ch[1].ptr<float>(), cstride * sizeof(float));
      std::memcpy(input_tensor_values.data() + 2 * cstride, ch[2].ptr<float>(), cstride * sizeof(float));
   }
   else {
      // NHWC normalize in-place
      for(int y = 0; y < height; ++y) {
         float* p = rgb.ptr<float>(y);
         for(int x = 0; x < width; ++x) {
            float r = p[3 * x + 0], g = p[3 * x + 1], b = p[3 * x + 2];
            p[3 * x + 0] = (r - spec.mean[0]) / spec.stdd[0];
            p[3 * x + 1] = (g - spec.mean[1]) / spec.stdd[1];
            p[3 * x + 2] = (b - spec.mean[2]) / spec.stdd[2];
         }
      }

      input_tensor_values.assign((float*)rgb.datastart, (float*)rgb.dataend);
   }

   return input_tensor_values;
}

//
// OpenPose
//

struct KP { float x, y, conf; };

// BGR image -> preprocessed NCHW float tensor.
// Uses letterbox (preserve aspect ratio) and returns the transform so keypoints
// decoded in model-input space can be mapped back into the original image space.
static void openpose_preprocess(const cv::Mat& img, int W, int H, std::vector<float>& out, float& lb_scale, int& lb_pad_x, int& lb_pad_y) {
   // Letterbox: resize with preserved aspect, then pad to (W,H)
   const float sx = (float)W / (float)img.cols;
   const float sy = (float)H / (float)img.rows;
   lb_scale = std::min(sx, sy);

   // (a picture as thin as 1 x 3000 keeps a pixel of its short side: cv::resize throws for 0)
   const int new_w = std::max(1, (int)std::round(img.cols * lb_scale));
   const int new_h = std::max(1, (int)std::round(img.rows * lb_scale));

   cv::Mat resized;
   cv::resize(img, resized, cv::Size(new_w, new_h), 0, 0, cv::INTER_LINEAR);

   cv::Mat r(H, W, img.type(), cv::Scalar(0, 0, 0));
   lb_pad_x = (W - new_w) / 2;
   lb_pad_y = (H - new_h) / 2;
   resized.copyTo(r(cv::Rect(lb_pad_x, lb_pad_y, new_w, new_h)));

   cv::Mat rgb; cv::cvtColor(r, rgb, cv::COLOR_BGR2RGB);
   rgb.convertTo(rgb, CV_32F, 1.0f / 255.0f);

   // Normalize to [-1,1] which many OpenPose ONNX exports expect
   rgb = (rgb - 0.5f) / 0.5f;

   std::vector<cv::Mat> ch; cv::split(rgb, ch);
   out.resize((size_t)3 * H * W);
   size_t cs = (size_t)H * W;
   std::memcpy(out.data() + 0 * cs, ch[0].ptr<float>(), cs * sizeof(float));
   std::memcpy(out.data() + 1 * cs, ch[1].ptr<float>(), cs * sizeof(float));
   std::memcpy(out.data() + 2 * cs, ch[2].ptr<float>(), cs * sizeof(float));
}

// class ids [H,W] -> color mask
static cv::Mat colorize_class_map(const cv::Mat& class_map) {
   cv::Mat mask(class_map.rows, class_map.cols, CV_8UC3);
   for(int y = 0; y < class_map.rows; ++y) {
      const uint8_t* row = class_map.ptr<uint8_t>(y);
      for(int x = 0; x < class_map.cols; ++x) {
         mask.at<cv::Vec3b>(y, x) = class_to_color(row[x]);
      }
   }
   return mask;
}

// argmax in 2D float array
static cv::Point2f argmax2d(const float* m, int H, int W, float& peak) {
   int bx = 0, by = 0; float bv = -1e9f;
   for(int y = 0; y < H; ++y) {
      const float* row = m + y * W;
      for(int x = 0; x < W; ++x) { float v = row[x]; if(v > bv) { bv = v; by = y; bx = x; } }
   }
   peak = bv; 
   
   return { (float)bx,(float)by };
}

//
// Yolo utilities 
//

// Preprocessing metadata used to undo letterbox and map boxes back to the original image.
struct PreprocInfo {
   int in_w = 0, in_h = 0; // network input size
   int img_w = 0, img_h = 0; // original image size
   float scale = 1.0f; // resize scale used during letterbox
   float pad_x = 0.0f, pad_y = 0.0f; // padding applied (left/top)
};

// Aspect-preserving resize with padding (letterbox)
static inline cv::Mat letterbox(const cv::Mat& img, int resize_height, int resize_width, PreprocInfo& info) {
   info.img_w = img.cols; 
   info.img_h = img.rows;
   info.in_w = resize_width; 
   info.in_h = resize_height;

   const float r = std::min((float)resize_width / img.cols, (float)resize_height / img.rows);
   // (a picture as thin as 1 x 3000 keeps a pixel of its short side: cv::resize throws for 0)
   const int new_w = std::max(1, (int)std::round(img.cols * r));
   const int new_h = std::max(1, (int)std::round(img.rows * r));
   info.scale = r;
   info.pad_x = (resize_width - new_w) * 0.5f;
   info.pad_y = (resize_height - new_h) * 0.5f;

   cv::Mat resized; cv::resize(img, resized, cv::Size(new_w, new_h));
   cv::Mat out(resize_height, resize_width, img.type(), cv::Scalar(114, 114, 114));
   resized.copyTo(out(cv::Rect((int)info.pad_x, (int)info.pad_y, new_w, new_h)));

   return out;
}

//  Simple IoU and NMS utilities for YOLO post-processing
static float iou_rect(float x1, float y1, float x2, float y2, float X1, float Y1, float X2, float Y2) {
   float xx1 = std::max(x1, X1), yy1 = std::max(y1, Y1);
   float xx2 = std::min(x2, X2), yy2 = std::min(y2, Y2);
   float w = std::max(0.f, xx2 - xx1), h = std::max(0.f, yy2 - yy1);
   float inter = w * h, uni = (x2 - x1) * (y2 - y1) + (X2 - X1) * (Y2 - Y1) - inter;

   return uni <= 0 ? 0.f : inter / uni;
}

static void nms(std::vector<size_t>& keep_idx, const std::vector<cv::Rect>& boxes, const std::vector<double>& scores, float iou_thres) {
   std::vector<size_t> idx(boxes.size());
   std::iota(idx.begin(), idx.end(), 0);
   std::sort(idx.begin(), idx.end(), [&](size_t a, size_t b) {
      return scores[a] > scores[b]; 
   });

   std::vector<char> sup(boxes.size(), 0);
   for(size_t i = 0; i < idx.size(); ++i) {
      size_t p = idx[i];
      // replace `continue` with if/else
      if(!sup[p]) {
         keep_idx.push_back(p);
         for(size_t j = i + 1; j < idx.size(); ++j) {
            size_t q = idx[j];
            if(!sup[q]) {
               float iou = iou_rect((float)boxes[p].x, (float)boxes[p].y,
                                    (float)(boxes[p].x + boxes[p].width),
                                    (float)(boxes[p].y + boxes[p].height),
                                    (float)boxes[q].x, (float)boxes[q].y,
                                    (float)(boxes[q].x + boxes[q].width),
                                    (float)(boxes[q].y + boxes[q].height));
               if(iou > iou_thres) sup[q] = 1;
            }
            else {
               // suppressed q
            }
         }
      }
      else {
         // suppressed pivot p
      }
   }
}

// Preprocess the image for YOLO (legacy direct-resize kept for compatibility)
static std::vector<float> yolo_preprocess(const cv::Mat& img, int resize_height, int resize_width) {
   cv::Mat resized, float_img, blob;

   // Resize and convert to float RGB
   const cv::Size input_size(resize_width, resize_height);
   cv::resize(img, resized, input_size);
   cv::cvtColor(resized, resized, cv::COLOR_BGR2RGB);
   resized.convertTo(float_img, CV_32F, 1.0 / 255.0);

   // Convert to blob in NCHW format (1x3xHxW)
   cv::dnn::blobFromImage(float_img, blob, 1.0, input_size, cv::Scalar(), true, false);

   // Copy data from cv::Mat to std::vector<float>
   std::vector<float> input_tensor_values(blob.total());
   std::memcpy(input_tensor_values.data(), blob.ptr<float>(), blob.total() * sizeof(float));

   return input_tensor_values;
}

// YOLO preprocess that uses letterbox (recommended for YOLO11/YOLO12)
static inline std::vector<float> yolo_preprocess_letterbox(const cv::Mat& img, int resize_height, int resize_width, PreprocInfo& info) {
   cv::Mat lb = letterbox(img, resize_height, resize_width, info);
   cv::Mat rgb; cv::cvtColor(lb, rgb, cv::COLOR_BGR2RGB);
   rgb.convertTo(rgb, CV_32F, 1.0 / 255.0);
   
   std::vector<cv::Mat> ch(3); 
   cv::split(rgb, ch);

   std::vector<float> input; input.reserve((size_t)3 * rgb.rows * rgb.cols);
   for(auto& c : ch) {
      input.insert(input.end(), (float*)c.datastart, (float*)c.dataend);
   }

   return input;
}

//
// ResNet utilities
//

// Preprocess image for ResNet
static std::vector<float> resnet_preprocess(const cv::Mat& img, int resize_height, int resize_width) {
   cv::Mat resized;
   cv::resize(img, resized, cv::Size(resize_width, resize_height));

   // Convert BGR -> RGB to match ImageNet mean/std ordering
   cv::cvtColor(resized, resized, cv::COLOR_BGR2RGB);

   resized.convertTo(resized, CV_32F, 1.0f / 255.0f);

   // Split channels
   std::vector<cv::Mat> channels(3);
   cv::split(resized, channels);

   // Normalize using ImageNet mean/std for each channel
   const float mean[3] = { 0.485f, 0.456f, 0.406f };
   const float stdd[3] = { 0.229f, 0.224f, 0.225f };
   for(int i = 0; i < 3; ++i) {
      channels[i] = (channels[i] - mean[i]) / stdd[i];
   }

   // Convert to CHW format and flatten
   std::vector<float> input_tensor_values;
   input_tensor_values.reserve((size_t)3 * resize_height * resize_width);
   for(const auto& channel : channels) {
      input_tensor_values.insert(input_tensor_values.end(), (float*)channel.datastart, (float*)channel.dataend);
   }

   return input_tensor_values;
}

//
// General utilities and functions
//

// close a yolo session
static void close_session(VMContext & context) {
   // Deferred while a thread runs it, or device tensors or IO bindings still use it
   // (session_registry.h)
   APITools_CloseHandle(context, SESSION_KIND, APITools_GetIntValue(context, 0));

   // The Env is global and shared by every session, so closing one session must
   // not tear it down. Resetting it here left any other live session pointing
   // at a destroyed Env, and made the next new_session dereference a null one
   // -- the QNN and Vitis variants have no re-create guard at all.
}

// Get available execution provider names
void get_provider_names(VMContext& context) {
   // Get output parameter
   APITOOLS_ARRAY_HOLDER(output_holder, 0, APITOOLS_STRING_ARRAY);

   // Get execution provider names
   std::vector<std::wstring> execution_provider_names;

   auto execution_providers = Ort::GetAvailableProviders();
   for(size_t i = 0; i < execution_providers.size(); ++i) {
      auto& execution_provider = execution_providers[i];
      execution_provider_names.push_back(BytesToUnicode(execution_provider));
   }

   // Copy results
   size_t* output_string_array = APITools_MakeIntArray(context, execution_provider_names.size());
   size_t* output_string_array_buffer = output_string_array + 3;
   for(size_t i = 0; i < execution_provider_names.size(); ++i) {
      output_string_array_buffer[i] = (size_t)APITools_CreateStringObject(context, execution_provider_names[i]);
   }

   // get provider names and set output holder
   output_holder[0] = (size_t)output_string_array;
}

// Build an input tensor in FP32 or FP16 depending on the model input type.
//
// BOTH Ort::Value::CreateTensor overloads used here take, in the ORT header's
// own words, "a user supplied buffer": ORT wraps the pointer and does not copy,
// so the buffer must outlive the tensor and the Run that consumes it. The FP32
// path is fine -- it wraps the caller's nchw_f32, alive for the whole call --
// but the FP16 path built its halves in a vector local to THIS function and
// wrapped that. The vector was destroyed on return, so the tensor handed back
// pointed into freed memory and Run read whatever had replaced it.
//
// Hence half_storage is a parameter and not a local: the buffer belongs to the
// caller, whose frame outlives the Run. Only a model whose input is FP16 reaches
// that branch, which is how this survived -- every shipped model is FP32.
static inline Ort::Value make_tensor_match_input_type(const std::vector<float>& nchw_f32, const std::vector<int64_t>& shape, ONNXTensorElementDataType elem_type,
                                                      std::vector<uint16_t>& half_storage) {
   Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);
   if(elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
      half_storage.resize(nchw_f32.size());
      for(size_t i = 0; i < nchw_f32.size(); ++i) half_storage[i] = f32_to_f16(nchw_f32[i]);
      // Use the byte-size overload for FP16
      return Ort::Value::CreateTensor(mem,
                                      half_storage.data(), half_storage.size() * sizeof(uint16_t),
                                      shape.data(), (size_t)shape.size(),
                                      ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16);
   }

   // Default: FP32
   return Ort::Value::CreateTensor<float>(mem, const_cast<float*>(nchw_f32.data()), nchw_f32.size(), shape.data(), (size_t)shape.size());
}

//
// Reading and writing structs
//

// Read OpenCV image from raw data
static cv::Mat opencv_raw_read(size_t* image_obj, VMContext& context) {
   if(!image_obj) {
      return cv::Mat();
   }

   const int type = (int)image_obj[0];
   const int rows = (int)image_obj[2];
   const int cols = (int)image_obj[1];
   size_t* data_array = (size_t*)image_obj[3];
   if(!data_array) {
      return cv::Mat();
   }

   // reject non-positive dimensions before constructing the Mat
   if(rows <= 0 || cols <= 0) {
      return cv::Mat();
   }

   // get parameters
   const size_t data_size = APITools_GetArraySize(data_array);
   const unsigned char* data = (unsigned char*)APITools_GetArray(data_array);
   if(!data) {
      return cv::Mat();
   }

   // The dimensions and type are program-controlled; an attached byte array whose
   // size does not match the Mat's footprint would overrun image.data on memcpy.
   // A bogus 'type' can also make the Mat constructor throw across the C ABI.
   try {
      cv::Mat image(rows, cols, type);
      if(image.data && data_size == image.total() * image.elemSize()) {
         memcpy(image.data, data, data_size);
         return image;
      }
   }
   catch(const cv::Exception&) {
      // fall through to empty Mat
   }

   return cv::Mat();
}

// Write OpenCV image to raw data
// Twin of opencv_raw_write in opencv/opencv.h -- keep the two in step. They are
// separate copies because the ONNX and OpenCV libraries build independently.
static size_t* opencv_raw_write(cv::Mat& image, VMContext& context) {
   // An empty Mat has no data: returning an Image around a zero-byte memcpy from a
   // null pointer is undefined behaviour, so hand back Nil as the OpenCV library does.
   if(!image.data) {
      return nullptr;
   }

   size_t* image_obj = APITools_CreateObject(context, L"API.OpenCV.Image");

   image_obj[0] = image.type(); // type
   image_obj[1] = image.cols; // columns
   image_obj[2] = image.rows; // rows

   const size_t data_size = image.total() * image.elemSize(); // size
   size_t* array = APITools_MakeByteArray(context, data_size);
   unsigned char* byte_array = (unsigned char*)(array + 3);
   memcpy(byte_array, image.data, data_size);
   image_obj[3] = (size_t)array;

   return image_obj;
}

//
// Inference
//

// Process Yolo image using ONNX model
// How many classes a model's "names" metadata lists, "{0: 'person', 1: 'bicycle'}" as
// Ultralytics and YOLOv5 exports write it: a colon outside the quotes for each. 0 without it
static int yolo_named_classes(Ort::Session& session) {
   Ort::AllocatorWithDefaultOptions allocator;
   const Ort::ModelMetadata metadata = session.GetModelMetadata();
   const Ort::AllocatedStringPtr names = metadata.LookupCustomMetadataMapAllocated("names", allocator);
   int count = 0;
   char quote = 0;
   for(const char* next = names ? names.get() : ""; *next; ++next) {
      if(quote) {
         if(*next == '\\' && next[1]) {
            ++next;
         }
         else if(*next == quote) {
            quote = 0;
         }
      }
      else if(*next == '\'' || *next == '"') {
         quote = *next;
      }
      else if(*next == ':') {
         ++count;
      }
   }
   return count;
}

// Whether a [1, rows, 6] output is the boxes of an end-to-end or NMS export (two corners, a score
// and a class number) and not a raw head turned round: in every row the second corner is not before
// the first, and the last number is whole. A raw head has sizes where these have the second corner,
// smaller than the middle for candidates far from the origin, and probabilities last
static bool yolo_suppressed(const float* values, int64_t rows) {
   for(int64_t i = 0; i < rows; ++i) {
      const float* row = values + i * 6;
      if(!(row[2] >= row[0] && row[3] >= row[1] && row[5] >= 0.f && row[5] == std::floor(row[5]))) {
         return false;
      }
   }
   return true;
}

// Whether an input of the size the caller asks for is one to make: at most 2^24 pixels, as
// API.LocalModels takes. Past it the tensor is gigabytes, and the call does not come back
static bool legacy_input_size(int width, int height) {
   if((int64_t)width * height <= 16777216) {
      return true;
   }
   std::wcerr << L"ONNX: an input of " << width << L" x " << height << L" is more than the 16777216 pixels one can have" << std::endl;
   return false;
}

static void yolo_image_inf(VMContext& context) {
   auto start = std::chrono::high_resolution_clock::now();

   APITOOLS_ARG(Ort::Session, session, SESSION_KIND, 1);

   APITOOLS_ARRAY(input_array, 2, APITOOLS_BYTE_ARRAY);
   const long input_size = ((long)APITools_GetArraySize(input_array));
   const unsigned char* input_bytes = (unsigned char*)APITools_GetArray(input_array);

   const int resize_height = (int)APITools_GetIntValue(context, 3);
   const int resize_width = (int)APITools_GetIntValue(context, 4);

   const double conf_threshold = APITools_GetFloatValue(context, 5);
   APITOOLS_ARGS_OK;
   const double iou_threshold = 0.45; //  default NMS IoU

   APITOOLS_ARRAY(labels_array, 6, APITOOLS_STRING_ARRAY);
   const long labels_size = ((long)APITools_GetArraySize(labels_array));
   const size_t* labels_objs = APITools_GetArray(labels_array);

   // Validate parameters
   if(!session || !input_bytes || !labels_objs || conf_threshold < 0.0 || resize_height < 1 || resize_width < 1 || labels_size < 1) {
      return;
   }
   if(!legacy_input_size(resize_width, resize_height)) {
      return;
   }

   try {
      cv::Mat buf(1, (int)input_size, CV_8U, (void*)input_bytes);
      cv::Mat img = image_imdecode(buf, cv::IMREAD_COLOR);
      if(img.empty()) {
         std::wcerr << L"Failed to read image!" << std::endl;
         return;
      }

      // Preprocess image using letterbox (YOLO11/12 compatible)
      PreprocInfo pp;
      std::vector<float> input_tensor_values = yolo_preprocess_letterbox(img, resize_height, resize_width, pp);
      std::array<int64_t, 4> input_shape = { 1, 3, resize_height, resize_width };

      // Detect model input type. GetTensorTypeAndShapeInfo() returns a VIEW into
      // the TypeInfo, so the TypeInfo must outlive it — calling it on the
      // temporary read freed memory and returned garbage element types.
      Ort::TypeInfo input_type_info = session->GetInputTypeInfo(0);
      auto ti = input_type_info.GetTensorTypeAndShapeInfo();
      auto elem = ti.GetElementType(); // ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT or _FLOAT16

      // Build tensor that matches the model input type (FP16 if model expects FP16)
      // outlives the Run below -- the FP16 tensor wraps this buffer, it does not copy
      std::vector<uint16_t> input_half;
      Ort::Value input_tensor = make_tensor_match_input_type(
         input_tensor_values, { 
            input_shape.begin(), 
            input_shape.end() 
         },
         elem, input_half
      );

      // Get input/output names
      Ort::AllocatorWithDefaultOptions allocator;

      Ort::AllocatedStringPtr input_name_ptr = session->GetInputNameAllocated(0, allocator);
      std::string input_name_str(input_name_ptr.get());
      std::vector<const char*> input_names = { input_name_str.c_str() };

      Ort::AllocatedStringPtr output_name_ptr = session->GetOutputNameAllocated(0, allocator);
      std::string output_name_str(output_name_ptr.get());
      std::vector<const char*> output_names = { output_name_str.c_str() };

      // Run inference
      auto output_tensors = session->Run(
         Ort::RunOptions{ nullptr },
         input_names.data(),
         &input_tensor,
         1,
         output_names.data(),
         1);

      // Process output and shape information
      Ort::Value& output_tensor = output_tensors.front();
      const Ort::TensorTypeAndShapeInfo shape_info = output_tensor.GetTensorTypeAndShapeInfo();
      const size_t output_len = shape_info.GetElementCount();

      // [1, numbers, candidates] or [1, candidates, numbers], the smaller of the two being a
      // candidate's numbers: its box's four, and at least one class's score
      const std::vector<int64_t> head = shape_info.GetShape();
      const auto not_a_head = "the model's output is not a YOLO head: [1, 4 + classes, candidates] or the two last turned round";
      if(head.size() != 3 || head[0] != 1) {
         throw output_refused(not_a_head);
      }
      std::vector<float> widened;
      const float* output_data = output_floats(output_tensor, widened);
      if(head[2] == 6 && yolo_suppressed(output_data, head[1])) {
         throw output_refused("the model's output is an end-to-end or NMS export's boxes, [1, boxes, 6]: export the model without NMS");
      }
      if(std::min(head[1], head[2]) < 5) {
         throw output_refused(not_a_head);
      }

      // Build results
      size_t* yolo_result_obj = APITools_CreateObject(context, L"API.Onnx.YoloResult");

      // Copy raw output for debugging/compat
      size_t* output_array = APITools_MakeFloatArray(context, output_len);
      double* output_array_buffer = reinterpret_cast<double*>(output_array + 3);
      for(size_t i = 0; i < output_len; ++i) {
         output_array_buffer[i] = static_cast<double>(output_data[i]);
      }
      yolo_result_obj[0] = (size_t)output_array;

      // Copy output shape
      auto output_shape = output_tensor.GetTensorTypeAndShapeInfo().GetShape();
      size_t* output_shape_array = APITools_MakeIntArray(context, output_shape.size());
      size_t* output_shape_array_buffer = output_shape_array + 3;
      for(size_t i = 0; i < output_shape.size(); ++i) {
         output_shape_array_buffer[i] = output_shape[i];
      }
      yolo_result_obj[1] = (size_t)output_shape_array;

      // Copy original image size
      const int rows = img.rows;
      const int cols = img.cols;

      size_t* output_image_array = APITools_MakeIntArray(context, 2);
      size_t* output_image_array_buffer = output_image_array + 3;
      output_image_array_buffer[0] = rows;
      output_image_array_buffer[1] = cols;
      yolo_result_obj[2] = (size_t)output_image_array;

      // Decode YOLO11/YOLO12 fused head: supports [1,num_channel,N] or [1,N,num_channel] and (4+nc) or (4+1+nc)
      const int64_t A = output_shape[1];
      const int64_t B = output_shape[2];

      // channels per candidate (~84 or 85): the side that fits the classes the model names, else
      // the smaller. A small input has fewer candidates than a candidate has channels
      const int named = yolo_named_classes(*session);
      const auto fits_names = [named](int64_t size) { return named > 0 && (size == 4 + named || size == 5 + named); };
      const int64_t num_channels = fits_names(A) != fits_names(B) ? (fits_names(A) ? A : B) : std::min<int64_t>(A, B);
      const int64_t num_candidates = num_channels == A ? B : A; // number of candidates (~8400)
      const bool need_transpose = (A == num_channels); // original was [1,num_channel,N]

      std::vector<float> preds; 
      preds.reserve((size_t)num_candidates * num_channels);
      const float* data_ptr = output_data;
      if(need_transpose) {
         preds.resize((size_t)num_candidates * num_channels);
         // transpose [1,num_channel,N] -> [N,num_channel]
         for(int64_t c = 0; c < num_channels; ++c) {
            for(int64_t n = 0; n < num_candidates; ++n) {
               preds[(size_t)n * num_channels + c] = output_data[c * num_candidates + n];
            }
         }
         data_ptr = preds.data();
      }

      // head layout: a box's four numbers and a score for every class the model has, however
      // many labels there are. YOLOv5 puts an objectness score before them, which a head of
      // 5 + classes has; the model says how many classes it has, else the labels do
      const int c_total = (int)num_channels;
      const bool has_obj = c_total == 5 + (named > 0 ? named : (int)labels_size);
      const int idx_obj = 4;
      const int idx_cls0 = has_obj ? 5 : 4;
      const int nc = c_total - idx_cls0;

      const auto not_finite = "the detector's output holds NaN or infinite numbers: a numerically broken export";

      // collect candidates
      std::vector<cv::Rect> boxes;
      boxes.reserve((size_t)num_candidates);
      std::vector<double> scores;
      scores.reserve((size_t)num_candidates);
      std::vector<int> classes;
      classes.reserve((size_t)num_candidates);

      for(int64_t i = 0; i < num_candidates; ++i) {
         const float* p = data_ptr + i * num_channels;
         float cx = p[0], cy = p[1], w = p[2], h = p[3];
         // a box that is not a number is a broken export's whatever its score: under the
         // threshold it passed, and a detector of such boxes found nothing. An infinite one is
         // refused only where it would be returned (below): a head that takes exp() of a size
         // can overflow for a candidate that is background
         if(std::isnan(cx) || std::isnan(cy) || std::isnan(w) || std::isnan(h)) {
            throw output_refused(not_finite);
         }

         // each class (and objectness) is a probability, as a standard Ultralytics export gives
         // it, and is used as it is
         // one that is NaN or infinite, -Inf too, is no probability, and a broken export's
         int best = 0; float bestp = 0.f;
         for(int j = 0; j < nc; ++j) {
            const float pj = p[idx_cls0 + j];
            if(!std::isfinite(pj)) {
               throw output_refused(not_finite);
            }
            if(pj > bestp) { 
               bestp = pj; 
               best = j; 
            }
         }
         float obj = has_obj ? p[idx_obj] : 1.f;
         if(!std::isfinite(obj)) {
            throw output_refused(not_finite);
         }
         float score = obj * bestp;
         // if/else instead of continue on confidence
         if(score >= (float)conf_threshold) {

            // xywh (pixel space at network input) -> xyxy
            float x1 = cx - w * 0.5f;
            float y1 = cy - h * 0.5f;
            float x2 = cx + w * 0.5f;
            float y2 = cy + h * 0.5f;

            // undo letterbox
            x1 = (x1 - pp.pad_x) / pp.scale;
            y1 = (y1 - pp.pad_y) / pp.scale;
            x2 = (x2 - pp.pad_x) / pp.scale;
            y2 = (y2 - pp.pad_y) / pp.scale;

            // before clipping, which would make a box of an infinite one
            if(!std::isfinite(x1) || !std::isfinite(y1) || !std::isfinite(x2) || !std::isfinite(y2)) {
               throw output_refused(not_finite);
            }

            // clip to image
            x1 = std::min(std::max(x1, 0.f), (float)cols - 1);
            y1 = std::min(std::max(y1, 0.f), (float)rows - 1);
            x2 = std::min(std::max(x2, 0.f), (float)cols - 1);
            y2 = std::min(std::max(y2, 0.f), (float)rows - 1);

            const int left = (int)std::round(x1);
            const int top = (int)std::round(y1);
            const int width = (int)std::round(x2 - x1);
            const int height = (int)std::round(y2 - y1);
            if(width > 0 && height > 0) {
               boxes.emplace_back(left, top, width, height);
               scores.push_back((double)score);
               classes.push_back(best);
            }
         }
      }

      // NMS (class-wise)
      std::vector<size_t> keep;
      nms(keep, boxes, scores, (float)iou_threshold);

      // Build class result objects
      std::vector<size_t> class_results;
      class_results.reserve(keep.size());
      for(size_t i = 0; i < keep.size(); ++i) {
         const size_t j = keep[i];

         const int class_id = classes[j];
         const double confidence = scores[j];
         const cv::Rect& box = boxes[j];

#ifdef _DEBUG
         std::wcerr << L"class_id: " << class_id << L", confidence: " << confidence << L", rect: (" << box.x << "," << box.y << L"," << box.width << "," << box.height << ")" << std::endl;
#endif
         size_t* class_result_obj = APITools_CreateObject(context, L"API.Onnx.YoloClassification");
         if(class_result_obj) {
            class_result_obj[0] = class_id;
            // the label came in as an argument, so it may be young, as a made name is, while
            // the result object is natively allocated and therefore old (#864). A class past
            // the labels is named by its number
            if(class_id < labels_size) {
               class_result_obj[1] = labels_objs[class_id];
               APITools_WriteBarrier(context, class_result_obj);
            }
            else {
               class_result_obj[1] = (size_t)APITools_CreateStringObject(context, L"LABEL_" + std::to_wstring(class_id));
               APITools_WriteBarrier(context, class_result_obj);
            }
            *((double*)(&class_result_obj[2])) = confidence;

            size_t* class_rect_obj = APITools_CreateObject(context, L"API.OpenCV.Rect");

            class_rect_obj[0] = box.x;
            class_rect_obj[1] = box.y;
            class_rect_obj[2] = box.width;
            class_rect_obj[3] = box.height;

            class_result_obj[3] = (size_t)class_rect_obj;

            class_results.push_back((size_t)class_result_obj);
         }
      }

      // Create class results array
      size_t* class_array = APITools_MakeIntArray(context, class_results.size());
      size_t* class_array_ptr = class_array + 3;
      for(size_t i = 0; i < class_results.size(); ++i) {
         class_array_ptr[i] = class_results[i];
      }
      yolo_result_obj[3] = (size_t)class_array;

      APITools_SetObjectValue(context, 0, yolo_result_obj);

      auto end = std::chrono::high_resolution_clock::now();
      auto duration_ms = std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
      std::wcerr << L"=> ONNX YOLO inference and processing time: " << duration_ms << L" ms" << std::endl;
   }
   catch(const Ort::Exception& e) {
      std::wcerr << L"ONNX Runtime Error: " << e.what() << std::endl;
   }
   catch(const std::exception& e) {
      std::wcerr << L"ONNX Runtime Error: " << e.what() << std::endl;
   }
}

// Process Resnet image using ONNX model
static void resnet_image_inf(VMContext& context) {
   auto start = std::chrono::high_resolution_clock::now();
   APITOOLS_ARG(Ort::Session, session, SESSION_KIND, 1);

   APITOOLS_ARRAY(input_array, 2, APITOOLS_BYTE_ARRAY);
   const long input_size = ((long)APITools_GetArraySize(input_array));
   const unsigned char* input_bytes = (unsigned char*)APITools_GetArray(input_array);

   const int resize_height = (int)APITools_GetIntValue(context, 3);
   const int resize_width = (int)APITools_GetIntValue(context, 4);
   APITOOLS_ARGS_OK;

   APITOOLS_ARRAY(labels_array, 5, APITOOLS_STRING_ARRAY);
   const long labels_size = (long)APITools_GetArraySize(labels_array);
   const size_t* labels_objs = APITools_GetArray(labels_array);

   // Validate parameters
   if(!session || !input_bytes || !labels_objs || resize_height < 1 || resize_width < 1 || labels_size < 1) {
      return;
   }
   if(!legacy_input_size(resize_width, resize_height)) {
      return;
   }

   try {
      cv::Mat buf(1, (int)input_size, CV_8U, (void*)input_bytes);
      cv::Mat img = image_imdecode(buf, cv::IMREAD_COLOR);
      if(img.empty()) {
         std::wcerr << L"Failed to read image!" << std::endl;
         return;
      }

      // Preprocess image for YOLO
      std::vector<float> input_tensor_values = resnet_preprocess(img, resize_height, resize_width);
      std::array<int64_t, 4> input_shape = { 1, 3, resize_height, resize_width };

      // keep the TypeInfo alive: GetTensorTypeAndShapeInfo() is a view (see yolo path)
      Ort::TypeInfo input_type_info = session->GetInputTypeInfo(0);
      auto ti = input_type_info.GetTensorTypeAndShapeInfo();
      auto elem = ti.GetElementType();

      // outlives the Run below -- the FP16 tensor wraps this buffer, it does not copy
      std::vector<uint16_t> input_half;
      Ort::Value input_tensor = make_tensor_match_input_type(
         input_tensor_values,
         { input_shape.begin(), input_shape.end() },
         elem, input_half
      );

      // Get input/output names
      Ort::AllocatorWithDefaultOptions allocator;

      Ort::AllocatedStringPtr input_name_ptr = session->GetInputNameAllocated(0, allocator);
      std::string input_name_str = input_name_ptr.get();
      std::vector<const char*> input_names = { input_name_str.c_str() };

      Ort::AllocatedStringPtr output_name_ptr = session->GetOutputNameAllocated(0, allocator);
      std::string output_name_str = output_name_ptr.get();
      std::vector<const char*> output_names = { output_name_str.c_str() };

      // Run inference
      auto output_tensors = session->Run(
         Ort::RunOptions{ nullptr },
         input_names.data(),
         &input_tensor,
         1,
         output_names.data(),
         1);

      // Process output and shape information
      Ort::Value& output_tensor = output_tensors.front();
      std::vector<float> widened;
      const float* output_data = output_floats(output_tensor, widened);
      const size_t output_len = output_tensor.GetTensorTypeAndShapeInfo().GetElementCount();
      require_numbers(output_data, output_len, true);
      // a row of nothing but -Infinity has no probabilities
      if(std::none_of(output_data, output_data + output_len, [](float value) { return std::isfinite(value); })) {
         throw output_refused("the model's output holds no finite number: a numerically broken export");
      }

      // Copy output
      size_t* output_array = APITools_MakeFloatArray(context, output_len);
      double* output_array_buffer = reinterpret_cast<double*>(output_array + 3);

      // Find max for numerical stability
      double max_logit = output_data[0];
      for(size_t j = 1; j < output_len; j++) {
         if(output_data[j] > max_logit) {
            max_logit = output_data[j];
         }
      }

      // Compute exp(logit - max_logit)
      double sum_exp = 0.0;
      for(size_t j = 0; j < output_len; j++) {
         output_array_buffer[j] = std::exp(output_data[j] - max_logit);
         sum_exp += output_array_buffer[j];
      }

      // normalize
      for(size_t j = 0; j < output_len; j++) {
         output_array_buffer[j] /= sum_exp;
      }

      // find the top confidence
      size_t image_index = 0;
      double top_confidence = output_array_buffer[0];
      for(size_t j = 1; j < output_len; j++) {
         if(output_array_buffer[j] > top_confidence) {
            top_confidence = output_array_buffer[j];
            image_index = j;
         }
      }

      // Build results
      size_t* resnet_result_obj = APITools_CreateObject(context, L"API.Onnx.ResNetResult");
      resnet_result_obj[0] = (size_t)output_array;

      resnet_result_obj[1] = image_index; // top index
      *((double*)(&resnet_result_obj[2])) = top_confidence; // top confidence

      // copy label name
      if(image_index < (size_t)labels_size) {
         // a received (possibly young) label into an old result object (#864)
         resnet_result_obj[3] = labels_objs[image_index];
         APITools_WriteBarrier(context, resnet_result_obj);
      }

      APITools_SetObjectValue(context, 0, resnet_result_obj);

      auto end = std::chrono::high_resolution_clock::now();
      auto duration_ms = std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
      std::wcerr << L"=> ONNX ResNet inference and processing time: " << duration_ms << L" ms" << std::endl;
   }
   catch(const Ort::Exception& e) {
      std::wcerr << L"ONNX Runtime Error: " << e.what() << std::endl;
   }
   catch(const std::exception& e) {
      std::wcerr << L"ONNX Runtime Error: " << e.what() << std::endl;
   }
}

// Process Deeplab image using ONNX model
static void deeplab_image_inf(VMContext& context) {
   auto start = std::chrono::high_resolution_clock::now();

   APITOOLS_ARG(Ort::Session, session, SESSION_KIND, 1);

   APITOOLS_ARRAY(input_array, 2, APITOOLS_BYTE_ARRAY);
   const long input_size = ((long)APITools_GetArraySize(input_array));
   const unsigned char* input_bytes = (unsigned char*)APITools_GetArray(input_array);

   const std::vector<std::wstring>& deeplab_labels = APITools_GetStringsValues(context, 3);

   // Validate parameters
   if(!session || !input_bytes) {
      return;
   }

   try {
      cv::Mat buf(1, (int)input_size, CV_8U, (void*)input_bytes);
      cv::Mat img = image_imdecode(buf, cv::IMREAD_COLOR);
      if(img.empty()) {
         std::wcerr << L"Failed to read image!" << std::endl;
         return;
      }

      // Detect model input dimensions
      Ort::TypeInfo input_type_info = session->GetInputTypeInfo(0);
      auto tensor_info = input_type_info.GetTensorTypeAndShapeInfo();
      auto model_input_shape = tensor_info.GetShape();
      auto elem = tensor_info.GetElementType();

      int net_h = 0, net_w = 0;
      // Expected: [1,3,H,W] or similar
      if(model_input_shape.size() == 4) {
         if(model_input_shape[2] > 0 && model_input_shape[3] > 0) {
            net_h = static_cast<int>(model_input_shape[2]);
            net_w = static_cast<int>(model_input_shape[3]);
         }
      }
      if(net_h <= 0 || net_w <= 0) {
         // Fallback: just use source image size
         net_h = img.rows;
         net_w = img.cols;
      }

      // Preprocess image for Deeplab
      std::vector<int64_t> input_shape;
      std::vector<float> preprocessed_input = deeplab_preprocess(img, net_h, net_w, input_shape);

      // outlives the Run below -- the FP16 tensor wraps this buffer, it does not copy
      std::vector<uint16_t> input_half;
      Ort::Value input_tensor = make_tensor_match_input_type(
         preprocessed_input,          // FP32 buffer from preprocessing
         input_shape,   // already a std::vector<int64_t>
         elem, input_half
      );

      // Get input/output names
      Ort::AllocatorWithDefaultOptions allocator;

      Ort::AllocatedStringPtr input_name_ptr = session->GetInputNameAllocated(0, allocator);
      std::string input_name_str = input_name_ptr.get();
      std::vector<const char*> input_names = { input_name_str.c_str() };

      Ort::AllocatedStringPtr output_name_ptr = session->GetOutputNameAllocated(0, allocator);
      std::string output_name_str = output_name_ptr.get();
      std::vector<const char*> output_names = { output_name_str.c_str() };

      // Run inference
      auto output_tensors = session->Run(
         Ort::RunOptions{ nullptr },
         input_names.data(),
         &input_tensor,
         1,
         output_names.data(),
         1);

      Ort::Value& output_tensor = output_tensors.front();
      auto info = output_tensor.GetTensorTypeAndShapeInfo();
      auto shape = info.GetShape(); // {1,num_channel,H,W}

      // (an output with a side of 0 is empty, which output_floats refuses)
      if(shape.size() != 4 || shape[0] != 1) {
         throw output_refused("the model's output is not [1, classes, height, width]");
      }
      std::vector<float> widened;
      const float* logits = output_floats(output_tensor, widened);
      require_numbers(logits, info.GetElementCount(), true);

      // set results
      size_t* deeplab_result_obj = APITools_CreateObject(context, L"API.Onnx.DeepLabResult");

      // set images. The mask is coloured from the same class map the classes are counted in, which
      // reads an output laid out channels last as well as channels first
      cv::Mat mask = colorize_class_map(build_logits_tensor(logits, shape));
      if(mask.empty()) {
         throw output_refused("no class map could be made of the model's output");
      }

      cv::Mat masked;
      cv::resize(mask, masked, img.size(), 0, 0, cv::INTER_NEAREST);

      cv::Mat overlaid;
      cv::addWeighted(img, 0.55, masked, 0.45, 0.0, overlaid);

      // masked image
      size_t* maked_image_array = APITools_MakeIntArray(context, 2);
      size_t* masked_image_array_buffer = maked_image_array + 3;
      masked_image_array_buffer[0] = masked.rows;
      masked_image_array_buffer[1] = masked.cols;
      deeplab_result_obj[0] = (size_t)maked_image_array;

      size_t* masked_obj = opencv_raw_write(masked, context);
      deeplab_result_obj[1] = (size_t)masked_obj;

      // overlay image
      size_t* overlay_image_array = APITools_MakeIntArray(context, 2);
      size_t* output_image_array_buffer = overlay_image_array + 3;
      output_image_array_buffer[0] = overlaid.rows;
      output_image_array_buffer[1] = overlaid.cols;
      deeplab_result_obj[2] = (size_t)overlay_image_array;

      size_t* overlay_obj = opencv_raw_write(overlaid, context);
      deeplab_result_obj[3] = (size_t)overlay_obj;

      // set DeepLab metadata
      const cv::Size source_size(img.cols, img.rows);  // from your input image
      const DeepLabSummary summary = process_deeplab_output(logits, shape, source_size);

      std::vector<size_t> class_results;
      class_results.reserve(summary.class_ids.size());

      // build results
      for(size_t i = 0; i < summary.class_ids.size(); ++i) {
         size_t* deeplab_cls_obj = APITools_CreateObject(context, L"API.Onnx.DeepLabClassification");

         // build polygon list for this class
         if(deeplab_cls_obj) {
            const size_t cls_id = summary.class_ids[i];

            std::vector<size_t*> poly_objs;
            auto polys = extract_polygons(summary.class_map_src, (int)cls_id, 2.0);
            for(size_t i = 0; i < polys.size(); ++i) {
               const auto& poly = polys[i];
               for(size_t k = 0; k < poly.size(); ++k) {

                  size_t* x_obj = APITools_CreateObject(context, L"System.IntRef");
                  x_obj[0] = poly[k].x;

                  size_t* y_obj = APITools_CreateObject(context, L"System.IntRef");
                  y_obj[0] = poly[k].y;

                  size_t* pair_obj = APITools_CreateObject(context, L"Collection.Tuple.Pair");
                  pair_obj[0] = (size_t)x_obj;
                  pair_obj[1] = (size_t)y_obj;

                  poly_objs.push_back(pair_obj);
               }
            }

            // copy results
            size_t* polygon_array = APITools_MakeIntArray(context, poly_objs.size());
            size_t* polygon_array_buffer = polygon_array + 3;
            for(size_t i = 0; i < poly_objs.size(); ++i) {
               polygon_array_buffer[i] = (size_t)poly_objs[i];
            }

            // set classification
            deeplab_cls_obj[0] = cls_id;

            const std::wstring& cls_name = (cls_id < deeplab_labels.size()) ? deeplab_labels[cls_id] : (L"unknown_" + std::to_wstring(cls_id));
            deeplab_cls_obj[1] = (size_t)APITools_CreateStringObject(context, cls_name);

            const double confidence = summary.coverage[i];
            *((double*)(&deeplab_cls_obj[2])) = confidence;

            deeplab_cls_obj[3] = (size_t)polygon_array;

            // add classification to results
            class_results.push_back((size_t)deeplab_cls_obj);
         }
      }
      
      // build results array
      size_t* class_array = APITools_MakeIntArray(context, class_results.size());
      size_t* class_array_ptr = class_array + 3;
      for(size_t i = 0; i < class_results.size(); ++i) {
         class_array_ptr[i] = class_results[i];
      }
      deeplab_result_obj[4] = (size_t)class_array;

      APITools_SetObjectValue(context, 0, deeplab_result_obj);

      const auto end = std::chrono::high_resolution_clock::now();
      const auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
      std::wcerr << L"=> ONNX Deeplab inference completed in " << duration << L" ms." << std::endl;
   }
   catch(const Ort::Exception& e) {
      std::wcerr << L"ONNX Runtime Error: " << e.what() << std::endl;
   }
   catch(const std::exception& e) {
      std::wcerr << L"ONNX Runtime Error: " << e.what() << std::endl;
   }
}

// Process OpenPose image using ONNX model
static void openpose_image_inf(VMContext& context) {
   auto start = std::chrono::high_resolution_clock::now();

   APITOOLS_ARG(Ort::Session, session, SESSION_KIND, 1);

   APITOOLS_ARRAY(input_array, 2, APITOOLS_BYTE_ARRAY);
   const long input_size = ((long)APITools_GetArraySize(input_array));
   const unsigned char* input_bytes = (unsigned char*)APITools_GetArray(input_array);

   APITOOLS_ARRAY(labels_array, 3, APITOOLS_STRING_ARRAY);
   const long labels_size = ((long)APITools_GetArraySize(labels_array));
   const size_t* labels_objs = APITools_GetArray(labels_array);

   // Validate parameters
   if(!session || !input_bytes || !labels_objs) {
      return;
   }

   try {
      cv::Mat buf(1, (int)input_size, CV_8U, (void*)input_bytes);
      cv::Mat img = image_imdecode(buf, cv::IMREAD_COLOR);
      if(img.empty()) {
         std::wcerr << L"Failed to read image!" << std::endl;
         return;
      }

      // Preprocess image for OpenPose
      Ort::AllocatorWithDefaultOptions alloc;

      std::string in_name = session->GetInputNameAllocated(0, alloc).get();
      std::vector<std::string> out_names_s;
      size_t output_count = session->GetOutputCount();
      std::vector<const char*> out_names(output_count);
      out_names_s.resize(output_count);
      for(size_t i = 0; i < output_count; ++i) {
         out_names_s[i] = session->GetOutputNameAllocated(i, alloc).get(); out_names[i] = out_names_s[i].c_str();
      }

      // Input shape/type — keep the TypeInfo alive: GetTensorTypeAndShapeInfo()
      // is a view (see yolo path); the temporary version returned garbage shapes,
      // silently forcing the 368x368 fallback below
      Ort::TypeInfo input_type_info = session->GetInputTypeInfo(0);
      auto input_type_shape = input_type_info.GetTensorTypeAndShapeInfo();
      auto input_shape_vec = input_type_shape.GetShape(); // expect [1,3,H,W]
      int input_height = input_shape_vec.size() >= 3 && input_shape_vec[2] > 0 ? (int)input_shape_vec[2] : 368;
      int input_width = input_shape_vec.size() >= 4 && input_shape_vec[3] > 0 ? (int)input_shape_vec[3] : 368;
      auto input_elem = input_type_shape.GetElementType();

      // Preprocess with letterbox (aspect-preserving resize + padding)
      std::vector<float> input_tensor_data;
      float lb_scale = 1.f;
      int lb_pad_x = 0, lb_pad_y = 0;
      openpose_preprocess(img, input_width, input_height, input_tensor_data, lb_scale, lb_pad_x, lb_pad_y);

      // Match FP32 / FP16, same helper as YOLO / DeepLab / ResNet
      std::vector<int64_t> input_shape{ 1, 3, input_height, input_width };
      // outlives the Run below -- the FP16 tensor wraps this buffer, it does not copy
      std::vector<uint16_t> input_half;
      Ort::Value input = make_tensor_match_input_type(
         input_tensor_data, {
            input_shape.begin(),
            input_shape.end()
         },
         input_elem, input_half);

      // Run
      const char* in_names[] = { in_name.c_str() };
      auto outs = session->Run(
         Ort::RunOptions{ nullptr },
         in_names,
         &input,
         1,
         out_names.data(),
         out_names.size());

      size_t heat_i = SIZE_MAX;
      int num_channel = 0, heatmap_height = 0, heatmap_width = 0;
      int channel_offset = 0; // for 57 = [38 PAFs | 19 heatmaps]
      int total_channels = 0; // actual channels in the tensor

      auto score_channels = [](int c) -> int {
         // prefer exact known sizes, then closeness to 19
         if(c == 19 || c == 26 || c == 18 || c == 25) {
            return 1000;
         }

         if(c == 57) {
            return 900; // HM+PAF concat
         }

         return 100 - std::min(std::abs(c - 19), std::abs(c - 26));
      };

      int best = -1;
      for(size_t i = 0; i < outs.size(); ++i) {
         auto s = outs[i].GetTensorTypeAndShapeInfo().GetShape();
         if(s.size() == 4 && s[0] == 1) {
           int c = (int)s[1], h = (int)s[2], w = (int)s[3];
           if(h >= 8 && w >= 8 && h <= 2048 && w <= 2048) {
              int sc = score_channels(c) + (int)std::log2((double)h * w);
              if(sc > best) {
                 best = sc; heat_i = (size_t)i;
                 total_channels = c;
                 heatmap_height = h; 
                 heatmap_width = w;
              }
           }            
         }
      }
      // bail if truly nothing plausible
      if(heat_i == SIZE_MAX) {
         std::wcerr << L"No heatmap-like output found (none were 4D with N=1 and reasonable HxW)." << std::endl;
         return;
      }

      // decide how many HM channels and where they start
      if(total_channels == 57) { 
         num_channel = 19; 
         channel_offset = 38; 
      }
      else if(total_channels == 26 || total_channels == 25) { 
         num_channel = total_channels; 
      }
      else if(total_channels == 19 || total_channels == 18) { 
         num_channel = total_channels; 
      }
      else if(total_channels > 19 && total_channels < 128) { 
         num_channel = std::min(total_channels, 26); 
      } // generic fallback
      else { 
         num_channel = std::min(total_channels, 26); 
      }

      std::vector<float> widened;
      const float* base = output_floats(outs[heat_i], widened);
      require_numbers(base, outs[heat_i].GetTensorTypeAndShapeInfo().GetElementCount(), true);
      auto atHM = [&](size_t k, size_t y, size_t x) -> float {
         const size_t kk = k + channel_offset; // skips PAFs if needed
         // NCHW: [1, C_total, H, W]
         size_t idx = (size_t)kk * heatmap_height * heatmap_width + (size_t)y * heatmap_width + x;
         return base[idx];         
      };

      // find peaks (skip background = last channel)
      const size_t NUM_KP = std::max(0, std::min(num_channel - 1, 25)); // works for 18/19 and 25/26
      const float PEAK_THRESH = 0.02f;
      const float KP_BOX_THRESH = 0.02f;
      const int MIN_VALID_KP = 4;

      std::vector<KP> kps(NUM_KP, { -1.f, -1.f, 0.f });

      float minx = 1e9f, miny = 1e9f, maxx = -1e9f, maxy = -1e9f;
      int valid = 0;

      for(size_t k = 0; k < NUM_KP; ++k) {
         float bestv = -1e9f; int bx = -1, by = -1;
         for(int y = 0; y < heatmap_height; ++y) {
            for(int x = 0; x < heatmap_width; ++x) {
               float v = atHM(k, (size_t)y, (size_t)x);
               if(v > bestv) { bestv = v; by = y; bx = x; }
            }
         }
         if(bestv >= PEAK_THRESH && bx >= 0 && by >= 0) {
            // Keypoints are decoded in model-input (letterboxed) pixel space.
            // Map them back into the original image (crop) space by undoing
            // the letterbox padding and scale.
            float px = bx * (float)input_width / (float)heatmap_width;
            float py = by * (float)input_height / (float)heatmap_height;

            px = (px - (float)lb_pad_x) / lb_scale;
            py = (py - (float)lb_pad_y) / lb_scale;
            px = std::max(0.0f, std::min(px, (float)(img.cols - 1)));
            py = std::max(0.0f, std::min(py, (float)(img.rows - 1)));

            kps[k] = { px, py, bestv };

            if(bestv >= KP_BOX_THRESH) {
               minx = std::min(minx, px); miny = std::min(miny, py);
               maxx = std::max(maxx, px); maxy = std::max(maxy, py);
               ++valid;
            }
         }
      }

      cv::Rect person_bb;
      if(valid >= MIN_VALID_KP) {
         person_bb = cv::Rect(
            (int)std::max(0.f, minx), (int)std::max(0.f, miny),
            (int)std::max(1.f, maxx - minx), (int)std::max(1.f, maxy - miny)
         ) & cv::Rect(0, 0, img.cols, img.rows);
      }

      // Build results
      size_t* openpose_result_obj = APITools_CreateObject(context, L"API.Onnx.OpenPoseResult");

      // Normalize bbox to [0,1]
      double xn = person_bb.x / (double)img.cols;
      double yn = person_bb.y / (double)img.rows;
      double wn = person_bb.width / (double)img.cols;
      double hn = person_bb.height / (double)img.rows;

      *((double*)(&openpose_result_obj[0])) = xn;
      *((double*)(&openpose_result_obj[1])) = yn;
      *((double*)(&openpose_result_obj[2])) = wn;
      *((double*)(&openpose_result_obj[3])) = hn;
      
      std::vector<size_t> class_results;
      class_results.reserve(NUM_KP);

      for(size_t i = 0; i < NUM_KP; ++i) {
         size_t* openpose_class_obj = APITools_CreateObject(context, L"API.Onnx.OpenPoseClassification");
         if(openpose_class_obj) {
            const KP& p = kps[i];
            double x_norm = (p.conf > 0.f) ? (p.x / (double)img.cols) : -1.0;
            double y_norm = (p.conf > 0.f) ? (p.y / (double)img.rows) : -1.0;

            openpose_class_obj[0] = i; // id
            if(i < (size_t)labels_size) {
               // a received (possibly young) label into an old result object (#864)
               openpose_class_obj[1] = labels_objs[i]; // name
               APITools_WriteBarrier(context, openpose_class_obj);
            }
            *((double*)(&openpose_class_obj[2])) = x_norm; // normalized x
            *((double*)(&openpose_class_obj[3])) = y_norm; // normalized y
            *((double*)(&openpose_class_obj[4])) = p.conf; // confidence

            class_results.push_back((size_t)openpose_class_obj);
         }
      }

      // Create class results array
      size_t* class_array = APITools_MakeIntArray(context, class_results.size());
      size_t* class_array_ptr = class_array + 3;
      for(size_t i = 0; i < class_results.size(); ++i) {
         class_array_ptr[i] = class_results[i];
      }
      openpose_result_obj[6] = (size_t)class_array;

      // Draw keypoints and skeleton
      cv::Mat vis = img.clone();
      for(auto& p : kps) {
         if(p.conf > PEAK_THRESH && p.x >= 0) {
            cv::Point2f pp(p.x, p.y);
            cv::circle(vis, pp, 3, { 0, 255, 255 }, -1, cv::LINE_AA);
         }
      }

      // COCO-18 skeleton pairs
      const std::pair<int, int> pairs[] = {
         {1,2},{2,3},{3,4},     // neck -> right arm
         {1,5},{5,6},{6,7},     // neck -> left arm
         {1,8},{8,9},{9,10},    // neck -> right leg
         {1,11},{11,12},{12,13},// neck -> left leg
         {1,0},                 // neck -> nose
         {0,14},{14,16},        // nose -> right eye -> right ear
         {0,15},{15,17}         // nose -> left eye -> left ear
      };

      // draw skeleton
      for(auto& pr : pairs) {
         const int a = pr.first, b = pr.second;
         if(a >= 0 && (size_t)a < NUM_KP && b >= 0 && (size_t)b < NUM_KP &&
            kps[a].conf > PEAK_THRESH && kps[b].conf > PEAK_THRESH &&
            kps[a].x >= 0 && kps[b].x >= 0) {
            cv::Point2f aa(kps[a].x, kps[a].y); cv::Point2f bb(kps[b].x, kps[b].y);
            cv::line(vis, aa, bb, { 0, 255, 0 }, 2, cv::LINE_AA);
         }
      }

      // masked image
      size_t* maked_image_array = APITools_MakeIntArray(context, 2);
      size_t* pose_image_array_buffer = maked_image_array + 3;
      pose_image_array_buffer[0] = vis.rows;
      pose_image_array_buffer[1] = vis.cols;
      openpose_result_obj[4] = (size_t)maked_image_array;

      size_t* pose_obj = opencv_raw_write(vis, context);
      openpose_result_obj[5] = (size_t)pose_obj;

      APITools_SetObjectValue(context, 0, openpose_result_obj);

      const auto end = std::chrono::high_resolution_clock::now();
      const auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
      std::wcerr << L"=> ONNX OpenPose inference completed in " << duration << L" ms." << std::endl;
   }
   catch(const Ort::Exception& e) {
      std::wcerr << L"ONNX Runtime Error: " << e.what() << std::endl;
   }
   catch(const std::exception& e) {
      std::wcerr << L"ONNX Runtime Error: " << e.what() << std::endl;
   }
}

//
// Phi-3 / SLM text generation
//

struct SLMModelInfo {
   std::string input_ids_name;
   std::string position_ids_name;
   std::string attention_mask_name;
   std::vector<std::string> past_key_names;
   std::vector<std::string> past_value_names;

   std::string logits_name;
   std::vector<std::string> present_key_names;
   std::vector<std::string> present_value_names;

   int num_layers = 0;
   int num_kv_heads = 0;
   int head_dim = 0;
   ONNXTensorElementDataType kv_type = ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT;

   // The generation loop indexes the past/present key and value name arrays in
   // parallel up to num_layers. A model that exports a different count of .key
   // vs .value tensors would otherwise be read out of bounds; these gate the
   // KV paths on all four arrays actually having num_layers entries.
   bool past_kv_consistent() const {
      return num_layers > 0 &&
             (int)past_key_names.size() == num_layers &&
             (int)past_value_names.size() == num_layers;
   }
   bool present_kv_consistent() const {
      return num_layers > 0 &&
             (int)present_key_names.size() == num_layers &&
             (int)present_value_names.size() == num_layers;
   }
};

static SLMModelInfo discover_slm_model(Ort::Session* session) {
   SLMModelInfo info;
   Ort::AllocatorWithDefaultOptions alloc;

   size_t num_inputs = session->GetInputCount();
   for(size_t i = 0; i < num_inputs; ++i) {
      std::string name = session->GetInputNameAllocated(i, alloc).get();

      if(name == "input_ids") {
         info.input_ids_name = name;
      }
      else if(name == "position_ids") {
         info.position_ids_name = name;
      }
      else if(name == "attention_mask") {
         info.attention_mask_name = name;
      }
      else if(name.length() > 4 && name.substr(name.length() - 4) == ".key") {
         info.past_key_names.push_back(name);

         // Get KV type and shape info from first key tensor
         if(info.past_key_names.size() == 1) {
            try {
               auto type_info = session->GetInputTypeInfo(i);
               auto ti = type_info.GetTensorTypeAndShapeInfo();
               info.kv_type = ti.GetElementType();
               // Shape: [batch, num_kv_heads, past_seq, head_dim]
               auto shape = ti.GetShape();
               size_t ndims = shape.size();
               if(ndims >= 4 && ndims <= 8) {
                  info.num_kv_heads = (shape[1] > 0 && shape[1] < 256) ? (int)shape[1] : 32;
                  info.head_dim = (shape[3] > 0 && shape[3] < 1024) ? (int)shape[3] : 96;
               }
            }
            catch(...) {
               // Use defaults if shape introspection fails
               info.kv_type = ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16;
               info.num_kv_heads = 32;
               info.head_dim = 96;
            }
         }
      }
      else if(name.length() > 6 && name.substr(name.length() - 6) == ".value") {
         info.past_value_names.push_back(name);
      }
   }

   size_t num_outputs = session->GetOutputCount();
   for(size_t i = 0; i < num_outputs; ++i) {
      std::string name = session->GetOutputNameAllocated(i, alloc).get();

      if(name == "logits") {
         info.logits_name = name;
      }
      else if(name.length() > 4 && name.substr(name.length() - 4) == ".key") {
         info.present_key_names.push_back(name);
      }
      else if(name.length() > 6 && name.substr(name.length() - 6) == ".value") {
         info.present_value_names.push_back(name);
      }
   }

   info.num_layers = (int)info.past_key_names.size();

   // Sort for consistent ordering
   std::sort(info.past_key_names.begin(), info.past_key_names.end());
   std::sort(info.past_value_names.begin(), info.past_value_names.end());
   std::sort(info.present_key_names.begin(), info.present_key_names.end());
   std::sort(info.present_value_names.begin(), info.present_value_names.end());

   return info;
}

// Keeps the present keys and values (outputs 1 + 2i and 2 + 2i) for the next step. What is copied,
// and fed back, is sized by the inputs' type and sizes: an output of others would be read past,
// or cut short, and one of another shape that holds as many numbers would be read laid out wrong
static void save_present_kv(std::vector<Ort::Value>& outputs, const SLMModelInfo& info,
   std::vector<std::vector<std::vector<uint8_t>>>& cache, int64_t& seq_len)
{
   const size_t elem_size = info.kv_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16 ? 2 : 4;
   for(int i = 0; i < info.num_layers; ++i) {
      const size_t key_idx = 1 + (size_t)i * 2;
      const size_t val_idx = 2 + (size_t)i * 2;

      const auto key_shape = outputs[key_idx].GetTensorTypeAndShapeInfo().GetShape();
      const size_t expected = key_shape.size() == 4 && key_shape[2] > 0 ?
         (size_t)info.num_kv_heads * (size_t)key_shape[2] * (size_t)info.head_dim : 0;
      for(const size_t at : { key_idx, val_idx }) {
         const auto present = outputs[at].GetTensorTypeAndShapeInfo();
         // [1, key-value heads, the key's length, head size], as the past it is fed back as
         const auto shape = present.GetShape();
         const bool laid_out = expected && shape.size() == 4 && shape[0] == 1 && shape[1] == info.num_kv_heads &&
            shape[2] == key_shape[2] && shape[3] == info.head_dim;
         if(!laid_out || present.GetElementType() != info.kv_type || present.GetElementCount() != expected ||
            (info.kv_type != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT &&
             info.kv_type != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16)) {
            throw output_refused("the model's present keys and values are not of the past ones' type and sizes");
         }
      }
      seq_len = key_shape[2];

      const size_t n_bytes = expected * elem_size;
      cache[i][0].resize(n_bytes);
      cache[i][1].resize(n_bytes);
      std::memcpy(cache[i][0].data(), outputs[key_idx].GetTensorRawData(), n_bytes);
      std::memcpy(cache[i][1].data(), outputs[val_idx].GetTensorRawData(), n_bytes);
   }
}

// sample_token lives in phi3_sampling.h -- a dependency-free header so its
// numeric logic can be unit tested without ONNX Runtime or a model.
#include "phi3_sampling.h"

// Extract float logits from tensor (handles FP32 and FP16)
static std::vector<float> extract_last_logits(Ort::Value& logits_tensor, int& vocab_size) {
   auto shape_info = logits_tensor.GetTensorTypeAndShapeInfo();
   auto shape = shape_info.GetShape();
   auto elem_type = shape_info.GetElementType();

   // logits shape: [1, seq_len, vocab_size]. Guard the dimension access and the
   // last-row offset so an unexpected shape yields an empty result rather than
   // an out-of-bounds vector read or a negative pointer offset.
   vocab_size = 0;
   if(shape.size() != 3 || shape[0] != 1) {
      return {};
   }
   const int seq_len = (int)shape[1];
   const int vocab = (int)shape[2];
   if(seq_len < 1 || vocab < 1) {
      return {};
   }
   // (a batch of 0 has the shape and none of the numbers)
   if(shape_info.GetElementCount() < (size_t)seq_len * (size_t)vocab) {
      return {};
   }
   vocab_size = vocab;

   std::vector<float> last_logits(vocab_size);

   if(elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
      const float* data = logits_tensor.GetTensorData<float>();
      const float* last = data + (size_t)(seq_len - 1) * (size_t)vocab_size;
      std::copy(last, last + vocab_size, last_logits.begin());
   }
   else if(elem_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
      const uint16_t* data = logits_tensor.GetTensorData<uint16_t>();
      const uint16_t* last = data + (size_t)(seq_len - 1) * (size_t)vocab_size;
      for(int j = 0; j < vocab_size; ++j) {
         last_logits[j] = half_to_float_u16(last[j]);
      }
   }
   else {
      // an unhandled logits dtype would otherwise sample silently from zeros
      // (always token 0); surface it instead
      std::wcerr << L"Unsupported logits tensor element type: " << (int)elem_type << std::endl;
      vocab_size = 0;
      return {};
   }

   return last_logits;
}

// Phi-3 / SLM text generation inference with KV cache reuse
static void phi3_text_inf(VMContext& context) {
   auto start = std::chrono::high_resolution_clock::now();

   APITOOLS_ARG(Ort::Session, session, SESSION_KIND, 1);

   // Get input token IDs
   APITOOLS_ARRAY(token_array, 2, APITOOLS_INT_ARRAY);
   const long token_count = (long)APITools_GetArraySize(token_array);
   const size_t* token_data = APITools_GetArray(token_array);

   const int max_new_tokens = (int)APITools_GetIntValue(context, 3);
   const double temperature = APITools_GetFloatValue(context, 4);
   APITOOLS_ARGS_OK;

   // Get EOS token IDs
   APITOOLS_ARRAY(eos_array, 5, APITOOLS_INT_ARRAY);
   const long eos_count = (long)APITools_GetArraySize(eos_array);
   const size_t* eos_data = APITools_GetArray(eos_array);

   if(!session || !token_data || token_count < 1 || max_new_tokens < 1) {
      return;
   }

   // Collect EOS tokens
   std::vector<int64_t> eos_tokens;
   for(long i = 0; i < eos_count; ++i) {
      eos_tokens.push_back((int64_t)eos_data[i]);
   }

   try {
      // Convert prompt token IDs
      std::vector<int64_t> prompt_tokens(token_count);
      for(long i = 0; i < token_count; ++i) {
         prompt_tokens[i] = (int64_t)token_data[i];
      }

      // Discover model I/O
      SLMModelInfo model_info = discover_slm_model(session);

      if(model_info.input_ids_name.empty() || model_info.logits_name.empty()) {
         std::wcerr << L"Could not identify SLM model input/output tensor names." << std::endl;
         return;
      }

      const bool has_kv = model_info.past_kv_consistent();
      // not where a cache that grows gives wrong output without an error (see onnx_new_session)
      SessionRecord record;
      const bool cache_wrong = registry_find(session, record) && record.growing_cache_wrong;
      const bool use_kv_cache = has_kv && model_info.present_kv_consistent() && !cache_wrong;

      std::wcerr << L"=> SLM model: " << model_info.num_layers << L" layers, "
                 << model_info.num_kv_heads << L" kv_heads, head_dim=" << model_info.head_dim
                 << (use_kv_cache ? L", kv_cache=on" : L", kv_cache=off") << std::endl;

      Ort::MemoryInfo mem_info = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);

      std::vector<int64_t> generated_tokens;
      generated_tokens.reserve((size_t)std::min(max_new_tokens, 4096));

      // Build input name list (stable across all steps)
      std::vector<std::string> in_name_strs;
      in_name_strs.push_back(model_info.input_ids_name);
      if(!model_info.position_ids_name.empty()) {
         in_name_strs.push_back(model_info.position_ids_name);
      }
      if(!model_info.attention_mask_name.empty()) {
         in_name_strs.push_back(model_info.attention_mask_name);
      }
      if(has_kv) {
         for(int i = 0; i < model_info.num_layers; ++i) {
            in_name_strs.push_back(model_info.past_key_names[i]);
            in_name_strs.push_back(model_info.past_value_names[i]);
         }
      }

      // Build output name list: logits + present KV (if caching)
      std::vector<std::string> out_name_strs;
      out_name_strs.push_back(model_info.logits_name);
      if(use_kv_cache) {
         for(int i = 0; i < model_info.num_layers; ++i) {
            out_name_strs.push_back(model_info.present_key_names[i]);
            out_name_strs.push_back(model_info.present_value_names[i]);
         }
      }

      std::vector<const char*> in_names(in_name_strs.size());
      for(size_t i = 0; i < in_name_strs.size(); ++i) {
         in_names[i] = in_name_strs[i].c_str();
      }
      std::vector<const char*> out_names(out_name_strs.size());
      for(size_t i = 0; i < out_name_strs.size(); ++i) {
         out_names[i] = out_name_strs[i].c_str();
      }

      // KV cache storage: kv_cache[layer][0=key,1=value] = raw bytes
      const size_t kv_elem_size = (model_info.kv_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) ? 2 : 4;
      int64_t kv_seq_len = 0;
      std::vector<std::vector<std::vector<uint8_t>>> kv_cache;
      if(use_kv_cache) {
         kv_cache.resize(model_info.num_layers, std::vector<std::vector<uint8_t>>(2));
      }

      int64_t total_seq_len = (int64_t)prompt_tokens.size();

      // Generation loop with KV cache reuse
      for(int step = 0; step < max_new_tokens; ++step) {
         // Prepare per-step data (must outlive inputs vector until after Run)
         std::vector<int64_t> step_ids;
         std::vector<int64_t> step_pos;
         std::vector<int64_t> step_mask;
         std::vector<int64_t> ids_shape, pos_shape, mask_shape;

         if(!use_kv_cache || step == 0) {
            // Prefill (or no-cache mode): pass full sequence
            if(use_kv_cache) {
               step_ids = prompt_tokens;
            }
            else {
               // No cache: rebuild full sequence each step
               step_ids = prompt_tokens;
               for(auto t : generated_tokens) {
                  step_ids.push_back(t);
               }
            }
            int64_t seq_len = (int64_t)step_ids.size();
            ids_shape = {1, seq_len};

            step_pos.resize(seq_len);
            for(int64_t p = 0; p < seq_len; ++p) {
               step_pos[p] = p;
            }
            pos_shape = {1, seq_len};

            step_mask.assign(seq_len, 1);
            mask_shape = {1, seq_len};
         }
         else {
            // Decode: pass only the new token + cached KV
            step_ids = {generated_tokens.back()};
            ids_shape = {1, 1};

            step_pos = {total_seq_len - 1};
            pos_shape = {1, 1};

            step_mask.assign(total_seq_len, 1);
            mask_shape = {1, total_seq_len};
         }

         // Build input tensors
         std::vector<Ort::Value> inputs;

         inputs.push_back(Ort::Value::CreateTensor<int64_t>(
            mem_info, step_ids.data(), step_ids.size(),
            ids_shape.data(), ids_shape.size()));

         if(!model_info.position_ids_name.empty()) {
            inputs.push_back(Ort::Value::CreateTensor<int64_t>(
               mem_info, step_pos.data(), step_pos.size(),
               pos_shape.data(), pos_shape.size()));
         }

         if(!model_info.attention_mask_name.empty()) {
            inputs.push_back(Ort::Value::CreateTensor<int64_t>(
               mem_info, step_mask.data(), step_mask.size(),
               mask_shape.data(), mask_shape.size()));
         }

         if(has_kv) {
            if(!use_kv_cache || step == 0) {
               // Empty past KV for prefill / no-cache
               for(int i = 0; i < model_info.num_layers; ++i) {
                  std::vector<int64_t> kv_shape = {1, (int64_t)model_info.num_kv_heads, 0, (int64_t)model_info.head_dim};
                  inputs.push_back(Ort::Value::CreateTensor(
                     mem_info, (float*)nullptr, 0,
                     kv_shape.data(), kv_shape.size(),
                     model_info.kv_type));
                  inputs.push_back(Ort::Value::CreateTensor(
                     mem_info, (float*)nullptr, 0,
                     kv_shape.data(), kv_shape.size(),
                     model_info.kv_type));
               }
            }
            else {
               // Feed cached KV from previous step
               for(int i = 0; i < model_info.num_layers; ++i) {
                  std::vector<int64_t> kv_shape = {1, (int64_t)model_info.num_kv_heads, kv_seq_len, (int64_t)model_info.head_dim};
                  size_t n_bytes = (size_t)model_info.num_kv_heads * kv_seq_len * model_info.head_dim * kv_elem_size;
                  inputs.push_back(Ort::Value::CreateTensor(
                     mem_info, (void*)kv_cache[i][0].data(), n_bytes,
                     kv_shape.data(), kv_shape.size(),
                     model_info.kv_type));
                  inputs.push_back(Ort::Value::CreateTensor(
                     mem_info, (void*)kv_cache[i][1].data(), n_bytes,
                     kv_shape.data(), kv_shape.size(),
                     model_info.kv_type));
               }
            }
         }

         // Run inference
         auto outputs = session->Run(
            Ort::RunOptions{nullptr},
            in_names.data(),
            inputs.data(),
            inputs.size(),
            out_names.data(),
            out_names.size());

         // Extract logits and sample
         int vocab_size = 0;
         std::vector<float> last_logits = extract_last_logits(outputs[0], vocab_size);
         if(vocab_size < 1) {
            throw output_refused("the model's logits are not [1, sequence, vocabulary] of FP32 or FP16");
         }
         int64_t next_token = sample_token(last_logits.data(), vocab_size, temperature);

         // Check EOS
         bool is_eos = false;
         for(auto eos : eos_tokens) {
            if(next_token == eos) { is_eos = true; break; }
         }
         if(is_eos) break;

         generated_tokens.push_back(next_token);
         total_seq_len++;

         // Save present KV cache for next step
         if(use_kv_cache) {
            save_present_kv(outputs, model_info, kv_cache, kv_seq_len);
         }
      }

      // Build Objeck result
      size_t* phi3_result_obj = APITools_CreateObject(context, L"API.Onnx.Phi3Result");

      // Copy generated tokens
      size_t* gen_token_array = APITools_MakeIntArray(context, generated_tokens.size());
      size_t* gen_token_buffer = gen_token_array + 3;
      for(size_t i = 0; i < generated_tokens.size(); ++i) {
         gen_token_buffer[i] = (size_t)generated_tokens[i];
      }
      phi3_result_obj[0] = (size_t)gen_token_array;

      APITools_SetObjectValue(context, 0, phi3_result_obj);

      auto end = std::chrono::high_resolution_clock::now();
      auto duration_ms = std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
      double tps = (duration_ms > 0) ? (generated_tokens.size() * 1000.0 / duration_ms) : 0;
      std::wcerr << L"=> SLM generation: " << generated_tokens.size() << L" tokens in "
                 << duration_ms << L" ms (" << format_rate(tps) << L" tok/s)" << std::endl;
   }
   catch(const Ort::Exception& e) {
      std::wcerr << L"ONNX Runtime Error: " << e.what() << std::endl;
   }
   catch(const std::exception& e) {
      std::wcerr << L"ONNX Runtime Error: " << e.what() << std::endl;
   }
}

//
// Phi-3 Vision (multimodal) inference
//

// CLIP normalization constants
static const float CLIP_MEAN[] = {0.48145466f, 0.4578275f, 0.40821073f};
static const float CLIP_STD[]  = {0.26862954f, 0.26130258f, 0.27577711f};

// HD transform: calculate output size for an image
static std::pair<int,int> calc_hd_transform_size(int width, int height, int hd_num = 16) {
   bool transposed = false;
   if(width < height) {
      std::swap(width, height);
      transposed = true;
   }
   double ratio = (double)width / height;
   int scale = 1;
   while(scale * (int)std::ceil((double)scale / ratio) <= hd_num) {
      scale++;
   }
   scale--;

   int new_w = scale * 336;
   int new_h = (int)(new_w / ratio);

   // Pad height to multiple of 336
   int padded_h = (int)(std::ceil((double)new_h / 336.0) * 336);
   int padded_w = new_w;

   if(transposed) {
      std::swap(padded_w, padded_h);
   }
   return {padded_w, padded_h};
}

// Calculate number of image tokens for given image dimensions
static int calc_num_image_tokens(int width, int height, int hd_num = 16) {
   auto [pw, ph] = calc_hd_transform_size(width, height, hd_num);
   int h_crops = ph / 336;
   int w_crops = pw / 336;
   return (h_crops * w_crops + 1) * 144 + 1 + (h_crops + 1) * 12;
}

// Preprocess image for Phi-3 Vision: HD transform + CLIP normalization + crop splitting
// Returns pixel_values [1, num_crops+1, 3, 336, 336] and image_sizes [1, 2]
static bool phi3v_preprocess_image(
   const std::vector<uint8_t>& jpeg_bytes,
   int num_crops,
   std::vector<float>& pixel_values,
   int& actual_num_crops,
   int& padded_h, int& padded_w,
   int& num_img_tokens)
{
   // Decode image
   cv::Mat img = image_imdecode(cv::Mat(jpeg_bytes), cv::IMREAD_COLOR);
   if(img.empty()) return false;
   cv::cvtColor(img, img, cv::COLOR_BGR2RGB);

   int orig_w = img.cols, orig_h = img.rows;

   // HD transform: determine resize dimensions
   bool transposed = false;
   int work_w = orig_w, work_h = orig_h;
   if(work_w < work_h) {
      std::swap(work_w, work_h);
      transposed = true;
   }

   double ratio = (double)work_w / work_h;
   int scale = 1;
   while(scale * (int)std::ceil((double)scale / ratio) <= num_crops) {
      scale++;
   }
   scale--;

   int new_w = scale * 336;
   int new_h = (int)(new_w / ratio);

   // Resize (in landscape orientation)
   cv::Mat resized;
   if(transposed) {
      cv::resize(img, resized, cv::Size(new_h, new_w), 0, 0, cv::INTER_CUBIC);
   } else {
      cv::resize(img, resized, cv::Size(new_w, new_h), 0, 0, cv::INTER_CUBIC);
   }

   // Pad to multiple of 336 with white (255)
   int rh = resized.rows, rw = resized.cols;
   int tar_h = (int)(std::ceil((double)rh / 336.0) * 336);
   int tar_w = (int)(std::ceil((double)rw / 336.0) * 336);
   int top_pad = (tar_h - rh) / 2;
   int bot_pad = tar_h - rh - top_pad;
   int left_pad = (tar_w - rw) / 2;
   int right_pad = tar_w - rw - left_pad;

   cv::Mat padded;
   cv::copyMakeBorder(resized, padded, top_pad, bot_pad, left_pad, right_pad,
                      cv::BORDER_CONSTANT, cv::Scalar(255, 255, 255));

   padded_h = padded.rows;
   padded_w = padded.cols;
   int h_crops = padded_h / 336;
   int w_crops = padded_w / 336;
   int local_crops = h_crops * w_crops;
   actual_num_crops = local_crops + 1; // +1 for global
   num_img_tokens = (local_crops + 1) * 144 + 1 + (h_crops + 1) * 12;

   // Convert to float [0,1] and normalize with CLIP stats
   cv::Mat float_img;
   padded.convertTo(float_img, CV_32FC3, 1.0 / 255.0);

   // Create global image: bicubic resize to 336x336
   cv::Mat global_img;
   cv::resize(float_img, global_img, cv::Size(336, 336), 0, 0, cv::INTER_CUBIC);

   // Allocate output: (num_crops+1) x 3 x 336 x 336
   int total_crops = num_crops + 1; // padded to max
   pixel_values.resize(total_crops * 3 * 336 * 336, 0.0f);

   // Helper: write a 336x336 crop to pixel_values at given crop index (CHW format, normalized)
   auto write_crop = [&](const cv::Mat& crop, int crop_idx) {
      for(int c = 0; c < 3; ++c) {
         for(int y = 0; y < 336; ++y) {
            for(int x = 0; x < 336; ++x) {
               float val = crop.at<cv::Vec3f>(y, x)[c];
               val = (val - CLIP_MEAN[c]) / CLIP_STD[c];
               int offset = crop_idx * (3 * 336 * 336) + c * (336 * 336) + y * 336 + x;
               pixel_values[offset] = val;
            }
         }
      }
   };

   // Crop 0: global image
   write_crop(global_img, 0);

   // Crops 1..local_crops: local 336x336 patches from HD image
   int crop_idx = 1;
   for(int r = 0; r < h_crops; ++r) {
      for(int col = 0; col < w_crops; ++col) {
         cv::Rect roi(col * 336, r * 336, 336, 336);
         cv::Mat patch = float_img(roi);
         write_crop(patch, crop_idx++);
      }
   }

   return true;
}

// Phi-3 Vision multimodal text generation
// Context layout: [0]=result, [1]=vision_session, [2]=embed_session, [3]=decoder_session,
//                 [4]=image_bytes, [5]=prefix_tokens, [6]=suffix_tokens,
//                 [7]=max_tokens, [8]=temperature, [9]=eos_tokens
static void phi3_vision_inf(VMContext& context) {
   auto start = std::chrono::high_resolution_clock::now();

   APITOOLS_ARG(Ort::Session, vision_session, SESSION_KIND, 1);
   APITOOLS_ARG(Ort::Session, embed_session, SESSION_KIND, 2);
   APITOOLS_ARG(Ort::Session, decoder_session, SESSION_KIND, 3);

   // Image bytes
   APITOOLS_ARRAY(img_array, 4, APITOOLS_BYTE_ARRAY);
   const long img_size = (long)APITools_GetArraySize(img_array);
   const unsigned char* img_data = (unsigned char*)APITools_GetArray(img_array);

   // Prefix tokens (before image placeholder)
   APITOOLS_ARRAY(prefix_array, 5, APITOOLS_INT_ARRAY);
   const long prefix_count = (long)APITools_GetArraySize(prefix_array);
   const size_t* prefix_data = APITools_GetArray(prefix_array);

   // Suffix tokens (after image placeholder)
   APITOOLS_ARRAY(suffix_array, 6, APITOOLS_INT_ARRAY);
   const long suffix_count = (long)APITools_GetArraySize(suffix_array);
   const size_t* suffix_data = APITools_GetArray(suffix_array);

   const int max_new_tokens = (int)APITools_GetIntValue(context, 7);
   const double temperature = APITools_GetFloatValue(context, 8);
   APITOOLS_ARGS_OK;

   // EOS tokens
   APITOOLS_ARRAY(eos_array, 9, APITOOLS_INT_ARRAY);
   const long eos_count = (long)APITools_GetArraySize(eos_array);
   const size_t* eos_data = APITools_GetArray(eos_array);

   if(!vision_session || !embed_session || !decoder_session || img_size < 1) {
      return;
   }

   std::vector<int64_t> eos_tokens;
   for(long i = 0; i < eos_count; ++i) {
      eos_tokens.push_back((int64_t)eos_data[i]);
   }

   try {
      // Step 1: Image preprocessing
      std::vector<uint8_t> jpeg_bytes(img_data, img_data + img_size);

      const int NUM_CROPS = 16;
      std::vector<float> pixel_values;
      int actual_crops, pad_h, pad_w, num_img_tokens;
      if(!phi3v_preprocess_image(jpeg_bytes, NUM_CROPS, pixel_values, actual_crops, pad_h, pad_w, num_img_tokens)) {
         std::wcerr << L"Failed to preprocess image" << std::endl;
         return;
      }

      std::wcerr << L"=> Vision: " << pad_w << L"x" << pad_h
                 << L", crops=" << actual_crops << L", img_tokens=" << num_img_tokens << std::endl;

      Ort::MemoryInfo mem_info = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);

      // Step 2: Run vision model
      // Detect expected input type for pixel_values
      ONNXTensorElementDataType pv_expected_type;
      {
         Ort::AllocatorWithDefaultOptions alloc;
         auto type_info = vision_session->GetInputTypeInfo(0);
         pv_expected_type = type_info.GetTensorTypeAndShapeInfo().GetElementType();
      }

      // pixel_values: [1, num_crops+1, 3, 336, 336] - padded to max
      std::vector<int64_t> pv_shape = {1, (int64_t)(NUM_CROPS + 1), 3, 336, 336};
      std::vector<uint16_t> pixel_values_fp16;
      Ort::Value pv_tensor{nullptr};

      if(pv_expected_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
         pixel_values_fp16.resize(pixel_values.size());
         for(size_t i = 0; i < pixel_values.size(); ++i) {
            pixel_values_fp16[i] = f32_to_f16(pixel_values[i]);
         }
         pv_tensor = Ort::Value::CreateTensor(
            mem_info, pixel_values_fp16.data(), pixel_values_fp16.size() * sizeof(uint16_t),
            pv_shape.data(), pv_shape.size(),
            ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16);
      }
      else {
         pv_tensor = Ort::Value::CreateTensor<float>(
            mem_info, pixel_values.data(), pixel_values.size(),
            pv_shape.data(), pv_shape.size());
      }

      // image_sizes: [1, 2] = {padded_h, padded_w}
      std::vector<int64_t> img_sizes_data = {(int64_t)pad_h, (int64_t)pad_w};
      std::vector<int64_t> img_sizes_shape = {1, 2};
      Ort::Value img_sizes_tensor = Ort::Value::CreateTensor<int64_t>(
         mem_info, img_sizes_data.data(), img_sizes_data.size(),
         img_sizes_shape.data(), img_sizes_shape.size());

      const char* vision_in_names[] = {"pixel_values", "image_sizes"};
      const char* vision_out_names[] = {"visual_features"};
      std::vector<Ort::Value> vision_inputs;
      vision_inputs.push_back(std::move(pv_tensor));
      vision_inputs.push_back(std::move(img_sizes_tensor));

      auto vision_outputs = vision_session->Run(
         Ort::RunOptions{nullptr},
         vision_in_names, vision_inputs.data(), vision_inputs.size(),
         vision_out_names, 1);

      // visual_features shape
      auto vf_info = vision_outputs[0].GetTensorTypeAndShapeInfo();
      auto vf_shape = vf_info.GetShape();
      auto vf_type = vf_info.GetElementType();
      if(vf_shape.size() != 3 || vf_shape[0] != 1 || vf_shape[1] < 1 || vf_shape[2] < 1) {
         throw output_refused("the image tower's output is not [1, tokens, hidden]");
      }
      int64_t vf_tokens = vf_shape[1];
      int64_t hidden_size = vf_shape[2];
      std::wcerr << L"=> Visual features: [" << vf_shape[0] << L"," << vf_tokens
                 << L"," << hidden_size << L"] type=" << vf_type << std::endl;

      // Step 3: Build input_ids with image placeholder tokens
      const int64_t IMG_PLACEHOLDER = -1;
      std::vector<int64_t> input_ids;
      for(long i = 0; i < prefix_count; ++i) {
         input_ids.push_back((int64_t)prefix_data[i]);
      }
      int64_t img_start_pos = (int64_t)input_ids.size();
      for(int64_t i = 0; i < vf_tokens; ++i) {
         input_ids.push_back(IMG_PLACEHOLDER);
      }
      for(long i = 0; i < suffix_count; ++i) {
         input_ids.push_back((int64_t)suffix_data[i]);
      }

      // Step 4: Run embedding model on input_ids
      std::vector<int64_t> embed_ids = input_ids;
      for(auto& id : embed_ids) {
         if(id == IMG_PLACEHOLDER) id = 0;
      }

      int64_t seq_len = (int64_t)embed_ids.size();
      std::vector<int64_t> embed_ids_shape = {1, seq_len};

      const char* embed_in_names[] = {"input_ids"};
      const char* embed_out_names[] = {"inputs_embeds"};
      std::vector<Ort::Value> embed_inputs;
      embed_inputs.push_back(Ort::Value::CreateTensor<int64_t>(
         mem_info, embed_ids.data(), embed_ids.size(),
         embed_ids_shape.data(), embed_ids_shape.size()));

      auto embed_outputs = embed_session->Run(
         Ort::RunOptions{nullptr},
         embed_in_names, embed_inputs.data(), embed_inputs.size(),
         embed_out_names, 1);

      // inputs_embeds: [1, seq_len, hidden_size]. The visual features are written into it, so
      // it has to be of the image tower's hidden size and hold a row for each token
      const auto check_embeds = [hidden_size](const Ort::Value& embeds, int64_t tokens) {
         const auto shape = embeds.GetTensorTypeAndShapeInfo().GetShape();
         if(shape.size() != 3 || shape[0] != 1 || shape[1] != tokens) {
            throw output_refused("the text embedding's output is not [1, tokens, hidden]");
         }
         if(shape[2] != hidden_size) {
            throw output_refused("the image tower's hidden size is not the text embedding's");
         }
      };
      check_embeds(embed_outputs[0], seq_len);
      // the features are written into the embeddings, in the embeddings' own type
      const auto fuse = [&](Ort::Value& embeds) {
         const auto embed_type = embeds.GetTensorTypeAndShapeInfo().GetElementType();
         const auto known = [](ONNXTensorElementDataType type) {
            return type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT || type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16;
         };
         if(!known(embed_type) || !known(vf_type)) {
            throw output_refused("the image features and the text embeddings are not both FP32 or FP16");
         }

         const size_t first = (size_t)(img_start_pos * hidden_size);
         const size_t count = (size_t)(vf_tokens * hidden_size);
         if(embed_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
            float* to = embeds.GetTensorMutableData<float>() + first;
            if(vf_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
               std::memcpy(to, vision_outputs[0].GetTensorData<float>(), count * sizeof(float));
            }
            else {
               const uint16_t* from = vision_outputs[0].GetTensorData<uint16_t>();
               for(size_t i = 0; i < count; ++i) {
                  to[i] = half_to_float_u16(from[i]);
               }
            }
         }
         else {
            uint16_t* to = embeds.GetTensorMutableData<uint16_t>() + first;
            if(vf_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
               std::memcpy(to, vision_outputs[0].GetTensorData<uint16_t>(), count * sizeof(uint16_t));
            }
            else {
               const float* from = vision_outputs[0].GetTensorData<float>();
               for(size_t i = 0; i < count; ++i) {
                  to[i] = f64_to_f16(from[i]);
               }
            }
         }
      };

      // Step 5: Fuse visual features into embeddings at placeholder positions
      fuse(embed_outputs[0]);

      // Step 6: Discover decoder model I/O
      SLMModelInfo decoder_info = discover_slm_model(decoder_session);

      std::string embeds_input_name;
      {
         Ort::AllocatorWithDefaultOptions alloc;
         size_t ni = decoder_session->GetInputCount();
         for(size_t i = 0; i < ni; ++i) {
            std::string name = decoder_session->GetInputNameAllocated(i, alloc).get();
            if(name == "inputs_embeds") {
               embeds_input_name = name;
               break;
            }
         }
      }

      if(embeds_input_name.empty()) {
         std::wcerr << L"Decoder model does not have inputs_embeds input" << std::endl;
         return;
      }

      // Step 7: Build decoder input/output names
      bool has_kv = decoder_info.past_kv_consistent();
      bool use_kv_cache = false; // DML GQA decode bug produces garbage with KV cache; use full recompute

      std::vector<std::string> dec_out_strs;
      dec_out_strs.push_back(decoder_info.logits_name);
      if(use_kv_cache) {
         for(int i = 0; i < decoder_info.num_layers; ++i) {
            dec_out_strs.push_back(decoder_info.present_key_names[i]);
            dec_out_strs.push_back(decoder_info.present_value_names[i]);
         }
      }
      std::vector<const char*> dec_out_names(dec_out_strs.size());
      for(size_t i = 0; i < dec_out_strs.size(); ++i) {
         dec_out_names[i] = dec_out_strs[i].c_str();
      }

      std::vector<std::string> dec_in_strs;
      dec_in_strs.push_back(embeds_input_name);
      if(!decoder_info.position_ids_name.empty()) {
         dec_in_strs.push_back(decoder_info.position_ids_name);
      }
      if(!decoder_info.attention_mask_name.empty()) {
         dec_in_strs.push_back(decoder_info.attention_mask_name);
      }
      if(has_kv) {
         for(int i = 0; i < decoder_info.num_layers; ++i) {
            dec_in_strs.push_back(decoder_info.past_key_names[i]);
            dec_in_strs.push_back(decoder_info.past_value_names[i]);
         }
      }
      std::vector<const char*> dec_in_names(dec_in_strs.size());
      for(size_t i = 0; i < dec_in_strs.size(); ++i) {
         dec_in_names[i] = dec_in_strs[i].c_str();
      }

      std::wcerr << L"=> Vision decoder: " << decoder_info.num_layers << L" layers, "
                 << decoder_info.num_kv_heads << L" kv_heads, head_dim=" << decoder_info.head_dim
                 << (use_kv_cache ? L", kv_cache=on" : L", kv_cache=off") << std::endl;

      // KV cache storage
      const size_t kv_elem_size = (decoder_info.kv_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) ? 2 : 4;
      int64_t kv_seq_len = 0;
      std::vector<std::vector<std::vector<uint8_t>>> kv_cache;
      if(use_kv_cache) {
         kv_cache.resize(decoder_info.num_layers, std::vector<std::vector<uint8_t>>(2));
      }

      // Step 8: First decoder pass (prefill) with fused embeddings
      std::vector<int64_t> generated_tokens;
      generated_tokens.reserve((size_t)std::min(max_new_tokens, 4096));

      int64_t total_seq = seq_len;

      {
         std::vector<Ort::Value> dec_inputs;
         dec_inputs.push_back(std::move(embed_outputs[0]));

         std::vector<int64_t> pos_ids(total_seq);
         std::vector<int64_t> pos_shape = {1, total_seq};
         if(!decoder_info.position_ids_name.empty()) {
            for(int64_t p = 0; p < total_seq; ++p) pos_ids[p] = p;
            dec_inputs.push_back(Ort::Value::CreateTensor<int64_t>(
               mem_info, pos_ids.data(), pos_ids.size(),
               pos_shape.data(), pos_shape.size()));
         }

         std::vector<int64_t> mask(total_seq, 1);
         std::vector<int64_t> mask_shape = {1, total_seq};
         if(!decoder_info.attention_mask_name.empty()) {
            dec_inputs.push_back(Ort::Value::CreateTensor<int64_t>(
               mem_info, mask.data(), mask.size(),
               mask_shape.data(), mask_shape.size()));
         }

         if(has_kv) {
            for(int i = 0; i < decoder_info.num_layers; ++i) {
               std::vector<int64_t> kv_shape = {1, (int64_t)decoder_info.num_kv_heads, 0, (int64_t)decoder_info.head_dim};
               dec_inputs.push_back(Ort::Value::CreateTensor(
                  mem_info, (float*)nullptr, 0,
                  kv_shape.data(), kv_shape.size(),
                  decoder_info.kv_type));
               dec_inputs.push_back(Ort::Value::CreateTensor(
                  mem_info, (float*)nullptr, 0,
                  kv_shape.data(), kv_shape.size(),
                  decoder_info.kv_type));
            }
         }

         auto dec_outputs = decoder_session->Run(
            Ort::RunOptions{nullptr},
            dec_in_names.data(), dec_inputs.data(), dec_inputs.size(),
            dec_out_names.data(), dec_out_names.size());

         int vocab_size = 0;
         std::vector<float> last_logits = extract_last_logits(dec_outputs[0], vocab_size);
         if(vocab_size < 1) {
            throw output_refused("the model's logits are not [1, sequence, vocabulary] of FP32 or FP16");
         }
         int64_t next_token = sample_token(last_logits.data(), vocab_size, temperature);

         // Save KV cache from prefill
         if(use_kv_cache) {
            save_present_kv(dec_outputs, decoder_info, kv_cache, kv_seq_len);
         }

         bool is_eos = false;
         for(auto eos : eos_tokens) {
            if(next_token == eos) { is_eos = true; break; }
         }
         if(!is_eos) {
            generated_tokens.push_back(next_token);
            total_seq++;
         }
         else {
            goto vision_done;
         }
      }

      // Step 9: Subsequent decode steps with KV cache
      for(int step = 1; step < max_new_tokens; ++step) {
         // Data vectors must outlive the decoder Run call
         std::vector<int64_t> step_ids;
         std::vector<int64_t> pos_ids;
         std::vector<int64_t> pos_shape;
         std::vector<int64_t> mask;
         std::vector<int64_t> mask_shape;
         std::vector<int64_t> kv_shape = {1, (int64_t)decoder_info.num_kv_heads, 0, (int64_t)decoder_info.head_dim};
         std::vector<Ort::Value> dec_inputs;

         if(use_kv_cache) {
            // Embed only the last generated token
            step_ids = {generated_tokens.back()};
            std::vector<int64_t> step_shape = {1, 1};

            std::vector<Ort::Value> step_embed_inputs;
            step_embed_inputs.push_back(Ort::Value::CreateTensor<int64_t>(
               mem_info, step_ids.data(), step_ids.size(),
               step_shape.data(), step_shape.size()));

            auto step_embed_out = embed_session->Run(
               Ort::RunOptions{nullptr},
               embed_in_names, step_embed_inputs.data(), step_embed_inputs.size(),
               embed_out_names, 1);

            dec_inputs.push_back(std::move(step_embed_out[0]));

            // Position = total_seq - 1 (current position)
            pos_ids = {total_seq - 1};
            pos_shape = {1, 1};
            if(!decoder_info.position_ids_name.empty()) {
               dec_inputs.push_back(Ort::Value::CreateTensor<int64_t>(
                  mem_info, pos_ids.data(), pos_ids.size(),
                  pos_shape.data(), pos_shape.size()));
            }

            // Attention mask covers full sequence
            mask.assign(total_seq, 1);
            mask_shape = {1, total_seq};
            if(!decoder_info.attention_mask_name.empty()) {
               dec_inputs.push_back(Ort::Value::CreateTensor<int64_t>(
                  mem_info, mask.data(), mask.size(),
                  mask_shape.data(), mask_shape.size()));
            }

            // Feed cached KV
            kv_shape = {1, (int64_t)decoder_info.num_kv_heads, kv_seq_len, (int64_t)decoder_info.head_dim};
            for(int i = 0; i < decoder_info.num_layers; ++i) {
               size_t n_bytes = (size_t)decoder_info.num_kv_heads * kv_seq_len * decoder_info.head_dim * kv_elem_size;
               dec_inputs.push_back(Ort::Value::CreateTensor(
                  mem_info, (void*)kv_cache[i][0].data(), n_bytes,
                  kv_shape.data(), kv_shape.size(),
                  decoder_info.kv_type));
               dec_inputs.push_back(Ort::Value::CreateTensor(
                  mem_info, (void*)kv_cache[i][1].data(), n_bytes,
                  kv_shape.data(), kv_shape.size(),
                  decoder_info.kv_type));
            }
         }
         else {
            // No KV cache: re-encode full sequence
            step_ids = input_ids;
            for(auto& id : step_ids) {
               if(id == IMG_PLACEHOLDER) id = 0;
            }
            for(auto t : generated_tokens) {
               step_ids.push_back(t);
            }
            int64_t step_seq = (int64_t)step_ids.size();
            std::vector<int64_t> step_shape = {1, step_seq};

            std::vector<Ort::Value> step_embed_inputs;
            step_embed_inputs.push_back(Ort::Value::CreateTensor<int64_t>(
               mem_info, step_ids.data(), step_ids.size(),
               step_shape.data(), step_shape.size()));

            auto step_embed_out = embed_session->Run(
               Ort::RunOptions{nullptr},
               embed_in_names, step_embed_inputs.data(), step_embed_inputs.size(),
               embed_out_names, 1);

            // Re-fuse visual features
            check_embeds(step_embed_out[0], step_seq);
            fuse(step_embed_out[0]);

            dec_inputs.push_back(std::move(step_embed_out[0]));

            pos_ids.resize(step_seq);
            pos_shape = {1, step_seq};
            if(!decoder_info.position_ids_name.empty()) {
               for(int64_t p = 0; p < step_seq; ++p) pos_ids[p] = p;
               dec_inputs.push_back(Ort::Value::CreateTensor<int64_t>(
                  mem_info, pos_ids.data(), pos_ids.size(),
                  pos_shape.data(), pos_shape.size()));
            }

            mask.assign(step_seq, 1);
            mask_shape = {1, step_seq};
            if(!decoder_info.attention_mask_name.empty()) {
               dec_inputs.push_back(Ort::Value::CreateTensor<int64_t>(
                  mem_info, mask.data(), mask.size(),
                  mask_shape.data(), mask_shape.size()));
            }

            if(has_kv) {
               kv_shape = {1, (int64_t)decoder_info.num_kv_heads, 0, (int64_t)decoder_info.head_dim};
               for(int i = 0; i < decoder_info.num_layers; ++i) {
                  dec_inputs.push_back(Ort::Value::CreateTensor(
                     mem_info, (float*)nullptr, 0,
                     kv_shape.data(), kv_shape.size(),
                     decoder_info.kv_type));
                  dec_inputs.push_back(Ort::Value::CreateTensor(
                     mem_info, (float*)nullptr, 0,
                     kv_shape.data(), kv_shape.size(),
                     decoder_info.kv_type));
               }
            }
         }

         auto dec_outputs = decoder_session->Run(
            Ort::RunOptions{nullptr},
            dec_in_names.data(), dec_inputs.data(), dec_inputs.size(),
            dec_out_names.data(), dec_out_names.size());

         int vocab_size = 0;
         std::vector<float> last_logits = extract_last_logits(dec_outputs[0], vocab_size);
         if(vocab_size < 1) {
            throw output_refused("the model's logits are not [1, sequence, vocabulary] of FP32 or FP16");
         }
         int64_t next_token = sample_token(last_logits.data(), vocab_size, temperature);

         // Save KV cache
         if(use_kv_cache) {
            save_present_kv(dec_outputs, decoder_info, kv_cache, kv_seq_len);
         }

         bool is_eos = false;
         for(auto eos : eos_tokens) {
            if(next_token == eos) { is_eos = true; break; }
         }
         if(is_eos) break;

         generated_tokens.push_back(next_token);
         total_seq++;
      }

      vision_done:
      // Build Objeck result
      size_t* result_obj = APITools_CreateObject(context, L"API.Onnx.Phi3Result");
      size_t* gen_array = APITools_MakeIntArray(context, generated_tokens.size());
      size_t* gen_buf = gen_array + 3;
      for(size_t i = 0; i < generated_tokens.size(); ++i) {
         gen_buf[i] = (size_t)generated_tokens[i];
      }
      result_obj[0] = (size_t)gen_array;
      APITools_SetObjectValue(context, 0, result_obj);

      auto end = std::chrono::high_resolution_clock::now();
      auto duration_ms = std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
      double tps = (duration_ms > 0) ? (generated_tokens.size() * 1000.0 / duration_ms) : 0;
      std::wcerr << L"=> Vision generation: " << generated_tokens.size() << L" tokens in "
                 << duration_ms << L" ms (" << format_rate(tps) << L" tok/s)" << std::endl;
   }
   catch(const Ort::Exception& e) {
      std::wcerr << L"ONNX Runtime Error (vision): " << e.what() << std::endl;
   }
   catch(const std::exception& e) {
      std::wcerr << L"ONNX Runtime Error (vision): " << e.what() << std::endl;
   }
}

//
// Face recognition — SCRFD detector + ArcFace recognizer (InsightFace buffalo_l)
//

// FaceDet and the anchor decode live in scrfd_decode.h, free of ONNX Runtime
// and OpenCV so they can be unit tested against synthetic tensors.

// ArcFace standard 112x112 alignment template (left-eye, right-eye, nose, left-mouth, right-mouth)
static const float ARCFACE_DST[5][2] = {
   {38.2946f, 51.6963f}, {73.5318f, 51.5014f}, {56.0252f, 71.7366f},
   {41.5493f, 92.3655f}, {70.7299f, 92.2041f}
};

// Preprocess BGR image for SCRFD: letterbox to input_w x input_h, normalize (px - 127.5) / 128
static std::vector<float> scrfd_preprocess(const cv::Mat& img, int input_w, int input_h, PreprocInfo& pp) {
   cv::Mat lb = letterbox(img, input_h, input_w, pp);
   cv::Mat rgb;
   cv::cvtColor(lb, rgb, cv::COLOR_BGR2RGB);
   rgb.convertTo(rgb, CV_32F, 1.0f / 128.0f, -127.5f / 128.0f);

   std::vector<cv::Mat> ch(3);
   cv::split(rgb, ch);

   const size_t cs = (size_t)input_h * input_w;
   std::vector<float> input(3 * cs);
   std::memcpy(input.data() + 0 * cs, ch[0].ptr<float>(), cs * sizeof(float));
   std::memcpy(input.data() + 1 * cs, ch[1].ptr<float>(), cs * sizeof(float));
   std::memcpy(input.data() + 2 * cs, ch[2].ptr<float>(), cs * sizeof(float));
   return input;
}

// Align detected face to 112x112 ArcFace template using 5 landmarks
static cv::Mat face_align(const cv::Mat& img, const float kps[10]) {
   std::vector<cv::Point2f> src_pts = {
      {kps[0], kps[1]}, {kps[2], kps[3]}, {kps[4], kps[5]},
      {kps[6], kps[7]}, {kps[8], kps[9]}
   };
   std::vector<cv::Point2f> dst_pts;
   for(int i = 0; i < 5; ++i)
      dst_pts.push_back({ARCFACE_DST[i][0], ARCFACE_DST[i][1]});

   cv::Mat M = cv::estimateAffinePartial2D(src_pts, dst_pts, cv::noArray(), cv::LMEDS);
   if(M.empty()) {
      // fallback: crop around eye midpoint
      float cx = (kps[0] + kps[2]) * 0.5f;
      float cy = (kps[1] + kps[3]) * 0.5f;
      float sz = std::abs(kps[2] - kps[0]) * 3.2f;
      int x = std::max(0, (int)(cx - sz * 0.5f));
      int y = std::max(0, (int)(cy - sz * 0.5f));
      int w = std::min(img.cols - x, (int)sz);
      int h = std::min(img.rows - y, (int)sz);
      if(w < 1 || h < 1) return cv::Mat();
      cv::Mat crop = img(cv::Rect(x, y, w, h));
      cv::Mat aligned;
      cv::resize(crop, aligned, cv::Size(112, 112));
      return aligned;
   }

   cv::Mat aligned;
   cv::warpAffine(img, aligned, M, cv::Size(112, 112), cv::INTER_LINEAR, cv::BORDER_REFLECT);
   return aligned;
}

// Preprocess aligned 112x112 BGR face for ArcFace: RGB, normalize to [-1, 1]
static std::vector<float> arcface_preprocess(const cv::Mat& aligned) {
   cv::Mat rgb;
   cv::cvtColor(aligned, rgb, cv::COLOR_BGR2RGB);
   rgb.convertTo(rgb, CV_32F, 1.0f / 127.5f, -1.0f);

   std::vector<cv::Mat> ch(3);
   cv::split(rgb, ch);

   const size_t cs = 112 * 112;
   std::vector<float> input(3 * cs);
   std::memcpy(input.data() + 0 * cs, ch[0].ptr<float>(), cs * sizeof(float));
   std::memcpy(input.data() + 1 * cs, ch[1].ptr<float>(), cs * sizeof(float));
   std::memcpy(input.data() + 2 * cs, ch[2].ptr<float>(), cs * sizeof(float));
   return input;
}

// Decode SCRFD outputs into face detections with NMS
// det_10g.onnx outputs 9 tensors: 3x score([N,1]), 3x bbox([N,4]), 3x kps([N,10])
// grouped by stride (8, 16, 32) with 2 anchors per grid cell
static std::vector<FaceDet> scrfd_decode(
   const std::vector<Ort::Value>& outs,
   int input_w, int input_h,
   float conf_threshold,
   const PreprocInfo& pp)
{
   // Unwrap the Ort tensors into plain [rows, cols] descriptors; the anchor
   // decode itself lives in scrfd_decode.h so it can be unit tested.
   std::vector<ScrfdTensor> tensors;
   tensors.reserve(outs.size());
   // the numbers of the FP16 outputs, which outlive the decoding below
   std::vector<std::vector<float>> widened(outs.size());
   for(size_t i = 0; i < outs.size(); ++i) {
      auto shape = outs[i].GetTensorTypeAndShapeInfo().GetShape();
      if(shape.size() < 2) continue;
      ScrfdTensor t;
      // every dimension of a tensor that is not empty is 1 or more, so it holds rows x cols
      t.data = output_floats(outs[i], widened[i]);
      t.rows = (long)shape[shape.size() - 2];
      t.cols = (long)shape[shape.size() - 1];
      tensors.push_back(t);
   }

   ScrfdPreproc geom;
   geom.scale = pp.scale;
   geom.pad_x = pp.pad_x;
   geom.pad_y = pp.pad_y;

   bool complete = false;
   bool finite = true;
   std::vector<FaceDet> candidates =
      scrfd_decode_candidates(tensors, input_w, input_h, conf_threshold, geom, &complete, &finite);
   // another kind of graph would look like a picture with no face in it
   if(!complete) {
      throw std::runtime_error("the detector model is not an SCRFD detector: one gives scores [n,1], boxes [n,4] "
         "and landmarks [n,10] for each of the strides 8, 16 and 32 of a " + std::to_string(input_w) + "x" +
         std::to_string(input_h) + " input, 9 outputs; this graph's outputs (" + std::to_string(outs.size()) +
         ") are not those");
   }
   if(!finite) {
      throw std::runtime_error("the detector's outputs hold NaN or infinite numbers: a numerically broken export");
   }

   // NMS
   std::vector<cv::Rect> boxes;
   std::vector<double> scores;
   boxes.reserve(candidates.size());
   scores.reserve(candidates.size());
   for(auto& d : candidates) {
      boxes.emplace_back((int)d.x1, (int)d.y1, (int)(d.x2 - d.x1), (int)(d.y2 - d.y1));
      scores.push_back((double)d.score);
   }
   std::vector<size_t> keep;
   nms(keep, boxes, scores, 0.4f);

   std::vector<FaceDet> results;
   results.reserve(keep.size());
   for(size_t k : keep) results.push_back(candidates[k]);
   return results;
}

// Run SCRFD: returns all detected faces
static std::vector<FaceDet> scrfd_run(Ort::Session* det, const cv::Mat& img,
                                      float conf_threshold, PreprocInfo& pp) {
   const int INPUT_W = 640, INPUT_H = 640;
   std::vector<float> in_data = scrfd_preprocess(img, INPUT_W, INPUT_H, pp);
   const std::vector<int64_t> in_shape = {1, 3, INPUT_H, INPUT_W};

   Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);
   Ort::Value in_tensor = Ort::Value::CreateTensor<float>(
      mem, in_data.data(), in_data.size(), in_shape.data(), in_shape.size());

   Ort::AllocatorWithDefaultOptions alloc;
   auto in_name_ptr = det->GetInputNameAllocated(0, alloc);
   const char* in_name = in_name_ptr.get();

   // Collect all output names
   const size_t n_out = det->GetOutputCount();
   std::vector<std::string> out_name_strs;
   std::vector<const char*> out_names;
   out_name_strs.reserve(n_out);
   out_names.reserve(n_out);
   for(size_t i = 0; i < n_out; ++i) {
      out_name_strs.push_back(det->GetOutputNameAllocated(i, alloc).get());
      out_names.push_back(out_name_strs.back().c_str());
   }

   auto out_tensors = det->Run(Ort::RunOptions{nullptr}, &in_name, &in_tensor, 1,
                               out_names.data(), out_names.size());

   return scrfd_decode(out_tensors, INPUT_W, INPUT_H, conf_threshold, pp);
}

// Run ArcFace on an aligned 112x112 face; returns L2-normalized 512-dim embedding
static std::vector<float> arcface_run(Ort::Session* rec, const cv::Mat& aligned) {
   std::vector<float> in_data = arcface_preprocess(aligned);
   const std::vector<int64_t> in_shape = {1, 3, 112, 112};

   Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);
   Ort::Value in_tensor = Ort::Value::CreateTensor<float>(
      mem, in_data.data(), in_data.size(), in_shape.data(), in_shape.size());

   Ort::AllocatorWithDefaultOptions alloc;
   auto in_name_ptr  = rec->GetInputNameAllocated(0, alloc);
   auto out_name_ptr = rec->GetOutputNameAllocated(0, alloc);
   const char* in_name  = in_name_ptr.get();
   const char* out_name = out_name_ptr.get();

   auto out_tensors = rec->Run(Ort::RunOptions{nullptr}, &in_name, &in_tensor, 1, &out_name, 1);

   std::vector<float> widened;
   const float* data = output_floats(out_tensors[0], widened);
   const size_t n    = out_tensors[0].GetTensorTypeAndShapeInfo().GetElementCount();

   // another graph that takes the same picture is not this recognizer
   if(n != 512) {
      throw std::runtime_error("the face recognizer gives " + std::to_string(n) + " numbers for a face, not ArcFace's 512");
   }
   require_numbers(data, n, false);

   std::vector<float> emb(data, data + n);
   float norm = 0.f;
   for(float v : emb) norm += v * v;
   norm = std::sqrt(norm);
   if(norm > 1e-6f) for(float& v : emb) v /= norm;
   return emb;
}

// Build a Objeck FaceDetection object from a FaceDet struct
static size_t* make_face_detection_obj(VMContext& context, const FaceDet& d) {
   size_t* obj = APITools_CreateObject(context, L"API.Onnx.FaceDetection");
   if(!obj) return nullptr;

   // @score : Float  → [0]
   *reinterpret_cast<double*>(&obj[0]) = (double)d.score;

   // @bounds : Rect  → [1]
   size_t* rect_obj = APITools_CreateObject(context, L"API.OpenCV.Rect");
   if(rect_obj) {
      rect_obj[0] = (size_t)std::max(0, (int)d.x1);
      rect_obj[1] = (size_t)std::max(0, (int)d.y1);
      rect_obj[2] = (size_t)std::max(0, (int)(d.x2 - d.x1));
      rect_obj[3] = (size_t)std::max(0, (int)(d.y2 - d.y1));
   }
   obj[1] = (size_t)rect_obj;

   // @landmarks : Float[]  → [2] (10 doubles: x0,y0,...,x4,y4)
   size_t* lm_arr = APITools_MakeFloatArray(context, 10);
   double* lm_buf = reinterpret_cast<double*>(lm_arr + 3);
   for(int i = 0; i < 10; ++i) lm_buf[i] = (double)d.kps[i];
   obj[2] = (size_t)lm_arr;

   return obj;
}

// context: [0]=result FaceDetection[], [1]=det_session, [2]=image bytes, [3]=conf_threshold
static void face_detect_inf(VMContext& context) {
   auto start = std::chrono::high_resolution_clock::now();

   APITOOLS_ARG(Ort::Session, det, SESSION_KIND, 1);

   APITOOLS_ARRAY(img_arr, 2, APITOOLS_BYTE_ARRAY);
   const long img_sz = (long)APITools_GetArraySize(img_arr);
   const unsigned char* img_bytes = (unsigned char*)APITools_GetArray(img_arr);

   const float conf_threshold = (float)APITools_GetFloatValue(context, 3);
   APITOOLS_ARGS_OK;

   if(!det || !img_bytes || img_sz < 1) return;
   if(std::isnan(conf_threshold) || conf_threshold < 0.0f || conf_threshold > 1.0f) return;
   if(img_sz > (long)INT_MAX) return;

   try {
      cv::Mat buf(1, (int)img_sz, CV_8U, (void*)img_bytes);
      cv::Mat img = image_imdecode(buf, cv::IMREAD_COLOR);
      if(img.empty()) { std::wcerr << L"face_detect: failed to decode image" << std::endl; return; }

      PreprocInfo pp;
      std::vector<FaceDet> dets = scrfd_run(det, img, conf_threshold, pp);

      // Build result array
      size_t* out_arr = APITools_MakeIntArray(context, dets.size());
      size_t* out_buf = out_arr + 3;
      for(size_t i = 0; i < dets.size(); ++i) {
         out_buf[i] = (size_t)make_face_detection_obj(context, dets[i]);
      }
      size_t* batch = APITools_CreateObject(context, L"API.Onnx.FaceDetectionResult");
      batch[0] = (size_t)out_arr;
      APITools_SetObjectValue(context, 0, batch);

      auto end = std::chrono::high_resolution_clock::now();
      auto ms  = std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
      std::wcerr << L"=> SCRFD: " << dets.size() << L" face(s) in " << ms << L" ms" << std::endl;
   }
   catch(const Ort::Exception& e) {
      std::wcerr << L"ONNX face_detect error: " << BytesToUnicode(e.what()) << std::endl;
   }
   catch(const std::exception& e) {
      std::wcerr << L"ONNX face_detect error: " << e.what() << std::endl;
   }
}

// context: [0]=result FaceResult[], [1]=det_session, [2]=rec_session, [3]=image bytes, [4]=conf_threshold
static void face_recognize_inf(VMContext& context) {
   auto start = std::chrono::high_resolution_clock::now();

   APITOOLS_ARG(Ort::Session, det, SESSION_KIND, 1);
   APITOOLS_ARG(Ort::Session, rec, SESSION_KIND, 2);

   APITOOLS_ARRAY(img_arr, 3, APITOOLS_BYTE_ARRAY);
   const long img_sz = (long)APITools_GetArraySize(img_arr);
   const unsigned char* img_bytes = (unsigned char*)APITools_GetArray(img_arr);

   const float conf_threshold = (float)APITools_GetFloatValue(context, 4);
   APITOOLS_ARGS_OK;

   if(!det || !rec || !img_bytes || img_sz < 1) return;
   if(std::isnan(conf_threshold) || conf_threshold < 0.0f || conf_threshold > 1.0f) return;
   if(img_sz > (long)INT_MAX) return;

   try {
      cv::Mat buf(1, (int)img_sz, CV_8U, (void*)img_bytes);
      cv::Mat img = image_imdecode(buf, cv::IMREAD_COLOR);
      if(img.empty()) { std::wcerr << L"face_recognize: failed to decode image" << std::endl; return; }

      PreprocInfo pp;
      std::vector<FaceDet> dets = scrfd_run(det, img, conf_threshold, pp);

      std::vector<size_t> result_ptrs;
      result_ptrs.reserve(dets.size());

      for(auto& d : dets) {
         cv::Mat aligned = face_align(img, d.kps);
         if(aligned.empty()) continue;

         std::vector<float> emb = arcface_run(rec, aligned);

         // Build FaceResult: [0]=FaceDetection*, [1]=Float[] embedding
         size_t* res_obj = APITools_CreateObject(context, L"API.Onnx.FaceResult");
         if(!res_obj) continue;

         res_obj[0] = (size_t)make_face_detection_obj(context, d);

         size_t* emb_arr = APITools_MakeFloatArray(context, emb.size());
         double* emb_buf = reinterpret_cast<double*>(emb_arr + 3);
         for(size_t i = 0; i < emb.size(); ++i) emb_buf[i] = (double)emb[i];
         res_obj[1] = (size_t)emb_arr;

         result_ptrs.push_back((size_t)res_obj);
      }

      size_t* out_arr = APITools_MakeIntArray(context, result_ptrs.size());
      size_t* out_buf = out_arr + 3;
      for(size_t i = 0; i < result_ptrs.size(); ++i) out_buf[i] = result_ptrs[i];
      size_t* batch = APITools_CreateObject(context, L"API.Onnx.FaceRecognitionResult");
      batch[0] = (size_t)out_arr;
      APITools_SetObjectValue(context, 0, batch);

      auto end = std::chrono::high_resolution_clock::now();
      auto ms  = std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
      std::wcerr << L"=> Face recognize: " << result_ptrs.size() << L" face(s) in " << ms << L" ms" << std::endl;
   }
   catch(const Ort::Exception& e) {
      std::wcerr << L"ONNX face_recognize error: " << BytesToUnicode(e.what()) << std::endl;
   }
   catch(const std::exception& e) {
      std::wcerr << L"ONNX face_recognize error: " << e.what() << std::endl;
   }
}

//
// ===========================================================================
// Generic model execution
// ===========================================================================
//
// Everything above this line owns one model family: it preprocesses, runs and
// decodes a YOLO, a ResNet, a DeepLab, an OpenPose, a Phi-3 or an SCRFD. Eight
// verticals with no shared chokepoint is why #1028 (a failed session that read
// as success) and #1030 (diagnostics written to the program's stdout) each had
// to be fixed in eight places, both in the same release.
//
// The two entry points below are that chokepoint. Hand generic_run a set of
// named tensors and it returns the model's outputs as named tensors; model_info
// reports what a model wants and returns, so a caller can build them. There is
// no letterboxing here, no NMS, no sampling: those are properties of a MODEL
// FAMILY, not of ONNX Runtime, and they belong above this layer, written once in
// Objeck where any backend can reuse them (docs/INFERENCE_ENGINES_PLAN.md).
//
// The per-family functions stay. They are a convenience layer, they work, and
// people use them.
//

// The datatype name Objeck sees. REPORTED, never demanded: the model declares
// its own input types and this layer converts to them, so a caller never has to
// know FP16 from FP32 in order to run a model.
static const wchar_t* elem_type_name(ONNXTensorElementDataType type) {
   switch(type) {
   case ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT:   return L"FP32";
   case ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16: return L"FP16";
   case ONNX_TENSOR_ELEMENT_DATA_TYPE_BFLOAT16: return L"BF16";
   case ONNX_TENSOR_ELEMENT_DATA_TYPE_DOUBLE:  return L"FP64";
   case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT8:    return L"INT8";
   case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT16:   return L"INT16";
   case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT32:   return L"INT32";
   case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64:   return L"INT64";
   case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8:   return L"UINT8";
   case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT16:  return L"UINT16";
   case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT32:  return L"UINT32";
   case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT64:  return L"UINT64";
   case ONNX_TENSOR_ELEMENT_DATA_TYPE_BOOL:    return L"BOOL";
   default:                                    return L"UNSUPPORTED";
   }
}

// An Objeck String[]: an Int array whose elements are String object pointers.
// Every element is freshly allocated here, so none of this needs a write
// barrier -- the barrier is for storing an object the library RECEIVED
// (tools/cicd/check_native_write_barrier.py).
static size_t* make_string_array(VMContext& context, const std::vector<std::wstring>& values) {
   size_t* array = APITools_MakeIntArray(context, values.size());
   size_t* buffer = array + ARRAY_HEADER_OFFSET;
   for(size_t i = 0; i < values.size(); ++i) {
      buffer[i] = (size_t)APITools_CreateStringObject(context, values[i]);
   }

   return array;
}

// An Objeck Int[]. Negative values round-trip: an Objeck Int is a signed 64-bit
// value in the same slot, which matters because a dynamic dimension is -1.
static size_t* make_int_array(VMContext& context, const std::vector<int64_t>& values) {
   size_t* array = APITools_MakeIntArray(context, values.size());
   size_t* buffer = array + ARRAY_HEADER_OFFSET;
   for(size_t i = 0; i < values.size(); ++i) {
      buffer[i] = (size_t)values[i];
   }

   return array;
}

// A double to an integer type: truncated toward zero, and SATURATED at the type's range
// (a NaN is 0). A plain C++ cast of an out-of-range double is undefined behaviour, which
// is what an INT8 or UINT8 input fed 300.0 used to be.
template <typename T>
static inline T saturate_cast(double value) {
   if(value != value) {
      return (T)0;
   }
   const double lowest = (double)std::numeric_limits<T>::lowest();
   const double highest = (double)std::numeric_limits<T>::max();
   if(value <= lowest) {
      return std::numeric_limits<T>::lowest();
   }
   if(value >= highest) {
      return std::numeric_limits<T>::max();
   }
   return (T)value;
}

template <typename T>
static void store_elements(std::vector<uint8_t>& block, const double* src, size_t count) {
   block.resize(count * sizeof(T));
   T* dst = reinterpret_cast<T*>(block.data());
   for(size_t i = 0; i < count; ++i) {
      dst[i] = saturate_cast<T>(src[i]);
   }
}

template <>
inline void store_elements<float>(std::vector<uint8_t>& block, const double* src, size_t count) {
   block.resize(count * sizeof(float));
   float* dst = reinterpret_cast<float*>(block.data());
   for(size_t i = 0; i < count; ++i) {
      dst[i] = (float)src[i];
   }
}

template <>
inline void store_elements<double>(std::vector<uint8_t>& block, const double* src, size_t count) {
   block.resize(count * sizeof(double));
   if(count > 0) {
      std::memcpy(block.data(), src, count * sizeof(double));
   }
}

// Convert the caller's doubles into the element type the MODEL declares, into a
// buffer the caller owns.
//
// Objeck carries every tensor as Float[], i.e. doubles, and the model decides
// what it actually wants. A double holds every integer up to 2^53 exactly, which
// covers token ids, class indexes, attention masks and pixel values with room to
// spare; the Objeck side refuses an integer tensor outside that range rather than
// letting it round here, where nothing could attribute the loss.
//
// An element type this layer does not carry is REFUSED, by name. Reinterpreting
// a buffer the model is about to read produces confident nonsense, and the model
// has no way to tell anyone it happened.
static bool fill_input_block(std::vector<uint8_t>& block, ONNXTensorElementDataType type,
                             const double* src, size_t count, const std::wstring& name) {
   switch(type) {
   case ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT:
      store_elements<float>(block, src, count);
      return true;

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_DOUBLE:
      store_elements<double>(block, src, count);
      return true;

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT8:
      store_elements<int8_t>(block, src, count);
      return true;

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT16:
      store_elements<int16_t>(block, src, count);
      return true;

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT32:
      store_elements<int32_t>(block, src, count);
      return true;

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64:
      store_elements<int64_t>(block, src, count);
      return true;

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8:
      store_elements<uint8_t>(block, src, count);
      return true;

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT16:
      store_elements<uint16_t>(block, src, count);
      return true;

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT32:
      store_elements<uint32_t>(block, src, count);
      return true;

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT64:
      store_elements<uint64_t>(block, src, count);
      return true;

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16: {
      block.resize(count * sizeof(uint16_t));
      uint16_t* dst = reinterpret_cast<uint16_t*>(block.data());
      for(size_t i = 0; i < count; ++i) {
         dst[i] = f64_to_f16(src[i]);   // from the double itself: one rounding, not two
      }
      return true;
   }

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_BFLOAT16: {
      block.resize(count * sizeof(uint16_t));
      uint16_t* dst = reinterpret_cast<uint16_t*>(block.data());
      for(size_t i = 0; i < count; ++i) {
         dst[i] = f64_to_bf16(src[i]);
      }
      return true;
   }

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_BOOL:
      // ONNX BOOL is one byte, and anything non-zero is true. Casting the double
      // straight to a bool-sized integer would make 2.0 and 256.0 disagree.
      block.resize(count);
      for(size_t i = 0; i < count; ++i) {
         block[i] = (src[i] != 0.0) ? 1 : 0;
      }
      return true;

   default:
      std::wcerr << L">>> ONNX: input '" << name << L"' wants element type "
                 << elem_type_name(type)
                 << L", which this layer does not carry. <<<" << std::endl;
      return false;
   }
}

template <typename T>
static void load_elements(const Ort::Value& value, double* dst, size_t count) {
   const T* src = value.GetTensorData<T>();
   for(size_t i = 0; i < count; ++i) {
      dst[i] = (double)src[i];
   }
}

// Convert a model output to the doubles Objeck reads. Refuses by name for the
// same reason fill_input_block does.
static bool read_output_block(const Ort::Value& value, ONNXTensorElementDataType type,
                              double* dst, size_t count, const std::wstring& name) {
   switch(type) {
   case ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT:
      load_elements<float>(value, dst, count);
      return true;

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_DOUBLE:
      load_elements<double>(value, dst, count);
      return true;

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT8:
      load_elements<int8_t>(value, dst, count);
      return true;

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT16:
      load_elements<int16_t>(value, dst, count);
      return true;

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT32:
      load_elements<int32_t>(value, dst, count);
      return true;

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64:
      load_elements<int64_t>(value, dst, count);
      return true;

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8:
      load_elements<uint8_t>(value, dst, count);
      return true;

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT16:
      load_elements<uint16_t>(value, dst, count);
      return true;

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT32:
      load_elements<uint32_t>(value, dst, count);
      return true;

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT64:
      load_elements<uint64_t>(value, dst, count);
      return true;

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16: {
      const uint16_t* src = reinterpret_cast<const uint16_t*>(value.GetTensorRawData());
      for(size_t i = 0; i < count; ++i) {
         dst[i] = (double)half_to_float_u16(src[i]);
      }
      return true;
   }

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_BFLOAT16: {
      const uint16_t* src = reinterpret_cast<const uint16_t*>(value.GetTensorRawData());
      for(size_t i = 0; i < count; ++i) {
         dst[i] = (double)bf16_to_float_u16(src[i]);
      }
      return true;
   }

   case ONNX_TENSOR_ELEMENT_DATA_TYPE_BOOL: {
      const uint8_t* src = reinterpret_cast<const uint8_t*>(value.GetTensorRawData());
      for(size_t i = 0; i < count; ++i) {
         dst[i] = src[i] ? 1.0 : 0.0;
      }
      return true;
   }

   default:
      std::wcerr << L">>> ONNX: output '" << name << L"' has element type "
                 << elem_type_name(type)
                 << L", which this layer does not carry. <<<" << std::endl;
      return false;
   }
}

// An argument that is an Objeck array, or nullptr when the slot held Nil. Taking
// holder[0] without the null check is a fault on a Nil argument, which is an
// ordinary thing for a caller to pass.
static inline size_t* arg_array(VMContext& context, size_t index, size_t kind) {
   return APITools_GetArrayOf(context, index, kind);
}

// What a model wants and returns, so a caller can size its inputs.
//
//   0: out  API.Onnx.ModelInfo, or Nil
//   1: in   session : Int
//
// A dimension the model leaves symbolic -- batch size, sequence length -- is
// reported as -1 rather than guessed at. The caller chooses it, and only the
// caller can.
static void model_info(VMContext& context) {
   // Written explicitly. Returning without touching slot 0 leaves the caller's
   // own initialisation standing in for a result, which is correct only by
   // accident -- the #1028 shape.
   APITools_SetObjectValue(context, 0, nullptr);

   APITOOLS_ARG(Ort::Session, session, SESSION_KIND, 1);
   if(!session) {
      std::wcerr << L">>> ONNX: model info requested for a session that is not open. <<<" << std::endl;
      return;
   }

   try {
      Ort::AllocatorWithDefaultOptions allocator;

      std::vector<std::wstring> in_names, in_types, out_names, out_types;
      std::vector<int64_t> in_ranks, in_dims, out_ranks, out_dims;

      const size_t input_count = session->GetInputCount();
      for(size_t i = 0; i < input_count; ++i) {
         Ort::AllocatedStringPtr name = session->GetInputNameAllocated(i, allocator);
         in_names.push_back(BytesToUnicode(name.get()));

         // keep the TypeInfo alive: GetTensorTypeAndShapeInfo() is a view onto it
         Ort::TypeInfo type_info = session->GetInputTypeInfo(i);
         if(type_info.GetONNXType() != ONNX_TYPE_TENSOR) {
            // A sequence or map input. Reported rather than thrown, so a model
            // with one unusual input still describes the rest of itself.
            in_types.push_back(L"NON_TENSOR");
            in_ranks.push_back(0);
            continue;
         }

         auto shape_info = type_info.GetTensorTypeAndShapeInfo();
         in_types.push_back(elem_type_name(shape_info.GetElementType()));

         const std::vector<int64_t> shape = shape_info.GetShape();
         in_ranks.push_back((int64_t)shape.size());
         for(size_t d = 0; d < shape.size(); ++d) {
            in_dims.push_back(shape[d]);
         }
      }

      const size_t output_count = session->GetOutputCount();
      for(size_t i = 0; i < output_count; ++i) {
         Ort::AllocatedStringPtr name = session->GetOutputNameAllocated(i, allocator);
         out_names.push_back(BytesToUnicode(name.get()));

         Ort::TypeInfo type_info = session->GetOutputTypeInfo(i);
         if(type_info.GetONNXType() != ONNX_TYPE_TENSOR) {
            out_types.push_back(L"NON_TENSOR");
            out_ranks.push_back(0);
            continue;
         }

         auto shape_info = type_info.GetTensorTypeAndShapeInfo();
         out_types.push_back(elem_type_name(shape_info.GetElementType()));

         const std::vector<int64_t> shape = shape_info.GetShape();
         out_ranks.push_back((int64_t)shape.size());
         for(size_t d = 0; d < shape.size(); ++d) {
            out_dims.push_back(shape[d]);
         }
      }

      // Arrays before the object, so nothing half-built is reachable.
      size_t* in_names_array = make_string_array(context, in_names);
      size_t* in_types_array = make_string_array(context, in_types);
      size_t* in_ranks_array = make_int_array(context, in_ranks);
      size_t* in_dims_array = make_int_array(context, in_dims);
      size_t* out_names_array = make_string_array(context, out_names);
      size_t* out_types_array = make_string_array(context, out_types);
      size_t* out_ranks_array = make_int_array(context, out_ranks);
      size_t* out_dims_array = make_int_array(context, out_dims);

      size_t* info_obj = APITools_CreateObject(context, L"API.Onnx.ModelInfo");
      info_obj[0] = (size_t)in_names_array;
      info_obj[1] = (size_t)in_types_array;
      info_obj[2] = (size_t)in_ranks_array;
      info_obj[3] = (size_t)in_dims_array;
      info_obj[4] = (size_t)out_names_array;
      info_obj[5] = (size_t)out_types_array;
      info_obj[6] = (size_t)out_ranks_array;
      info_obj[7] = (size_t)out_dims_array;

      APITools_SetObjectValue(context, 0, info_obj);
   }
   catch(const std::exception& e) {
      std::wcerr << L">>> ONNX: reading model info failed: "
                 << BytesToUnicode(e.what()) << L" <<<" << std::endl;
   }
}

// Run a model on named tensors and return its outputs as named tensors.
//
//   0: out  API.Onnx.RunResult, or Nil
//   1: in   session      : Int
//   2: in   input_names  : String[]   empty => the model's own names, in order
//   3: in   input_ranks  : Int[]      one per input tensor
//   4: in   input_dims   : Int[]      every input's dimensions, concatenated
//   5: in   input_data   : Float[]    every input's elements, concatenated
//   6: in   output_names : String[]   empty => every output the model has
//
// The flat shape is deliberate: it keeps the native boundary to one call and one
// pass, and it never reaches user code -- API.Onnx.Session->Run takes and returns
// Vector<Tensor> and does the flattening in Objeck.
//
// Nothing here prints a timing line, unlike the eight functions above. A decoder
// built on this calls it in a loop -- one Run per generated token for an SLM --
// and an unconditional line per call would bury the program's own output.
static void generic_run(VMContext& context) {
   APITools_SetObjectValue(context, 0, nullptr);

   APITOOLS_ARG(Ort::Session, session, SESSION_KIND, 1);
   if(!session) {
      std::wcerr << L">>> ONNX: run on a session that is not open. <<<" << std::endl;
      return;
   }

   // Empty here means "use the model's own", which is the useful default for a
   // single-input model. It also covers a Nil element in the array, which
   // APITools_GetStringsValues reports the same way -- a caller error either
   // way, and one the count check below catches whenever the model has more
   // than one input.
   const std::vector<std::wstring> given_input_names = APITools_GetStringsValues(context, 2);
   const std::vector<std::wstring> wanted_output_names = APITools_GetStringsValues(context, 6);

   size_t* ranks_array = arg_array(context, 3, APITOOLS_INT_ARRAY);
   size_t* dims_array = arg_array(context, 4, APITOOLS_INT_ARRAY);
   size_t* data_array = arg_array(context, 5, APITOOLS_FLOAT_ARRAY);
   if(!ranks_array || !dims_array || !data_array) {
      std::wcerr << L">>> ONNX: run needs input ranks, dimensions and data. <<<" << std::endl;
      return;
   }

   const size_t tensor_count = APITools_GetArraySize(ranks_array);
   const size_t dim_count = APITools_GetArraySize(dims_array);
   const size_t data_count = APITools_GetArraySize(data_array);
   if(tensor_count < 1) {
      std::wcerr << L">>> ONNX: run needs at least one input tensor. <<<" << std::endl;
      return;
   }

   const int64_t* ranks = reinterpret_cast<const int64_t*>(ranks_array + ARRAY_HEADER_OFFSET);
   const int64_t* dims = reinterpret_cast<const int64_t*>(dims_array + ARRAY_HEADER_OFFSET);
   const double* data = reinterpret_cast<const double*>(data_array + ARRAY_HEADER_OFFSET);

   // The three arrays describe each other, so a mismatch is caught here rather
   // than read past. Every one of these was reachable from Objeck before the
   // Objeck side validated too; both layers check, because the native layer is
   // the one that would fault.
   size_t dims_needed = 0;
   for(size_t i = 0; i < tensor_count; ++i) {
      if(ranks[i] < 1) {
         std::wcerr << L">>> ONNX: input " << i << L" has rank " << ranks[i]
                    << L"; a tensor needs at least one dimension. <<<" << std::endl;
         return;
      }
      dims_needed += (size_t)ranks[i];
   }
   if(dims_needed != dim_count) {
      std::wcerr << L">>> ONNX: the ranks account for " << dims_needed
                 << L" dimension(s) but " << dim_count << L" were supplied. <<<" << std::endl;
      return;
   }

   std::vector<size_t> counts(tensor_count);
   size_t data_needed = 0;
   size_t dim_at = 0;
   for(size_t i = 0; i < tensor_count; ++i) {
      size_t elements = 1;
      for(int64_t d = 0; d < ranks[i]; ++d) {
         const int64_t extent = dims[dim_at++];
         // Zero is legitimate and 0 elements is a real tensor: every SLM's first
         // forward pass passes an EMPTY key/value cache, shaped [1,heads,0,dim].
         // Rejecting it as "not concrete" is what a rank/extent check gets wrong
         // first -- found by probing Phi-3, whose 64 cache inputs are all empty
         // on the prefill step. Negative is still refused: a model's own -1 means
         // the CALLER chooses, not that the extent may be left unset.
         if(extent < 0) {
            std::wcerr << L">>> ONNX: input " << i << L" has dimension " << extent
                       << L". A model's own -1 means the caller chooses that extent, "
                       << L"not that it may be left unset. <<<" << std::endl;
            return;
         }
         elements *= (size_t)extent;
      }
      counts[i] = elements;
      data_needed += elements;
   }
   if(data_needed != data_count) {
      std::wcerr << L">>> ONNX: the shapes account for " << data_needed
                 << L" element(s) but " << data_count << L" were supplied. <<<" << std::endl;
      return;
   }

   try {
      Ort::AllocatorWithDefaultOptions allocator;

      const size_t model_input_count = session->GetInputCount();
      std::vector<std::string> model_input_names(model_input_count);
      for(size_t i = 0; i < model_input_count; ++i) {
         Ort::AllocatedStringPtr name = session->GetInputNameAllocated(i, allocator);
         model_input_names[i] = name.get();
      }

      if(!given_input_names.empty() && given_input_names.size() != tensor_count) {
         std::wcerr << L">>> ONNX: " << given_input_names.size() << L" input name(s) for "
                    << tensor_count << L" tensor(s). <<<" << std::endl;
         return;
      }
      if(given_input_names.empty() && tensor_count != model_input_count) {
         std::wcerr << L">>> ONNX: " << tensor_count << L" input tensor(s) with no names, but the "
                    << L"model has " << model_input_count
                    << L". Name them to supply a subset. <<<" << std::endl;
         return;
      }

      // Every buffer below must outlive the Run: Ort::Value::CreateTensor takes
      // "a user supplied buffer" and wraps the pointer rather than copying it.
      // Sized up front, so nothing is reallocated while a tensor points into it.
      std::vector<std::vector<uint8_t>> blocks(tensor_count);
      std::vector<std::vector<int64_t>> shapes(tensor_count);
      std::vector<std::string> input_name_bytes(tensor_count);
      std::vector<Ort::Value> input_values;
      input_values.reserve(tensor_count);

      Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);

      dim_at = 0;
      size_t data_at = 0;
      for(size_t i = 0; i < tensor_count; ++i) {
         const std::wstring name = given_input_names.empty()
            ? BytesToUnicode(model_input_names[i])
            : given_input_names[i];
         input_name_bytes[i] = UnicodeToBytes(name);

         // Which input this is, because its DECLARED type is what we convert to.
         size_t model_index = model_input_count;
         for(size_t m = 0; m < model_input_count; ++m) {
            if(model_input_names[m] == input_name_bytes[i]) {
               model_index = m;
               break;
            }
         }
         if(model_index == model_input_count) {
            std::wcerr << L">>> ONNX: the model has no input named '" << name << L"'. It wants: ";
            for(size_t m = 0; m < model_input_count; ++m) {
               if(m > 0) {
                  std::wcerr << L", ";
               }
               std::wcerr << BytesToUnicode(model_input_names[m]);
            }
            std::wcerr << L". <<<" << std::endl;
            return;
         }

         Ort::TypeInfo type_info = session->GetInputTypeInfo(model_index);
         if(type_info.GetONNXType() != ONNX_TYPE_TENSOR) {
            std::wcerr << L">>> ONNX: input '" << name
                       << L"' is not a tensor; this layer carries tensors only. <<<" << std::endl;
            return;
         }
         auto shape_info = type_info.GetTensorTypeAndShapeInfo();
         const ONNXTensorElementDataType elem_type = shape_info.GetElementType();

         // Converting millions of elements is long enough to matter to a collection that is
         // waiting: park for it. It reads the caller's Float[] (an old-generation array: it
         // does not move, and the caller's argument keeps it alive) and writes native memory.
         bool filled = false;
         {
            APITools_Parked parked(context);
            filled = fill_input_block(blocks[i], elem_type, data + data_at, counts[i], name);
         }
         if(!filled) {
            return;
         }

         // An empty tensor still needs a non-null data pointer: reserving gives
         // data() a real address while size() stays 0, which is what the shape
         // says the model should read.
         if(blocks[i].empty()) {
            blocks[i].reserve(1);
         }

         shapes[i].assign(dims + dim_at, dims + dim_at + ranks[i]);
         input_values.push_back(Ort::Value::CreateTensor(
            memory,
            blocks[i].data(), blocks[i].size(),
            shapes[i].data(), shapes[i].size(),
            elem_type));

         dim_at += (size_t)ranks[i];
         data_at += counts[i];
      }

      // Output names, then the pointers into them: a std::string's buffer does
      // not survive the vector growing, so the pointer vector is built only once
      // the name vector is final.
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

      std::vector<const char*> input_name_ptrs(tensor_count);
      for(size_t i = 0; i < tensor_count; ++i) {
         input_name_ptrs[i] = input_name_bytes[i].c_str();
      }
      std::vector<const char*> output_name_ptrs(output_name_bytes.size());
      for(size_t i = 0; i < output_name_bytes.size(); ++i) {
         output_name_ptrs[i] = output_name_bytes[i].c_str();
      }

      // Everything the run reads is native memory built above (blocks, shapes, names): the
      // Objeck arrays were copied into it. So the thread can be parked for the length of the
      // inference, and a collection started by another thread does not wait for it. Nothing
      // the VM manages is touched in this scope (APITools_Parked).
      std::vector<Ort::Value> outputs;
      {
         APITools_Parked parked(context);
         outputs = session->Run(
            Ort::RunOptions{ nullptr },
            input_name_ptrs.data(), input_values.data(), input_values.size(),
            output_name_ptrs.data(), output_name_ptrs.size());
      }

      // Collect: names and types as strings, shapes concatenated with a rank per
      // output, elements concatenated. The Objeck side splits them back apart.
      std::vector<std::wstring> out_names(outputs.size()), out_types(outputs.size());
      std::vector<int64_t> out_ranks(outputs.size()), out_dims;
      std::vector<size_t> out_counts(outputs.size());
      size_t total_elements = 0;

      for(size_t i = 0; i < outputs.size(); ++i) {
         out_names[i] = BytesToUnicode(output_name_bytes[i]);
         if(!outputs[i].IsTensor()) {
            std::wcerr << L">>> ONNX: output '" << out_names[i]
                       << L"' is not a tensor; this layer carries tensors only. <<<" << std::endl;
            return;
         }

         const Ort::TensorTypeAndShapeInfo shape_info = outputs[i].GetTensorTypeAndShapeInfo();
         out_types[i] = elem_type_name(shape_info.GetElementType());

         const std::vector<int64_t> shape = shape_info.GetShape();
         out_ranks[i] = (int64_t)shape.size();
         for(size_t d = 0; d < shape.size(); ++d) {
            out_dims.push_back(shape[d]);
         }

         out_counts[i] = shape_info.GetElementCount();
         total_elements += out_counts[i];
      }

      size_t* out_data_array = APITools_MakeFloatArray(context, total_elements);
      double* out_data = reinterpret_cast<double*>(out_data_array + ARRAY_HEADER_OFFSET);

      size_t out_at = 0;
      for(size_t i = 0; i < outputs.size(); ++i) {
         const Ort::TensorTypeAndShapeInfo shape_info = outputs[i].GetTensorTypeAndShapeInfo();
         if(!read_output_block(outputs[i], shape_info.GetElementType(),
                               out_data + out_at, out_counts[i], out_names[i])) {
            return;
         }
         out_at += out_counts[i];
      }

      size_t* names_array = make_string_array(context, out_names);
      size_t* types_array = make_string_array(context, out_types);
      size_t* ranks_out_array = make_int_array(context, out_ranks);
      size_t* dims_out_array = make_int_array(context, out_dims);

      size_t* result_obj = APITools_CreateObject(context, L"API.Onnx.RunResult");
      result_obj[0] = (size_t)names_array;
      result_obj[1] = (size_t)types_array;
      result_obj[2] = (size_t)ranks_out_array;
      result_obj[3] = (size_t)dims_out_array;
      result_obj[4] = (size_t)out_data_array;

      APITools_SetObjectValue(context, 0, result_obj);
   }
   catch(const std::exception& e) {
      std::wcerr << L">>> ONNX: run failed: " << BytesToUnicode(e.what()) << L" <<<" << std::endl;
   }
}
