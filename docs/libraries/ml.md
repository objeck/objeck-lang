# Machine learning (System.ML)

**In plain words:** The program studies examples with known answers, then guesses the answer for new ones. New to Objeck? [Start here](../GETTING_STARTED.md).

Train models on your own data and use them to predict: fit lines, classify rows, group similar points, find the odd ones out and measure how good the answers are. `System.ML` is the core library; related libraries add boosting, neural image models, time series and more.

| | |
|---|---|
| `use` | `System.ML` |
| Compile with | `-lib ml,csv,gen_collect` |
| Needs | nothing |

## The ML libraries

Each line is what to pass to `-lib`; the compiler does not add a library's own dependencies for you.

| What you want | `use` | `-lib` |
|---|---|---|
| Regression, classification, clustering, outliers, PCA, small neural networks | `System.ML` | `ml,csv,gen_collect` |
| Gradient-boosted trees | `System.ML.Boost` | `ml_boost,ml,gen_collect,csv` |
| Convolutional networks for images | `System.ML.Cnn` | `ml_cnn,ml,ml_lab,opencv,csv,json,cipher,gen_collect` |
| Forecasting a series over time | `System.ML.TimeSeries` | `ml_timeseries,gen_collect` |
| Nearest-vector search | `System.ML.VectorSearch` | `ml_vector,gen_collect` |
| Repeatable experiments and parameter sweeps | `System.ML.Lab` | `ml,ml_lab,csv,json` |
| HTML or Markdown study reports | `System.ML.Report` | `ml_report,ml_lab,ml,stats,plot,csv,json,gen_collect` |
| Face and pair verification scores | `System.ML.Verification` | `ml_verify,gen_collect` |
| CLIP image embeddings | `System.ML.Clip` | `ml_clip,ml_verify,opencv,onnx,models,cipher,json,gen_collect` |

## Example

A fitted line and a nearest-neighbour vote. The program is [`ml.obs`](../../programs/examples/libraries/ml.obs):

```ruby
use System.ML;

class MlExample {
  function : Main(args : String[]) ~ Nil {
    # training data, one row per sample: hours studied and the score reached
    hours := [[1.0][2.0][3.0][4.0][5.0]];
    score := [[52.0][58.0][65.0][71.0][79.0]];

    # true fits an intercept too; without it the line is forced through zero
    line := LinearRegression->New();
    line->Fit(hours, score, true);

    # predict cases that were not in the data, one per row: 6 and 7 hours
    guess := line->Predict([[6.0][7.0]]);
    # R squared: how much of the variation the line explains, 1.0 is all of it
    "r squared {$(line->GetRSquared()):.3}"->PrintLine();
    "six hours -> {$(guess[0, 0]):.1}"->PrintLine();
    "seven hours -> {$(guess[1, 0]):.1}"->PrintLine();

    # fruit by weight (grams) and width (cm), with a name for each row
    fruit := [
      [120.0, 6.0][130.0, 6.4][125.0, 6.2]
      [300.0, 9.0][330.0, 9.4][310.0, 9.1]];
    names := ["plum", "plum", "plum", "melon", "melon", "melon"];

    # no training step: a new point takes the name most of its 3 closest have
    knn := KNearestNeighbors->New(fruit, names);
    "290 g, 8.8 cm is a {$(knn->Classify(3, [290.0, 8.8]))}"->PrintLine();
  }
}
```

```text
$ obc -src ml.obs -lib ml,csv,gen_collect
$ obr ml.obe
r squared 0.998
six hours -> 85.1
seven hours -> 91.8
290 g, 8.8 cm is a melon
```

The line explains almost all of the variation in the five scores, and the new fruit sits among the melons.

How it works:

- Data is a `Float[,]` with one row per sample and one column per measurement.
- Models follow one pattern: construct, `Fit` to training data, then `Predict`.
- Pass `true` as the third argument to `LinearRegression->Fit`. Without it the line has no intercept and these numbers come out badly wrong.

## Train from a CSV file

`TableEncoder` turns a table into numbers, including text columns. `machines.csv` holds temperature and vibration readings, with a column saying what state each machine was in:

```text
temperature,vibration,state
42,1.2,ok
55,2.0,ok
61,3.1,ok
48,4.0,ok
70,2.5,ok
52,2.8,ok
82,8.1,failing
77,9.0,failing
88,6.5,failing
69,8.8,failing
85,7.4,failing
74,7.9,failing
```

A random forest learns to tell the two states apart:

```ruby
use System.ML, Data.CSV, System.IO.Filesystem;

class FromCsv {
  function : Main(args : String[]) ~ Nil {
    table := CsvTable->New(FileReader->ReadFile("machines.csv"));
    if(<>table->IsParsed()) {
      "could not read machines.csv"->ErrorLine();
      return;
    };

    # "state" holds the answer; every other column is an input
    encoder := TableEncoder->New("state");
    x := encoder->FitTransform(table);
    # "ok" becomes 0.0 and anything else 1.0
    labels := encoder->TransformLabelsBinary(table, "ok");
    y := Bool->New[labels->Size()];
    each(i : labels) {
      y[i] := labels[i] > 0.5;
    };

    # 25 trees, any depth (-1), split from 2 rows up, random seed 7
    forest := RandomForestClassifier->New(25, -1, 2, 7);
    forest->Fit(x, y);

    # two new readings, with the columns in the file's order
    answers := forest->Predict([[50.0, 2.2][80.0, 8.4]]);
    "50 degrees, 2.2: failing = {$(answers[0])}"->PrintLine();
    "80 degrees, 8.4: failing = {$(answers[1])}"->PrintLine();
  }
}
```

```text
$ obc -src table.obs -lib ml,csv,gen_collect
$ obr table.obe
50 degrees, 2.2: failing = false
80 degrees, 8.4: failing = true
```

Twelve rows show how the calls fit together, not how good a model would be. To measure that, test on rows the model never saw, as [`ml_classify_26.obs`](../../programs/deploy/ml_classify_26.obs) does with cross-validation.

## Save a model

A fitted model can be written to a file and loaded by another program:

```ruby
use System.ML;

class Keep {
  function : Main(args : String[]) ~ Nil {
    line := LinearRegression->New();
    line->Fit([[1.0][2.0][3.0]], [[3.0][5.0][7.0]], true);
    line->Store("line.model");

    # later, or in another program: no training data needed
    loaded := LinearRegression->Load("line.model");
    if(loaded = Nil) {
      "could not load the model"->ErrorLine();
      return;
    };
    guess := loaded->Predict([[10.0][11.0]]);
    "10 -> {$(guess[0, 0]):.1}"->PrintLine();
  }
}
```

```text
$ obc -src keep.obs -lib ml,csv,gen_collect
$ obr keep.obe
10 -> 21.0
```

## Main classes

| Class | What you do with it |
|---|---|
| `LinearRegression`, `LogisticRegression` | `Fit` and `Predict` numbers, or yes/no answers |
| `DecisionTreeClassifier`, `RandomForestClassifier` | classify rows; the forest also reports `GetFeatureImportances` |
| `KNearestNeighbors`, `KernelSVM` | classify by closeness, or with a curved boundary |
| `KMeans`, `DBSCAN`, `GaussianMixture` | group points without labels |
| `PCA`, `FeatureScaler`, `TableEncoder` | prepare data |
| `Metrics`, `CrossValidation` | score a model honestly |
| `NeuralNetwork`, `Matrix2D` | build a network, or work with matrices |

## More

- [AI guide: machine learning](../AI.md#machine-learning-systemml), with [regression](../AI.md#regression), [classification](../AI.md#classification) and [saving models](../AI.md#model-persistence)
- Longer programs: [`programs/examples/ml/`](../../programs/examples/ml/), and [`ml_regression_25.obs`](../../programs/deploy/ml_regression_25.obs) and [`ml_outliers_27.obs`](../../programs/deploy/ml_outliers_27.obs), which ship with a release
- [API reference: `LogisticRegression`](https://www.objeck.org/api/latest/system.ml-logisticregression.html)
- Source: [`ml_core.obs`](../../core/compiler/lib_src/ml_core.obs), [`ml_linear.obs`](../../core/compiler/lib_src/ml_linear.obs), [`ml_tree.obs`](../../core/compiler/lib_src/ml_tree.obs), [`ml_data.obs`](../../core/compiler/lib_src/ml_data.obs) and the other `ml_*.obs` files
