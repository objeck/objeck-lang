/***************************************************************************
 * The pixel work of segmentation models: the class of each pixel from a grid of
 * scores, and the colors and outlines of a class map.
 *
 * Free of the VM. Included by opencv.cpp after opencv.h.
 *
 * Copyright (c) 2026, Randy Hollines
 ***************************************************************************/

#ifndef __CLASS_MAP_H__
#define __CLASS_MAP_H__

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

// the most classes a map has, and the most numbers a grid of scores holds
static const long long CLASS_MAP_MOST_CLASSES = 1LL << 16;
static const long long CLASS_MAP_MOST_SCORES = 1LL << 28;

// Where a pixel of the picture falls on the grid of scores, along one axis. Bilinear
// interpolation with the cells' centres at half numbers, as torch's interpolate does it
// (align_corners=False)
struct ClassMapAxis {
   std::vector<int> low;
   std::vector<int> high;
   std::vector<float> weight;    // of the high cell
   std::vector<char> inside;     // whether the pixel's centre is on the grid at all
};

static ClassMapAxis class_map_axis(int length, int cells, double step, double start) {
   ClassMapAxis axis;
   axis.low.resize(length);
   axis.high.resize(length);
   axis.weight.resize(length);
   axis.inside.resize(length);

   const float scale = (float)step;
   const float shift = (float)start;
   // room for the rounding of the mapping when a centre lies on the edge, and no more
   const double slack = 1e-9 * cells;
   for(int i = 0; i < length; ++i) {
      // the centre of the pixel, in cells from the grid's edge: in double to say whether it
      // is on the grid, and in float, as torch has it, to interpolate
      const double exact = step * (i + 0.5) + start;
      axis.inside[i] = exact >= -slack && exact <= cells + slack;
      const float at = scale * (i + 0.5f) + shift;

      float from = at - 0.5f;
      if(!(from > 0.0f)) {
         from = 0.0f;
      }
      if(from > (float)cells) {
         from = (float)cells;
      }
      // (held to the last cell as a whole number: past 2^24 a float rounds cells - 1 up)
      const int low = std::min((int)from, cells - 1);
      axis.low[i] = low;
      axis.high[i] = std::min(low + 1, cells - 1);
      axis.weight[i] = std::min(std::max(from - (float)low, 0.0f), 1.0f);
   }
   return axis;
}

// The number FP16 holds that is nearest, a tie going to the even one, of a float no larger
// than FP16 goes
static inline float class_map_half(float value) {
   uint32_t bits;
   std::memcpy(&bits, &value, sizeof(bits));
   // under 2^-14 FP16's numbers are 2^-24 apart
   if((bits & 0x7fffffffu) < 0x38800000u) {
      return std::nearbyint(value * 16777216.0f) / 16777216.0f;
   }
   bits = (bits + 0x0fffu + ((bits >> 13) & 1u)) & ~0x1fffu;
   std::memcpy(&value, &bits, sizeof(value));
   return value;
}

// The number BF16 holds that is nearest, a tie going to the even one, of a float no larger
// than BF16 goes: the float's top half, its exponent being BF16's
static inline float class_map_brain(float value) {
   uint32_t bits;
   std::memcpy(&bits, &value, sizeof(bits));
   bits = (bits + 0x7fffu + ((bits >> 16) & 1u)) & ~0xffffu;
   std::memcpy(&value, &bits, sizeof(value));
   return value;
}

// What a model's scores are held in, which is what they are rounded to once interpolated
static const int CLASS_MAP_FP32 = 0;
static const int CLASS_MAP_FP16 = 1;
static const int CLASS_MAP_BF16 = 2;

// The class of each pixel, for scores held as 'Score': row by row, class by class. The first
// class is taken as it comes, so that scores as low as a number goes still give a class. With
// 'Held' of FP16 or BF16 an interpolated score is rounded to it before it is compared, as
// torch gives the scores of such a model
template <typename Score, int Held>
static void class_map_pick(const double* scores, size_t count, int classes, size_t cells, int columns, bool planar,
                           int width, int height, const ClassMapAxis& across, const ClassMapAxis& down,
                           std::vector<int>& ids) {
   std::vector<Score> planes(count);
   for(size_t c = 0; c < (size_t)classes; ++c) {
      for(size_t i = 0; i < cells; ++i) {
         planes[c * cells + i] = (Score)(planar ? scores[c * cells + i] : scores[i * classes + c]);
      }
   }

   ids.assign((size_t)width * height, -1);
   std::vector<Score> best(width);
   // held here, so that the inner loops need not reach through the axis for them
   const int* lefts = across.low.data();
   const int* rights = across.high.data();
   const float* shares = across.weight.data();
   const char* seen = across.inside.data();
   for(int y = 0; y < height; ++y) {
      if(!down.inside[y]) {
         continue;
      }
      int* row = &ids[(size_t)y * width];
      const Score low_share = 1.0f - down.weight[y];
      const Score high_share = down.weight[y];
      for(int c = 0; c < classes; ++c) {
         const Score* plane = &planes[(size_t)c * cells];
         const Score* upper = plane + (size_t)down.low[y] * columns;
         const Score* lower = plane + (size_t)down.high[y] * columns;
         const auto at = [=](int x) -> Score {
            const int left = lefts[x];
            const int right = rights[x];
            const Score share = shares[x];
            const Score value = low_share * ((1.0f - share) * upper[left] + share * upper[right]) +
               high_share * ((1.0f - share) * lower[left] + share * lower[right]);
            if constexpr(Held == CLASS_MAP_FP16) {
               return class_map_half(value);
            }
            else if constexpr(Held == CLASS_MAP_BF16) {
               return class_map_brain(value);
            }
            else {
               return value;
            }
         };

         if(c == 0) {
            for(int x = 0; x < width; ++x) {
               best[x] = at(x);
               if(seen[x]) {
                  row[x] = 0;
               }
            }
         }
         else {
            for(int x = 0; x < width; ++x) {
               const Score value = at(x);
               if(seen[x] && value > best[x]) {
                  best[x] = value;
                  row[x] = c;
               }
            }
         }
      }
   }
}

// For each pixel of a width x height picture the class that scores highest where the pixel
// falls on the grid, the earlier of two equals, or -1 where it falls outside it. 'scores'
// holds classes x rows x columns numbers, one class after another when 'planar', else one
// cell after another. The centre of pixel x lies start_x + (x + 0.5) * step_x cells from
// the grid's left edge, and likewise down. False for sizes that do not fit or a score that
// is not a finite number. 'held' says what the scores are: CLASS_MAP_FP32, FP16 or BF16
static bool class_map_argmax(const double* scores, size_t count, long long classes, long long rows, long long columns,
                             bool planar, int width, int height, double step_x, double start_x, double step_y,
                             double start_y, int held, std::vector<int>& ids) {
   if(!scores || classes < 1 || classes > CLASS_MAP_MOST_CLASSES || rows < 1 || columns < 1 || width < 1 ||
      height < 1 || rows > CLASS_MAP_MOST_SCORES || columns > CLASS_MAP_MOST_SCORES / rows ||
      classes > CLASS_MAP_MOST_SCORES / (rows * columns) || (size_t)(classes * rows * columns) != count ||
      !std::isfinite(step_x) || !std::isfinite(start_x) || !std::isfinite(step_y) || !std::isfinite(start_y)) {
      return false;
   }

   // a model's scores are floats, and are compared as floats, as torch compares them.
   // Numbers a float would round, from a program's own decoder, are compared as they are
   bool narrow = true;
   for(size_t i = 0; i < count; ++i) {
      const double value = scores[i];
      if(!std::isfinite(value)) {
         return false;
      }
      if(narrow && (std::fabs(value) > (double)FLT_MAX || (double)(float)value != value)) {
         narrow = false;
      }
   }

   const ClassMapAxis across = class_map_axis(width, (int)columns, step_x, start_x);
   const ClassMapAxis down = class_map_axis(height, (int)rows, step_y, start_y);
   const size_t cells = (size_t)(rows * columns);
   if(narrow && held == CLASS_MAP_FP16) {
      class_map_pick<float, CLASS_MAP_FP16>(scores, count, (int)classes, cells, (int)columns, planar, width, height,
                                            across, down, ids);
   }
   else if(narrow && held == CLASS_MAP_BF16) {
      class_map_pick<float, CLASS_MAP_BF16>(scores, count, (int)classes, cells, (int)columns, planar, width, height,
                                            across, down, ids);
   }
   else if(narrow) {
      class_map_pick<float, CLASS_MAP_FP32>(scores, count, (int)classes, cells, (int)columns, planar, width, height,
                                            across, down, ids);
   }
   else {
      class_map_pick<double, CLASS_MAP_FP32>(scores, count, (int)classes, cells, (int)columns, planar, width, height,
                                             across, down, ids);
   }
   return true;
}

// The color of a class, the one the PASCAL VOC palette gives it: class 0 is black, and
// neighbouring classes are far apart
static cv::Vec3b class_map_color(int id) {
   int red = 0, green = 0, blue = 0;
   for(int bit = 7, value = id; bit >= 0 && value > 0; --bit, value >>= 3) {
      red |= (value & 1) << bit;
      green |= ((value >> 1) & 1) << bit;
      blue |= ((value >> 2) & 1) << bit;
   }
   return cv::Vec3b((uint8_t)blue, (uint8_t)green, (uint8_t)red);
}

// Each pixel of a BGR picture mixed with the color of its class, 'opacity' of the color to
// 1 - 'opacity' of the picture. A pixel of no class (below 0) keeps its own
static bool class_map_paint(const cv::Mat& picture, const std::vector<int>& ids, double opacity, cv::Mat& result) {
   if(picture.empty() || picture.type() != CV_8UC3 || ids.size() != (size_t)picture.rows * picture.cols ||
      !(opacity >= 0.0 && opacity <= 1.0)) {
      return false;
   }

   result = picture.clone();
   size_t at = 0;
   for(int y = 0; y < result.rows; ++y) {
      cv::Vec3b* row = result.ptr<cv::Vec3b>(y);
      for(int x = 0; x < result.cols; ++x, ++at) {
         if(ids[at] < 0) {
            continue;
         }
         const cv::Vec3b color = class_map_color(ids[at]);
         for(int c = 0; c < 3; ++c) {
            row[x][c] = (uint8_t)(row[x][c] * (1.0 - opacity) + color[c] * opacity + 0.5);
         }
      }
   }
   return true;
}

// The outlines of one class of a map, one around each area of it (an area inside a hole of
// another too, the holes themselves not), each simplified to within 'epsilon' pixels, as
// numbers: how many outlines, then for each how many points and their x and y
static bool class_map_outlines(const std::vector<int>& ids, int width, int height, int id, double epsilon,
                               std::vector<int>& result) {
   if(width < 1 || height < 1 || ids.size() != (size_t)width * height || !(epsilon >= 0.0)) {
      return false;
   }

   cv::Mat mask(height, width, CV_8U);
   size_t at = 0;
   for(int y = 0; y < height; ++y) {
      uint8_t* row = mask.ptr<uint8_t>(y);
      for(int x = 0; x < width; ++x, ++at) {
         row[x] = ids[at] == id ? 255 : 0;
      }
   }

   std::vector<std::vector<cv::Point>> contours;
   std::vector<cv::Vec4i> tree;
   // two levels: the outer edges of areas, however deep they lie, and below each its holes
   cv::findContours(mask, contours, tree, cv::RETR_CCOMP, cv::CHAIN_APPROX_SIMPLE);

   result.assign(1, 0);
   for(size_t i = 0; i < contours.size(); ++i) {
      // (a contour with a parent is a hole's edge)
      if(tree[i][3] >= 0) {
         continue;
      }
      const std::vector<cv::Point>& contour = contours[i];
      std::vector<cv::Point> outline;
      if(contour.size() >= 3) {
         cv::approxPolyDP(contour, outline, epsilon, true);
      }
      // an area too thin or too small to be simplified keeps its edge as it was found, which
      // for a line a pixel wide is its two ends and for a lone pixel its one point
      if(outline.size() < 3) {
         outline = contour;
      }
      ++result[0];
      result.push_back((int)outline.size());
      for(const auto& point : outline) {
         result.push_back(point.x);
         result.push_back(point.y);
      }
   }
   return true;
}

#endif
