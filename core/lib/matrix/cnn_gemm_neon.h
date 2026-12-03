// Hand-written NEON matrix product for MSVC on ARM64 (included by cnn_kernels_impl.h under _M_ARM64 only).
// Eigen 3.4 cannot use NEON with MSVC (MSVC defines no __ARM_NEON, its float32x4_t is a struct and Eigen's prefetch is GCC
// inline assembly), so there the default kernels would be scalar. gcc and clang keep Eigen's NEON kernels.
//
// C(m x n) (+)= op(A)(m x k) * op(B)(k x n), all row-major with leading dimensions as in GemmFn. The operands are packed in
// blocks of KC columns of A and rows of B into 8-wide strips and multiplied by an 8x8 register tile (16 accumulators).
#include <arm64_neon.h>
#include <vector>
#include <cstring>

namespace objk_neon {

enum { MR = 8, NR = 8, KC = 256 };

// one 8x8 tile: acc += Ap(kc x 8) * Bp(kc x 8); Ap holds 8 row values per k, Bp 8 column values per k
inline void Tile(const float* ap, const float* bp, int kc, float* out /* 64 floats, row-major 8x8 */) {
  float32x4_t c00 = vdupq_n_f32(0.0f), c01 = c00, c10 = c00, c11 = c00, c20 = c00, c21 = c00, c30 = c00, c31 = c00;
  float32x4_t c40 = c00, c41 = c00, c50 = c00, c51 = c00, c60 = c00, c61 = c00, c70 = c00, c71 = c00;
  for(int p = 0; p < kc; ++p) {
    const float32x4_t a0 = vld1q_f32(ap), a1 = vld1q_f32(ap + 4);
    const float32x4_t b0 = vld1q_f32(bp), b1 = vld1q_f32(bp + 4);
    c00 = vfmaq_laneq_f32(c00, b0, a0, 0); c01 = vfmaq_laneq_f32(c01, b1, a0, 0);
    c10 = vfmaq_laneq_f32(c10, b0, a0, 1); c11 = vfmaq_laneq_f32(c11, b1, a0, 1);
    c20 = vfmaq_laneq_f32(c20, b0, a0, 2); c21 = vfmaq_laneq_f32(c21, b1, a0, 2);
    c30 = vfmaq_laneq_f32(c30, b0, a0, 3); c31 = vfmaq_laneq_f32(c31, b1, a0, 3);
    c40 = vfmaq_laneq_f32(c40, b0, a1, 0); c41 = vfmaq_laneq_f32(c41, b1, a1, 0);
    c50 = vfmaq_laneq_f32(c50, b0, a1, 1); c51 = vfmaq_laneq_f32(c51, b1, a1, 1);
    c60 = vfmaq_laneq_f32(c60, b0, a1, 2); c61 = vfmaq_laneq_f32(c61, b1, a1, 2);
    c70 = vfmaq_laneq_f32(c70, b0, a1, 3); c71 = vfmaq_laneq_f32(c71, b1, a1, 3);
    ap += MR;
    bp += NR;
  }
  vst1q_f32(out, c00); vst1q_f32(out + 4, c01); vst1q_f32(out + 8, c10); vst1q_f32(out + 12, c11);
  vst1q_f32(out + 16, c20); vst1q_f32(out + 20, c21); vst1q_f32(out + 24, c30); vst1q_f32(out + 28, c31);
  vst1q_f32(out + 32, c40); vst1q_f32(out + 36, c41); vst1q_f32(out + 40, c50); vst1q_f32(out + 44, c51);
  vst1q_f32(out + 48, c60); vst1q_f32(out + 52, c61); vst1q_f32(out + 56, c70); vst1q_f32(out + 60, c71);
}

inline void Gemm(float* c, int ldc, const float* a, int lda, bool ta, const float* b, int ldb, bool tb, int m, int n, int k, bool acc) {
  if(m <= 0 || n <= 0) {
    return;
  }
  if(k <= 0) {
    if(!acc) {
      for(int i = 0; i < m; ++i) { std::memset(c + (size_t)i * ldc, 0, sizeof(float) * n); }
    }
    return;
  }
  thread_local std::vector<float> apack, bpack;
  const int mstrips = (m + MR - 1) / MR, nstrips = (n + NR - 1) / NR;
  for(int p0 = 0; p0 < k; p0 += KC) {
    const int kc = (k - p0 < KC) ? k - p0 : KC;
    const bool first = (p0 == 0) && !acc;
    apack.resize((size_t)mstrips * kc * MR);
    bpack.resize((size_t)kc * NR);
    // pack all of A for this k block: strip s holds rows s*8..s*8+7 as [p][8]
    for(int s = 0; s < mstrips; ++s) {
      float* dst = apack.data() + (size_t)s * kc * MR;
      const int i0 = s * MR, mr = (m - i0 < MR) ? m - i0 : MR;
      for(int p = 0; p < kc; ++p, dst += MR) {
        if(!ta) {
          for(int i = 0; i < mr; ++i) { dst[i] = a[(size_t)(i0 + i) * lda + p0 + p]; }
        } else {
          const float* src = a + (size_t)(p0 + p) * lda + i0;
          for(int i = 0; i < mr; ++i) { dst[i] = src[i]; }
        }
        for(int i = mr; i < MR; ++i) { dst[i] = 0.0f; }
      }
    }
    for(int t = 0; t < nstrips; ++t) {
      const int j0 = t * NR, nr = (n - j0 < NR) ? n - j0 : NR;
      float* dst = bpack.data();
      for(int p = 0; p < kc; ++p, dst += NR) {
        if(!tb) {
          const float* src = b + (size_t)(p0 + p) * ldb + j0;
          for(int j = 0; j < nr; ++j) { dst[j] = src[j]; }
        } else {
          for(int j = 0; j < nr; ++j) { dst[j] = b[(size_t)(j0 + j) * ldb + p0 + p]; }
        }
        for(int j = nr; j < NR; ++j) { dst[j] = 0.0f; }
      }
      for(int s = 0; s < mstrips; ++s) {
        alignas(16) float tile[MR * NR];
        Tile(apack.data() + (size_t)s * kc * MR, bpack.data(), kc, tile);
        const int i0 = s * MR, mr = (m - i0 < MR) ? m - i0 : MR;
        for(int i = 0; i < mr; ++i) {
          float* crow = c + (size_t)(i0 + i) * ldc + j0;
          const float* trow = tile + i * NR;
          if(nr == NR) {
            if(first) {
              vst1q_f32(crow, vld1q_f32(trow)); vst1q_f32(crow + 4, vld1q_f32(trow + 4));
            } else {
              vst1q_f32(crow, vaddq_f32(vld1q_f32(crow), vld1q_f32(trow)));
              vst1q_f32(crow + 4, vaddq_f32(vld1q_f32(crow + 4), vld1q_f32(trow + 4)));
            }
          } else {
            for(int j = 0; j < nr; ++j) { crow[j] = first ? trow[j] : crow[j] + trow[j]; }
          }
        }
      }
    }
  }
}

}  // namespace objk_neon
