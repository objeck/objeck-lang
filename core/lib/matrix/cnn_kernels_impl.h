// The Eigen side of cnn_kernels.h. Included by matrix.cpp (Eigen under its own name, the build's flags)
// and by cnn_kernels_avx2.cpp (Eigen renamed, AVX2 flags). The includer defines OBJK_KERNEL_NS, the
// namespace, and OBJK_KERNEL_TABLE, the name of the function that returns the table, and has already
// included <Eigen/Dense>. Nothing here is visible outside the including translation unit but the table.

namespace OBJK_KERNEL_NS {

template<class T>
void GemmImpl(T* c, int ldc, const T* a, int lda, bool ta, const T* b, int ldb, bool tb, int m, int n, int k, bool acc) {
  typedef Eigen::Matrix<T, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor> RM;
  typedef Eigen::OuterStride<> OS;
  typedef Eigen::Map<RM, 0, OS> MapC;
  typedef Eigen::Map<const RM, 0, OS> MapA;
  MapC C(c, m, n, OS(ldc));
  MapA A(a, ta ? k : m, ta ? m : k, OS(lda));
  MapA B(b, tb ? n : k, tb ? k : n, OS(ldb));
  if(!ta && !tb) {
    if(acc) { C.noalias() += A * B; } else { C.noalias() = A * B; }
  } else if(ta && !tb) {
    if(acc) { C.noalias() += A.transpose() * B; } else { C.noalias() = A.transpose() * B; }
  } else if(!ta && tb) {
    if(acc) { C.noalias() += A * B.transpose(); } else { C.noalias() = A * B.transpose(); }
  } else {
    if(acc) { C.noalias() += A.transpose() * B.transpose(); } else { C.noalias() = A.transpose() * B.transpose(); }
  }
}

}  // namespace OBJK_KERNEL_NS
