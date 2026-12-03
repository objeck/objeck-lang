// The table of matrix-product kernels (see cnn_kernels.h). Types only, no inline functions and no standard
// headers: cnn_kernels_avx2.cpp is compiled with AVX2 and must not emit shared inline code that the linker
// could pick for the rest of the library.
#ifndef __OBJK_CNN_KERNELS_TYPES_H__
#define __OBJK_CNN_KERNELS_TYPES_H__

namespace objk_cnn {

// C (m x n, row stride ldc) [+]= op(A) * op(B) with op(A) m x k and op(B) k x n, all row-major.
// A is stored k x m (row stride lda) when ta, else m x k; B is stored n x k when tb, else k x n.
template<class T>
struct GemmFn {
  typedef void (*type)(T* c, int ldc, const T* a, int lda, bool ta, const T* b, int ldb, bool tb, int m, int n, int k, bool acc);
};

struct KernelSet {
  GemmFn<float>::type gemm_f32;
  GemmFn<double>::type gemm_f64;
  const char* name;
};

const KernelSet* KernelsDefault();  // matrix.cpp
#ifdef OBJK_CNN_HAVE_AVX2
const KernelSet* KernelsAvx2();     // cnn_kernels_avx2.cpp: called once, and only on a CPU that has AVX2 + FMA
#endif
#ifdef OBJK_CNN_HAVE_AVX512
const KernelSet* KernelsAvx512();   // cnn_kernels_avx512.cpp: likewise, only on a CPU with AVX-512 F, VL, DQ and BW
#endif

}  // namespace objk_cnn

#endif
