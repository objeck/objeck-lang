#!/usr/bin/env python3
"""Writes prob_mean_exact_test.obs: the mean and the variance of results of every size on paths of every
probability, against what exact rational arithmetic gives.

    python gen_prob_mean_exact.py            write the test
    python gen_prob_mean_exact.py --check    exit 1 when the committed file is not what this makes

Each model draws a path from a Categorical (a weight of 1, or a rare one from 1e-5 to 1e-300), weighs it by 0 to
3 observations of a Bernoulli of 1e-310 to 1e-50 and returns a Float from 5e-324 to 1.8e308, of either sign, or
an Int up to 2^62, so that a path's share of the mean ranges from 1e-1000 times 1e308 to 1e308. Some models hold
pairs of paths of the same probability and opposite results, which cancel exactly and leave what the others add.
The mean is the Float nearest the exact quotient, found with Fractions of the Floats themselves: it may be off
by a part in 1e9 (the rounding in the logarithms the probabilities are held as) and by 2 of the smallest Floats.
A model whose unpaired paths add to more than 1e6 times the mean is not used, because their rounding would show.
"""
import math
import os
import random
import sys
from fractions import Fraction

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "prob_mean_exact_test.obs")
CASES = 300

FLOAT_SIZES = [1.7976931348623157e308, 1.0e308, 1.0e300, 1.0e150, 12345.678, 3.5, 1.0, 1.0e-100,
               1.0e-300, 2.2250738585072014e-308, 1.0e-310, 1.0e-320, 5e-324, 0.0]
OBSERVES = [1.0e-310, 1.0e-200, 1.0e-100, 1.0e-50]


def lit(x):
    r = repr(float(x))
    if "e" not in r:
        return r
    m, e = r.split("e")
    return (m if "." in m else m + ".0") + "e" + str(int(e))


def num(x):
    """an Objeck literal of a Float, negative ones too"""
    s = lit(abs(x))
    return s if x >= 0 else "0.0 - " + s


def random_value(rng, as_int):
    if as_int:
        bits = rng.choice([3, 8, 20, 40, 53, 62])
        return rng.randint(-(1 << bits), 1 << bits)
    size = rng.choice(FLOAT_SIZES)
    if size in (0.0, 5e-324, 1.7976931348623157e308):
        v = size
    else:
        v = size * rng.uniform(0.5, 1.0)
    if v > 1.7976931348623157e308:
        v = 1.7976931348623157e308
    return v if rng.random() < 0.6 else -v


def fraction_of(v):
    return Fraction(v)


def build_window(rng, as_int):
    """a path that returns nothing, and rare ones of large results whose shares of the mean are between 1e-323
    and 1e-295, from where a share is a subnormal to where it is not: the mean is only what they add"""
    paths = [(1.0, [], 0 if as_int else 0.0, False)]
    for _ in range(rng.randint(1, 5)):
        value = random_value(rng, as_int)
        while value == 0:
            value = random_value(rng, as_int)
        target = rng.uniform(-323.5, -295)
        obs = [rng.choice(OBSERVES[:2]) for _ in range(rng.choice([1, 2, 3]))]
        log_w = target - math.log10(abs(value)) - sum(math.log10(o) for o in obs)
        if not -300 <= log_w <= 0:
            obs = [1.0e-310] * 2
            log_w = target - math.log10(abs(value)) - sum(math.log10(o) for o in obs)
            if not -300 <= log_w <= 0:
                continue
        paths.append((float(10 ** log_w), obs, value, False))
        if rng.random() < 0.3:
            # the opposite result on a path of the same probability: the pair cancels, and the others stay
            paths.append((paths[-1][0], paths[-1][1], -value, True))
    return paths


def build_grid(rng):
    """results a few of the smallest Floats apart on ordinary paths, and maybe a huge one on a path so rare that it
    adds nothing to the mean but is a result: the variance is the spread of the small ones, to the last digit"""
    paths = []
    for _ in range(rng.randint(2, 8)):
        w = rng.choice([1.0, 0.5, 0.25, 0.3, 0.7, 0.1, 1.0e-5, 1.0e-30])
        paths.append((w, [], rng.randint(-6, 6) * 5e-324, False))
    if rng.random() < 0.7:
        value = rng.choice([1.0e300, -1.0e300, 1.7976931348623157e308, 1.0e-100, -7.0e-101, 1.0e-290])
        paths.append((1.0e-300, [1.0e-310, 1.0e-100][: rng.randint(1, 2)], value, False))
    return paths


def build_paths(rng, as_int):
    k = rng.choice([1, 2, 2, 3, 3, 4, 5, 6, 8, 12, 20, 40, 60])
    mode = rng.choice(["any", "zero", "zero", "tiny"])
    paths = []
    commons = 0
    while len(paths) < k:
        if commons < 2 and rng.random() < 0.3:
            w = 1.0
            commons += 1
        else:
            w = float(10 ** (-rng.uniform(5, 300)))
        obs = [rng.choice(OBSERVES) for _ in range(rng.choice([0, 0, 1, 2, 3]))]
        value = random_value(rng, as_int)
        # the common paths often return little or nothing, so that the rare ones decide the mean
        if w == 1.0 and mode != "any":
            if as_int:
                value = 0 if mode == "zero" else rng.randint(-3, 3)
            else:
                value = 0.0 if mode == "zero" else rng.choice([5e-324, -5e-324, 1e-320, 1e-310, -1e-300, 1e-300, 0.0])
        paired = rng.random() < 0.25 and len(paths) + 2 <= k and value != 0
        paths.append((w, obs, value, False))
        if paired:
            paths.append((w, obs, -value, True))
    if commons == 0:
        w, obs, v, pair = paths[0]
        paths[0] = (1.0, obs, v, pair)
        if pair:
            w2, obs2, v2, p2 = paths[1]
            paths[1] = (1.0, obs2, v2, p2)
    return paths


def mass_of(w, obs):
    m = Fraction(w)
    for o in obs:
        m *= Fraction(o)
    return m


def reference(paths):
    total_w = sum(Fraction(w) for w, _, _, _ in paths)
    masses = [mass_of(w, obs) / total_w for w, obs, _, _ in paths]
    z = sum(masses)
    probs = [m / z for m in masses]
    values = [fraction_of(v) for _, _, v, _ in paths]
    mean = sum(p * v for p, v in zip(probs, values))
    var = sum(p * (v - mean) ** 2 for p, v in zip(probs, values))
    return probs, values, mean, var


def pairs_in(paths):
    """indexes of the paths that cancel exactly in a pair: a path, and the one after it with the opposite result"""
    out = set()
    for i in range(len(paths) - 1):
        a, b = paths[i], paths[i + 1]
        if b[3] and a[0] == b[0] and a[1] == b[1] and a[2] == -b[2]:
            out.add(i)
            out.add(i + 1)
    return out


def usable(paths, probs, values, mean):
    paired = pairs_in(paths)
    rest = sum(abs(p * v) for i, (p, v) in enumerate(zip(probs, values)) if i not in paired)
    if mean == 0:
        return rest == 0 or all(i in paired or values[i] == 0 for i in range(len(paths)))
    return rest <= 1000000 * abs(mean)


def log_of(fr):
    if fr == 0:
        return float("-inf")
    return math.log(fr.numerator) - math.log(fr.denominator)


def model_text(n, paths, as_int):
    kind = "Int" if as_int else "Float"
    lines = ["model M%d() ~ %s {" % (n, kind), "\tw := Float->New[%d];" % len(paths)]
    for i, (w, obs, v, _) in enumerate(paths):
        lines.append("\tw[%d] := %s;" % (i, lit(w)))
    lines.append("\ti := sample Categorical(w);")
    for i, (w, obs, v, _) in enumerate(paths):
        body = "".join("observe true ~ Bernoulli(%s); " % lit(o) for o in obs)
        value = str(v) if as_int else num(v)
        lines.append("\tif(i = %d) { %sreturn %s; };" % (i, body, value))
    lines += ["\treturn %s;" % ("0" if as_int else "0.0"), "}", ""]
    return "\n".join(lines)


def build():
    rng = random.Random(20261223)
    cases = []
    while len(cases) < CASES:
        as_int = len(cases) % 4 == 3
        if len(cases) % 7 == 5 and not as_int:
            paths = build_grid(rng)
        elif len(cases) % 3 == 1:
            paths = build_window(rng, as_int)
        else:
            paths = build_paths(rng, as_int)
        probs, values, mean, var = reference(paths)
        if not usable(paths, probs, values, mean):
            continue
        cases.append((paths, as_int, probs, values, mean, var))

    models, calls, functions = [], [], []
    stats = {"paths": 0, "zero": 0, "tiny": 0, "huge": 0, "cancel": 0}
    for n, (paths, as_int, probs, values, mean, var) in enumerate(cases):
        models.append(model_text(n, paths, as_int))
        want = float(mean)
        stats["paths"] += len(paths)
        if mean == 0:
            stats["zero"] += 1
        elif abs(want) < 2.3e-308:
            stats["tiny"] += 1
        if abs(want) > 1e290:
            stats["huge"] += 1
        stats["cancel"] += len(pairs_in(paths)) // 2
        lv = log_of(var)
        lv_lit = lit(lv) if lv != float("-inf") else "0.0"
        functions.append(
            "\tfunction : Case%d() ~ Nil {\n"
            "\t\tp := infer M%d() using enumerate();\n"
            "\t\tMean(\"M%d\", p, %s, %s);\n"
            "\t\tSpread(\"M%d\", p, %s, %s);\n"
            "\t}\n" % (n, n, n, num(want), "true" if mean == 0 else "false", n, lv_lit, "true" if var == 0 else "false")
        )
        calls.append("\t\tCase%d();" % n)

    # a posterior made by hand from probabilities and their logarithms, for every size of result
    hand = []
    hrng = random.Random(77)
    h = 0
    while h < 60:
        k = hrng.randint(1, 12)
        raw = []
        for i in range(k):
            raw.append(Fraction(10) ** (-hrng.randint(0, 700)) * Fraction(hrng.randint(1, 9), 1))
        z = sum(raw)
        probs = [r / z for r in raw]
        vals = [random_value(hrng, False) for _ in range(k)]
        values = [Fraction(v) for v in vals]
        mean = sum(p * v for p, v in zip(probs, values))
        rest = sum(abs(p * v) for p, v in zip(probs, values))
        if mean != 0 and rest > 1000000 * abs(mean):
            continue
        want = float(mean)
        arr = lambda xs, f: "[" + ", ".join(f(x) for x in xs) + "]"
        hand.append(
            "\t\tHand(%s, %s, %s, %s);\n"
            % (
                arr(vals, num),
                arr(probs, lambda p: lit(float(p))),
                arr(probs, lambda p: lit(log_of(p))),
                num(want),
            )
        )
        h += 1
        stats["paths"] += k

    head = HEADER.format(cases=len(cases), paths=stats["paths"], zero=stats["zero"], tiny=stats["tiny"],
                         huge=stats["huge"], cancel=stats["cancel"], hand=len(hand))
    return (head + "\n".join(calls) + "\n" + "".join(hand) + MIDDLE + "\n".join(functions) + TAIL + "\n".join(models) + FIXED)


HEADER = '''# EXTRA_LIBS: ai
#~
The mean and the variance of results of every size on paths of every probability. {cases} random models
({paths} paths in all, with those of the hand-made posteriors) return a Float from 5e-324 to 1.8e308 of either sign, or an
Int, on paths from 1 down to 1e-1000 (a Categorical's rare weight and up to three observations of 1e-310 to
1e-50), some in pairs of equal probability and opposite results that cancel exactly. The mean is the Float
nearest the exact quotient found with Fractions ({zero} means are exactly 0, {tiny} are below the smallest normal
Float, {huge} are above 1e290, {cancel} pairs of paths cancel), and the logarithm of the variance is what they give.
{hand} posteriors are made by hand from probabilities and their logarithms. Fixed cases follow: the infinite and
the undefined, a single path, results that overflow on the way.
Generated by gen_prob_mean_exact.py: do not edit.
~#
use System.AI;

class ProbMeanExactTest {{
	@fails : static : Int;

	function : Main(args : String[]) ~ Nil {{
		@fails := 0;
		Fixed();
'''

MIDDLE = '''
		if(@fails = 0) {
			"OK"->PrintLine();
		}
		else {
			"FAIL: prob mean exact ({$@fails})"->PrintLine();
			Runtime->Exit(1);
		};
	}

	# the mean within a part in 1e9 and 2 of the smallest Floats; exactly 0 where it cancels to 0
	function : Mean(name : String, p : Posterior, want : Float, zero : Bool) ~ Nil {
		got := p->Mean();
		if(zero) {
			Check(got = 0.0, "{$name}: the mean cancels to 0, not {$got}");
		}
		else {
			Check((got - want)->Abs() <= 1.0e-9 * want->Abs() + 1.0e-323, "{$name}: mean: got {$got}, want {$want}");
		};
		Check(got - got = 0.0, "{$name}: the mean is a number: {$got}");
	}

	# the logarithm of the variance within 1e-6, or negative infinity where there is none
	function : Spread(name : String, p : Posterior, want : Float, none : Bool) ~ Nil {
		got := p->LogVariance();
		if(none) {
			Check(got = Float->NegInf(), "{$name}: no variance, but {$got}");
		}
		else {
			Check((got - want)->Abs() <= 1.0e-6 * (1.0 + want->Abs()), "{$name}: log variance: got {$got}, want {$want}");
		};
	}

	# a posterior made by hand: its mean, from the probabilities and their logarithms
	function : Hand(values : Float[], probs : Float[], logs : Float[], want : Float) ~ Nil {
		n := values->Size();
		held := ProbValue->New[n];
		each(i : n) {
			held[i] := ProbValue->Of(values[i]);
		};
		p := Posterior->New("enumerate", held, probs, logs, n, n, 0.0);
		Mean("by hand", p, want, false);
	}

	function : Fixed() ~ Nil {
		# the case that was found: a result of 1e300 on a path of 1e-620 adds 1e-320
		p := infer Rare() using enumerate();
		got := p->Mean();
		Check(got > 0.0 & (got - 1.0e-320)->Abs() <= 1.0e-9 * 1.0e-320 + 1.0e-323, "Rare: the mean is 1e-320, not {$got}");

		# two results of the largest Float: the mean stays finite, and is the largest Float
		big := infer Big() using enumerate();
		Check(big->Mean() = 1.7976931348623157e308, "Big: the mean of two largest Floats is one, not {$big->Mean()}");
		Check(big->LogVariance() = Float->NegInf(), "Big: and the variance is none");

		# opposite largest Floats on equal paths: 0, and a tiny result beside them is not lost
		c := infer Opposed() using enumerate();
		want := 1.0e-10 * (1.0e-300 / (2.0 + 1.0e-300));
		Check((c->Mean() - want)->Abs() <= 1.0e-9 * want, "Opposed: the mean is what the third path adds, not {$c->Mean()}");

		# an infinite result decides the mean, two of opposite sign are not a number, a ruled out one does not count
		inf := infer Infinite() using enumerate();
		Check(inf->Mean() = Float->Inf(), "Infinite: the mean is infinity");
		both := infer Both() using enumerate();
		got := both->Mean();
		Check(got <> got, "Both: infinity and its opposite make a mean that is not a number, not {$got}");
		ruled := infer RuledOut() using enumerate();
		Check(ruled->Mean() = 2.0, "RuledOut: an infinite result that cannot happen is not counted, the mean is {$ruled->Mean()}");

		# a single path, of every kind
		one := infer One() using enumerate();
		Check(one->Mean() = 1.5e-310, "One: a single result is the mean, not {$one->Mean()}");
		ints := infer Ints() using enumerate();
		Check(ints->Mean() = 4611686018427387904.0, "Ints: the mean of 2^62 and 2^62 is 2^62, not {$ints->Mean()}");
		odd := infer Odd() using enumerate();
		Check((odd->Mean() - 4611686018427387903.5)->Abs() <= 1.0e3, "Odd: the mean of two Ints past 2^53 is not rounded first, {$odd->Mean()}");

		# sampled: the likely result decides, and results of 1e300 on paths of e^-745 add nothing
		each(k : 3) {
			sampled := infer Sampled() using importance(300, 3 + k);
			Check((sampled->Mean() - 5.0)->Abs() <= 1.0e-9, "Sampled {$k}: the mean is {$sampled->Mean()}, not 5");
			Check(sampled->Mean() >= sampled->Min() & sampled->Mean() <= sampled->Max(), "Sampled {$k}: the mean is between the least and the greatest");
		};

		# rejection: 1024 equal weights, which a Float holds exactly, so the mean is exact too
		each(k : 3) {
			rejected := infer Sign() using rejection(1024, 7 + k);
			more := rejected->Probability(4611686018427387904);
			less := rejected->Probability(-4611686018427387904);
			Check(rejected->Mean() = (more - less) * 4611686018427387904.0, "Rejection {$k}: the mean is {$rejected->Mean()}, not {$((more - less) * 4611686018427387904.0)}");
			Check(rejected->Variance() > 0.0, "Rejection {$k}: and the variance is not 0");
		};

		# printed: a mean past 1e304 is not 10000 times itself lost to infinity
		wide := infer Wide() using enumerate();
		text := wide->ToString();
		Check(text->Find("inf") < 0, "Wide: the summary of a mean of 4e305 has no infinity: {$text}");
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
model Rare() ~ Float {
	rare := sample Bernoulli(0.5);
	if(rare) {
		observe true ~ Bernoulli(1.0e-310);
		observe true ~ Bernoulli(1.0e-310);
		return 1.0e300;
	};
	return 0.0;
}

model Big() ~ Float {
	b := sample Bernoulli(0.3);
	if(b) {
		return 1.7976931348623157e308;
	};
	return 1.7976931348623157e308;
}

# plus and minus the same, on paths of the same probability, and a tiny result on a rare one beside them
model Opposed() ~ Float {
	b := sample UniformInt(0, 2);
	if(b = 0) {
		return 1.0e308;
	};
	if(b = 1) {
		return 0.0 - 1.0e308;
	};
	observe true ~ Bernoulli(1.0e-300);
	return 1.0e-10;
}

model Infinite() ~ Float {
	b := sample Bernoulli(0.5);
	if(b) {
		return Float->Inf();
	};
	return 1.0;
}

model Both() ~ Float {
	b := sample Bernoulli(0.5);
	if(b) {
		return Float->Inf();
	};
	return Float->NegInf();
}

# the path of the infinite result is ruled out by an observation of what cannot be
model RuledOut() ~ Float {
	b := sample Bernoulli(0.5);
	if(b) {
		observe true ~ Bernoulli(0.0);
		return Float->Inf();
	};
	return 2.0;
}

model One() ~ Float {
	return 1.5e-310;
}

model Ints() ~ Int {
	b := sample Bernoulli(0.5);
	return 4611686018427387904;
}

model Odd() ~ Int {
	b := sample Bernoulli(0.5);
	if(b) {
		return 4611686018427387903;
	};
	return 4611686018427387904;
}

model Sign() ~ Int {
	b := sample Bernoulli(0.5);
	if(b) {
		return 4611686018427387904;
	};
	return -4611686018427387904;
}

# seven results of 1e305 and more, which a summary prints the mean of
model Wide() ~ Float {
	i := sample UniformInt(0, 6);
	return 1.0e305 * (i + 1)->As(Float);
}

# which of four, observed 38.6 deviations from a mean that is 0 for three of them; those three
# return 1e300, and the fourth 5
model Sampled() ~ Float {
	x := sample UniformInt(0, 3);
	if(x = 0) {
		observe 38.6 ~ Normal(38.6, 1.0);
		return 5.0;
	};
	observe 38.6 ~ Normal(0.0, 1.0);
	return 1.0e300;
}
'''


def main():
    text = build()
    # the counts in the header are those of the random models
    if "--check" in sys.argv:
        have = open(OUT, encoding="utf-8", newline="").read() if os.path.exists(OUT) else ""
        if have != text:
            print("prob_mean_exact_test.obs is stale: run gen_prob_mean_exact.py")
            return 1
        return 0
    with open(OUT, "w", encoding="utf-8", newline="") as f:
        f.write(text)
    print("wrote", OUT)
    return 0


if __name__ == "__main__":
    sys.exit(main())
