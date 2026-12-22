# Probabilistic programs: `model`, `sample`, `observe`, `infer`

Status: shipped. Library `System.AI` (`core/compiler/lib_src/ai_prob.obs`, in `ai.obl`); syntax in `core/compiler/parser.cpp`.
The user guide is [AI.md](../AI.md#probabilistic-programs-systemai); this file is the design: what each construct means, what it
becomes, and what it deliberately does not do.

## Why

Objeck had search, Monte Carlo tree search, Naive Bayes and bandits, each with a private random-number generator and no common way to
state "this value is uncertain, and I saw that". A probabilistic program separates the two halves of reasoning under uncertainty:
the **model** says how the world could produce what was seen, and **inference** works backwards from what was seen. Writing the
first half as ordinary code, and getting the second from the runtime, is the whole feature.

## Syntax

```
model Name(parameters) ~ Result { statements }          # declaration, at class position
x := sample Dist(arguments);                             # inside a model only
observe condition;                                       # inside a model only
observe value ~ Dist(arguments);                         # inside a model only
infer Name(arguments) using method(settings)             # an expression, anywhere
```

* `Result` is `Bool`, `Int`, `Float` or `String`: the types a `Posterior` can count.
* `method` is `enumerate()`, `enumerate(max_runs)`, `importance(samples, seed)` or `rejection(samples, seed)`. There is no default, because
  they answer different questions and a silent default would hide which one was used.
* **Contextual words.** `model` is a keyword only at a declaration position (`model Name (`, `model Name ~`, `model Name {`), `infer`
  only before an identifier, `sample` and `observe` only inside a model body. Everywhere else all four are ordinary names, so no
  existing program changes meaning. A program that uses none of the syntax compiles to the same `.obe` as before; this was checked
  by compiling all 1,329 sources in `programs/regression` with the old and the new compiler.
* **`sample` and `observe` are reserved inside a model.** There they begin a draw and an observation, so nothing in a model can be
  called either: a parameter, a local, the variable of a loop, a lambda's parameter, or the name in an `on`, a `using` or an `is`. Each
  is a compile error at the name (`'sample' is reserved inside a model ...`). A parameter called `sample` was accepted before, and
  could then not be read. `infer`, `model`, `using` and the names of the methods are reserved nowhere, also in a model: `infer` is
  the expression only when a name follows it. Nor are the words of an `agent`. Outside a model all of them are ordinary names
  (`model_words_as_names_test`).
* `observe (x + 1.0) ~ Normal(m, s);` is read as a value, not as the start of a function type (`(Int) ~ Int`), by looking past the
  matching parenthesis for the `~`.

## Lowering

The parser rewrites a model to a class, in the way `agent` declarations are written to a class (see [AGENT_SYNTAX.md](AGENT_SYNTAX.md)):

```
model Coin(p : Float) ~ Bool { ... }

class Coin {
  function : public : Run(prob$trace : System.AI.ProbTrace, p : Float) ~ Bool { ... }
  function : public : Model(p : Float) ~ System.AI.ProbModel {
    return System.AI.ProbModel->New("Coin", \(System.AI.ProbTrace) ~ System.AI.ProbValue : (prob$t) => {
      return System.AI.ProbValue->Of(Coin->Run(prob$t, p));   # Shop.Coin->Run in a bundle Shop
    });
  }
}
```

| written | becomes |
|---|---|
| `sample Dist(args)` | `Dist->New(args)->Draw(prob$trace, site)` |
| `observe cond;` | `prob$trace->Condition(cond);` |
| `observe v ~ Dist(args);` | `Dist->New(args)->Observe(prob$trace, site, v);` |
| `infer M(args) using importance(n, s)` | `System.AI.Infer->Importance(M->Model(args), n, s)` |
| `infer M(args) using rejection(n, s)` | `System.AI.Infer->Rejection(M->Model(args), n, s)` |
| `infer M(args) using enumerate()` | `System.AI.Infer->Enumerate(M->Model(args))` |

* **Sites.** `site` is a number the parser gives each `sample` and `observe` in source order, per model. It labels where a choice came
  from, and the trace records it with the value. A site inside a loop is one site that is hit many times, and every visit is its own
  choice, taken in order. A library user writes the numbers by hand. Sites are what a trace-based sampler would use to propose a
  change to one choice and keep the rest.
* **Reading in place.** The generated class text holds the user's text only as placeholders. The body, the parameter list and the
  expressions in `sample` and `observe` are read by a second scanner positioned at the original line and column, so a type error or a
  misspelled variable in a model is reported where the user wrote it (the `agent` mechanism). Diagnostics are de-duplicated, so an
  error in a body that is read twice is reported once.
* **Hygiene.** The names the lowering adds (`prob$trace`, `prob$t`) have a `$` inside, which the scanner reads only in the text
  the compiler writes and no program can spell, in a string interpolation either (`"{$prob$trace}"` is an undefined variable).
  A model, its parameters and its locals may therefore be called anything but `sample` and `observe`, including
  `prob__trace` or `prob__total`: none can take the place of one the compiler writes, and the debugger and the editor hide a
  name for the `$` and never for a prefix someone might have written.
* **A class is a class.** In `infer M(...)` and `sample Dist(...)`, `M` and `Dist` are classes by their place in the syntax, and so is
  every class name the lowering writes (`System.AI.Infer`, `System.AI.ProbModel`, `System.AI.ProbValue`, and the model's own, with its bundle, before
  `->Run`). The parser marks each such call (`MethodCall::SetClassReceiver`) and the analyzer then never looks for a variable, so a
  variable, parameter, field, method or lambda parameter called `M` changes nothing. The names an `agent` and a `prompt`
  literal write are marked the same way. (`M->Run(...)` written by hand is an ordinary call, where a variable `M` comes first.)

## Semantics

A run of a model is a path: the sequence of `(value, probability)` of each `sample`, ended by the model's `return`. The program's
meaning is the distribution over returns, weighted by how well each path explains what `observe` saw.

* `observe cond;` gives a path weight 1 if `cond` holds and 0 if not. In `rejection` the path is thrown away and another is drawn.
* `observe v ~ Dist;` multiplies a path's weight by the probability (density, for a continuous `Dist`) of `v`.
* **Enumerate** walks every path that can happen, never an outcome of probability zero, with an odometer over the choices: the first run takes the first outcome of each choice, the next run
  advances the last choice, and so on; the run's prior is the product of the outcomes' probabilities. The answer is exact, to rounding.
  It needs every `sample` to be discrete with a known number of outcomes, which `Bernoulli`, `Categorical`, `UniformInt` and `Binomial` have;
  a `Normal` raises `ProbError`. It also assumes the *number* of choices on a path depends only on earlier choices, which holds for any
  model that is a function of its samples.
* **Importance** draws every `sample` from its own distribution (the prior) and weighs by the observations. It is a self-normalized
  estimator: the evidence is the mean weight, and `GetEffectiveSampleSize` is `(sum w)^2 / sum w^2`, which falls when few runs carry the weight.
* **Rejection** keeps a run if no `observe cond;` failed. It stops after `runs * 1000` attempts with a `ProbError` saying how many of the
  wanted runs were accepted, so a condition that can never hold is an error and not a hang. Its evidence is the share of runs that were
  kept: runs are drawn until the wanted number are kept, so the attempts are a negative binomial count and `kept / attempts` overstates the
  share (one run wanted, a half kept: 0.69 on average). `(kept - 1) / (attempts - 1)` is unbiased and is what `GetEvidence` returns for 2 runs or more;
  with one run wanted no estimator is unbiased and it is `kept / attempts`. The seeded runs and the posterior are not changed, only that number.
* **A run that never ends** is stopped by a limit on the random draws one run makes (and on its observations, so that a loop
  that only observes is stopped too): 1,000,000 unless `Infer->SetMaxDraws(n)` is called, or a `max_draws` is given as the last
  argument of `Infer->Importance`, `Rejection` or `Enumerate`; a `ProbTrace` made by hand has the limit too. It applies to
  sampling, rejection and enumeration alike, and raises a `ProbError` that names the limit and how to raise it, from inside the run, so a
  model that waits for a draw that cannot come (`while(<>(sample Bernoulli(1.0e-12))) {}`: a draw is at least 2.3e-10 and at most
  1 - 2.3e-10, so a probability below that never comes up) ends in an error and not in memory filling for ever. The `infer ... using`
  settings of the syntax do not take it: that would be a change to the compiler, so the limit is set with the call above or left at its default.
  A model that never draws or observes (`while(true) {}`) cannot be seen from a draw and is not stopped.
* **A result that is Nil**, as a `String` that is Nil boxed into a `ProbValue` or no value at all, is a `ProbError` in every method with the
  same message (`returned Nil`); the empty `String` is a result.
* **Randomness.** A seeded MRG32k3a stream (L'Ecuyer), seeded through six steps of MINSTD so nearby seeds are not correlated. It is
  integer arithmetic and one division to the unit interval, so the same seed gives the same stream on every platform and
  in the interpreter and the JIT. A posterior computed from it goes through the platform's `log`, `cos` and `exp`, so two
  platforms can differ in its last digits. `prob_random_test` pins the first draws for five seeds against an independent port.

## Library surface

`ProbError` (an `Error`), `ProbRandom`, `ProbValue`, `ProbTrace`, `ProbModel`, the distributions, `ProbOutcome`, `Posterior` and `Infer`.
A distribution is any class with `Draw(trace : ProbTrace, site : Int)`, plus `Observe(trace : ProbTrace, site : Int, value : T)` if it
can be observed. `Normal`, `Bernoulli` and the others follow it; `programs/regression/prob_model_syntax_test.obs` has a user-written
`Skewed` that wraps `Bernoulli`. Constructors validate: a probability outside 0 to 1, a non-positive spread, NaN or an infinity raises
`ProbError`, as does a parameter past what can be computed with (`Uniform` and `Normal` beyond 1e300, an `Exponential` rate
outside 1e-300 to 1e300, a `Beta` shape outside 1e-12 to 1e9, a `UniformInt` range too wide to count), naming the class and the value (`prob_errors_test`, 28 cases).
Log likelihoods are added exactly (an expansion sum), and `Normal` and `Exponential` observations are scored with what
rounding leaves off, so one term common to every run, however large, leaves what tells them apart. A run whose
likelihood is above 0 but too small for even its logarithm to be a `Float` weighs nothing; if no run can be weighed
against it, inference raises a `ProbError` rather than report a posterior.

A `Poisson` observation scores the logarithm of its rate as two `Float`s (about 28 digits), times the count in two halves,
so two rates one unit apart in their last place stay apart at any count; the logarithm of the factorial is the same for both
and cancels. Enumeration carries each path's probability as a logarithm, and `Probability`, `ProbabilityBetween`,
`Outcomes` and `Quantile` add the paths of a result through their logarithms where each is below 1e-290, so outcomes whose
paths are each less likely than the smallest `Float` still get their share; `ProbOutcome->GetLogProbability` gives it
as a logarithm, which holds what the `Float` cannot, as do `Posterior->LogProbability` and `LogProbabilityBetween`. `Mean` adds each result times its probability exactly, whatever their sizes (a
result of 1e300 on a path of 1e-620 adds 1e-320, and huge results of opposite signs cancel to what is beside them), each term
kept as a `Float` times a power of two in a sum for its own band of 512 powers of two, and `Variance` and `StdDev` measure
every result's distance from the most probable one and from the mean at that distance's own scale, so a result a hundred orders
of magnitude from the others, or a few of the smallest `Float`s apart, is neither lost nor rounded away; `Posterior->LogVariance` and
`LogStdDev` give a variance or deviation far outside what a `Float` holds. `Normal->LogProb` measures a
difference past the largest `Float` in quarters. `Poisson->LogProbParts` and `Normal->LogProbParts` return the log
probability as two `Float`s, a high part and what it leaves, where one `Float` has gaps wider than what one unit in the
last place of a rate or mean changes (at a count of 9e18, 65,536 against 1,462); for `Poisson` the logarithm of the count's
factorial is a `Float`, the same for every rate, so the difference of two rates' pairs is exact.

Int and Float results in one posterior are different results, even where they are the same number (the Int
2^53 + 1 is not the Float 2^53, and the Int 3 is not the Float 3.0): `Outcomes` lists both, `Probability(Int)` asks for the
Ints only, and `ProbabilityBetween` counts either by its exact value. Every numeric summary compares and subtracts an Int and a
Float exactly, without rounding the Int to a Float first, so `Variance` of 2^53 + 1 and the Float 2^53 at a half each is 0.25 and not 0
(`Min`, `Max`, `Quantile`, `Mean`, `Variance`, `StdDev` and `LogVariance`; `prob_mixed_numeric_test`, 120 random posteriors against
`Fraction`s). A `Probability(Int)` asked of a posterior whose possible results are all Floats is a `ProbError`, as for a `String`
one; a result that was ruled out does not count toward that, as it does not count toward `Outcomes` or any summary.

A result that is not a number (a model that returns NaN) is handled once for every accessor: where one that can happen exists, `Min`,
`Max`, `Quantile` (at every level, the ends too), `Mean`, `Variance`, `StdDev` and `LogVariance` are NaN, as the mean and variance
were; `Outcomes` and `Mode` list it as a result of its own; `ProbabilityBetween` puts it in no range, and its ends cannot be NaN
(`ProbError`). A NaN that was ruled out is no result. Where an order is needed (`Quantile` of a posterior without NaN) the order is total.

A `Binomial` makes its table of probabilities once for each `n` and `p` and keeps the last four, so a model that makes it again
for every path of an enumeration does not make it again (enumerating one `Binomial(5000, 0.5)` draw went from 2.4 s to 0.3 s,
and 100000 counts from a quarter of an hour to a second or so). The logarithm of a likely outcome keeps what 1 - p rounds off
(`Bernoulli(1e-20)` false is -1e-20, a `Binomial` of 10 trials and 1e-20 has -1e-19 for none, a `Categorical` of 1 and 1e-20
has -1e-20 for the first), and `ProbRandom->NextInt(n)` and `ProbTrace->ChooseUniform` refuse n below 1. `ChooseLog` checks what
`Choose` checks (no negative, NaN or infinite probability, a logarithm that is NaN or +infinity, at least one outcome that can
happen) in sampling and enumeration alike, and an outcome whose logarithm is negative infinity is never chosen.

Precision has limits: parameters and values are 64-bit `Float`s, so a difference lost before a distribution sees it
(as in `Normal(1.0e10 + 1.0e-10, 1.0)`) is gone; sampling draws have 32 bits, so an outcome rarer than about 1 in
4,000,000,000 is not drawn by `importance` or `rejection` (`enumerate` follows it); and `Quantile` adds the
probabilities exactly and counts a level as passed only by more than the rounding they carry (a few units in the last place of
each, per unit of its logarithm: about 5e-15 of the sum for results of a few outcomes) and a half unit in the last place of the
level, which is a `Float`, with every probability taken times 2^1000 so that paths that are each below the smallest `Float`
still add up (a result of four paths of 2e-324 has a probability and a quantile at it; `Mean` adds terms the same
way, and `Outcomes` puts results of a few of the smallest `Float`s, which round alike, in order of their logarithms): a level 1e-13 above a cumulative probability gives the next result, one a few units above it does not
(`prob_quantile_exact_test`: 240 random distributions of whole-number weights, with equal results, against the integer
quotient). A `Float` result is the nearest `Float`: a probability or variance
below 5e-324 reads 0, as any underflow does, and the logarithm accessors above are how to read it. The one logarithm no
accessor holds is a `Normal` density's that rounds past the largest `Float` (1.7976931348623157e308 and half a unit in its
last place: z = 1.8961503816e154 deviations out, whatever the standard deviation), whose exponent is past that of both
parts of a pair; `LogProb` and `LogProbParts` give negative infinity there, and the nearest `Float` below it (decided on the
whole sum in pairs, so only a logarithm within 1e-28 of that point could be misjudged; `prob_normal_range_test`, 181 cases,
generated by `gen_prob_normal_range.py` from mpmath), and an `observe` of it that cannot be compared with another run
raises a `ProbError`. No other distribution has such a cutoff: the logarithm of every other one is a few hundred
(`Bernoulli`, `Categorical`, `UniformInt`, `Binomial`), a few times 1e20 at most (`Poisson`), or the product of a rate
and a value, which overflows exactly where it does (`Exponential`).

Log weights are carried as exact sums (in units of 2^64), so what a sum of observations does to a path never overflows
and never needs a stand-in: where the log weight of a path, from the likeliest path's, is below what a `Float` holds
(-1.8e308) or below -2^64, the exact sum is kept. `Outcomes()` and `Mode()` put results in the exact order, including
results whose logarithms are the same `Float` there and results whose logarithms are no `Float`, which come last with
probability 0. A result's logarithm that is no `Float` is not negative infinity (that is a probability of 0) and not
a clamp: `LogProbability`, `LogProbabilityBetween`, `ProbOutcome->GetLogProbability()` raise `ProbError` for it, and so
does `GetLogEvidence()` where the observations together weigh below -1.8e308 (`GetEvidence()` is 0). A run left out
because one observation's density is below e to the -1.8e308 (`Beyond`) is weightless only beside runs whose own log
weights are `Float`s, and `infer` raises `ProbError` where any run's is not. Every other constant in the library
(1e-290 and 1e280 where weights are rescaled, 1e290 and 1e-300 where results are summed, 1e300 on parameters) scales or
bounds numbers and never stands in for a log weight; the stand-in that did, -1e308, is gone.
(`prob_log_weights_test`, generated by `gen_prob_log_weights.py` from mpmath: 140 random models, each enumerated and
sampled.)

## Diagnostics

Each message is pinned by a `bad_model_*` test with its line and column and `# EXPECT_ERROR_COUNT: 1`, except one that checks an
error in a body is reported once. They are: a model with no result type, a result type that is not Bool, Int, Float or String
(a name, and a name followed by `[`), an unclosed body, `sample` or `observe` outside a model, `sample` with no distribution,
`observe` of a literal, `infer` with no `using`, an unknown method, a wrong number of settings for `importance` or `enumerate`, an error inside the body, and a
parameter or variable called `sample` or `observe`. A malformed `infer`, `sample` or `observe` is reported in every place an expression goes
(before `??`, `->`, `[`, an operator, in a lambda, at the end of the file), and never ends the compiler.
After a malformed header the parser skips the body, so one mistake gives one message and not a cascade.

## In the editor and the debugger

* **Debugger.** The compiler gives the glue it writes (the `Model` function and the lambda handed to `ProbModel`) no line, so a
  breakpoint on a model's header stops once per run, at the entry of the model, and a step never lands in generated code: step in on an `infer`
  goes to the first line of the model's body, step out of the body comes back to the caller, and the generated frames are left out
  of the stack. A lambda written in a model's body is the program's, and has its lines. The
  locals the lowering adds (`prob$trace`, `prob$t`) and the compiler's other generated names (`agent$...`, the `#` temporaries)
  are not listed, and are unknown to `evaluate`, `setVariable` and the `obd` commands; a name of the program such as `prob__total` is. A `Bool` is shown as `true` or `false` with the type `Bool`, in models and everywhere else: a `-debug` image
  records the type of a `Bool` local (`BOOL_PARM_MARK` in `core/shared/sys.h`; without `-debug` the image is unchanged), so the
  compiler, `obr` and `obd` have to be the same build.
* **Completion.** At the top of a file, and in the braces of a `bundle`, `model`, `agent`, `class` and the other declarations are offered; in a class body `function`,
  `method` and `New`. The words come from the text, since the word being typed is not yet a program.
* **Formatter.** `observe (x + 1.0) ~ Normal(0.0, 1.0);` keeps the space after `observe`, which the parser does not need but a
  reader does: `observe(x + 1.0)` reads as a call. A model is the only place `observe` is a word, so the formatter reads the space as written.

## Non-goals, and what would come next

* **No MCMC or variational inference.** Importance and rejection are weak when the observation is unlikely under the prior; the effective
  sample size says so. Metropolis-Hastings over a trace is the natural next step, and the site numbering exists to support it.
* **No nested models.** A `sample` from another model's posterior needs site names qualified by path.
* **Purity is not checked.** A model runs thousands of times; I/O or changes to shared state in the body repeat that often. The compiler
  cannot see this, and the guide says so.
* **Enumeration is discrete only**, and exponential in the number of choices; `enumerate(max_runs)` caps it.
* **Not a probabilistic-agent construct.** Sampling an LLM N times and voting is a use of `ProbModel`, not part of this design.

## Tests

| test | covers |
|---|---|
| `prob_random_test` | the stream, against an independent port |
| `prob_numerics_test` | extreme weights and parameters, outcomes that cannot happen, tails, settings by name |
| `prob_limits_test` | rates one unit apart at counts to 9e18, a difference past the largest `Float`, results the smallest `Float`s apart, a mean that cancels beside a tiny result, paths below the smallest `Float` |
| `prob_mean_exact_test` | `Mean` and `LogVariance` of results from 5e-324 to 1.8e308, of either sign, and Ints, on paths from 1 down to 1e-1000, some in cancelling pairs: 300 random models, 60 hand-made posteriors and fixed cases (infinite, undefined, ruled out, one path, 2^62) against `Fraction`s (generated by `gen_prob_mean_exact.py`) |
| `prob_rare_paths_test` | results made of paths that are each below the smallest `Float`: 150 random models (4,000 paths) against `Fraction`s, the probability, logarithm, mean and `Quantile` at each cumulative probability, between two, near 0 and 1, monotone in the level, and sampled posteriors (generated by `gen_prob_rare_paths.py`) |
| `prob_quantile_exact_test` | `Quantile` at, a hair above and a hair below each cumulative probability of 240 random exact distributions (with equal results, tiny and huge weights), of 1000 equally weighted draws and of an importance posterior |
| `prob_log_weights_test` | 140 random models whose observations each weigh a `Float` and together weigh more than one holds: the order, probabilities, logarithms, evidence, mean and variance against mpmath, enumerated and sampled (generated by `gen_prob_log_weights.py`) |
| `prob_normal_range_test` | the logarithm of a Normal density over 181 values from 1e150 to 2e154 deviations out and at both sides of the point where it rounds past the largest `Float`, against mpmath (generated by `gen_prob_normal_range.py`) |
| `prob_runtime_limits_test` | a run that never ends stopped in sampling, rejection and enumeration, `ChooseLog` and `Choose` in both modes, `NextInt(0)`, a Nil `String` result, `Probability(Int)` beside a ruled-out `String`, log-densities near 1, the table of a `Binomial(100000, 0.5)` enumerated, the evidence of rejection |
| `prob_mixed_numeric_test` | Int and Float results together near 2^53 to 2^62, and results that are NaN, against `Fraction`s (generated by `gen_prob_mixed_numeric.py`) |
| `prob_enumerate_test` | exact posteriors, to 1e-9 |
| `prob_sampling_test` | importance and rejection against exact answers, within tolerances taken from the standard error |
| `prob_errors_test` | constructor validation, trace misuse |
| `prob_model_syntax_test` | every construct, parenthesized observed values, user distributions, loops, early `return` |
| `prob_model_bundle_test` | models inside a `bundle` and next to other classes |
| `bad_model_*` (39) | the diagnostics above |
| `model_shadowed_names_test`, `model_shadowed_classes_test` | `infer` and `sample` beside variables, parameters, fields, methods and classes of the same names |
| `model_words_as_names_test` | the words of `model`, `infer` and `agent` as ordinary names |
| `test_editor_grammars.py` | the VS Code and Sublime grammars highlight the four words |

Example: `programs/deploy/probabilistic_53.obs`.
