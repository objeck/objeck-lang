/***************************************************************************
 * Sparse matrices (System.ML.SparseMatrix): compressed sparse row storage and the kernels
 * the text-classification path needs. No VM dependency: sparse_api.h is the Objeck binding.
 *
 * Copyright (c) 2026, Randy Hollines
 * All rights reserved.
 * BSD 3-clause license, as the rest of the library.
 ***************************************************************************/

// Design notes
//  - Values are float64: an Objeck Float is a double, so a sparse result equals the dense one to
//    summation order and nothing is converted on the way in or out. float32 would halve the memory
//    and bandwidth, but TF-IDF matrices are small next to the weight matrices (1M nonzeros is 12 MB)
//    and L-BFGS wants the extra digits.
//  - Row-major CSR: int64 row pointers (a matrix may hold more than 2^31 nonzeros), int32 column
//    indices (the column count is limited to 2^31 - 1), columns sorted and unique within a row, no
//    stored zeros. Every kernel relies on that, and every constructor establishes it.
//  - A kernel makes each output element in one thread in a fixed order, and reductions run over
//    blocks whose size does not depend on the thread count, so a result repeats bit for bit whatever
//    the pool size is. The pool is the CNN code's (objk_cnn::Pool), so one process has one set of workers.
//  - Nothing here throws on bad input: every entry returns false and sets `err`.

#ifndef __OBJK_SPARSE_H__
#define __OBJK_SPARSE_H__

#include "cnn.h"

namespace objk_sparse {

typedef std::vector<double> Vec;

struct Csr {
  int64_t rows;
  int64_t cols;
  std::vector<int64_t> indptr;  // rows + 1
  std::vector<int32_t> indices; // nnz
  std::vector<double> data;     // nnz
  Csr() : rows(0), cols(0) { indptr.push_back(0); }
  int64_t Nnz() const { return indptr.back(); }
};

// elements one dense result may hold (2^28 doubles = 2 GiB); a larger one is refused, not attempted
static const int64_t kMaxDense = (int64_t)1 << 28;
static const int64_t kMaxIndex = 2147483647LL;

// runs f(lo, hi) over [0, n) cut into blocks of `grain`; the cut depends on n and grain only
static inline void ForBlocks(int64_t n, int64_t grain, const std::function<void(int64_t, int64_t)>& f) {
  if(n <= 0) {
    return;
  }
  if(grain < 1) {
    grain = 1;
  }
  const int64_t blocks = (n + grain - 1) / grain;
  if(blocks == 1) {
    f(0, n);
    return;
  }
  objk_cnn::Pool::Instance().For((long)blocks, [&](long b, int) {
    const int64_t lo = (int64_t)b * grain;
    f(lo, std::min(n, lo + grain));
  });
}

// work-sized grain: about 16k multiply-adds per block, at least one row
static inline int64_t RowGrain(const Csr& s, int64_t width) {
  const int64_t per_row = std::max<int64_t>(1, (s.Nnz() / std::max<int64_t>(1, s.rows) + 1) * std::max<int64_t>(1, width));
  return std::max<int64_t>(1, 32768 / per_row);
}

// Establishes the invariants from a validated CSR-like input: sorts each row, sums duplicates, drops zeros.
static inline void Canonicalize(Csr& m) {
  std::vector<std::pair<int32_t, double>> row;
  int64_t out = 0;
  std::vector<int64_t> new_ptr(m.rows + 1, 0);
  for(int64_t i = 0; i < m.rows; ++i) {
    const int64_t b = m.indptr[i], e = m.indptr[i + 1];
    row.clear();
    for(int64_t p = b; p < e; ++p) {
      row.push_back(std::make_pair(m.indices[p], m.data[p]));
    }
    std::stable_sort(row.begin(), row.end(), [](const std::pair<int32_t, double>& a, const std::pair<int32_t, double>& c) { return a.first < c.first; });
    for(size_t k = 0; k < row.size();) {
      size_t j = k;
      double sum = 0.0;
      while(j < row.size() && row[j].first == row[k].first) {
        sum += row[j].second;
        ++j;
      }
      if(sum != 0.0) {
        m.indices[out] = row[k].first;
        m.data[out] = sum;
        ++out;
      }
      k = j;
    }
    new_ptr[i + 1] = out;
  }
  m.indptr.swap(new_ptr);
  m.indices.resize((size_t)out);
  m.data.resize((size_t)out);
}

static inline bool ValidShape(int64_t rows, int64_t cols, std::string& err) {
  if(rows < 0 || cols < 0) {
    err = "negative size";
    return false;
  }
  if(cols > kMaxIndex) {
    err = "more than 2147483647 columns";
    return false;
  }
  if(rows > kMaxDense) {
    err = "more than 268 million rows";
    return false;
  }
  return true;
}

// triplets (row, col, value), duplicates summed
static inline bool FromTriplets(int64_t rows, int64_t cols, int64_t n, const int64_t* r, const int64_t* c, const double* v, Csr& out, std::string& err) {
  if(!ValidShape(rows, cols, err)) {
    return false;
  }
  if(n < 0 || (n > 0 && (!r || !c || !v))) {
    err = "the triplet arrays are Nil or of different lengths";
    return false;
  }
  std::vector<int64_t> count(rows + 1, 0);
  for(int64_t i = 0; i < n; ++i) {
    if(r[i] < 0 || r[i] >= rows || c[i] < 0 || c[i] >= cols) {
      err = "triplet " + std::to_string(i) + " is outside the " + std::to_string(rows) + " x " + std::to_string(cols) + " matrix";
      return false;
    }
    count[r[i] + 1]++;
  }
  for(int64_t i = 0; i < rows; ++i) {
    count[i + 1] += count[i];
  }
  Csr m;
  m.rows = rows;
  m.cols = cols;
  m.indptr = count;
  m.indices.resize((size_t)n);
  m.data.resize((size_t)n);
  std::vector<int64_t> fill(count.begin(), count.end() - 1);
  for(int64_t i = 0; i < n; ++i) {
    const int64_t p = fill[r[i]]++;
    m.indices[p] = (int32_t)c[i];
    m.data[p] = v[i];
  }
  Canonicalize(m);
  out = std::move(m);
  return true;
}

// Raw CSR arrays (Objeck Int arrays are int64). Rows must be sorted by column; duplicates, order and zeros are repaired.
static inline bool FromCsr(int64_t rows, int64_t cols, const int64_t* indptr, int64_t indptr_n, const int64_t* idx, int64_t idx_n, const double* val, int64_t val_n, Csr& out, std::string& err) {
  if(!ValidShape(rows, cols, err)) {
    return false;
  }
  if(!indptr || indptr_n != rows + 1) {
    err = "indptr must hold rows + 1 entries";
    return false;
  }
  if(indptr[0] != 0) {
    err = "indptr must start at 0";
    return false;
  }
  for(int64_t i = 0; i < rows; ++i) {
    if(indptr[i + 1] < indptr[i]) {
      err = "indptr must not decrease";
      return false;
    }
  }
  const int64_t nnz = indptr[rows];
  if(idx_n < nnz || val_n < nnz || (nnz > 0 && (!idx || !val))) {
    err = "indices and values must hold indptr[rows] entries";
    return false;
  }
  Csr m;
  m.rows = rows;
  m.cols = cols;
  m.indptr.assign(indptr, indptr + rows + 1);
  m.indices.resize((size_t)nnz);
  m.data.assign(val, val + nnz);
  for(int64_t p = 0; p < nnz; ++p) {
    if(idx[p] < 0 || idx[p] >= cols) {
      err = "column index " + std::to_string(idx[p]) + " is outside 0.." + std::to_string(cols - 1);
      return false;
    }
    m.indices[p] = (int32_t)idx[p];
  }
  Canonicalize(m);
  out = std::move(m);
  return true;
}

// Dense matrices are Objeck's: column-major, element (i, j) at d[j * rows + i]
static inline bool FromDense(int64_t rows, int64_t cols, const double* d, Csr& out, std::string& err) {
  if(!ValidShape(rows, cols, err)) {
    return false;
  }
  Csr m;
  m.rows = rows;
  m.cols = cols;
  for(int64_t i = 0; i < rows; ++i) {
    for(int64_t j = 0; j < cols; ++j) {
      const double v = d[j * rows + i];
      if(v != 0.0) {
        m.indices.push_back((int32_t)j);
        m.data.push_back(v);
      }
    }
    m.indptr.push_back((int64_t)m.data.size());
  }
  out = std::move(m);
  return true;
}

// out must hold rows * cols doubles, column-major
static inline bool ToDense(const Csr& s, double* out, std::string& err) {
  if(s.rows * s.cols > kMaxDense) {
    err = "the dense matrix would hold over 268 million values";
    return false;
  }
  std::fill(out, out + s.rows * s.cols, 0.0);
  for(int64_t i = 0; i < s.rows; ++i) {
    for(int64_t p = s.indptr[i]; p < s.indptr[i + 1]; ++p) {
      out[(int64_t)s.indices[p] * s.rows + i] = s.data[p];
    }
  }
  return true;
}

static inline void Transpose(const Csr& s, Csr& t) {
  Csr m;
  m.rows = s.cols;
  m.cols = s.rows;
  m.indptr.assign((size_t)s.cols + 1, 0);
  const int64_t nnz = s.Nnz();
  for(int64_t p = 0; p < nnz; ++p) {
    m.indptr[s.indices[p] + 1]++;
  }
  for(int64_t j = 0; j < s.cols; ++j) {
    m.indptr[j + 1] += m.indptr[j];
  }
  m.indices.resize((size_t)nnz);
  m.data.resize((size_t)nnz);
  std::vector<int64_t> fill(m.indptr.begin(), m.indptr.end() - 1);
  for(int64_t i = 0; i < s.rows; ++i) {
    for(int64_t p = s.indptr[i]; p < s.indptr[i + 1]; ++p) {
      const int64_t q = fill[s.indices[p]]++;
      m.indices[q] = (int32_t)i;
      m.data[q] = s.data[p];
    }
  }
  t = std::move(m);
}

// rows in the given order (repeats allowed)
static inline bool SliceRows(const Csr& s, const int64_t* rows, int64_t n, Csr& out, std::string& err) {
  if(n < 0 || (n > 0 && !rows)) {
    err = "the row list is Nil";
    return false;
  }
  Csr m;
  m.rows = n;
  m.cols = s.cols;
  m.indptr.assign((size_t)n + 1, 0);
  for(int64_t i = 0; i < n; ++i) {
    if(rows[i] < 0 || rows[i] >= s.rows) {
      err = "row " + std::to_string(rows[i]) + " is outside 0.." + std::to_string(s.rows - 1);
      return false;
    }
    m.indptr[i + 1] = m.indptr[i] + (s.indptr[rows[i] + 1] - s.indptr[rows[i]]);
  }
  m.indices.resize((size_t)m.indptr[n]);
  m.data.resize((size_t)m.indptr[n]);
  ForBlocks(n, 256, [&](int64_t lo, int64_t hi) {
    for(int64_t i = lo; i < hi; ++i) {
      const int64_t b = s.indptr[rows[i]], len = s.indptr[rows[i] + 1] - b;
      std::copy(s.indices.begin() + b, s.indices.begin() + b + len, m.indices.begin() + m.indptr[i]);
      std::copy(s.data.begin() + b, s.data.begin() + b + len, m.data.begin() + m.indptr[i]);
    }
  });
  out = std::move(m);
  return true;
}

// The dense operands below are column-major (Objeck's layout). Each output column is made by one
// thread: a sparse matrix-vector product against one column of the dense operand, which is
// contiguous and (for a text model, 9k to 60k rows) small enough for the cache.

// out (rows x n) = S (rows x cols) * B (cols x n)
static inline void MulDense(const Csr& s, const double* B, int64_t n, double* out) {
  ForBlocks(n, 1, [&](int64_t lo, int64_t hi) {
    for(int64_t j = lo; j < hi; ++j) {
      const double* b = B + j * s.cols;
      double* o = out + j * s.rows;
      for(int64_t i = 0; i < s.rows; ++i) {
        double sum = 0.0;
        for(int64_t p = s.indptr[i]; p < s.indptr[i + 1]; ++p) {
          sum += s.data[p] * b[s.indices[p]];
        }
        o[i] = sum;
      }
    }
  });
}

// out (cols x n) = S' (cols x rows) * B (rows x n), by scatter: S is not transposed
static inline void TMulDense(const Csr& s, const double* B, int64_t n, double* out) {
  ForBlocks(n, 1, [&](int64_t lo, int64_t hi) {
    for(int64_t j = lo; j < hi; ++j) {
      const double* b = B + j * s.rows;
      double* o = out + j * s.cols;
      for(int64_t c = 0; c < s.cols; ++c) {
        o[c] = 0.0;
      }
      for(int64_t i = 0; i < s.rows; ++i) {
        const double a = b[i];
        if(a == 0.0) {
          continue;
        }
        for(int64_t p = s.indptr[i]; p < s.indptr[i + 1]; ++p) {
          o[s.indices[p]] += a * s.data[p];
        }
      }
    }
  });
}

// out (m x cols) = D (m x rows) * S (rows x cols); output column c is a sum of columns of D
static inline void DenseMul(const double* D, int64_t m, const Csr& s, double* out) {
  Csr t;
  Transpose(s, t);
  ForBlocks(t.rows, 1, [&](int64_t lo, int64_t hi) {
    for(int64_t c = lo; c < hi; ++c) {
      double* o = out + c * m;
      for(int64_t i = 0; i < m; ++i) {
        o[i] = 0.0;
      }
      for(int64_t p = t.indptr[c]; p < t.indptr[c + 1]; ++p) {
        const double a = t.data[p];
        const double* d = D + (int64_t)t.indices[p] * m;
        for(int64_t i = 0; i < m; ++i) {
          o[i] += a * d[i];
        }
      }
    }
  });
}

// out (rows) = S v (cols)
static inline void MulVec(const Csr& s, const double* v, double* out) {
  ForBlocks(s.rows, RowGrain(s, 1), [&](int64_t lo, int64_t hi) {
    for(int64_t i = lo; i < hi; ++i) {
      double sum = 0.0;
      for(int64_t p = s.indptr[i]; p < s.indptr[i + 1]; ++p) {
        sum += s.data[p] * v[s.indices[p]];
      }
      out[i] = sum;
    }
  });
}

// out (cols) = S' v (rows): a serial scatter, O(nnz)
static inline void TMulVec(const Csr& s, const double* v, double* out) {
  std::fill(out, out + s.cols, 0.0);
  for(int64_t i = 0; i < s.rows; ++i) {
    const double a = v[i];
    if(a == 0.0) {
      continue;
    }
    for(int64_t p = s.indptr[i]; p < s.indptr[i + 1]; ++p) {
      out[s.indices[p]] += a * s.data[p];
    }
  }
}

static inline void NormalizeRows(Csr& s) {
  ForBlocks(s.rows, 1024, [&](int64_t lo, int64_t hi) {
    for(int64_t i = lo; i < hi; ++i) {
      double sq = 0.0;
      for(int64_t p = s.indptr[i]; p < s.indptr[i + 1]; ++p) {
        sq += s.data[p] * s.data[p];
      }
      if(sq > 0.0) {
        // divides, as TF_IDF's dense path does, so the two give the same bits
        const double norm = std::sqrt(sq);
        for(int64_t p = s.indptr[i]; p < s.indptr[i + 1]; ++p) {
          s.data[p] /= norm;
        }
      }
    }
  });
}

static inline void RowSums(const Csr& s, double* out) {
  for(int64_t i = 0; i < s.rows; ++i) {
    double sum = 0.0;
    for(int64_t p = s.indptr[i]; p < s.indptr[i + 1]; ++p) {
      sum += s.data[p];
    }
    out[i] = sum;
  }
}

static inline void ColSums(const Csr& s, double* out) {
  std::fill(out, out + s.cols, 0.0);
  const int64_t nnz = s.Nnz();
  for(int64_t p = 0; p < nnz; ++p) {
    out[s.indices[p]] += s.data[p];
  }
}

// multiplies column j by f[j]; a product that is exactly zero is dropped to keep the no-stored-zeros rule
static inline void ScaleCols(Csr& s, const double* f) {
  const int64_t nnz = s.Nnz();
  for(int64_t p = 0; p < nnz; ++p) {
    s.data[p] *= f[s.indices[p]];
  }
  bool zero = false;
  for(int64_t p = 0; p < nnz && !zero; ++p) {
    zero = s.data[p] == 0.0;
  }
  if(zero) {
    Canonicalize(s);
  }
}

static inline void ScaleRows(Csr& s, const double* f) {
  for(int64_t i = 0; i < s.rows; ++i) {
    for(int64_t p = s.indptr[i]; p < s.indptr[i + 1]; ++p) {
      s.data[p] *= f[i];
    }
  }
  bool zero = false;
  for(int64_t p = 0; p < s.Nnz() && !zero; ++p) {
    zero = s.data[p] == 0.0;
  }
  if(zero) {
    Canonicalize(s);
  }
}

//
// Logistic regression on a sparse matrix. Minimises
//   mean_i [ log(1 + exp(z_i)) - y_i z_i ]  +  0.5 * l2 * |w|^2,     z = X w + b
// which is what LogisticRegression's gradient descent minimises (the bias is not penalised).
// scikit-learn's C = 1 is l2 = 1 / rows.
//
struct LogRegOptions {
  double l2;
  int solver;     // 0 L-BFGS, 1 gradient descent
  int max_iter;
  double rate;    // gradient descent step
  double tol;     // L-BFGS stops when the largest gradient entry is below it
  int history;
  LogRegOptions() : l2(0.0), solver(0), max_iter(200), rate(0.1), tol(1e-6), history(10) {}
};

struct LogRegResult {
  Vec w;
  double bias;
  double loss;    // mean cross-entropy, without the penalty
  double objective;
  double grad_max;
  int iterations;
  bool converged;
  LogRegResult() : bias(0.0), loss(0.0), objective(0.0), grad_max(0.0), iterations(0), converged(false) {}
};

class LogRegProblem {
  const Csr& x_;
  Csr xt_;
  const double* y_;
  double l2_;
  Vec z_, r_;
  const int64_t n_, d_;

 public:
  LogRegProblem(const Csr& x, const double* y, double l2) : x_(x), y_(y), l2_(l2), n_(x.rows), d_(x.cols) {
    Transpose(x, xt_);
    z_.resize((size_t)n_);
    r_.resize((size_t)n_);
  }

  // theta = [w (d); b]. Returns the objective; fills grad (d + 1) and ce (the unpenalised mean loss)
  double Eval(const Vec& theta, Vec& grad, double& ce) {
    const double b = theta[(size_t)d_];
    const int64_t blocks = (n_ + 511) / 512;
    Vec part_loss((size_t)std::max<int64_t>(1, blocks), 0.0), part_r((size_t)std::max<int64_t>(1, blocks), 0.0);
    ForBlocks(n_, 512, [&](int64_t lo, int64_t hi) {
      double loss = 0.0, rs = 0.0;
      for(int64_t i = lo; i < hi; ++i) {
        double z = b;
        for(int64_t p = x_.indptr[i]; p < x_.indptr[i + 1]; ++p) {
          z += x_.data[p] * theta[x_.indices[p]];
        }
        const double az = std::fabs(z);
        loss += std::max(z, 0.0) + std::log1p(std::exp(-az)) - y_[i] * z;
        const double s = z >= 0.0 ? 1.0 / (1.0 + std::exp(-z)) : std::exp(z) / (1.0 + std::exp(z));
        r_[(size_t)i] = s - y_[i];
        rs += r_[(size_t)i];
      }
      part_loss[(size_t)(lo / 512)] = loss;
      part_r[(size_t)(lo / 512)] = rs;
    });
    double loss = 0.0, rsum = 0.0;
    for(size_t k = 0; k < part_loss.size(); ++k) {
      loss += part_loss[k];
      rsum += part_r[k];
    }
    const double inv = n_ > 0 ? 1.0 / (double)n_ : 0.0;
    ce = loss * inv;
    grad.resize((size_t)d_ + 1);
    ForBlocks(d_, std::max<int64_t>(1, 32768 / std::max<int64_t>(1, (xt_.Nnz() / std::max<int64_t>(1, d_) + 1))), [&](int64_t lo, int64_t hi) {
      for(int64_t j = lo; j < hi; ++j) {
        double g = 0.0;
        for(int64_t p = xt_.indptr[j]; p < xt_.indptr[j + 1]; ++p) {
          g += xt_.data[p] * r_[xt_.indices[p]];
        }
        grad[(size_t)j] = g * inv + l2_ * theta[(size_t)j];
      }
    });
    grad[(size_t)d_] = rsum * inv;
    double pen = 0.0;
    for(int64_t j = 0; j < d_; ++j) {
      pen += theta[(size_t)j] * theta[(size_t)j];
    }
    return ce + 0.5 * l2_ * pen;
  }
};

static inline double Dot(const Vec& a, const Vec& b) {
  double s = 0.0;
  for(size_t i = 0; i < a.size(); ++i) {
    s += a[i] * b[i];
  }
  return s;
}

static inline double MaxAbs(const Vec& a) {
  double m = 0.0;
  for(size_t i = 0; i < a.size(); ++i) {
    m = std::max(m, std::fabs(a[i]));
  }
  return m;
}

static inline bool LogRegFit(const Csr& x, const double* y, const LogRegOptions& opt, LogRegResult& res, std::string& err) {
  if(x.rows < 1 || x.cols < 1) {
    err = "the matrix must have at least one row and one column";
    return false;
  }
  if(x.cols >= kMaxIndex - 1) {
    err = "too many columns";
    return false;
  }
  for(int64_t i = 0; i < x.rows; ++i) {
    if(!(y[i] >= 0.0 && y[i] <= 1.0)) {
      err = "labels must be in [0, 1]";
      return false;
    }
  }
  if(!(opt.l2 >= 0.0) || opt.max_iter < 1 || !(opt.tol >= 0.0)) {
    err = "l2 must be >= 0, iterations >= 1 and tol >= 0";
    return false;
  }
  const size_t dim = (size_t)x.cols + 1;
  LogRegProblem prob(x, y, opt.l2);
  Vec theta(dim, 0.0), grad;
  double ce = 0.0;
  double f = prob.Eval(theta, grad, ce);
  int iters = 0;
  bool converged = false;

  if(opt.solver == 1) {
    for(; iters < opt.max_iter; ++iters) {
      for(size_t k = 0; k < dim; ++k) {
        theta[k] -= opt.rate * grad[k];
      }
      f = prob.Eval(theta, grad, ce);
    }
  } else {
    const int m = std::max(1, std::min(opt.history, 50));
    std::vector<Vec> S, Y;
    std::vector<double> rho;
    Vec dir(dim), q(dim), tnew(dim), gnew;
    for(; iters < opt.max_iter; ++iters) {
      if(MaxAbs(grad) <= opt.tol) {
        converged = true;
        break;
      }
      // two-loop recursion: dir = -H grad
      q = grad;
      std::vector<double> alpha(S.size());
      for(int k = (int)S.size() - 1; k >= 0; --k) {
        alpha[k] = rho[k] * Dot(S[k], q);
        for(size_t i = 0; i < dim; ++i) {
          q[i] -= alpha[k] * Y[k][i];
        }
      }
      double gamma = 1.0;
      if(!S.empty()) {
        gamma = Dot(S.back(), Y.back()) / Dot(Y.back(), Y.back());
      }
      for(size_t i = 0; i < dim; ++i) {
        q[i] *= gamma;
      }
      for(size_t k = 0; k < S.size(); ++k) {
        const double beta = rho[k] * Dot(Y[k], q);
        for(size_t i = 0; i < dim; ++i) {
          q[i] += S[k][i] * (alpha[k] - beta);
        }
      }
      for(size_t i = 0; i < dim; ++i) {
        dir[i] = -q[i];
      }
      double dg0 = Dot(dir, grad);
      if(!(dg0 < 0.0)) {
        // not a descent direction (lost curvature): restart from steepest descent
        S.clear(); Y.clear(); rho.clear();
        for(size_t i = 0; i < dim; ++i) {
          dir[i] = -grad[i];
        }
        dg0 = Dot(dir, grad);
      }
      // line search: Armijo + curvature (weak Wolfe) by bracketing and bisection
      double step = S.empty() ? std::min(1.0, 1.0 / std::max(1e-12, std::sqrt(Dot(grad, grad)))) : 1.0;
      double lo = 0.0, hi = 0.0;
      bool have_hi = false, found = false;
      double fnew = f, cenew = ce;
      Vec best_t, best_g;
      double best_f = f, best_ce = ce;
      for(int ls = 0; ls < 40; ++ls) {
        for(size_t i = 0; i < dim; ++i) {
          tnew[i] = theta[i] + step * dir[i];
        }
        fnew = prob.Eval(tnew, gnew, cenew);
        if(!(fnew <= f + 1e-4 * step * dg0)) {
          hi = step;
          have_hi = true;
        } else {
          if(fnew < best_f) {
            best_f = fnew; best_ce = cenew; best_t = tnew; best_g = gnew;
          }
          if(Dot(gnew, dir) < 0.9 * dg0) {
            lo = step;
          } else {
            found = true;
            break;
          }
        }
        step = have_hi ? 0.5 * (lo + hi) : step * 2.0;
      }
      if(!found) {
        if(best_t.empty()) {
          break; // no progress possible
        }
        tnew = std::move(best_t); gnew = std::move(best_g); fnew = best_f; cenew = best_ce;
      }
      Vec s(dim), yv(dim);
      for(size_t i = 0; i < dim; ++i) {
        s[i] = tnew[i] - theta[i];
        yv[i] = gnew[i] - grad[i];
      }
      const double sy = Dot(s, yv);
      if(sy > 1e-300) {
        if((int)S.size() == m) {
          S.erase(S.begin()); Y.erase(Y.begin()); rho.erase(rho.begin());
        }
        S.push_back(std::move(s)); Y.push_back(std::move(yv)); rho.push_back(1.0 / sy);
      }
      const double decrease = f - fnew;
      theta = tnew; grad = gnew; f = fnew; ce = cenew;
      if(decrease >= 0.0 && decrease <= 1e-15 * std::max(1.0, std::fabs(f)) && MaxAbs(grad) <= std::max(opt.tol, 1e-9) * 100.0) {
        converged = true;
        ++iters;
        break;
      }
    }
    if(!converged && MaxAbs(grad) <= opt.tol) {
      converged = true;
    }
  }
  res.w.assign(theta.begin(), theta.begin() + (size_t)x.cols);
  res.bias = theta[(size_t)x.cols];
  res.loss = ce;
  res.objective = f;
  res.grad_max = MaxAbs(grad);
  res.iterations = iters;
  res.converged = converged;
  return true;
}

// Adam on one parameter array in place, all values in [0, n). `step` is rate / (1 - beta1^t) and bias2 is sqrt(1 - beta2^t),
// the same arithmetic as DenseNetwork's Objeck loop.
static inline void Adam(double* param, const double* grad, double* m, double* v, int64_t n, double step, double beta1, double beta2, double bias2, double eps) {
  ForBlocks(n, 16384, [&](int64_t lo, int64_t hi) {
    for(int64_t i = lo; i < hi; ++i) {
      const double g = grad[i];
      const double mi = beta1 * m[i] + (1.0 - beta1) * g;
      const double vi = beta2 * v[i] + (1.0 - beta2) * g * g;
      m[i] = mi;
      v[i] = vi;
      param[i] = param[i] - step * mi / (std::sqrt(vi) / bias2 + eps);
    }
  });
}

}  // namespace objk_sparse

#endif
