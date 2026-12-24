# Machine learning studies

Small programs written while learning and building `System.ML`: decision trees, regression, clustering and hand-written neural networks. Some use the library; others do the arithmetic themselves to show how a method works. For the library as it is today, read [docs/libraries/ml.md](../../../docs/libraries/ml.md), then the fuller studies in [`examples/ml/`](../../examples/ml/).

```text
obc -src dt3.obs -lib ml,csv
obr dt3.obe
```

Run from this folder so that `data/` is found. "Lib" is what the file needs on the `-lib` line.

| File | What it is for | Lib |
|---|---|---|
| [`ct.obs`](ct.obs) | a classification tree built by hand (heart-disease example) | |
| [`dt.obs`](dt.obs) | entropy and information gain of a decision tree | |
| [`dt1.obs`](dt1.obs) | Gini impurity and splitting | |
| [`dt2.obs`](dt2.obs) | weighted Gini impurity from a CSV file (argument: `data/dt2_perf.csv`) | `csv` |
| [`dt3.obs`](dt3.obs) | the library's `DecisionTree`: train and measure accuracy | `ml,csv` |
| [`line.obs`](line.obs) | distances between points and lines, the geometry behind a support-vector machine | |
| [`lr.obs`](lr.obs) | simple linear regression by hand | |
| [`lr2.obs`](lr2.obs) | multiple regression by hand | |
| [`mn.obs`](mn.obs) | a single perceptron learning OR | |
| [`nn0.obs`](nn0.obs) | read digit images from CSV and shape them into matrices (argument: a file) | `ml,csv` |
| [`nn1.obs`](nn1.obs) | a small neural network by hand | |
| [`nn6.obs`](nn6.obs) | the library's `NeuralNetwork` on `data/gender.csv`; saves and reloads the model | `ml,csv` |
| [`nn7.obs`](nn7.obs) | a matrix dot product | `ml,csv` |
| [`data/gen.obs`](data/gen.obs) | print made-up weight and height records like `data/gender.csv` | |

**These no longer compile** with this release, because `System.ML` changed under them: `km.obs` (`KMeans->LoadData`), `lr3.obs`, `mn1.obs`, `nn2.obs`, `nn3.obs`, `nn4.obs` (matrix calls and types that are gone) and `nn5.obs` (a syntax error).

The `data/` folder also holds the CSV and spreadsheet files used above. `build.cmd` is a maintainer script that rebuilds `ml.obl`; it does not build these programs.
