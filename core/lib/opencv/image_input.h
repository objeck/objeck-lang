/***************************************************************************
 * The pixel work behind a model's input: Pillow's resampling, the pixels as a
 * tensor, and the warp that aligns a picture to a set of points.
 *
 * Free of the VM. Included by opencv.cpp after opencv.h.
 *
 * The resampling is Pillow's (src/libImaging/Resample.c, and Geometry.c for
 * NEAREST), restated: a Hugging Face image processor resizes with Pillow, whose
 * filters widen with the scale when an image is made smaller, so OpenCV's give
 * other pixels and a model other answers. The licence of Pillow is MIT-CMU:
 * Copyright (c) 1997-2011 Secret Labs AB, (c) 1995-2011 Fredrik Lundh and
 * contributors, (c) 2010 Jeffrey A. Clark and contributors.
 *
 * Copyright (c) 2026, Randy Hollines
 ***************************************************************************/

#ifndef __IMAGE_INPUT_H__
#define __IMAGE_INPUT_H__

#include <algorithm>
#include <cfloat>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

// the largest side and pixel count the entry points make
static const long long IMAGE_MOST_SIDE = 32768;
static const long long IMAGE_MOST_PIXELS = 1LL << 27;
// the most pixels made a tensor: three numbers of 8 bytes each, 384 MB. An allocation the VM
// cannot make ends the program, so what would ask for more is refused
static const long long IMAGE_MOST_TENSOR_PIXELS = 1LL << 24;

static bool image_size_ok(long long width, long long height) {
   return width > 0 && height > 0 && width <= IMAGE_MOST_SIDE && height <= IMAGE_MOST_SIDE &&
      width * height <= IMAGE_MOST_PIXELS;
}

// Pillow's numbers for its filters (PIL.Image.Resampling)
enum PillowFilter {
   PILLOW_NEAREST = 0,
   PILLOW_LANCZOS = 1,
   PILLOW_BILINEAR = 2,
   PILLOW_BICUBIC = 3,
   PILLOW_BOX = 4,
   PILLOW_HAMMING = 5
};

static double pillow_sinc(double x) {
   if(x == 0.0) {
      return 1.0;
   }
   x *= 3.14159265358979323846;
   return std::sin(x) / x;
}

static double pillow_weight(int filter, double x) {
   switch(filter) {
   case PILLOW_BOX:
      return x > -0.5 && x <= 0.5 ? 1.0 : 0.0;

   case PILLOW_BILINEAR:
      x = std::fabs(x);
      return x < 1.0 ? 1.0 - x : 0.0;

   case PILLOW_HAMMING:
      x = std::fabs(x);
      if(x == 0.0) {
         return 1.0;
      }
      if(x >= 1.0) {
         return 0.0;
      }
      x = x * 3.14159265358979323846;
      return std::sin(x) / x * (0.54f + 0.46f * std::cos(x));

   case PILLOW_BICUBIC: {
      const double a = -0.5;
      x = std::fabs(x);
      if(x < 1.0) {
         return ((a + 2.0) * x - (a + 3.0)) * x * x + 1.0;
      }
      if(x < 2.0) {
         return (((x - 5.0) * x + 8.0) * x - 4.0) * a;
      }
      return 0.0;
   }

   case PILLOW_LANCZOS:
      return -3.0 <= x && x < 3.0 ? pillow_sinc(x) * pillow_sinc(x / 3.0) : 0.0;
   }
   return 0.0;
}

static double pillow_support(int filter) {
   switch(filter) {
   case PILLOW_BOX:
      return 0.5;

   case PILLOW_BILINEAR:
   case PILLOW_HAMMING:
      return 1.0;

   case PILLOW_BICUBIC:
      return 2.0;

   case PILLOW_LANCZOS:
      return 3.0;
   }
   return 0.0;
}

// The source pixels each output pixel of one axis is made of, and their weights in fixed
// point, as Pillow precomputes them for 8-bit images
struct PillowAxis {
   int most = 0;                   // the most sources of one output pixel
   std::vector<int> first;         // the first source of each output pixel
   std::vector<int> count;         // and how many there are
   std::vector<int32_t> weights;   // 'most' of them for each output pixel
};

static const int PILLOW_PRECISION_BITS = 32 - 8 - 2;

static PillowAxis pillow_axis(int in_size, int out_size, int filter) {
   PillowAxis axis;
   const double scale = (double)in_size / out_size;
   const double filter_scale = scale < 1.0 ? 1.0 : scale;
   const double support = pillow_support(filter) * filter_scale;
   axis.most = (int)std::ceil(support) * 2 + 1;
   axis.first.resize(out_size);
   axis.count.resize(out_size);
   axis.weights.assign((size_t)out_size * axis.most, 0);

   std::vector<double> weights(axis.most);
   for(int i = 0; i < out_size; ++i) {
      const double center = (i + 0.5) * scale;
      const double inverse = 1.0 / filter_scale;
      int low = (int)(center - support + 0.5);
      if(low < 0) {
         low = 0;
      }
      int high = (int)(center + support + 0.5);
      if(high > in_size) {
         high = in_size;
      }
      const int count = std::min(high - low, axis.most);

      double total = 0.0;
      for(int x = 0; x < count; ++x) {
         weights[x] = pillow_weight(filter, (x + low - center + 0.5) * inverse);
         total += weights[x];
      }
      for(int x = 0; x < count; ++x) {
         const double value = total != 0.0 ? weights[x] / total : weights[x];
         const double fixed = value * (1 << PILLOW_PRECISION_BITS);
         axis.weights[(size_t)i * axis.most + x] = value < 0 ? (int32_t)(-0.5 + fixed) : (int32_t)(0.5 + fixed);
      }
      axis.first[i] = low;
      axis.count[i] = count;
   }
   return axis;
}

static inline uint8_t pillow_clip(int64_t sum) {
   const int64_t value = sum >> PILLOW_PRECISION_BITS;
   return (uint8_t)(value < 0 ? 0 : value > 255 ? 255 : value);
}

// One pass of the resampling: each row made 'width' wide
static void pillow_across(const cv::Mat& source, cv::Mat& result, int width, int filter) {
   const int channels = source.channels();
   const PillowAxis axis = pillow_axis(source.cols, width, filter);
   result.create(source.rows, width, source.type());
   for(int y = 0; y < source.rows; ++y) {
      const uint8_t* from = source.ptr<uint8_t>(y);
      uint8_t* to = result.ptr<uint8_t>(y);
      for(int x = 0; x < width; ++x) {
         const int32_t* weights = &axis.weights[(size_t)x * axis.most];
         for(int c = 0; c < channels; ++c) {
            int64_t sum = 1 << (PILLOW_PRECISION_BITS - 1);
            for(int i = 0; i < axis.count[x]; ++i) {
               sum += (int64_t)from[(axis.first[x] + i) * channels + c] * weights[i];
            }
            to[x * channels + c] = pillow_clip(sum);
         }
      }
   }
}

// The other: each column made 'height' high
static void pillow_down(const cv::Mat& source, cv::Mat& result, int height, int filter) {
   const PillowAxis axis = pillow_axis(source.rows, height, filter);
   result.create(height, source.cols, source.type());
   const int row_bytes = source.cols * source.channels();
   std::vector<int64_t> sums(row_bytes);
   for(int y = 0; y < height; ++y) {
      std::fill(sums.begin(), sums.end(), (int64_t)1 << (PILLOW_PRECISION_BITS - 1));
      const int32_t* weights = &axis.weights[(size_t)y * axis.most];
      for(int i = 0; i < axis.count[y]; ++i) {
         const uint8_t* from = source.ptr<uint8_t>(axis.first[y] + i);
         for(int x = 0; x < row_bytes; ++x) {
            sums[x] += (int64_t)from[x] * weights[i];
         }
      }
      uint8_t* to = result.ptr<uint8_t>(y);
      for(int x = 0; x < row_bytes; ++x) {
         to[x] = pillow_clip(sums[x]);
      }
   }
}

// Resizes an 8-bit image of 1 or 3 channels as PIL.Image.resize does with that filter.
// False for another kind of image or filter. (Pillow multiplies an alpha channel into the
// colors before it resamples them, which is not done here, so 4 channels are refused.)
static bool pillow_resize(const cv::Mat& source, cv::Mat& result, int width, int height, int filter) {
   if(source.empty() || source.depth() != CV_8U || (source.channels() != 1 && source.channels() != 3) ||
      filter < PILLOW_NEAREST || filter > PILLOW_HAMMING || !image_size_ok(width, height)) {
      return false;
   }
   const int channels = source.channels();

   if(width == source.cols && height == source.rows) {
      result = source.clone();
      return true;
   }

   // NEAREST is not a filter in Pillow: each output pixel takes the source pixel under its
   // centre, stepping by adding the scale
   if(filter == PILLOW_NEAREST) {
      std::vector<int> columns(width);
      const double step_x = (double)source.cols / width;
      double at = step_x * 0.5;
      for(int x = 0; x < width; ++x) {
         columns[x] = std::min((int)at, source.cols - 1);
         at += step_x;
      }
      result.create(height, width, source.type());
      const double step_y = (double)source.rows / height;
      double row = step_y * 0.5;
      for(int y = 0; y < height; ++y) {
         const uint8_t* from = source.ptr<uint8_t>(std::min((int)row, source.rows - 1));
         uint8_t* to = result.ptr<uint8_t>(y);
         for(int x = 0; x < width; ++x) {
            for(int c = 0; c < channels; ++c) {
               to[x * channels + c] = from[columns[x] * channels + c];
            }
         }
         row += step_y;
      }
      return true;
   }

   // one pass across the rows and one down the columns, an axis that keeps its size left
   // alone. Rows go first, except where the height shrinks more than twice as much as the
   // width: then the columns do, as Pillow 13 orders them. (The two orders differ by a level
   // in places; before 13 Pillow always took the rows first.)
   const bool down_first = source.rows - height > 0 && source.rows - height > ((long long)source.cols - width) * 2;
   cv::Mat made = source;
   for(int pass = 0; pass < 2; ++pass) {
      cv::Mat next;
      if((pass == 0) != down_first) {
         if(width == made.cols) {
            continue;
         }
         pillow_across(made, next, width, filter);
      }
      else {
         if(height == made.rows) {
            continue;
         }
         pillow_down(made, next, height, filter);
      }
      made = next;
   }
   result = made;
   return true;
}

// Whether the numbers of a normalization give a tensor: finite as the FP32 they are used in,
// and no deviation 0, which one too small for FP32 becomes
static bool image_normalization_ok(double scale, const float mean[3], const float deviation[3]) {
   bool ok = std::isfinite(scale) && std::fabs(scale * 255.0) <= (double)FLT_MAX;
   // pixels run from 0 to 255 and what is made of one rises or falls with it, so the two ends
   // say whether every pixel comes out finite
   const float largest = ok ? (float)(255 * scale) : 0.f;
   for(int c = 0; c < 3; ++c) {
      ok = ok && std::isfinite(mean[c]) && std::isfinite(deviation[c]) && deviation[c] != 0.f &&
         std::isfinite((0.f - mean[c]) / deviation[c]) && std::isfinite((largest - mean[c]) / deviation[c]);
   }
   return ok;
}

// The pixels of an 8-bit BGR image as a tensor: (pixel * scale - mean) / std, computed in
// float as numpy computes a float32 array. 'rgb' reverses the channel order; 'planar' writes
// one channel after another (NCHW), else the channels of each pixel together (NHWC). mean and
// std are in the order of the output's channels. 'out' holds rows * cols * 3 values.
template <typename T>
static void image_tensor(const cv::Mat& image, bool rgb, bool planar, double scale, const float mean[3],
                         const float deviation[3], T* out) {
   const size_t pixels = (size_t)image.rows * (size_t)image.cols;

   // the 256 values each channel can give
   float table[3][256];
   for(int c = 0; c < 3; ++c) {
      for(int v = 0; v < 256; ++v) {
         const float scaled = (float)(v * scale);
         table[c][v] = (scaled - mean[c]) / deviation[c];
      }
   }

   size_t at = 0;
   for(int y = 0; y < image.rows; ++y) {
      const uint8_t* row = image.ptr<uint8_t>(y);
      for(int x = 0; x < image.cols; ++x, ++at) {
         for(int c = 0; c < 3; ++c) {
            const float value = table[c][row[x * 3 + (rgb ? 2 - c : c)]];
            out[planar ? c * pixels + at : at * 3 + c] = (T)value;
         }
      }
   }
}

// Warps an image so that the points 'from' land as near the points 'to' as a similarity can
// put them (estimateAffinePartial2D, least median of squares), with the border reflected.
// False when the points do not define one.
static bool align_points(const cv::Mat& image, const double* from, const double* to, size_t count,
                         int width, int height, cv::Mat& result) {
   if(image.empty() || count < 2) {
      return false;
   }

   std::vector<cv::Point2f> source;
   std::vector<cv::Point2f> target;
   for(size_t i = 0; i < count; ++i) {
      if(!std::isfinite(from[i * 2]) || !std::isfinite(from[i * 2 + 1]) || !std::isfinite(to[i * 2]) ||
         !std::isfinite(to[i * 2 + 1])) {
         return false;
      }
      source.push_back(cv::Point2f((float)from[i * 2], (float)from[i * 2 + 1]));
      target.push_back(cv::Point2f((float)to[i * 2], (float)to[i * 2 + 1]));
   }

   // one point repeated fits any scale and rotation: OpenCV may return a matrix for it. So do
   // targets that are one point, which the similarity reaches by shrinking the picture to nothing
   bool apart = false;
   bool spread = false;
   for(size_t i = 1; i < count; ++i) {
      apart = apart || std::fabs(source[i].x - source[0].x) > 1e-3f || std::fabs(source[i].y - source[0].y) > 1e-3f;
      spread = spread || std::fabs(target[i].x - target[0].x) > 1e-3f || std::fabs(target[i].y - target[0].y) > 1e-3f;
   }
   if(!apart || !spread) {
      return false;
   }

   const cv::Mat matrix = cv::estimateAffinePartial2D(source, target, cv::noArray(), cv::LMEDS);
   if(matrix.empty() || !cv::checkRange(matrix)) {
      return false;
   }
   // a matrix that cannot be turned back has no picture to show
   const double turned = matrix.at<double>(0, 0) * matrix.at<double>(1, 1) -
      matrix.at<double>(0, 1) * matrix.at<double>(1, 0);
   if(!(std::fabs(turned) > 1e-10)) {
      return false;
   }
   cv::warpAffine(image, result, matrix, cv::Size(width, height), cv::INTER_LINEAR, cv::BORDER_REFLECT);
   return !result.empty();
}

// A region of an 8-bit BGR picture sampled into width x height pixels: pixel (u, v) is the
// picture at (left + u * step_x, top + v * step_y), bilinear and rounded to a whole level,
// and black where that lies outside the picture's pixels. This is what scipy's
// affine_transform does with order 1, which Hugging Face's top-down pose processor uses
static bool sample_region(const cv::Mat& source, cv::Mat& result, double left, double top, double step_x,
                          double step_y, int width, int height) {
   if(source.empty() || source.type() != CV_8UC3 || width < 1 || height < 1 || !std::isfinite(left) ||
      !std::isfinite(top) || !std::isfinite(step_x) || !std::isfinite(step_y)) {
      return false;
   }

   result.create(height, width, CV_8UC3);
   const double most_x = source.cols - 1;
   const double most_y = source.rows - 1;
   // a place the last digit of a sum puts outside the pixels is on the edge one
   const double slack = 1e-6;
   for(int v = 0; v < height; ++v) {
      uint8_t* to = result.ptr<uint8_t>(v);
      double y = top + v * step_y;
      const bool row_inside = y >= -slack && y <= most_y + slack;
      y = std::min(std::max(y, 0.0), most_y);
      for(int u = 0; u < width; ++u) {
         double x = left + u * step_x;
         if(!(row_inside && x >= -slack && x <= most_x + slack)) {
            to[u * 3] = to[u * 3 + 1] = to[u * 3 + 2] = 0;
            continue;
         }
         x = std::min(std::max(x, 0.0), most_x);
         const int x0 = (int)x;
         const int y0 = (int)y;
         const int x1 = std::min(x0 + 1, source.cols - 1);
         const int y1 = std::min(y0 + 1, source.rows - 1);
         const double wx = x - x0;
         const double wy = y - y0;
         const uint8_t* upper = source.ptr<uint8_t>(y0);
         const uint8_t* lower = source.ptr<uint8_t>(y1);
         for(int c = 0; c < 3; ++c) {
            const double value = (1.0 - wy) * ((1.0 - wx) * upper[x0 * 3 + c] + wx * upper[x1 * 3 + c]) +
               wy * ((1.0 - wx) * lower[x0 * 3 + c] + wx * lower[x1 * 3 + c]);
            to[u * 3 + c] = (uint8_t)std::min(255.0, value + 0.5);
         }
      }
   }
   return true;
}

// ---------------------------------------------------------------------------------------------
// The part of a picture that a model reading one person is shown. In, 'region' holds the
// person's box as x, y, width and height, the padding, and 1 for the whole picture in place of
// the box. The box is widened to the shape of the input_width x input_height input, then by the
// padding. Out, it holds left, top, step_x and step_y, such that pixel (u, v) of the input is
// the picture at (left + u * step_x, top + v * step_y), then the picture's width and height
static const size_t IMAGE_REGION = 6;

static void image_person_region(double region[IMAGE_REGION], int image_width, int image_height,
                                long long input_width, long long input_height) {
   const bool whole = region[5] != 0.0;
   const double box_x = whole ? 0.0 : region[0];
   const double box_y = whole ? 0.0 : region[1];
   double width = whole ? (double)image_width : region[2];
   double height = whole ? (double)image_height : region[3];
   const double padding = region[4];
   const double center_x = box_x + width * 0.5;
   const double center_y = box_y + height * 0.5;

   const double aspect = (double)input_width / (double)input_height;
   if(width > aspect * height) {
      height = width / aspect;
   }
   else if(width < aspect * height) {
      width = height * aspect;
   }
   width *= padding;
   height *= padding;

   region[0] = center_x - width * 0.5;
   region[1] = center_y - height * 0.5;
   region[2] = width / (double)(input_width - 1);
   region[3] = height / (double)(input_height - 1);
   region[4] = (double)image_width;
   region[5] = (double)image_height;
}

// ---------------------------------------------------------------------------------------------
// From an image to a model's input, in one call: API.LocalModels' ImagePreprocessor, and the
// vision models' runs, which keep the pixels and the tensor out of the VM's memory. Both
// native libraries use this, so the two make the same numbers.

// how an image becomes an input, as ImagePreprocessor holds it
struct ImagePlan {
   long long mode;                        // IMAGE_KEEP, ...
   long long width, height;               // the size stretched or letterboxed to
   long long shortest;                    // the shortest edge's length
   long long crop_width, crop_height;     // 0 for no crop
   long long pad;                         // a letterbox's gray
   long long filter;                      // Pillow's number; -1 for OpenCV's bilinear
   bool rgb, planar;
   long long only_width, only_height;     // the only input size the model takes; 0 for any
   long long align_width, align_height;   // an aligned face's size
   double scale;
   float mean[3], deviation[3];
};

enum ImageMode { IMAGE_KEEP = 0, IMAGE_STRETCH = 1, IMAGE_LETTERBOX = 2, IMAGE_SHORTEST = 3 };

// why an input was not made; ImagePreprocessor says each in words
enum ImageStatus {
   IMAGE_OK = 0,
   IMAGE_NOT_READ = 1,
   IMAGE_RESIZE_TOO_LARGE = 2,
   IMAGE_NOT_RESIZED = 3,
   IMAGE_NOT_PADDED = 4,
   IMAGE_NOT_CROPPED = 5,
   IMAGE_TOO_LARGE = 6,
   IMAGE_NO_TENSOR = 7,
   IMAGE_OTHER_SIZE = 8,
   IMAGE_NOT_ALIGNED = 9,
   IMAGE_NOT_RUN = 10,
   IMAGE_NOT_SAMPLED = 11
};

// the input's size, the image's, and what was actually done to the image: the size it was
// resized to, and where that starts in the input (what padding added before it, less what a
// crop cut off). A point of the input lies in the image at
// (point - offset) * image side / resized side.
struct ImagePlaced {
   long long status;
   long long width, height, image_width, image_height;
   long long resized_width, resized_height, offset_x, offset_y;
};

static const size_t IMAGE_SETTINGS = 14;
static const size_t IMAGE_FACTORS = 7;
static const size_t IMAGE_PLACED = 9;

static void image_read_plan(const long long* settings, const double* factors, ImagePlan& plan) {
   plan.mode = settings[0];
   plan.width = settings[1];
   plan.height = settings[2];
   plan.shortest = settings[3];
   plan.crop_width = settings[4];
   plan.crop_height = settings[5];
   plan.pad = settings[6];
   plan.filter = settings[7];
   plan.rgb = settings[8] != 0;
   plan.planar = settings[9] != 0;
   plan.only_width = settings[10];
   plan.only_height = settings[11];
   plan.align_width = settings[12];
   plan.align_height = settings[13];
   plan.scale = factors[0];
   for(int c = 0; c < 3; ++c) {
      plan.mean[c] = (float)factors[1 + c];
      plan.deviation[c] = (float)factors[4 + c];
   }
}

static void image_write_placed(const ImagePlaced& placed, double* out) {
   out[0] = (double)placed.status;
   out[1] = (double)placed.width;
   out[2] = (double)placed.height;
   out[3] = (double)placed.image_width;
   out[4] = (double)placed.image_height;
   out[5] = (double)placed.resized_width;
   out[6] = (double)placed.resized_height;
   out[7] = (double)placed.offset_x;
   out[8] = (double)placed.offset_y;
}

// A PNG of 16 bits a sample as 8 bits, as Pillow's convert("RGB") makes it: a gray one is
// clipped at 255, and one with alpha or color keeps the high byte of each sample
static cv::Mat image_narrow_png(const cv::Mat& deep, bool gray) {
   cv::Mat image(deep.rows, deep.cols, CV_8UC3);
   for(int y = 0; y < deep.rows; ++y) {
      const uint16_t* from = deep.ptr<uint16_t>(y);
      uint8_t* to = image.ptr<uint8_t>(y);
      for(int x = 0; x < deep.cols * 3; ++x) {
         to[x] = (uint8_t)(gray ? std::min<uint16_t>(from[x], 255) : from[x] >> 8);
      }
   }
   return image;
}

// EXIF's orientation, 1 to 8, of a TIFF block; 1 when it says none
static int image_tiff_orientation(const unsigned char* tiff, size_t length) {
   const auto little32 = [](const unsigned char* at) {
      return (size_t)at[0] | ((size_t)at[1] << 8) | ((size_t)at[2] << 16) | ((size_t)at[3] << 24);
   };
   // (begun by some writers as a JPEG's segment is)
   if(length >= 6 && !std::memcmp(tiff, "Exif\0\0", 6)) {
      tiff += 6;
      length -= 6;
   }
   if(length < 8 || (tiff[0] != tiff[1]) || (tiff[0] != 'M' && tiff[0] != 'I')) {
      return 1;
   }
   const bool big = tiff[0] == 'M';
   const auto number16 = [big](const unsigned char* at) {
      return big ? (at[0] << 8) | at[1] : at[0] | (at[1] << 8);
   };
   const size_t directory = big ? ((size_t)number16(tiff + 4) << 16) | (size_t)number16(tiff + 6) : little32(tiff + 4);
   if(directory < 8 || directory > length - 2) {
      return 1;
   }
   // no more entries than the block can hold, whatever the file says
   const int count = (int)std::min((size_t)number16(tiff + directory), (length - directory - 2) / 12);
   for(int i = 0; i < count; ++i) {
      const size_t entry = directory + 2 + (size_t)i * 12;
      if(entry + 12 > length) {
         return 1;
      }
      if(number16(tiff + entry) == 0x0112) {
         const int value = number16(tiff + entry + 8);
         return value >= 1 && value <= 8 ? value : 1;
      }
   }
   return 1;
}

// EXIF's orientation, 1 to 8, of a WebP file; 1 when the bytes are not a WebP or say none
static int image_webp_orientation(const unsigned char* bytes, size_t size) {
   if(size < 12 || std::memcmp(bytes, "RIFF", 4) || std::memcmp(bytes + 8, "WEBP", 4)) {
      return 1;
   }
   const auto little32 = [](const unsigned char* at) {
      return (size_t)at[0] | ((size_t)at[1] << 8) | ((size_t)at[2] << 16) | ((size_t)at[3] << 24);
   };

   // chunks of a name, a length and the data, padded to an even length
   for(size_t at = 12; at + 8 <= size;) {
      size_t length = little32(bytes + at + 4);
      if(std::memcmp(bytes + at, "EXIF", 4)) {
         at += 8 + length + (length & 1);
         continue;
      }
      return image_tiff_orientation(bytes + at + 8, std::min(length, size - at - 8));
   }
   return 1;
}

// turns a picture as stored into the picture as its EXIF orientation shows it
static void image_turn(cv::Mat& image, int orientation) {
   // 5 to 8 swap the sides; then 2 and 6 mirror across, 4 and 8 down, 3 and 7 both
   if(orientation >= 5) {
      cv::transpose(image, image);
   }
   if(orientation == 2 || orientation == 6) {
      cv::flip(image, image, 1);
   }
   else if(orientation == 4 || orientation == 8) {
      cv::flip(image, image, 0);
   }
   else if(orientation == 3 || orientation == 7) {
      cv::flip(image, image, -1);
   }
}

// cv::imdecode with the EXIF orientation applied to a WebP too, which OpenCV does not do for
// every build. 'flags' are those of a decode that applies the orientation of other files.
// Empty, and never an exception, for no bytes and for more pixels than OpenCV takes: it
// throws for both, and an exception that leaves a native call ends the program
static cv::Mat image_imdecode_applied(const cv::Mat& encoded, int flags);
static cv::Mat image_imdecode(const cv::Mat& encoded, int flags) {
   if(encoded.empty()) {
      return cv::Mat();
   }
   try {
      return image_imdecode_applied(encoded, flags);
   }
   catch(const std::exception&) {
      return cv::Mat();
   }
}

static cv::Mat image_imdecode_applied(const cv::Mat& encoded, int flags) {
   const int orientation = image_webp_orientation(encoded.ptr<unsigned char>(), encoded.total());
   if(orientation == 1) {
      return cv::imdecode(encoded, flags);
   }

   // (told to leave it, so that a build that reads a WebP's EXIF does not turn it twice)
   cv::Mat image = cv::imdecode(encoded, flags | cv::IMREAD_IGNORE_ORIENTATION);
   if(!image.empty()) {
      image_turn(image, orientation);
   }
   return image;
}

// An image file's pixels as 8-bit BGR, the EXIF orientation applied; empty when the bytes
// are not an image. Deeper than 8 bits, only a PNG of 16 is read: what Pillow makes of
// other deep files differs from OpenCV's by format, so they are refused
static cv::Mat image_decode(const unsigned char* bytes, size_t size) {
   if(!bytes || size < 1 || size > (size_t)INT_MAX) {
      return cv::Mat();
   }
   try {
      // a header over the caller's bytes, which imdecode only reads
      const cv::Mat encoded(1, (int)size, CV_8U, (void*)bytes);
      // ANYDEPTH: an 8-bit file decodes as without it, a deeper one keeps its depth
      cv::Mat image = image_imdecode(encoded, cv::IMREAD_COLOR | cv::IMREAD_ANYDEPTH);
      if(!image.empty() && image.type() == CV_8UC3) {
         return image;
      }
      // the signature, then IHDR, whose color type is the file's 26th byte, 0 for gray
      if(!image.empty() && image.type() == CV_16UC3 && size > 25 &&
         !std::memcmp(bytes, "\x89PNG\r\n\x1a\n", 8)) {
         return image_narrow_png(image, bytes[25] == 0);
      }
   }
   catch(const std::exception&) {
      // not an image
   }
   return cv::Mat();
}

// A decode with transparency, made 8-bit BGR over white with the arithmetic of Pillow's
// alpha_composite; a 16-bit sample gives its high byte first. 'multiplied' says the colors are
// already multiplied by their alpha
static cv::Mat image_over_white(const cv::Mat& decoded, bool multiplied = false) {
   const bool deep = decoded.depth() == CV_16U;
   cv::Mat image(decoded.rows, decoded.cols, CV_8UC3);
   for(int y = 0; y < decoded.rows; ++y) {
      uint8_t* to = image.ptr<uint8_t>(y);
      for(int x = 0; x < decoded.cols; ++x) {
         uint32_t sample[4];
         for(int c = 0; c < 4; ++c) {
            sample[c] = deep ? (uint32_t)(decoded.ptr<uint16_t>(y)[x * 4 + c] >> 8) : decoded.ptr<uint8_t>(y)[x * 4 + c];
         }
         for(int c = 0; c < 3; ++c) {
            if(multiplied) {
               to[x * 3 + c] = (uint8_t)std::min(255u, sample[c] + 255u - sample[3]);
               continue;
            }
            const uint32_t sum = (sample[c] * sample[3] + 255u * (255u - sample[3])) * 128u + (0x80u << 7);
            to[x * 3 + c] = sample[3] == 0 ? 255 : (uint8_t)((((sum >> 8) + sum) >> 8) >> 7);
         }
      }
   }
   return image;
}

// What a PNG's chunks say that its decoded pixels do not: the transparency chunk (tRNS),
// nullptr when it has none, and the EXIF orientation
static void image_png_chunks(const unsigned char* bytes, size_t size, const unsigned char*& trns, size_t& trns_size,
                             int& orientation) {
   trns = nullptr;
   trns_size = 0;
   orientation = 1;
   // after the signature: a length, a name, the data and a CRC
   for(size_t at = 8; at + 12 <= size;) {
      const size_t length = ((size_t)bytes[at] << 24) | ((size_t)bytes[at + 1] << 16) |
         ((size_t)bytes[at + 2] << 8) | (size_t)bytes[at + 3];
      if(length > size - at - 12) {
         return;
      }
      if(!std::memcmp(bytes + at + 4, "tRNS", 4)) {
         trns = bytes + at + 8;
         trns_size = length;
      }
      else if(!std::memcmp(bytes + at + 4, "eXIf", 4)) {
         orientation = image_tiff_orientation(bytes + at + 8, length);
      }
      at += 12 + length;
   }
}

// Whether a BMP is one of 32 bits a pixel with an alpha mask, which OpenCV decodes with its alpha.
// Without the mask the fourth byte means nothing
static bool image_bmp_has_alpha(const unsigned char* bytes, size_t size) {
   // the file's header, then a bitmap header long enough to hold the four masks
   if(size < 70 || bytes[0] != 'B' || bytes[1] != 'M') {
      return false;
   }
   const auto number32 = [bytes](size_t at) {
      return (uint32_t)bytes[at] | ((uint32_t)bytes[at + 1] << 8) | ((uint32_t)bytes[at + 2] << 16) |
         ((uint32_t)bytes[at + 3] << 24);
   };
   // bits a pixel, BI_BITFIELDS, and the alpha mask
   return number32(14) >= 56 && bytes[28] == 32 && bytes[29] == 0 && number32(30) == 3 && number32(66) != 0;
}

// Whether a TIFF's first picture is RGB with one extra sample that is its alpha. Another file of
// four samples a pixel (CMYK) must not be read as one with transparency. Returns the value of
// ExtraSamples, 1 for colors already multiplied by their alpha and 2 for colors that are not, or
// 0 for another file. 'alpha_at' is set to where that value is and 'turned_at' to where the
// Orientation tag's is, 0 when it has none
static int image_tiff_alpha(const unsigned char* bytes, size_t size, size_t& alpha_at, size_t& turned_at) {
   alpha_at = turned_at = 0;
   if(size < 8 || bytes[0] != bytes[1] || (bytes[0] != 'I' && bytes[0] != 'M')) {
      return 0;
   }
   const bool big = bytes[0] == 'M';
   const auto number16 = [bytes, big](size_t at) {
      return big ? (bytes[at] << 8) | bytes[at + 1] : (bytes[at + 1] << 8) | bytes[at];
   };
   const auto number32 = [&number16, big](size_t at) {
      return big ? ((size_t)number16(at) << 16) | (size_t)number16(at + 2) :
         ((size_t)number16(at + 2) << 16) | (size_t)number16(at);
   };
   if(number16(2) != 42) {
      return 0;
   }
   const size_t directory = number32(4);
   if(directory < 8 || directory > size - 2) {
      return 0;
   }
   const size_t count = std::min((size_t)number16(directory), (size - directory - 2) / 12);
   bool rgb = false;
   int alpha = 0;
   for(size_t i = 0; i < count; ++i) {
      const size_t entry = directory + 2 + i * 12;
      const int tag = number16(entry);
      // PhotometricInterpretation 2 is RGB; ExtraSamples, one of them, 1 or 2 is alpha
      if(tag == 274) {
         turned_at = entry + 8;
      }
      else if(tag == 262) {
         rgb = number16(entry + 8) == 2;
      }
      else if(tag == 338) {
         const int kind = number16(entry + 8);
         if(number32(entry + 4) == 1 && (kind == 1 || kind == 2)) {
            alpha = kind;
            alpha_at = entry + 8;
         }
      }
   }
   return rgb ? alpha : 0;
}

// A gray TIFF's first picture with one extra sample that is its alpha, over white; empty for
// another file. OpenCV drops such an alpha, so a copy of the file is decoded that says it holds a
// gray picture twice as wide, the gray and alpha bytes by turns, and they are pulled apart here
static cv::Mat image_gray_alpha_tiff(const unsigned char* bytes, size_t size) {
   if(size < 8 || bytes[0] != bytes[1] || (bytes[0] != 'I' && bytes[0] != 'M')) {
      return cv::Mat();
   }
   const bool big = bytes[0] == 'M';
   const auto number16 = [bytes, big](size_t at) {
      return big ? (bytes[at] << 8) | bytes[at + 1] : (bytes[at + 1] << 8) | bytes[at];
   };
   const auto number32 = [&number16, big](size_t at) {
      return big ? ((size_t)number16(at) << 16) | (size_t)number16(at + 2) :
         ((size_t)number16(at + 2) << 16) | (size_t)number16(at);
   };
   if(number16(2) != 42) {
      return cv::Mat();
   }
   const size_t directory = number32(4);
   if(directory < 8 || directory > size - 2) {
      return cv::Mat();
   }
   const size_t count = std::min((size_t)number16(directory), (size - directory - 2) / 12);

   // the copy that is decoded, and how its numbers are written: in the file's byte order
   std::vector<unsigned char> gray(bytes, bytes + size);
   const auto write16 = [&gray, big](size_t at, size_t value) {
      gray[at + (big ? 1 : 0)] = (unsigned char)(value & 0xff);
      gray[at + (big ? 0 : 1)] = (unsigned char)((value >> 8) & 0xff);
   };
   const auto write32 = [&write16, big](size_t at, size_t value) {
      write16(at + (big ? 2 : 0), value & 0xffff);
      write16(at + (big ? 0 : 2), value >> 16);
   };
   // one LONG in place of an entry's type, count and value
   const auto write_long = [&write16, &write32](size_t entry, size_t value) {
      write16(entry + 2, 4);
      write32(entry + 4, 1);
      write32(entry + 8, value);
   };

   size_t width = 0, height = 0, tile = 0;
   int photometric = -1, samples = 0, planar = 1, predictor = 1, alpha = 0;
   bool eight_bits = false;
   for(size_t i = 0; i < count; ++i) {
      const size_t entry = directory + 2 + i * 12;
      const int tag = number16(entry);
      const int type = number16(entry + 2);
      const size_t values = number32(entry + 4);
      // a SHORT or a LONG, the entry's first
      const size_t value = type == 4 ? number32(entry + 8) : (size_t)number16(entry + 8);
      switch(tag) {
      case 256:
         width = value;
         break;
      case 257:
         height = value;
         break;
      case 258:
         eight_bits = type == 3 && (values == 1 || values == 2) && number16(entry + 8) == 8 &&
            (values == 1 || number16(entry + 10) == 8);
         write32(entry + 4, 1);
         write16(entry + 10, 0);
         break;
      case 262:
         photometric = (int)value;
         write16(entry + 8, 1);
         break;
      case 274:
         write16(entry + 8, 1);
         break;
      case 277:
         samples = (int)value;
         write16(entry + 8, 1);
         break;
      case 280:
      case 281:
      case 339:
         write32(entry + 4, 1);
         break;
      case 284:
         planar = (int)value;
         break;
      case 317:
         predictor = (int)value;
         break;
      case 322:
         tile = value;
         break;
      case 338:
         if(values == 1 && (value == 1 || value == 2)) {
            alpha = (int)value;
         }
         // made a tag of no meaning: the copy has no sample to spare
         write16(entry, 65000);
         break;
      }
   }
   if(!alpha || samples != 2 || !eight_bits || (photometric != 0 && photometric != 1) || planar != 1 ||
      (predictor != 1 && predictor != 2) || width < 1 || height < 1 || width > (size_t)INT_MAX / 2 ||
      height > (size_t)INT_MAX || tile > (size_t)INT_MAX / 2) {
      return cv::Mat();
   }
   for(size_t i = 0; i < count; ++i) {
      const size_t entry = directory + 2 + i * 12;
      const int tag = number16(entry);
      if(tag == 256) {
         write_long(entry, width * 2);
      }
      else if(tag == 322) {
         write_long(entry, tile * 2);
      }
   }

   const cv::Mat encoded(1, (int)size, CV_8U, gray.data());
   cv::Mat decoded = cv::imdecode(encoded, cv::IMREAD_UNCHANGED);
   if(decoded.empty() || decoded.type() != CV_8UC1 || decoded.cols != (int)(width * 2) ||
      decoded.rows != (int)height) {
      return cv::Mat();
   }

   // A predictor stores each byte as what it adds to the one two before, and the decoder added
   // it to the one before: what was stored is the difference of neighbours, from which the
   // bytes are made again, afresh at the start of each row of a strip or a tile
   const int run = (int)(tile ? tile * 2 : width * 2);
   cv::Mat picture((int)height, (int)width, CV_8UC4);
   for(int y = 0; y < picture.rows; ++y) {
      uint8_t* row = decoded.ptr<uint8_t>(y);
      if(predictor == 2) {
         uint8_t before = 0;
         for(int x = 0; x < decoded.cols; ++x) {
            const bool first = x % run == 0;
            const uint8_t summed = row[x];
            const uint8_t stored = first ? summed : (uint8_t)(summed - before);
            before = summed;
            row[x] = x % run < 2 ? stored : (uint8_t)(stored + row[x - 2]);
         }
      }
      cv::Vec4b* to = picture.ptr<cv::Vec4b>(y);
      for(int x = 0; x < picture.cols; ++x) {
         const uint8_t level = photometric == 0 ? (uint8_t)(255 - row[x * 2]) : row[x * 2];
         to[x] = cv::Vec4b(level, level, level, row[x * 2 + 1]);
      }
   }

   cv::Mat image = image_over_white(picture, alpha == 1);
   image_turn(image, image_tiff_orientation(bytes, size));
   return image;
}

// image_decode, with what is transparent put over white, as the publishers' processors give a
// picture to a vision-language model (transformers' convert_to_rgb): a PNG with alpha or a
// transparency chunk, a WebP, a GIF, a BMP with an alpha mask or an 8-bit RGBA or gray and alpha
// TIFF. Another file is decoded as image_decode does
static cv::Mat image_decode_on_white(const unsigned char* bytes, size_t size) {
   if(!bytes || size < 1 || size > (size_t)INT_MAX) {
      return cv::Mat();
   }
   const bool png = size > 33 && !std::memcmp(bytes, "\x89PNG\r\n\x1a\n", 8);
   const bool webp = size >= 12 && !std::memcmp(bytes, "RIFF", 4) && !std::memcmp(bytes + 8, "WEBP", 4);
   const bool gif = size >= 6 && !std::memcmp(bytes, "GIF8", 4);
   const unsigned char* trns = nullptr;
   size_t trns_size = 0;
   int orientation = webp ? image_webp_orientation(bytes, size) : 1;
   if(png) {
      image_png_chunks(bytes, size, trns, trns_size, orientation);
   }
   // IHDR's bit depth and color type: 0 gray, 2 color, 3 palette, 4 and 6 with alpha
   const int depth = png ? bytes[24] : 8;
   const int color = png ? bytes[25] : -1;

   try {
      // a gray PNG's transparency is one level, which OpenCV's decode does not report
      if(color == 0 && trns && trns_size >= 2) {
         cv::Mat image = image_decode(bytes, size);
         const int key = (trns[0] << 8) | trns[1];
         const int level = depth == 1 ? key * 255 : depth == 2 ? key * 85 : depth == 4 ? key * 17 : key;
         for(int y = 0; level <= 255 && y < image.rows; ++y) {
            cv::Vec3b* row = image.ptr<cv::Vec3b>(y);
            for(int x = 0; x < image.cols; ++x) {
               if(row[x][0] == level) {
                  row[x] = cv::Vec3b(255, 255, 255);
               }
            }
         }
         return image;
      }

      // (a key in a 16-bit color PNG is one Pillow does not match, so none is looked for)
      if(webp || gif || color == 4 || color == 6 || (trns && (color == 3 || (color == 2 && depth == 8)))) {
         const cv::Mat encoded(1, (int)size, CV_8U, (void*)bytes);
         // UNCHANGED keeps the alpha, and leaves the orientation to be applied here
         const cv::Mat decoded = cv::imdecode(encoded, cv::IMREAD_UNCHANGED);
         if(!decoded.empty() && decoded.channels() == 4 &&
            (decoded.depth() == CV_8U || decoded.depth() == CV_16U)) {
            cv::Mat image = image_over_white(decoded);
            image_turn(image, orientation);
            return image;
         }
      }

      if(image_bmp_has_alpha(bytes, size)) {
         const cv::Mat encoded(1, (int)size, CV_8U, (void*)bytes);
         const cv::Mat decoded = cv::imdecode(encoded, cv::IMREAD_UNCHANGED);
         if(!decoded.empty() && decoded.type() == CV_8UC4) {
            return image_over_white(decoded);
         }
      }

      const cv::Mat gray_alpha = image_gray_alpha_tiff(bytes, size);
      if(!gray_alpha.empty()) {
         return gray_alpha;
      }

      size_t alpha_at = 0, turned_at = 0;
      const int alpha = image_tiff_alpha(bytes, size, alpha_at, turned_at);
      if(alpha) {
         // Decoded as stored: a copy that says its colors are multiplied already, which the
         // decoder then leaves as they are, and that says it is not turned, as the decoder turns
         // some of the eight orientations by itself when it keeps the alpha
         std::vector<unsigned char> stored(bytes, bytes + size);
         const int turn = image_tiff_orientation(bytes, size);
         for(const size_t at : {alpha_at, turned_at}) {
            if(at) {
               stored[at] = bytes[0] == 'M' ? 0 : 1;
               stored[at + 1] = bytes[0] == 'M' ? 1 : 0;
            }
         }
         const cv::Mat encoded(1, (int)size, CV_8U, stored.data());
         const cv::Mat decoded = cv::imdecode(encoded, cv::IMREAD_UNCHANGED);
         if(!decoded.empty() && decoded.type() == CV_8UC4) {
            cv::Mat image = image_over_white(decoded, alpha == 1);
            image_turn(image, turn);
            return image;
         }
      }
   }
   catch(const std::exception&) {
      return cv::Mat();
   }
   return image_decode(bytes, size);
}

// a size an input or an image on the way to one can have
static bool image_input_fits(long long width, long long height) {
   return width > 0 && height > 0 && width <= IMAGE_MOST_SIDE && height <= IMAGE_MOST_SIDE &&
      width * height <= IMAGE_MOST_TENSOR_PIXELS;
}

// to the nearest whole number, a half to the even one, as Python's round does it
static long long image_round(double value) {
   const long long whole = (long long)value;
   const double rest = value - (double)whole;
   if(rest > 0.5) {
      return whole + 1;
   }
   if(rest < 0.5) {
      return whole;
   }
   return whole % 2 == 0 ? whole : whole + 1;
}

static bool image_border(cv::Mat& pixels, long long left, long long top, long long right, long long bottom,
                         long long value) {
   if(left < 0 || top < 0 || right < 0 || bottom < 0 || value < 0 || value > 255 || pixels.empty() ||
      pixels.depth() != CV_8U || !image_size_ok((long long)pixels.cols + left + right,
                                                (long long)pixels.rows + top + bottom)) {
      return false;
   }
   cv::Mat result;
   cv::copyMakeBorder(pixels, result, (int)top, (int)bottom, (int)left, (int)right, cv::BORDER_CONSTANT,
                      cv::Scalar::all((double)value));
   pixels = result;
   return true;
}

// Whether the sizes a plan asks for can be an input's at all. They are the caller's numbers,
// so this is asked before anything is computed from them: placed.status says which were not,
// with them in width and height
static bool image_plan_sizes_ok(const ImagePlan& plan, ImagePlaced& placed) {
   auto side = [](long long value) { return value > 0 && value <= IMAGE_MOST_SIDE; };
   const bool sized = plan.mode == IMAGE_STRETCH || plan.mode == IMAGE_LETTERBOX;
   if((sized && !(side(plan.width) && side(plan.height))) || (plan.mode == IMAGE_SHORTEST && !side(plan.shortest))) {
      placed.status = IMAGE_RESIZE_TOO_LARGE;
      placed.width = sized ? plan.width : plan.shortest;
      placed.height = sized ? plan.height : plan.shortest;
      return false;
   }
   if(plan.crop_width > 0 && (plan.crop_width > IMAGE_MOST_SIDE || plan.crop_height > IMAGE_MOST_SIDE ||
                              plan.crop_height < 0)) {
      placed.status = IMAGE_TOO_LARGE;
      placed.width = plan.crop_width;
      placed.height = plan.crop_height;
      return false;
   }
   return true;
}

// Resizes, pads and crops 'pixels' as the plan says, into the input's pixels. placed.status
// says what could not be done, with the size that was asked for in width and height.
static void image_place(cv::Mat& pixels, const ImagePlan& plan, ImagePlaced& placed) {
   const long long image_width = pixels.cols;
   const long long image_height = pixels.rows;
   long long width = image_width;
   long long height = image_height;
   placed.status = IMAGE_OK;
   placed.image_width = image_width;
   placed.image_height = image_height;
   placed.resized_width = image_width;
   placed.resized_height = image_height;
   placed.offset_x = placed.offset_y = 0;
   if(pixels.empty()) {
      placed.status = IMAGE_NOT_READ;
      return;
   }
   if(!image_normalization_ok(plan.scale, plan.mean, plan.deviation)) {
      placed.status = IMAGE_NO_TENSOR;
      return;
   }
   if(!image_plan_sizes_ok(plan, placed)) {
      return;
   }

   if(plan.mode == IMAGE_STRETCH) {
      width = plan.width;
      height = plan.height;
   }
   else if(plan.mode == IMAGE_LETTERBOX) {
      const double across = (double)plan.width / (double)image_width;
      const double down = (double)plan.height / (double)image_height;
      const double ratio = across < down ? across : down;
      width = std::max(image_round((double)image_width * ratio), 1LL);
      height = std::max(image_round((double)image_height * ratio), 1LL);
   }
   else if(plan.mode == IMAGE_SHORTEST) {
      if(image_width <= image_height) {
         width = plan.shortest;
         height = (long long)((double)plan.shortest * (double)image_height / (double)image_width);
      }
      else {
         height = plan.shortest;
         width = (long long)((double)plan.shortest * (double)image_width / (double)image_height);
      }
   }
   placed.width = width;
   placed.height = height;

   if(width != image_width || height != image_height) {
      if(!image_input_fits(width, height)) {
         placed.status = IMAGE_RESIZE_TOO_LARGE;
         return;
      }
      cv::Mat resized;
      try {
         if(plan.filter < 0) {
            cv::resize(pixels, resized, cv::Size((int)width, (int)height), 0.0, 0.0, cv::INTER_LINEAR);
         }
         else if(!pillow_resize(pixels, resized, (int)width, (int)height, (int)plan.filter)) {
            placed.status = IMAGE_NOT_RESIZED;
            return;
         }
      }
      catch(const std::exception&) {
         placed.status = IMAGE_NOT_RESIZED;
         return;
      }
      pixels = resized;
   }
   // whole pixels: a side rounded to one has a ratio of its own
   placed.resized_width = width;
   placed.resized_height = height;

   if(plan.mode == IMAGE_LETTERBOX) {
      const long long left = (plan.width - width) / 2;
      const long long top = (plan.height - height) / 2;
      if(!image_border(pixels, left, top, plan.width - width - left, plan.height - height - top, plan.pad)) {
         placed.status = IMAGE_NOT_PADDED;
         return;
      }
      placed.offset_x = left;
      placed.offset_y = top;
      width = plan.width;
      height = plan.height;
   }

   if(plan.crop_width > 0) {
      // a side shorter than the crop is filled first, the odd pixel before the image
      const long long more_x = plan.crop_width > width ? plan.crop_width - width : 0;
      const long long more_y = plan.crop_height > height ? plan.crop_height - height : 0;
      if(more_x > 0 || more_y > 0) {
         if(!image_border(pixels, (more_x + 1) / 2, (more_y + 1) / 2, more_x / 2, more_y / 2, 0)) {
            placed.status = IMAGE_NOT_PADDED;
            return;
         }
         placed.offset_x += (more_x + 1) / 2;
         placed.offset_y += (more_y + 1) / 2;
         width += more_x;
         height += more_y;
      }
      const long long left = (width - plan.crop_width) / 2;
      const long long top = (height - plan.crop_height) / 2;
      if(left > 0 || top > 0 || width > plan.crop_width || height > plan.crop_height) {
         if(plan.crop_height < 1 || left < 0 || top < 0 || left + plan.crop_width > pixels.cols ||
            top + plan.crop_height > pixels.rows) {
            placed.status = IMAGE_NOT_CROPPED;
            return;
         }
         // a view of the pixels, not a copy of them
         pixels = pixels(cv::Rect((int)left, (int)top, (int)plan.crop_width, (int)plan.crop_height));
      }
      placed.offset_x -= left;
      placed.offset_y -= top;
      width = plan.crop_width;
      height = plan.crop_height;
   }

   placed.width = width;
   placed.height = height;
   if(!image_input_fits(width, height)) {
      placed.status = IMAGE_TOO_LARGE;
   }
   else if(pixels.type() != CV_8UC3 || pixels.cols != width || pixels.rows != height) {
      placed.status = IMAGE_NO_TENSOR;
   }
   else if((plan.only_width > 0 && width != plan.only_width) || (plan.only_height > 0 && height != plan.only_height)) {
      placed.status = IMAGE_OTHER_SIZE;
   }
}

#endif
