/***************************************************************************
 * Objeck entry points of the sparse matrix library (System.ML.SparseMatrix): handles, argument
 * checks and the calls into sparse.h. Included once, at the end of matrix.cpp.
 *
 * Copyright (c) 2026, Randy Hollines
 * All rights reserved.
 * BSD 3-clause license, as the rest of the library.
 ***************************************************************************/

// A SparseMatrix is an Int handle into g_matrices, as CnnModel's is into g_models. The Objeck object
// owns it and frees it with Close(); the VM has no finalizers, so a handle never closed lives until
// the library unloads (objk_sparse_shutdown). Entries copy what they need while they hold a
// shared_ptr, so a Close racing a call frees the matrix after the call. No entry throws or ends the
// program: bad input gives 0 / Nil and a reason for ml_sp_text.
//
// Objeck arrays handed to an entry are read and written in place, never while the thread is
// parked: a young array may move at a collection, and a pointer into it is only good while the
// thread is in native code that does not reach a safepoint.

#ifndef __OBJK_SPARSE_API_H__
#define __OBJK_SPARSE_API_H__

#include "sparse.h"
#include <map>

namespace objk_sparse_api {

using namespace objk_sparse;

static std::mutex g_sp_mutex;
static std::map<size_t, std::shared_ptr<Csr>> g_matrices;
static size_t g_sp_next_id = 1;
static std::string g_sp_error;

static std::shared_ptr<Csr> SpFind(size_t id) {
  std::lock_guard<std::mutex> lock(g_sp_mutex);
  std::map<size_t, std::shared_ptr<Csr>>::iterator it = g_matrices.find(id);
  return it == g_matrices.end() ? std::shared_ptr<Csr>() : it->second;
}

static void SpSetError(const std::string& e) {
  std::lock_guard<std::mutex> lock(g_sp_mutex);
  g_sp_error = e;
}

static size_t SpRegister(std::shared_ptr<Csr> m) {
  std::lock_guard<std::mutex> lock(g_sp_mutex);
  const size_t id = g_sp_next_id++;
  g_matrices[id] = std::move(m);
  return id;
}

// the Float / Int array behind argument `index` (a FloatArrayRef / IntArrayRef holder); false for Nil or another rank
static bool SpArray1(VMContext& context, size_t index, size_t kind, size_t*& array, int64_t& size) {
  size_t* holder = APITools_GetArrayRef(context, index, kind);
  if(!holder) {
    return false;
  }
  array = (size_t*)holder[0];
  if(!array || array[1] != 1) {
    return false;
  }
  size = (int64_t)array[0];
  return true;
}

static bool SpFloatArg(VMContext& context, size_t index, const double*& data, int64_t& size) {
  size_t* a = nullptr;
  if(!SpArray1(context, index, APITOOLS_FLOAT_ARRAY, a, size)) {
    return false;
  }
  data = (const double*)(a + 3);
  return true;
}

static bool SpIntArg(VMContext& context, size_t index, const int64_t*& data, int64_t& size) {
  size_t* a = nullptr;
  if(!SpArray1(context, index, APITOOLS_INT_ARRAY, a, size)) {
    return false;
  }
  data = (const int64_t*)(a + 3);
  return true;
}

// the Float[,] behind argument `index` (a FloatMatrixRef): column-major, rows = a[3], cols = a[2]
static bool SpMatrixArg(VMContext& context, size_t index, double*& data, int64_t& rows, int64_t& cols) {
  size_t* holder = APITools_GetArrayRef(context, index, APITOOLS_FLOAT_MATRIX);
  if(!holder) {
    return false;
  }
  size_t* a = (size_t*)holder[0];
  if(!a || a[1] != 2) {
    return false;
  }
  cols = (int64_t)a[2];
  rows = (int64_t)a[3];
  data = (double*)(a + 4);
  return true;
}

// stores `array` in the holder object of the class `kind` the caller passed as argument 0
static void SpReturn(VMContext& context, size_t kind, size_t* array) {
  size_t* holder = APITools_GetArrayRef(context, 0, kind);
  APITOOLS_ARGS_OK;
  if(holder) {
    holder[0] = (size_t)array;
    APITools_SetObjectValue(context, 0, holder);
  }
}

static void SpNothing(VMContext& context) {
  SpReturn(context, APITOOLS_ANY_ARRAY, nullptr);
}

static void SpReturnFloats(VMContext& context, const Vec& v) {
  size_t* array = APITools_MakeFloatArray(context, v.size());
  double* out = (double*)(array + 3);
  std::copy(v.begin(), v.end(), out);
  SpReturn(context, APITOOLS_FLOAT_ARRAY, array);
}

static void SpReturnHandle(VMContext& context, Csr&& m) {
  APITools_SetIntValue(context, 0, SpRegister(std::make_shared<Csr>(std::move(m))));
}

}  // namespace objk_sparse_api

#ifdef _WIN32
#define OBJK_SPARSE_EXPORT __declspec(dllexport)
#else
#define OBJK_SPARSE_EXPORT
#endif

void objk_sparse_shutdown() {
  std::lock_guard<std::mutex> lock(objk_sparse_api::g_sp_mutex);
  objk_sparse_api::g_matrices.clear();
}

extern "C" {
using namespace objk_sparse_api;

// ml_sp_from_triplets(ret Int handle; rows, cols, Int[] r, Int[] c, Float[] v) -> 0 when refused
OBJK_SPARSE_EXPORT void ml_sp_from_triplets(VMContext& context) {
  APITools_SetIntValue(context, 0, 0);
  const int64_t rows = (int64_t)APITools_GetIntValue(context, 1), cols = (int64_t)APITools_GetIntValue(context, 2);
  const int64_t *r = nullptr, *c = nullptr;
  const double* v = nullptr;
  int64_t rn = 0, cn = 0, vn = 0;
  if(!SpIntArg(context, 3, r, rn) || !SpIntArg(context, 4, c, cn) || !SpFloatArg(context, 5, v, vn) || rn != cn || rn != vn) {
    SpSetError("the triplet arrays are Nil or of different lengths");
    return;
  }
  Csr m;
  std::string err;
  try {
    if(!FromTriplets(rows, cols, rn, r, c, v, m, err)) {
      SpSetError(err);
      return;
    }
    SpReturnHandle(context, std::move(m));
  } catch(...) {
    SpSetError("out of memory");
  }
}

// ml_sp_from_csr(ret Int handle; rows, cols, Int[] indptr, Int[] indices, Float[] values)
OBJK_SPARSE_EXPORT void ml_sp_from_csr(VMContext& context) {
  APITools_SetIntValue(context, 0, 0);
  const int64_t rows = (int64_t)APITools_GetIntValue(context, 1), cols = (int64_t)APITools_GetIntValue(context, 2);
  const int64_t *ptr = nullptr, *idx = nullptr;
  const double* val = nullptr;
  int64_t pn = 0, in = 0, vn = 0;
  if(!SpIntArg(context, 3, ptr, pn) || !SpIntArg(context, 4, idx, in) || !SpFloatArg(context, 5, val, vn)) {
    SpSetError("the CSR arrays are Nil");
    return;
  }
  Csr m;
  std::string err;
  try {
    if(!FromCsr(rows, cols, ptr, pn, idx, in, val, vn, m, err)) {
      SpSetError(err);
      return;
    }
    SpReturnHandle(context, std::move(m));
  } catch(...) {
    SpSetError("out of memory");
  }
}

// ml_sp_from_dense(ret Int handle; Float[,] m)
OBJK_SPARSE_EXPORT void ml_sp_from_dense(VMContext& context) {
  APITools_SetIntValue(context, 0, 0);
  double* d = nullptr;
  int64_t rows = 0, cols = 0;
  if(!SpMatrixArg(context, 1, d, rows, cols)) {
    SpSetError("the matrix is Nil");
    return;
  }
  Csr m;
  std::string err;
  try {
    if(!FromDense(rows, cols, d, m, err)) {
      SpSetError(err);
      return;
    }
    SpReturnHandle(context, std::move(m));
  } catch(...) {
    SpSetError("out of memory");
  }
}

// ml_sp_release(id)
OBJK_SPARSE_EXPORT void ml_sp_release(VMContext& context) {
  const size_t id = APITools_GetIntValue(context, 1);
  std::shared_ptr<Csr> keep;
  {
    std::lock_guard<std::mutex> lock(g_sp_mutex);
    std::map<size_t, std::shared_ptr<Csr>>::iterator it = g_matrices.find(id);
    if(it != g_matrices.end()) {
      keep = it->second;
      g_matrices.erase(it);
    }
  }
}

// ml_sp_info(ret Int; id, what)  what: 0 rows, 1 cols, 2 nonzeros, 3 live handles; -1 for an unknown handle
OBJK_SPARSE_EXPORT void ml_sp_info(VMContext& context) {
  const size_t id = APITools_GetIntValue(context, 1);
  const int what = (int)APITools_GetIntValue(context, 2);
  if(what == 3) {
    std::lock_guard<std::mutex> lock(g_sp_mutex);
    APITools_SetIntValue(context, 0, g_matrices.size());
    return;
  }
  std::shared_ptr<Csr> m = SpFind(id);
  if(!m) {
    APITools_SetIntValue(context, 0, (size_t)-1);
    return;
  }
  APITools_SetIntValue(context, 0, what == 0 ? (size_t)m->rows : what == 1 ? (size_t)m->cols : (size_t)m->Nnz());
}

// ml_sp_text(ret String; id) the last refusal
OBJK_SPARSE_EXPORT void ml_sp_text(VMContext& context) {
  std::string text;
  {
    std::lock_guard<std::mutex> lock(g_sp_mutex);
    text = g_sp_error;
  }
  APITools_SetStringValue(context, 0, std::wstring(text.begin(), text.end()));
}

// ml_sp_note(String) records a refusal made on the Objeck side
OBJK_SPARSE_EXPORT void ml_sp_note(VMContext& context) {
  const wchar_t* text = APITools_GetStringValue(context, 1);
  std::wstring w = text ? text : L"";
  SpSetError(std::string(w.begin(), w.end()));
}

// ml_sp_derive(ret Int handle; id, op, Int[] rows)  op: 0 copy, 1 transpose, 2 row slice (rows), 3 L2-normalised rows
OBJK_SPARSE_EXPORT void ml_sp_derive(VMContext& context) {
  APITools_SetIntValue(context, 0, 0);
  const size_t id = APITools_GetIntValue(context, 1);
  const int op = (int)APITools_GetIntValue(context, 2);
  std::shared_ptr<Csr> s = SpFind(id);
  if(!s) {
    SpSetError("unknown or closed matrix");
    return;
  }
  Csr m;
  std::string err;
  try {
    switch(op) {
    case 0:
      m = *s;
      break;
    case 1:
      if(s->cols > kMaxDense) {
        SpSetError("too many columns to transpose (over 268 million)");
        return;
      }
      Transpose(*s, m);
      break;
    case 2: {
      const int64_t* rows = nullptr;
      int64_t n = 0;
      if(!SpIntArg(context, 3, rows, n)) {
        SpSetError("the row list is Nil");
        return;
      }
      if(!SliceRows(*s, rows, n, m, err)) {
        SpSetError(err);
        return;
      }
      break;
    }
    case 3:
      m = *s;
      NormalizeRows(m);
      break;
    default:
      SpSetError("unknown operation");
      return;
    }
    SpReturnHandle(context, std::move(m));
  } catch(...) {
    SpSetError("out of memory");
  }
}

// ml_sp_scale(ret Int handle; id, axis, Float[] factors)  axis 0: column j times f[j]; axis 1: row i times f[i]
OBJK_SPARSE_EXPORT void ml_sp_scale(VMContext& context) {
  APITools_SetIntValue(context, 0, 0);
  std::shared_ptr<Csr> s = SpFind(APITools_GetIntValue(context, 1));
  const int axis = (int)APITools_GetIntValue(context, 2);
  const double* f = nullptr;
  int64_t n = 0;
  if(!s) {
    SpSetError("unknown or closed matrix");
    return;
  }
  if(!SpFloatArg(context, 3, f, n) || n != (axis == 0 ? s->cols : s->rows) || (axis != 0 && axis != 1)) {
    SpSetError("the factors are Nil or do not match the matrix");
    return;
  }
  try {
    Csr m = *s;
    if(axis == 0) {
      ScaleCols(m, f);
    } else {
      ScaleRows(m, f);
    }
    SpReturnHandle(context, std::move(m));
  } catch(...) {
    SpSetError("out of memory");
  }
}

// ml_sp_to_dense(ret Float[,]; id)
OBJK_SPARSE_EXPORT void ml_sp_to_dense(VMContext& context) {
  std::shared_ptr<Csr> s = SpFind(APITools_GetIntValue(context, 1));
  if(!s) {
    SpSetError("unknown or closed matrix");
    SpNothing(context);
    return;
  }
  if(s->rows * s->cols > kMaxDense) {
    SpSetError("the dense matrix would hold over 268 million values");
    SpNothing(context);
    return;
  }
  size_t* out = APITools_MakeFloatMatrix(context, (size_t)s->rows, (size_t)s->cols);
  SpReturn(context, APITOOLS_FLOAT_MATRIX, out);
  std::string err;
  ToDense(*s, (double*)(out + 4), err);
}

// ml_sp_mul(ret Float[,]; id, mode, Float[,] b)  mode 0: S b, 1: S' b, 2: b S
OBJK_SPARSE_EXPORT void ml_sp_mul(VMContext& context) {
  std::shared_ptr<Csr> s = SpFind(APITools_GetIntValue(context, 1));
  const int mode = (int)APITools_GetIntValue(context, 2);
  double* b = nullptr;
  int64_t br = 0, bc = 0;
  if(!s) {
    SpSetError("unknown or closed matrix");
    SpNothing(context);
    return;
  }
  if(!SpMatrixArg(context, 3, b, br, bc)) {
    SpSetError("the matrix is Nil");
    SpNothing(context);
    return;
  }
  int64_t orow = 0, ocol = 0;
  if(mode == 0 && br == s->cols) {
    orow = s->rows; ocol = bc;
  } else if(mode == 1 && br == s->rows) {
    orow = s->cols; ocol = bc;
  } else if(mode == 2 && bc == s->rows) {
    orow = br; ocol = s->cols;
  } else {
    SpSetError("the shapes do not match: " + std::to_string(s->rows) + " x " + std::to_string(s->cols) + " with " + std::to_string(br) + " x " + std::to_string(bc) + (mode == 1 ? " (transposed)" : ""));
    SpNothing(context);
    return;
  }
  if(orow > kMaxDense || ocol > kMaxDense || orow * ocol > kMaxDense) {
    SpSetError("the result would hold over 268 million values");
    SpNothing(context);
    return;
  }
  size_t* out = APITools_MakeFloatMatrix(context, (size_t)orow, (size_t)ocol);
  SpReturn(context, APITOOLS_FLOAT_MATRIX, out);
  // the argument array may have been moved by the allocation above: read it again
  if(!SpMatrixArg(context, 3, b, br, bc)) {
    return;
  }
  double* o = (double*)(out + 4);
  try {
    if(mode == 0) {
      MulDense(*s, b, bc, o);
    } else if(mode == 1) {
      TMulDense(*s, b, bc, o);
    } else {
      DenseMul(b, br, *s, o);
    }
  } catch(...) {
    SpSetError("out of memory");
  }
}

// ml_sp_vec(ret Float[]; id, op, Float[] v)  op: 0 S v, 1 S' v, 2 column sums, 3 row sums (v unused)
OBJK_SPARSE_EXPORT void ml_sp_vec(VMContext& context) {
  std::shared_ptr<Csr> s = SpFind(APITools_GetIntValue(context, 1));
  const int op = (int)APITools_GetIntValue(context, 2);
  if(!s) {
    SpSetError("unknown or closed matrix");
    SpNothing(context);
    return;
  }
  if((op == 1 || op == 2) && s->cols > kMaxDense) {
    SpSetError("the result would hold over 268 million values");
    SpNothing(context);
    return;
  }
  const double* v = nullptr;
  int64_t n = 0;
  if(op == 0 || op == 1) {
    if(!SpFloatArg(context, 3, v, n) || n != (op == 0 ? s->cols : s->rows)) {
      SpSetError("the vector is Nil or its length does not match the matrix");
      SpNothing(context);
      return;
    }
  } else if(op != 2 && op != 3) {
    SpSetError("unknown operation");
    SpNothing(context);
    return;
  }
  try {
    Vec out((size_t)(op == 0 || op == 3 ? s->rows : s->cols));
    if(op == 0) {
      MulVec(*s, v, out.data());
    } else if(op == 1) {
      TMulVec(*s, v, out.data());
    } else if(op == 2) {
      ColSums(*s, out.data());
    } else {
      RowSums(*s, out.data());
    }
    SpReturnFloats(context, out);
  } catch(...) {
    SpSetError("out of memory");
    SpNothing(context);
  }
}

// ml_sp_row(ret Int[] / Float[]; id, row, what)  what 0: column indices (Int[]), 1: values (Float[])
OBJK_SPARSE_EXPORT void ml_sp_row(VMContext& context) {
  std::shared_ptr<Csr> s = SpFind(APITools_GetIntValue(context, 1));
  const int64_t row = (int64_t)APITools_GetIntValue(context, 2);
  const int what = (int)APITools_GetIntValue(context, 3);
  if(!s || row < 0 || row >= s->rows) {
    SpSetError("unknown matrix or row out of range");
    SpNothing(context);
    return;
  }
  const int64_t b = s->indptr[row], e = s->indptr[row + 1];
  if(what == 0) {
    size_t* array = APITools_MakeIntArray(context, (size_t)(e - b));
    for(int64_t p = b; p < e; ++p) {
      array[3 + p - b] = (size_t)(int64_t)s->indices[p];
    }
    SpReturn(context, APITOOLS_INT_ARRAY, array);
  } else {
    size_t* array = APITools_MakeFloatArray(context, (size_t)(e - b));
    for(int64_t p = b; p < e; ++p) {
      ((double*)(array + 3))[p - b] = s->data[p];
    }
    SpReturn(context, APITOOLS_FLOAT_ARRAY, array);
  }
}

// ml_sp_logreg(ret Float[]; id, Float[] y, l2, solver, max_iter, rate, tol)
//   -> [bias, loss, objective, max gradient, iterations, converged (1 / 0), w0, w1, ...]; Nil when refused
OBJK_SPARSE_EXPORT void ml_sp_logreg(VMContext& context) {
  std::shared_ptr<Csr> s = SpFind(APITools_GetIntValue(context, 1));
  const double* y = nullptr;
  int64_t yn = 0;
  if(!s) {
    SpSetError("unknown or closed matrix");
    SpNothing(context);
    return;
  }
  if(s->cols > kMaxDense / 4) {
    SpSetError("too many columns for a model (over 67 million)");
    SpNothing(context);
    return;
  }
  if(!SpFloatArg(context, 2, y, yn) || yn != s->rows) {
    SpSetError("the labels are Nil or their count differs from the row count");
    SpNothing(context);
    return;
  }
  LogRegOptions opt;
  opt.l2 = APITools_GetFloatValue(context, 3);
  opt.solver = (int)APITools_GetIntValue(context, 4);
  const int64_t iters = (int64_t)APITools_GetIntValue(context, 5);
  opt.max_iter = (int)std::min<int64_t>(iters, 100000000);
  opt.rate = APITools_GetFloatValue(context, 6);
  opt.tol = APITools_GetFloatValue(context, 7);
  Vec labels(y, y + yn);  // a copy: the solver runs parked, and the array may move meanwhile
  LogRegResult res;
  std::string err;
  bool ok = false;
  try {
    APITools_Parked parked(context);
    ok = LogRegFit(*s, labels.data(), opt, res, err);
  } catch(...) {
    ok = false;
    err = "out of memory";
  }
  if(!ok) {
    SpSetError(err);
    SpNothing(context);
    return;
  }
  Vec out;
  out.reserve(res.w.size() + 6);
  out.push_back(res.bias);
  out.push_back(res.loss);
  out.push_back(res.objective);
  out.push_back(res.grad_max);
  out.push_back((double)res.iterations);
  out.push_back(res.converged ? 1.0 : 0.0);
  out.insert(out.end(), res.w.begin(), res.w.end());
  SpReturnFloats(context, out);
}

// ml_sp_adam(ret Int ok; Float[,] param, grad, m, v, Float step, beta1, beta2, bias2, eps)
// one Adam update of param in place, m and v updated in place; the four must have one shape
OBJK_SPARSE_EXPORT void ml_sp_adam(VMContext& context) {
  APITools_SetIntValue(context, 0, 0);
  double *p = nullptr, *g = nullptr, *m = nullptr, *v = nullptr;
  int64_t r[4], c[4];
  if(!SpMatrixArg(context, 1, p, r[0], c[0]) || !SpMatrixArg(context, 2, g, r[1], c[1]) || !SpMatrixArg(context, 3, m, r[2], c[2]) || !SpMatrixArg(context, 4, v, r[3], c[3])) {
    SpSetError("a matrix is Nil");
    return;
  }
  for(int k = 1; k < 4; ++k) {
    if(r[k] != r[0] || c[k] != c[0]) {
      SpSetError("the matrices have different shapes");
      return;
    }
  }
  objk_sparse::Adam(p, g, m, v, r[0] * c[0], APITools_GetFloatValue(context, 5), APITools_GetFloatValue(context, 6), APITools_GetFloatValue(context, 7),
       APITools_GetFloatValue(context, 8), APITools_GetFloatValue(context, 9));
  APITools_SetIntValue(context, 0, 1);
}

}  // extern "C"

#include "textvec_api.h"

#endif
