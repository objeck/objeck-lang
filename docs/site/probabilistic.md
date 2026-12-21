# Probabilistic programs

A `model` is a function that makes random choices and says what it saw. `infer` runs it many times and reports what the choices were likely to have been, given what was seen. The model says how the world could produce the data; the runtime works backwards from it. Each program below was compiled and run with v{{version}}; the output shown is what it printed. None needs a key or a network.

## A model and a question

The grass is wet. Either it rained, or the sprinkler ran, and the sprinkler runs less often when it rained. `sample` makes a random choice, `observe` states what was seen, and `return` says what to report.

{{example:model}}

`enumerate()` follows every combination of choices and is exact: 0.2 / 0.52. `importance(20000, 7)` runs the model 20,000 times with the seed 7, and lands within a tenth of a percent. Both calls return a `Posterior`, which answers `Probability`, `Mean`, `Quantile`, `Outcomes` and more.

## The syntax

```objeck
model Name(parameters) ~ Result { statements }       # a declaration, where a class could be
x := sample Dist(arguments);                         # inside a model only
observe condition;                                   # inside a model only
observe value ~ Dist(arguments);                     # inside a model only
infer Name(arguments) using method(settings)         # an expression, anywhere
```

- `Result` is `Bool`, `Int`, `Float` or `String`: the types a `Posterior` can count.
- `method` is `enumerate()`, `enumerate(max_runs)`, `importance(samples, seed)` or `rejection(samples, seed)`. There is no default, because they answer different questions and a silent default would hide which one was used.
- The body is ordinary Objeck: `if`, loops, calls, `return` from inside a loop, your own classes. It runs thousands of times, so keep it free of side effects. The compiler cannot check that.

## Four words that are words only where they mean something

`model`, `sample`, `observe` and `infer` are contextual. Everywhere else they are ordinary names, so no existing program changes meaning, and a program that uses none of the syntax compiles to the same `.obe` as before (the regression suite was compiled with the old and the new compiler to check).

| word | a keyword | a name |
|---|---|---|
| `model` | at a declaration: `model Name (`, `model Name ~`, `model Name {` | anywhere else |
| `infer` | before an identifier | anywhere else |
| `sample` | inside a model body | anywhere else |
| `observe` | inside a model body | anywhere else |

`observe (x + 1.0) ~ Normal(m, s);` is read as a value and not as the start of a function type, by looking past the matching parenthesis for the `~`.

## What a model becomes

The parser rewrites a model to a class, the way an `agent` declaration is written to one:

```objeck
model Coin(p : Float) ~ Bool { ... }

class Coin {
  function : public : Run(prob$trace : System.AI.ProbTrace, p : Float) ~ Bool { ... }
  function : public : Model(p : Float) ~ System.AI.ProbModel {
    return System.AI.ProbModel->New("Coin", \(System.AI.ProbTrace) ~ System.AI.ProbValue : (prob$t) => {
      return System.AI.ProbValue->Of(Coin->Run(prob$t, p));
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

- **Sites.** `site` is a number the parser gives each `sample` and `observe` in source order, per model. It labels where a choice came from, and the trace records it with the value. A site in a loop is one site hit many times, and every visit is its own choice, taken in order.
- **Errors where you wrote them.** The body, the parameter list and the expressions in `sample` and `observe` are read in place, so a type error or a misspelled variable in a model is reported at the line and column of your text, not of the generated class.
- **Hygiene.** The names the lowering adds (`prob$trace`, `prob$t`) have a `$` inside, which no program can write, so a model, its parameters and its locals may be called anything, `prob__total` included.

Because the syntax is a convenience over a library, a model can also be built without it: `ProbModel->New(name, function)` takes a function of a `ProbTrace`. Use that to build a model from data at run time, which a `model` declaration, being fixed text, cannot.

## What `observe` means

A run of a model is a path: the `(value, probability)` of each `sample`, ended by the `return`. The program's meaning is the distribution over returns, weighted by how well each path explains what `observe` saw.

- `observe cond;` gives a path weight 1 if `cond` holds and 0 if not.
- `observe v ~ Dist(args);` multiplies a path's weight by the probability of `v` under `Dist` (the density, for a continuous distribution). This is how data enters a model.

Two readings of a thermostat, each off by about 2 degrees, in a room that could have been anywhere near 20:

{{example:prob_data}}

The exact answer for this model is a mean of 22.5 and a spread of 1.36, which the sampler finds. `GetEffectiveSampleSize` says how many independent samples the weighted runs are worth: far below the number of runs means the observations were unlikely under the model, and few runs carry the answer.

## Three ways to infer

| method | what it does | use it when |
|---|---|---|
| `enumerate()` | follows every combination of choices; the answer is exact | every `sample` is discrete (`Bernoulli`, `Categorical`, `UniformInt`, `Binomial`) and the paths are few. `enumerate(n)` stops with an error beyond `n` runs |
| `importance(samples, seed)` | draws every `sample` from its own distribution and weighs each run by how likely its observations were | anything: continuous values, observed data, many choices |
| `rejection(samples, seed)` | keeps `samples` runs in which every `observe cond;` held | the condition is not rare. It cannot weigh by `observe v ~ Dist` |

The same question three ways:

{{example:prob_methods}}

`enumerate` is exact and sees all 36 outcomes of two dice; the sampled answers differ from it by the noise a sample of that size has. Each method refuses a question it cannot answer, and the refusal is an error, never a wrong posterior:

| mistake | what happens |
|---|---|
| `enumerate` over a `Normal` or any other continuous draw | `ProbError`: a continuous or unbounded draw cannot be enumerated, use importance or rejection sampling |
| `rejection` with `observe v ~ Dist` | `ProbError`: rejection sampling cannot weigh a run by an observed value, use importance sampling or observe a condition |
| `rejection` with a condition that almost never holds | `ProbError` after `samples * 1000` attempts, saying how many of the runs wanted were accepted |
| `importance` where no run can be weighed | `ProbError`, not a posterior |

## Same seed, same answer

A sampling method draws from a seeded MRG32k3a stream (L'Ecuyer), started through six steps of MINSTD so nearby seeds are not correlated. It is integer arithmetic and one division to the unit interval, so the same seed gives the same stream on every platform, in the interpreter and in the JIT. What is computed from the stream goes through the platform's own `log`, `cos` and `exp`, so two platforms can differ in the last digits of a posterior, which is why the samples above round before they print.

## Distributions

| class | arguments | draws | `enumerate` |
|---|---|---|---|
| `Bernoulli(p)` | chance of `true` | `Bool` | yes |
| `Categorical(weights)` | a `Float[]`, normalized for you | `Int`, the index | yes |
| `UniformInt(low, high)` | both included | `Int` | yes |
| `Binomial(n, p)` | trials up to 100,000 | `Int` | yes |
| `Poisson(rate)` | above 0, at most 700 | `Int` | no |
| `Uniform(low, high)` | `high` above `low` | `Float` | no |
| `Normal(mean, sd)` | `sd` above 0 | `Float` | no |
| `Exponential(rate)` | from 1e-300 to 1e300 | `Float` | no |
| `Beta(a, b)` | both from 1e-12 to 1e9 | `Float` | no |

A distribution is any class with `Draw(trace : ProbTrace, site : Int)`, and one that also has `Observe(trace, site, value)` can follow `~` in an `observe`, so your own class, or one that wraps a library distribution, works as well. Arguments are checked when the distribution is made: a probability outside 0 to 1, a spread that is not above 0, NaN or an infinity raises `ProbError` naming the class and the value.

## Limits

- **No MCMC or variational inference.** Importance and rejection are weak when the observation is unlikely under the prior, and the effective sample size says so. Metropolis-Hastings over a trace is the natural next step, and the numbering of sites exists to support it.
- **No nested models.** A `sample` from another model's posterior would need site names qualified by path.
- **Purity is not checked.** I/O or a change to shared state in a body repeats as often as the model runs.
- **Enumeration is discrete only**, and exponential in the number of choices.
- **Precision.** Parameters and values are 64-bit `Float`s, and a sampling draw has 32 bits, so an outcome rarer than about 1 in 4,000,000,000 is not drawn by `importance` or `rejection` (`enumerate` follows it).
- **Not a probabilistic-agent construct.** Sampling an LLM many times and voting is a use of `ProbModel`, not part of this syntax.

## Reference

- [Probabilistic programs in the AI reference](../AI.md#probabilistic-programs-systemai): the distributions, every `Posterior` call and the compile errors
- [Language reference](../FEATURES.md#probabilistic-models): the rules in one place
- [Design note](../design/PROBABILISTIC_SYNTAX.md): the full design, the diagnostics and the tests behind each claim above
- [`probabilistic_53.obs`](../../programs/deploy/probabilistic_53.obs): a longer example with a coin of unknown bias
- [Libraries](../web/libraries.html): `ai` holds `System.AI`, built with `-lib ai,gen_collect`
