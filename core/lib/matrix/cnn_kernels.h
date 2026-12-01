/***************************************************************************
 * Matrix-product kernels of the CNN layers, chosen at run time
 *
 * Copyright (c) 2026, Randy Hollines
 * All rights reserved. (BSD 3-clause, as the rest of this library.)
 ***************************************************************************/

// The convolution and dense layers spend most of their time in a handful of matrix products. They
// are done by Eigen, which vectorizes for whatever instruction set the translation unit is compiled
// for: SSE2 for a plain x86-64 build, AVX2 + FMA with /arch:AVX2 or -mavx2 -mfma, about 1.4x faster
// per step. A shipped library cannot assume AVX2, so the products live in two translation units:
//
//   matrix.cpp           includes cnn_kernels_impl.h with the build's own flags: the SSE2 kernels (and
//                        NEON on arm64), the ones every CPU can run;
//   cnn_kernels_avx2.cpp x86-64 only, built with AVX2 + FMA, includes the same file with Eigen moved
//                        into its own namespace so the two instantiations of Eigen's templates are
//                        different symbols (one definition rule), and defines OBJK_CNN_HAVE_AVX2.
//
// ActiveKernels() picks once per process: AVX2 when the build has it and the CPU and the operating
// system support AVX2 and FMA, else SSE2. The environment variable OBJECK_ML_NOAVX2=1 forces SSE2, and
// SetKernelMode(1) does the same at run time (tests and comparisons). A build without
// OBJK_CNN_HAVE_AVX2 (macOS, arm64, MSYS2, 32-bit) has only the default kernels.
//
// FMA rounds a product-and-sum once instead of twice and AVX2 adds in a different order, so the two
// paths agree to float32 rounding (about 1e-6 relative per product, a few 1e-5 in a loss), not bit for
// bit. Within one path a run repeats bit for bit at a fixed thread count, as before.

#ifndef __OBJK_CNN_KERNELS_H__
#define __OBJK_CNN_KERNELS_H__

#include <atomic>
#include <cstdlib>
#include <cstring>
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <intrin.h>
#endif

#include "cnn_kernels_types.h"

namespace objk_cnn {

// does this CPU, and this operating system, run AVX2 and FMA
inline bool CpuHasAvx2Fma() {
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
  int r[4];
  __cpuid(r, 0);
  if(r[0] < 7) {
    return false;
  }
  __cpuid(r, 1);
  const bool osxsave = (r[2] & (1 << 27)) != 0, avx = (r[2] & (1 << 28)) != 0, fma = (r[2] & (1 << 12)) != 0;
  if(!osxsave || !avx || !fma) {
    return false;
  }
  if((_xgetbv(0) & 6) != 6) {  // the OS saves the XMM and YMM state
    return false;
  }
  __cpuidex(r, 7, 0);
  return (r[1] & (1 << 5)) != 0;
#elif defined(__GNUC__) && (defined(__x86_64__) || defined(__i386__))
  __builtin_cpu_init();
  return __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma");
#else
  return false;
#endif
}

// 0 = automatic, 1 = force the default (SSE2) kernels
inline std::atomic<int>& KernelMode() {
  static std::atomic<int> mode(-1);  // -1: not read from the environment yet
  return mode;
}

inline const KernelSet* ActiveKernels() {
  std::atomic<int>& mode = KernelMode();
  int m = mode.load();
  if(m < 0) {
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
    const char* e = std::getenv("OBJECK_ML_NOAVX2");
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    m = (e && *e && std::strcmp(e, "0") != 0) ? 1 : 0;
    mode.store(m);
  }
#ifdef OBJK_CNN_HAVE_AVX2
  static const KernelSet* avx2 = CpuHasAvx2Fma() ? KernelsAvx2() : nullptr;  // once, so the AVX2 code never runs on a CPU without it
  if(m == 0 && avx2) {
    return avx2;
  }
#endif
  return KernelsDefault();
}

inline void SetKernelMode(int m) { KernelMode().store(m ? 1 : 0); }

inline void Gemm(float* c, int ldc, const float* a, int lda, bool ta, const float* b, int ldb, bool tb, int m, int n, int k, bool acc) {
  ActiveKernels()->gemm_f32(c, ldc, a, lda, ta, b, ldb, tb, m, n, k, acc);
}
inline void Gemm(double* c, int ldc, const double* a, int lda, bool ta, const double* b, int ldb, bool tb, int m, int n, int k, bool acc) {
  ActiveKernels()->gemm_f64(c, ldc, a, lda, ta, b, ldb, tb, m, n, k, acc);
}

}  // namespace objk_cnn

#endif
