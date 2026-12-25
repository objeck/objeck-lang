#!/usr/bin/env python3
"""Writes prob_rare_paths_test.obs: models whose results are made of paths that are each too small to be a
Float and together are not, with the probabilities, cumulative probabilities and means that exact rational
arithmetic gives.

    python gen_prob_rare_paths.py            write the test
    python gen_prob_rare_paths.py --check    exit 1 when the committed file is not what this makes

Each model draws a path from a Categorical (a weight of 1, or a rare one from 1e-5 to 1e-300), weighs the path
by 0 to 2 observations of a Bernoulli of 1e-100 to 1e-300, and returns one of a few Ints, so that equal results
come from many paths. The probability of a result is the sum of its paths' weights times their observations,
over the sum of all of them, as a Fraction of the Floats themselves, rounded once to a Float (a Fraction
converts with correct rounding, to the smallest Floats too). A case in which two cumulative probabilities
are too close for the rounding in the weights to tell apart, or a level falls within it of one, is not used.
"""
import math
import os
import random
import sys
from fractions import Fraction

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "prob_rare_paths_test.obs")
CASES = 150
SMALLEST = 5e-324


def lit(x):
    r = repr(float(x))
    if "e" not in r:
        return r
    m, e = r.split("e")
    return (m if "." in m else m + ".0") + "e" + str(int(e))


def float_of(fr):
    return float(fr)


def build_rare_case(rng):
    """one path of weight 1, and 22 to 60 rare ones of one result that are each below the smallest Float and
    together a few of it, and some of another result that are each rare and not so small"""
    common = rng.randint(0, 6)
    group = rng.choice([v for v in range(7) if v != common])
    m = rng.randint(22, 60)
    exponent = rng.uniform(320.0, 322.5)
    paths = [(1.0, [], common)]
    for _ in range(m):
        # the mass of this path is 10^-(exponent) / m, give or take, as a weight times an observation
        digits = exponent + math.log10(m) - math.log10(rng.uniform(0.6, 1.4))
        b = rng.uniform(100, 250)
        a = digits - b
        paths.append((float(10 ** -a), [float(10 ** -b)], group))
    other = rng.choice([v for v in range(7) if v not in (common, group)])
    for _ in range(rng.randint(0, 5)):
        paths.append((float(10 ** -rng.uniform(5, 60)), [float(10 ** -rng.uniform(100, 200))], other))
    return paths


def build_case(rng):
    k = rng.randint(3, 9)
    paths = []
    commons = 0
    for _ in range(k):
        if commons < 2 and rng.random() < 0.25:
            w = 1.0
            commons += 1
        else:
            w = float(10 ** (-rng.uniform(5, 300)))
        obs = [float(10 ** (-rng.uniform(100, 300))) for _ in range(rng.choice([0, 0, 1, 1, 2]))]
        value = rng.randint(0, 6)
        paths.append((w, obs, value))
    if commons == 0:
        paths[0] = (1.0, paths[0][1], paths[0][2])
    return paths


def reference(paths):
    total_w = sum(Fraction(w) for w, _, _ in paths)
    mass = {}
    order = []
    for w, obs, v in paths:
        m = Fraction(w) / total_w
        for o in obs:
            m *= Fraction(o)
        mass[v] = mass.get(v, Fraction(0)) + m
    values = sorted(mass)
    z = sum(mass.values())
    probs = [mass[v] / z for v in values]
    cums = []
    run = Fraction(0)
    for p in probs:
        run += p
        cums.append(run)
    return values, probs, cums


def acceptable(values, probs, cums):
    """False where a result has no probability to speak of: it has no path, or none that is not 0 exactly."""
    return all(p > 0 for p in probs)


def levels_for(values, probs, cums):
    """(level, expected value) pairs, and the levels in order for the monotone ladder."""
    checks = []
    n = len(values)
    tails = [1 - c for c in cums]
    for i, c in enumerate(cums):
        q = float_of(c)
        prev = cums[i - 1] if i else Fraction(0)
        # a level at the cumulative probability of a result is that result, if the one before is clearly
        # below it: further than the rounding in the weights (a millionth) and than a few of the smallest Floats
        if 0 < q < 1 and c - prev > c * Fraction(1, 10 ** 6) and c - prev > Fraction(4, 10 ** 323):
            checks.append((q, values[i]))
        if i + 1 < n:
            mid = (c + cums[i + 1]) / 2
            q = float_of(mid)
            if 0 < q < 1 and Fraction(q) - c > Fraction(4, 10 ** 323) and Fraction(q) - c > c * Fraction(1, 10 ** 6) \
                    and cums[i + 1] - Fraction(q) > Fraction(4, 10 ** 323):
                checks.append((q, values[i + 1]))
    # levels near 1: the result with no more than 1 - q above it
    for q in (1.0 - 2.0 ** -53, 1.0 - 2.0 ** -52, 1.0 - 2.0 ** -50, 1.0 - 1e-12, 1.0 - 1e-9, 0.75, 0.999):
        limit = 1 - Fraction(q)
        ok = True
        want = None
        for i in range(n):
            t = tails[i]
            if abs(t - limit) <= Fraction(1, 10 ** 16) + limit / 10 ** 6:
                ok = False
            if want is None and t <= limit:
                want = values[i]
        if ok and want is not None:
            checks.append((q, want))
    # levels near 0 (a level at the smallest Float is a rounding of anything from half of it)
    for q in (5e-324, 1e-323, 1e-310, 1e-300, 1e-200, 1e-100, 1e-20, 1e-5, 0.25, 0.5):
        want = None
        ok = True
        for i, c in enumerate(cums):
            zone = max(Fraction(q) * Fraction(1, 10 ** 6), Fraction(3, 2 * 10 ** 323))
            if abs(c - Fraction(q)) <= zone:
                ok = False
            if want is None and c >= Fraction(q):
                want = values[i]
        if ok and want is not None:
            checks.append((q, want))
    return checks


def build():
    rng = random.Random(20261222)
    cases = []
    while len(cases) < CASES:
        paths = build_rare_case(rng) if len(cases) % 5 < 3 else build_case(rng)
        values, probs, cums = reference(paths)
        if len(values) < 2 or not acceptable(values, probs, cums):
            continue
        cases.append((paths, values, probs, cums))

    # means that only the rare paths decide: results 0 and 1, 1 from rare paths each below the smallest Float
    models = []
    calls = []
    functions = []
    stats = {"levels": 0, "paths": 0, "subnormal": 0, "merged": 0}
    for n, (paths, values, probs, cums) in enumerate(cases):
        lines = ["model R%d() ~ Int {" % n, "\tw := Float->New[%d];" % len(paths)]
        for i, (w, obs, v) in enumerate(paths):
            lines.append("\tw[%d] := %s;" % (i, lit(w)))
        lines.append("\ti := sample Categorical(w);")
        for i, (w, obs, v) in enumerate(paths):
            body = "".join("observe true ~ Bernoulli(%s); " % lit(o) for o in obs)
            lines.append("\tif(i = %d) { %sreturn %d; };" % (i, body, v))
        lines += ["\treturn 0;", "}", ""]
        models.append("\n".join(lines))

        checks = levels_for(values, probs, cums)
        # and the levels either side of a half, where the answer comes from one end and then the other, and
        # of 1, where one more of the last place is a 1 - q of the next size
        ladder = sorted(set([q for q, _ in checks] + [0.4999999999999999, 0.49999999999999994, 0.5, 0.5000000000000001,
                            0.5000000000000002, 0.5000000000000004, 0.9999999999999999, 0.9999999999999998, 0.9999999999999996,
                            5e-324, 1e-323, 1e-310, 1e-200, 0.1, 0.3, 0.7, 0.9]))
        stats["levels"] += len(checks)
        stats["paths"] += len(paths)
        stats["subnormal"] += sum(1 for c in cums if 0 < float_of(c) < 2.3e-308)
        stats["merged"] += len(paths) - len(values)
        mean = sum(Fraction(v) * p for v, p in zip(values, probs))
        arr = lambda xs, f: "[" + ", ".join(f(x) for x in xs) + "]"
        functions.append(
            "\tfunction : Case%d() ~ Nil {\n"
            "\t\tp := infer R%d() using enumerate();\n"
            "\t\tResults(\"R%d\", p, %s, %s, %s, %s);\n"
            "\t\tLevels(\"R%d\", p, %s, %s);\n"
            "\t\tLadder(\"R%d\", p, %s);\n"
            "\t}\n"
            % (
                n, n, n,
                arr(values, str),
                arr(probs, lambda x: lit(float_of(x))),
                arr(probs, lambda x: lit(math.log(x.numerator) - math.log(x.denominator))),
                lit(float_of(mean)),
                n,
                arr([q for q, _ in checks], lit),
                arr([v for _, v in checks], str),
                n,
                arr(ladder, lit),
            )
        )
        calls.append("\t\tCase%d();" % n)

    head = HEADER % (len(cases), stats["paths"], stats["levels"], stats["subnormal"])
    return head + "\n".join(calls) + "\n" + MIDDLE + "\n".join(functions) + TAIL + "\n".join(models) + FIXED


HEADER = '''# EXTRA_LIBS: ai
#~
Results made of paths that are each too small to be a Float and together are not. %d random models (%d
paths in all): a Categorical of a path of weight 1 and rare ones from 1e-5 to 1e-300, observations of a
Bernoulli of 1e-100 to 1e-300 on some, and an Int for each path so that equal results come from many. The
probability of each result, its cumulative probability and the mean are the Float nearest the exact
quotient, found with Fractions of the Floats themselves; Quantile at each cumulative probability is that
result, between two of them is the next, near 0 and 1 is the result with no more than 1 - q above it, and
never goes down as the level goes up (%d levels). %d of the cumulative probabilities are subnormal.
Generated by gen_prob_rare_paths.py: do not edit.
~#
use System.AI;

class ProbRarePathsTest {
	@fails : static : Int;

	function : Main(args : String[]) ~ Nil {
		@fails := 0;
		Fixed();
'''

MIDDLE = '''
		if(@fails = 0) {
			"OK"->PrintLine();
		}
		else {
			"FAIL: prob rare paths ({$@fails})"->PrintLine();
			Runtime->Exit(1);
		};
	}

	# the probability of each result (by value, the first element of each), its cumulative probability's
	# Float by the sum of those, and the mean
	function : Results(name : String, p : Posterior, values : Int[], probs : Float[], logs : Float[], mean : Float) ~ Nil {
		each(i : values) {
			got := p->Probability(values[i]);
			want := probs[i];
			Check((got - want)->Abs() <= 1.0e-9 * want + 1.0e-323, "{$name}: probability of {$values[i]}: got {$got}, want {$want}");
			log := p->LogProbability(values[i]);
			Check((log - logs[i])->Abs() <= 1.0e-9 * (1.0 + log->Abs()), "{$name}: log probability of {$values[i]}: got {$log}, want {$logs[i]}");
		};

		got := p->Mean();
		Check((got - mean)->Abs() <= 1.0e-9 * mean->Abs() + 5.0e-324, "{$name}: mean: got {$got}, want {$mean}");
		Check(p->Quantile(1.0) = values[values->Size() - 1]->As(Float), "{$name}: the top");
		Check(p->Quantile(0.0) = values[0]->As(Float), "{$name}: the bottom");
	}

	function : Levels(name : String, p : Posterior, levels : Float[], wanted : Int[]) ~ Nil {
		each(i : levels) {
			got := p->Quantile(levels[i]);
			Check(got = wanted[i]->As(Float), "{$name}: quantile {$levels[i]}: got {$got}, want {$wanted[i]}");
		};
	}

	# the levels from the least up: the quantile never goes down
	function : Ladder(name : String, p : Posterior, levels : Float[]) ~ Nil {
		before := -1.0;
		each(i : levels) {
			got := p->Quantile(levels[i]);
			Check(got >= before, "{$name}: quantile {$levels[i]} is {$got}, after {$before}");
			before := got;
		};
	}

	# the case that was found: four paths each below the smallest Float, a fifth that is all but 1
	function : Fixed() ~ Nil {
		p := infer Rare() using enumerate();
		rare := p->Probability(0);
		Check(rare > 0.0, "Rare: the probability of 0 is a number: {$rare}");
		Check(p->Quantile(rare) = 0.0, "Rare: the quantile at it is 0, not {$p->Quantile(rare)}");
		Check(p->Quantile(rare * 2.0) = 1.0, "Rare: and above twice it is 1");
		Check(p->Quantile(0.5) = 1.0 & p->Quantile(0.9999999999999999) = 1.0, "Rare: the median and the top");
		Check(p->Probability(1) > 0.999, "Rare: 1 is nearly all of it");

		# the mean of results only the rare paths make: every term is below the smallest Float
		m := infer Faint() using enumerate();
		Check(m->Probability(1) > 0.0, "Faint: the probability of 1 is a number");
		Check(m->Mean() > 0.0 & (m->Mean() - m->Probability(1))->Abs() <= 5.0e-324, "Faint: the mean is the probability of 1, not 0: {$m->Mean()} and {$m->Probability(1)}");

		# results that are a Float or two of the smallest, which round alike, and are not: 2.6e-324 and 3.4e-324
		c := infer Close() using enumerate();
		order := c->Outcomes();
		Check(c->Probability(1) = c->Probability(2) & c->Probability(1) > 0.0, "Close: the two round to the same Float");
		Check(order->Get(0)->GetValue()->AsInt() = 0 & order->Get(1)->GetValue()->AsInt() = 2 & order->Get(2)->GetValue()->AsInt() = 1, "Close: the likelier of the two comes first");
		Check(c->Quantile(c->Probability(2)) = 0.0, "Close: and a level that small is reached by 0");

		# sampled: each run of the three that are 38.6 deviations off weighs e to the -745, which is the
		# smallest Float or so, and a hundred of them add up to a number the cumulative probabilities have to see
		each(k : 3) {
			seed := 3 + k;
			sampled := infer Sampled() using importance(400, seed);
			Consistent("Sampled {$seed}", sampled, 4);
		};

		# a posterior made by hand: four weights of 0 whose logarithms say 2.5e-324 each
		values := ProbValue->New[5];
		weights := Float->New[5];
		logs := Float->New[5];
		each(i : 5) {
			values[i] := ProbValue->Of(i < 4 ? 0 : 1);
			weights[i] := 0.0;
			logs[i] := -743.9;
		};
		weights[4] := 1.0;
		logs[4] := 0.0;
		hand := Posterior->New("enumerate", values, weights, logs, 5, 5, 0.0);
		Check(hand->Probability(0) > 0.0, "by hand: the probability of 0 is a number");
		Check(hand->Quantile(hand->Probability(0)) = 0.0, "by hand: the quantile at it is 0");
		Check(hand->Quantile(1.0e-300) = 1.0, "by hand: and above it is 1");
	}

	# the cumulative probability of each result as ProbabilityBetween adds it, and Quantile at it: the
	# result, where the one before is clearly less likely
	function : Consistent(name : String, p : Posterior, results : Int) ~ Nil {
		before := 0.0;
		last := results - 1;
		each(v : last) {
			cumulative := p->ProbabilityBetween(-1.0e300, v->As(Float));
			if(cumulative > 0.0 & cumulative > 1.2 * before & p->Probability(v) > 0.0) {
				got := p->Quantile(cumulative);
				Check(got = v->As(Float), "{$name}: quantile at the probability of up to {$v}, {$cumulative}, is {$got}");
				Check(p->Quantile(cumulative * 1.5) > v->As(Float), "{$name}: and 1.5 times it is above");
			};
			before := cumulative;
		};
	}

	function : Check(ok : Bool, what : String) ~ Nil {
		if(<>ok) {
			"FAIL {$what}"->PrintLine();
			@fails += 1;
		};
	}

'''

TAIL = '''}

'''

FIXED = '''
model Rare() ~ Int {
	w := Float->New[5];
	w[0] := 1.0e-200; w[1] := 1.0e-200; w[2] := 1.0e-200; w[3] := 1.0e-200; w[4] := 1.0;
	i := sample Categorical(w);
	if(i < 4) {
		observe true ~ Bernoulli(2.0e-124);
		return 0;
	};
	return 1;
}

# two results that are each a rare path, 2.6e-324 and 3.4e-324, which are the same Float, the smallest, and the first
# met is the less likely
model Close() ~ Int {
	w := Float->New[3];
	w[0] := 1.0e-200; w[1] := 1.0e-200; w[2] := 1.0;
	i := sample Categorical(w);
	if(i = 0) {
		observe true ~ Bernoulli(2.6e-124);
		return 1;
	};
	if(i = 1) {
		observe true ~ Bernoulli(3.4e-124);
		return 2;
	};
	return 0;
}

# which of four, observed 38.6 deviations from a mean that is 0 for three of them; the likely one is the greatest result
model Sampled() ~ Int {
	x := sample UniformInt(0, 3);
	if(x = 0) {
		observe 38.6 ~ Normal(38.6, 1.0);
	}
	else {
		observe 38.6 ~ Normal(0.0, 1.0);
	};
	return 3 - x;
}

# four rare paths of 1, and one of 0: the mean is the probability of 1, each term of which is below the smallest Float
model Faint() ~ Int {
	w := Float->New[5];
	w[0] := 1.0e-200; w[1] := 1.0e-200; w[2] := 1.0e-200; w[3] := 1.0e-200; w[4] := 1.0;
	i := sample Categorical(w);
	if(i < 4) {
		observe true ~ Bernoulli(2.0e-124);
		return 1;
	};
	return 0;
}
'''


def main():
    text = build()
    if "--check" in sys.argv:
        have = open(OUT, encoding="utf-8", newline="").read() if os.path.exists(OUT) else ""
        if have != text:
            print("prob_rare_paths_test.obs is stale: run gen_prob_rare_paths.py")
            return 1
        return 0
    with open(OUT, "w", encoding="utf-8", newline="") as f:
        f.write(text)
    print("wrote", OUT)
    return 0


if __name__ == "__main__":
    sys.exit(main())
