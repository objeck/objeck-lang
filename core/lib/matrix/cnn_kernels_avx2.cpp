// The AVX2 + FMA matrix-product kernels of the CNN layers (see cnn_kernels.h). x86-64 only: the build
// compiles this file with /arch:AVX2 (MSVC) or -mavx2 -mfma (GCC, Clang) and defines
// OBJK_CNN_HAVE_AVX2 for the whole library. Everything is behind that macro, so a build that does not
// define it (arm64, macOS, 32-bit) gets an empty translation unit. The library must never be built
// with AVX2 as a whole: only these kernels run on the CPUs that have it, picked at run time.

#ifdef OBJK_CNN_HAVE_AVX2

#include <cstddef>
#include "cnn_kernels_types.h"

// Eigen moves into its own namespace here, so its templates (instantiated with AVX2 code in this file,
// with SSE2 code in matrix.cpp) are different symbols and cannot be merged by the linker
#define Eigen EigenAvx2K
#ifdef _WIN32
#ifdef _MSYS2
#include <Eigen/Dense>
#else
#include <eigen-3.4.0/Eigen/Dense>
#endif
#else
#include <Eigen/Dense>
#endif

#define OBJK_KERNEL_NS objk_kernels_avx2
#include "cnn_kernels_impl.h"

namespace objk_cnn {

// called once, from ActiveKernels, after the CPU check; constant data and no guard variables or inline
// library code of its own, since this file is compiled with AVX2
static const KernelSet g_avx2_set = { &objk_kernels_avx2::GemmImpl<float>, &objk_kernels_avx2::GemmImpl<double>, "AVX2+FMA" };

const KernelSet* KernelsAvx2() {
  // the same fixed cache sizes as matrix.cpp, so a product is blocked the same way on every core
  Eigen::setCpuCacheSizes(32 * 1024, 256 * 1024, 2 * 1024 * 1024);
  return &g_avx2_set;
}

}  // namespace objk_cnn

#endif
