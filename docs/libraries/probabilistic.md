# Probabilistic programs

**In plain words:** You describe how a thing happens by chance, say what you saw, and the computer works out the likely causes. New to Objeck? [Start here](../GETTING_STARTED.md).

**Needs Objeck v2026.12.1 or later.** `model`, `sample`, `observe` and `infer` are new in that release; an
older `obc` does not compile these programs.

Answer "what probably happened?" by writing how things happen. Describe the random choices in a `model`, state what you saw with `observe`, and `infer` tells you how likely each result is. The syntax is built into the language.

| | |
|---|---|
| `use` | `System.AI` |
| Compile with | `-lib ai,gen_collect` |
| Needs | nothing |

## Example

Two questions: did it rain, given that the grass is wet, and how biased is a coin that landed heads 7 times in 10? The program is [`probabilistic.obs`](../../programs/examples/libraries/probabilistic.obs):

```ruby
use System.AI;

# The grass is wet: it rained, or the sprinkler ran. Did it rain?
model Rain(p_rain : Float) ~ Bool {
  # 'sample' makes a random choice
  rain := sample Bernoulli(p_rain);
  # the sprinkler is rarely on when it rains
  chance := 0.4;
  if(rain) {
    chance := 0.01;
  };
  sprinkler := sample Bernoulli(chance);
  # 'observe' says what you saw: runs where the grass stayed dry are discarded
  observe rain | sprinkler;
  return rain;
}

# A coin of unknown bias lands heads 'heads' times in 'flips'. What is the bias?
model Bias(heads : Int, flips : Int) ~ Float {
  # before any flip, every bias from 0 to 1 is as likely as any other
  bias := sample Beta(1.0, 1.0);
  # each flip seen makes the biases that explain it more likely
  each(i : flips) {
    observe i < heads ~ Bernoulli(bias);
  };
  return bias;
}

class RainAndCoins {
  function : Main(args : String[]) ~ Nil {
    # try every combination of choices: exact, for small models with few values
    exact := infer Rain(0.2) using enumerate();
    "P(rain | wet grass) = {$(exact->Probability(true)):.3}"->PrintLine();

    # a continuous choice cannot be enumerated: run 50,000 times with seed 7
    bias := infer Bias(7, 10) using importance(50000, 7);
    # the answer is a distribution, so ask it for a mean and a range
    "bias mean {$(bias->Mean()):.2}, 90% between {$(bias->Quantile(0.05)):.2} and {$(bias->Quantile(0.95)):.2}"->PrintLine();
  }
}
```

```text
$ obc -src probabilistic.obs -lib ai,gen_collect
$ obr probabilistic.obe
P(rain | wet grass) = 0.385
bias mean 0.67, 90% between 0.43 and 0.87
```

Wet grass makes rain 38.5% likely, up from the 20% you started with. The coin is probably biased towards heads, but ten flips leave a wide range.

How it works:

- A `model` is a function that runs many times with different choices.
- `sample` draws from a distribution; `observe` rules out, or down-weights, runs that disagree with what you saw.
- `infer` returns a `Posterior`: the distribution of the model's result.

`model`, `sample`, `observe` and `infer` are only keywords in these positions, so existing programs that use them as names still compile.

## Choose how to infer

```ruby
use System.AI;

# two dice; all we are told is that they add up to at least 10. What was the first?
model FirstDie() ~ Int {
  first := sample UniformInt(1, 6);
  second := sample UniformInt(1, 6);
  observe first + second >= 10;
  return first;
}

class ThreeWays {
  function : Main(args : String[]) ~ Nil {
    # exact: every one of the 36 rolls
    Show("enumerate ", infer FirstDie() using enumerate());
    # sampled: 20,000 runs, each weighted by the observations
    Show("importance", infer FirstDie() using importance(20000, 1));
    # sampled: keep only the runs where the observation held
    Show("rejection ", infer FirstDie() using rejection(20000, 1));
  }

  function : Show(name : String, result : Posterior) ~ Nil {
    "{$name}  P(six) = {$(result->Probability(6)):.2}  mean = {$(result->Mean()):.1}"->PrintLine();
  }
}
```

```text
$ obc -src methods.obs -lib ai,gen_collect
$ obr methods.obe
enumerate   P(six) = 0.50  mean = 5.3
importance  P(six) = 0.50  mean = 5.3
rejection   P(six) = 0.50  mean = 5.3
```

| Method | Use it when |
|---|---|
| `enumerate()` | the choices are few and discrete: the answer is exact |
| `importance(runs, seed)` | choices are continuous or many; the general choice |
| `rejection(runs, seed)` | you want plain sampling and the condition is not too rare |

The sampled methods are seeded, so a run repeats.

## Sample your own distribution

```ruby
use System.AI;

# your own distribution: a die that lands on six half of the time.
# Any class with Draw and Observe can be sampled
class LoadedDie {
  @weights : Float[];

  New() {
    @weights := [0.1, 0.1, 0.1, 0.1, 0.1, 0.5];
  }

  # make the random choice (Choose returns 0 to 5)
  method : public : Draw(trace : ProbTrace, site : Int) ~ Int {
    return trace->Choose(site, @weights) + 1;
  }

  # weigh a run by how likely the value you saw was
  method : public : Observe(trace : ProbTrace, site : Int, value : Int) ~ Nil {
    trace->Score(@weights[value - 1]->Log());
  }
}

model Roll() ~ Int {
  face := sample LoadedDie();
  observe face > 3;
  return face;
}

class OwnDistribution {
  function : Main(args : String[]) ~ Nil {
    result := infer Roll() using enumerate();
    "P(six | more than three) = {$(result->Probability(6)):.3}"->PrintLine();
  }
}
```

```text
$ obc -src die.obs -lib ai,gen_collect
$ obr die.obe
P(six | more than three) = 0.714
```

## Main classes

| Class | What you do with it |
|---|---|
| `Bernoulli`, `Categorical`, `UniformInt`, `Binomial`, `Poisson` | make discrete choices |
| `Uniform`, `Normal`, `Exponential`, `Beta` | make continuous choices |
| `Posterior` | ask the result: `Probability`, `Mean`, `Variance`, `Quantile` |
| `ProbTrace` | write a distribution of your own: `Choose`, `Score` |
| `ProbError` | the error raised for a question that has no answer |

## More

- [Language reference](../FEATURES.md#probabilistic-models) and [AI guide](../AI.md#probabilistic-programs-systemai)
- A longer program: [`probabilistic_53.obs`](../../programs/deploy/probabilistic_53.obs), which ships with a release
- [API reference](https://www.objeck.org/api/latest/)
- Source: [`ai_prob.obs`](../../core/compiler/lib_src/ai_prob.obs)
