/***************************************************************************
 * Matrix-product kernels of the CNN layers, chosen at run time
 *
 * Copyright (c) 2026, Randy Hollines
 * All rights reserved. (BSD 3-clause, as the rest of this library.)
 ***************************************************************************/

// The convolution and dense layers spend most of their time in a handful of matrix products. They
// are done by Eigen, which vectorizes for whatever instruction set the translation unit is compiled
// for: SSE2 for a plain x86-64 build (NEON on arm64), AVX2 + FMA with /arch:AVX2 or -mavx2 -mfma (about
// 1.4x faster per step), AVX-512 with /arch:AVX512 or -mavx512f ... A shipped library cannot assume
// either, so the products live in up to three translation units:
//
//   matrix.cpp             includes cnn_kernels_impl.h with the build's own flags: level 0, the kernels every
//                          CPU can run (SSE2 on x86-64, NEON on arm64);
//   cnn_kernels_avx2.cpp   x86-64 only, built with AVX2 + FMA: level 1;
//   cnn_kernels_avx512.cpp x86-64 only, built with AVX-512 F/VL/DQ/BW + FMA: level 2.
//
// Each includes the same implementation with Eigen moved into its own namespace, so the instantiations
// of Eigen's templates are different symbols (one definition rule). The build defines
// OBJK_CNN_HAVE_AVX2 / OBJK_CNN_HAVE_AVX512 for the files it compiles.
//
// ActiveKernels() picks by CPUID plus the operating system's saved-state check (XGETBV). AVX-512 is
// chosen by itself only when OBJK_CNN_AVX512_DEFAULT is 1 (a measured decision); otherwise
// OBJECK_ML_AVX512=1 opts in. OBJECK_ML_NOAVX512=1 caps the level at AVX2 and OBJECK_ML_NOAVX2=1 forces
// level 0 for the whole process. SetKernelLevel(n) does it at run time (tests and comparisons), n being
// clamped to what the CPU runs. A build without the macros (macOS, arm64, MSYS2, 32-bit) has only level 0.
//
// FMA rounds a product-and-sum once instead of twice and wider vectors add in a different order, so the
// levels agree to float32 rounding (about 1e-6 relative per product, a few 1e-5 in a loss), not bit for
// bit. Within one level a run repeats bit for bit at a fixed thread count, as before.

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

// The highest instruction level this CPU and this operating system run: 0 = SSE2 (or NEON), 1 = AVX2 + FMA,
// 2 = AVX-512 (F, VL, DQ, BW; the OS saves the opmask and ZMM state). Not limited by what the build carries.
inline int CpuLevel() {
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
  int r[4];
  __cpuid(r, 0);
  if(r[0] < 7) {
    return 0;
  }
  __cpuid(r, 1);
  const bool osxsave = (r[2] & (1 << 27)) != 0, avx = (r[2] & (1 << 28)) != 0, fma = (r[2] & (1 << 12)) != 0;
  if(!osxsave || !avx || !fma) {
    return 0;
  }
  const unsigned long long xcr0 = _xgetbv(0);
  if((xcr0 & 6) != 6) {  // the OS saves the XMM and YMM state
    return 0;
  }
  __cpuidex(r, 7, 0);
  if((r[1] & (1 << 5)) == 0) {
    return 0;
  }
  const bool avx512 = (r[1] & (1 << 16)) && (r[1] & (1 << 17)) && (r[1] & (1 << 30)) && (r[1] & (1 << 31)) && (xcr0 & 0xE6) == 0xE6;
  return avx512 ? 2 : 1;
#elif defined(__GNUC__) && (defined(__x86_64__) || defined(__i386__))
  __builtin_cpu_init();
  if(!(__builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma"))) {
    return 0;
  }
  return (__builtin_cpu_supports("avx512f") && __builtin_cpu_supports("avx512vl") && __builtin_cpu_supports("avx512dq") &&
          __builtin_cpu_supports("avx512bw")) ? 2 : 1;
#else
  return 0;
#endif
}

// the highest level the build carries and the CPU runs
inline int HardwareLevel() {
  static const int level = [] {
    int l = CpuLevel();
#ifndef OBJK_CNN_HAVE_AVX512
    if(l > 1) { l = 1; }
#endif
#ifndef OBJK_CNN_HAVE_AVX2
    l = 0;
#endif
    return l;
  }();
  return level;
}

// Whether AVX-512 is chosen by itself when the CPU has it. It is a measured decision: on a Ryzen 9 7950X3D (Zen 4, which runs
// 512-bit operations as two 256-bit halves) Eigen's AVX-512 kernels are SLOWER than its AVX2 ones (a training step of the Ch5
// network at 64x64 takes 199 ms against 140 ms at 1 thread, 39 against 31 ms at 8, 33 against 26 ms at 16; the 224x224 step 548
// against 422 ms at 8 threads), and not faster than SSE2 by much. No CPU with full-width AVX-512 was available to measure, so it
// is off: OBJECK_ML_AVX512=1 opts in, and CnnRuntime->SetLevel(2) asks for it in code.
#ifndef OBJK_CNN_AVX512_DEFAULT
#define OBJK_CNN_AVX512_DEFAULT 0
#endif

inline bool EnvSet(const char* name) {
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
  const char* e = std::getenv(name);
#ifdef _MSC_VER
#pragma warning(pop)
#endif
  return e && *e && std::strcmp(e, "0") != 0;
}

// the level chosen without an explicit request: the hardware's, less what the environment and the default policy say
inline int AutoLevel() {
  static const int level = [] {
    int l = HardwareLevel();
    if(EnvSet("OBJECK_ML_NOAVX2")) {
      return 0;
    }
    if(l > 1 && (EnvSet("OBJECK_ML_NOAVX512") || (!OBJK_CNN_AVX512_DEFAULT && !EnvSet("OBJECK_ML_AVX512")))) {
      l = 1;
    }
    return l;
  }();
  return level;
}

// -1 = automatic, else the requested level (clamped to what the CPU runs when it is used)
inline std::atomic<int>& KernelRequest() {
  static std::atomic<int> request(-1);
  return request;
}

inline int ActiveLevel() {
  const int r = KernelRequest().load();
  if(r < 0) {
    return AutoLevel();
  }
  const int hw = HardwareLevel();
  return r < hw ? r : hw;
}

inline const KernelSet* ActiveKernels() {
  const int level = ActiveLevel();
#ifdef OBJK_CNN_HAVE_AVX512
  if(level >= 2) {
    static const KernelSet* k512 = KernelsAvx512();  // once, and only reached on a CPU that has AVX-512
    return k512;
  }
#endif
#ifdef OBJK_CNN_HAVE_AVX2
  if(level >= 1) {
    static const KernelSet* k2 = KernelsAvx2();  // once, so the AVX2 code never runs on a CPU without it
    return k2;
  }
#endif
  return KernelsDefault();
}

// level < 0: automatic
inline void SetKernelLevel(int level) { KernelRequest().store(level < 0 ? -1 : level); }

inline void Gemm(float* c, int ldc, const float* a, int lda, bool ta, const float* b, int ldb, bool tb, int m, int n, int k, bool acc) {
  ActiveKernels()->gemm_f32(c, ldc, a, lda, ta, b, ldb, tb, m, n, k, acc);
}
inline void Gemm(double* c, int ldc, const double* a, int lda, bool ta, const double* b, int ldb, bool tb, int m, int n, int k, bool acc) {
  ActiveKernels()->gemm_f64(c, ldc, a, lda, ta, b, ldb, tb, m, n, k, acc);
}

}  // namespace objk_cnn

#endif
