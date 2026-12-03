# Sparse matrices and text classification

`System.ML.SparseMatrix` is a compressed-sparse-row (CSR) matrix held in native memory (`libobjk_ml`, `core/lib/matrix/sparse.h`). It is part of `ml.obl`: compile with `-lib ml,gen_collect,csv`. Bag-of-words and TF-IDF matrices are over 99% zeros; every product here costs the stored entries, not rows x columns.

## Storage

- float64 values (an Objeck `Float` is a double, so nothing is converted on the way in or out, and a sparse result equals the dense one to summation order), int32 column indices (up to 2,147,483,647 columns), int64 row pointers.
- Columns are sorted and unique inside a row and no zero is stored; every constructor establishes this (triplets and CSR input may come in any order, repeats are added, a sum of zero is dropped).
- The matrix is a handle, as `CnnModel` is. The VM has no finalizers, so **call `Close()`** (safe twice). `SparseMatrix->LiveCount()` counts open matrices, for a test to find a leak. An unclosed matrix is freed when the library unloads.
- Nothing ends the program on bad input: `Nil`, a negative size, an index outside the matrix, a shape that does not fit or a closed matrix answer `Nil`, `false` or `-1`, and `SparseMatrix->GetLastError()` says why. Results above 268 million values (`ToDense`, a product) are refused.
- Products are multi-threaded on the pool the CNN layers use, and repeat bit for bit whatever the thread count (each output element is made by one thread, in a fixed order).

## API

```
S := SparseMatrix->FromTriplets(rows, cols, r, c, v);   # or FromCsr, FromDense, FromRows(Hash[]<IntRef, FloatRef>, cols)
S->Rows(); S->Cols(); S->NonZeros();
T := S->Transpose();  P := S->Slice([3, 1, 3]);  Q := S->SliceRange(0, 200);
U := S->NormalizeRows();  V := S->ScaleColumns(idf);  W := S->ScaleRows(f);
Z := S->Multiply(B);            # S B           (B: Cols x n)
G := S->TransposeMultiply(D);   # S' D          (D: Rows x n), a layer's weight gradient
H := S->MultiplyLeft(A);        # A S           (A: m x Rows)
S->MultiplyVector(v); S->TransposeMultiplyVector(u); S->ColumnSums(); S->RowSums();
S->ToDense(); S->GetRowIndices(i); S->GetRowValues(i);
S->Close();
```

## Text classification

`TF_IDF` counts terms natively (`core/lib/matrix/textvec.h`), a port of the Objeck tokenizer, n-gram, vocabulary and TF-IDF code that gives the same vocabulary, idf and values bit for bit (`SetNative(false)` runs the Objeck code; the test `nlp_tfidf_native` compares the two). Stemming and stopword removal stay in Objeck. `TransformCsr` / `FitTransformCsr` return a `CsrMatrix` (three arrays) instead of a dense matrix; `SparseMatrix->FromCsr` takes them. (`TF_IDF` cannot return a `SparseMatrix` itself, because that would make every program that links `nlp` link `ml` too.)

```
use System.ML;
use System.NLP;

tf := TF_IDF->New(min_n : 1, max_n : 2, min_df : 2, sublinear_tf : true, sk_tokens : true);
a := tf->FitTransformCsr(train_texts);
b := tf->TransformCsr(test_texts);
A := SparseMatrix->FromCsr(a->GetRows(), a->GetCols(), a->GetIndptr(), a->GetIndices(), a->GetValues());
B := SparseMatrix->FromCsr(b->GetRows(), b->GetCols(), b->GetIndptr(), b->GetIndices(), b->GetValues());

model := LogisticRegression->New(0.1, 200, 1.0 / train_texts->Size()->As(Float));   # l2 = 1 / rows is scikit-learn's C = 1
model->Fit(A, labels);          # L-BFGS in native code
predicted := model->PredictClass(B);

net := DenseNetwork->New([A->Cols(), 300, 200, 100, 1], DenseNetwork->Activation->RELU, DenseNetwork->Activation->SIGMOID, 7);
net->Fit(A, targets, 40);       # the input layer reads the nonzeros only
```

- `LogisticRegression->Fit(SparseMatrix, Bool[])` minimises the mean cross-entropy plus 0.5 l2 |w|^2 (the dense `Fit`'s objective, the bias not penalised). `SetSolver(LogisticRegression->Solver->GRADIENT_DESCENT)` runs the dense loop on the sparse rows; the default `LBFGS` converges in 10 to 20 iterations on text. `SetTolerance` sets the largest gradient entry L-BFGS stops at (default 1e-6); `GetIterations`, `IsConverged`.
- `DenseNetwork->Fit(SparseMatrix, Y, epochs)`, `Predict(SparseMatrix)` and `Loss(SparseMatrix, Y)` give the network the dense path gives (same seed and batches: equal to about 1e-12; the test `ml_sparse_network` checks it, with squared error and with `SetCrossEntropy(true)`). The first layer's product is never sent through the dense `Multiply`, so the large-product native threshold does not apply to it; deeper layers use it as before. Adam updates of a parameter matrix of 65,536 values or more run in native code (`DenseKernels->Adam`, the same arithmetic).
- Not checked for NaN: a dense `DenseNetwork` input is scanned; a sparse one is not.

The tests are `ml_sparse_matrix` (against a dense reference, with duplicates, empty rows, 1 x 1, 0 x n, two billion columns and every refusal), `ml_sparse_logistic`, `ml_sparse_network` and `nlp_tfidf_native`.
