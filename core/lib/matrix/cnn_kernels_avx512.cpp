// The AVX-512 matrix-product kernels of the CNN layers (see cnn_kernels.h). x86-64 only: the build
// compiles this file with /arch:AVX512 (MSVC) or -mavx512f -mavx512vl -mavx512dq -mavx512bw -mfma (GCC,
// Clang) and defines OBJK_CNN_HAVE_AVX512. Behind that macro, so a build without it gets an empty
// translation unit. Only these kernels use AVX-512, and only on a CPU that has it, picked at run time.

#ifdef OBJK_CNN_HAVE_AVX512

#include <cstddef>
#include "cnn_kernels_types.h"

// Eigen in its own namespace: its templates are instantiated with AVX-512 code here
#define Eigen EigenAvx512K
#ifdef _WIN32
#ifdef _MSYS2
#include <Eigen/Dense>
#else
#include <eigen-3.4.0/Eigen/Dense>
#endif
#else
#include <Eigen/Dense>
#endif

#define OBJK_KERNEL_NS objk_kernels_avx512
#include "cnn_kernels_impl.h"

namespace objk_cnn {

static const KernelSet g_avx512_set = { &objk_kernels_avx512::GemmImpl<float>, &objk_kernels_avx512::GemmImpl<double>, "AVX-512" };

// called once, from ActiveKernels, after the CPU check
const KernelSet* KernelsAvx512() {
  // the same fixed cache sizes as matrix.cpp, so a product is blocked the same way on every core
  Eigen::setCpuCacheSizes(32 * 1024, 256 * 1024, 2 * 1024 * 1024);
  return &g_avx512_set;
}

}  // namespace objk_cnn

#endif
