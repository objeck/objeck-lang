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
#include <climits>
#include <cmath>
#include <cstdint>
#include <vector>

// the largest side and pixel count the entry points make
static const long long IMAGE_MOST_SIDE = 32768;
static const long long IMAGE_MOST_PIXELS = 1LL << 27;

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

// The pixels of an 8-bit BGR image as a tensor: (pixel * scale - mean) / std, computed in
// float as numpy computes a float32 array. 'rgb' reverses the channel order; 'planar' writes
// one channel after another (NCHW), else the channels of each pixel together (NHWC). mean and
// std are in the order of the output's channels. 'out' holds rows * cols * 3 values.
static void image_tensor(const cv::Mat& image, bool rgb, bool planar, double scale, const float mean[3],
                         const float deviation[3], double* out) {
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
            out[planar ? c * pixels + at : at * 3 + c] = value;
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

   // one point repeated fits any scale and rotation: OpenCV may return a matrix for it
   bool apart = false;
   for(size_t i = 1; i < count; ++i) {
      apart = apart || std::fabs(source[i].x - source[0].x) > 1e-3f || std::fabs(source[i].y - source[0].y) > 1e-3f;
   }
   if(!apart) {
      return false;
   }

   const cv::Mat matrix = cv::estimateAffinePartial2D(source, target, cv::noArray(), cv::LMEDS);
   if(matrix.empty() || !cv::checkRange(matrix)) {
      return false;
   }
   cv::warpAffine(image, result, matrix, cv::Size(width, height), cv::INTER_LINEAR, cv::BORDER_REFLECT);
   return !result.empty();
}

#endif
