# Statistics (System.Stats)

**In plain words:** Describe a set of numbers, and test whether a difference between two sets is more than luck. New to Objeck? [Start here](../GETTING_STARTED.md).

Answer the usual questions about numbers: what a sample looks like, whether two groups really differ, how strongly two things move together and how one depends on others. Results come with p-values and confidence intervals.

| | |
|---|---|
| `use` | `System.Stats` |
| Compile with | `-lib stats,gen_collect` |
| Needs | nothing |

## Example

A test, a correlation and a fitted line. The program is [`stats.obs`](../../programs/examples/libraries/stats.obs):

```ruby
use System.Stats;

class StatsExample {
  function : Main(args : String[]) ~ Nil {
    # seconds to finish a task on two versions of a page
    old_page := [12.1, 11.4, 13.0, 12.6, 11.9, 12.3, 12.8, 11.7];
    new_page := [11.2, 10.8, 11.9, 11.0, 10.4, 11.5, 11.1, 10.9];

    # is the difference more than chance? Welch's test does not assume the
    # two groups vary by the same amount
    test := TTest->Welch(old_page, new_page);
    "mean difference {$(test->GetMeanDiff()):.3}, t {$(test->GetT()):.2}, p {$(test->GetP()):.5}"->PrintLine();
    "significant at 0.05: {$(test->IsSignificant(0.05))}"->PrintLine();

    # money spent on ads and what was sold, week by week
    ads := [1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0];
    sales := [3.1, 4.9, 7.2, 8.8, 11.1, 13.0, 14.8, 17.2];

    # how closely the two move together: -1 to 1
    link := Correlation->Pearson(ads, sales);
    "correlation r {$(link->GetR()):.4}, n {$(link->GetN())}"->PrintLine();

    # the line that predicts sales from ads; true adds the intercept
    fit := OLS->Fit(Design->Column(ads), sales, true);
    if(<>fit->IsValid()) {
      fit->GetError()->ErrorLine();
      return;
    };
    # coefficient 0 is the intercept, coefficient 1 the slope
    b := fit->GetCoefficients();
    "sales = {$(b[0]):.3} + {$(b[1]):.3} * ads, R squared {$(fit->GetRSquared()):.4}"->PrintLine();
  }
}
```

```text
$ obc -src stats.obs -lib stats,gen_collect
$ obr stats.obe
mean difference 1.125, t 4.44, p 0.00061
significant at 0.05: true
correlation r 0.9994, n 8
sales = 1.018 + 1.999 * ads, R squared 0.9989
```

The new page is about 1.1 seconds faster, a gap far larger than chance would give, and sales rise by about 2 for each unit spent on ads.

How it works:

- Data goes in as `Float[]`. Each call returns a result object that you read values from.
- `TTest` also has `OneSample`, `TwoSample` and `Paired`; choose by how the data was collected.
- A call that cannot answer (too few values, say) returns a result whose `IsValid` is `false`, and `GetError` says why.

## Describe a sample and compare several causes

`OLS` takes several predictors at once, including text ones, and prints a full table:

```ruby
use System.Stats;

class Groups {
  function : Main(args : String[]) ~ Nil {
    seconds := [12.1, 11.4, 13.0, 12.6, 9.8, 10.4, 10.1, 9.5];
    size := [3.0, 2.0, 5.0, 4.0, 3.0, 5.0, 4.0, 2.0];
    site := ["old", "old", "old", "old", "new", "new", "new", "new"];

    "mean {$(Stats->Mean(seconds)):.3}, median {$(Stats->Median(seconds)):.3}, sd {$(Stats->StdDev(seconds)):.3}"->PrintLine();

    # a text column becomes 0/1 columns, one per value after the first in
    # sorted order: here one column that is 1 for "old"
    predictors := Design->HStack(Design->Column(size), Design->Dummies(site));
    fit := OLS->Fit(predictors, seconds, true, ["size", "site=old"]);
    if(<>fit->IsValid()) {
      fit->GetError()->ErrorLine();
      return;
    };
    fit->ToString()->PrintLine();
  }
}
```

```text
$ obc -src groups.obs -lib stats,gen_collect
$ obr groups.obe
mean 11.113, median 10.900, sd 1.346
                              OLS Regression Results
=====================================================================================
No. Observations:              8    R-squared:              0.9878
Df Residuals:                  5    Adj. R-squared:         0.9829
Df Model:                      2    F-statistic:          201.8277
Resid. Std. Error:        0.1762    Prob (F-statistic):   1.656e-5
AIC:                      -2.834    BIC:                    -2.596
=====================================================================================
                        coef     std err          t       P>|t|      [0.025      0.975]
=====================================================================================
const                 8.4975      0.2140     39.707    1.910e-7      7.9474      9.0476
size                  0.4150      0.0557      7.448      0.0007      0.2718      0.5582
site=old              2.3250      0.1246     18.660    8.138e-6      2.0047      2.6453
=====================================================================================
```

Read it as: with page size held equal, the old site takes about 2.3 seconds longer.

## Main classes

| Class | What you do with it |
|---|---|
| `Stats` | `Mean`, `Median`, `Variance`, `StdDev`, `StdError`, `Covariance` |
| `TTest` | `OneSample`, `TwoSample`, `Welch`, `Paired` |
| `TTestResult` | `GetP`, `GetT`, `GetCiLow`, `GetCiHigh`, `GetCohenD`, `IsSignificant`, `ToString` |
| `Correlation` | `Pearson` |
| `OLS`, `OLSResult` | fit; `GetCoefficients`, `GetPValues`, `GetRSquared`, `Predict`, `ToString` |
| `Design` | build predictor columns: `Column`, `HStack`, `Dummies` |
| `Dist` | probabilities and quantiles for the t, normal, chi-square and F distributions |

## More

- [AI guide: statistics](../AI.md#statistics-systemstats)
- A longer program: [`fake_review_ttest.obs`](../../programs/examples/ml/fake_review_ttest.obs)
- [API reference: `TTest`](https://www.objeck.org/api/latest/system.stats-ttest.html)
- Source: [`stats.obs`](../../core/compiler/lib_src/stats.obs)
