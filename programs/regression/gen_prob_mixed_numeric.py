#!/usr/bin/env python3
"""Writes prob_mixed_numeric_test.obs: the summaries of a posterior that holds Int and Float results together,
against what exact rational arithmetic gives.

    python gen_prob_mixed_numeric.py            write the test
    python gen_prob_mixed_numeric.py --check    exit 1 when the committed file is not what this makes

Each model draws one of 2 to 8 outcomes from a Categorical and returns an Int or a Float for it. The values lie
within a few units of a base from 2^53 to 2^62, where an Int and a Float that are one or two apart cannot be told
apart by rounding the Int to a Float (the Int 2^53 + 1 and the Float 2^53, which a Float subtraction calls equal).
The expected mean, variance, minimum, maximum and quantiles are those of the exact values, found with Fractions
and rounded once to the nearest Float. A quantile is asked for at the middle of each outcome's share, so that the
answer does not depend on how the probabilities are rounded. An Int and a Float that are the same number are two
results, as the library documents; Probability is checked for each.
"""
import math
import os
import random
import sys
from fractions import Fraction

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "prob_mixed_numeric_test.obs")
CASES = 120
CHUNK = 12


def lit(x):
    r = repr(float(x))
    if "e" not in r:
        return r
    m, e = r.split("e")
    return (m if "." in m else m + ".0") + "e" + str(int(e))


def fnum(x):
    s = lit(abs(x))
    return s if x >= 0 else "0.0 - " + s


def inum(n):
    return str(n) if n >= 0 else "0 - " + str(-n)


def nearest(fr):
    """the Float nearest a Fraction"""
    return float(fr)


def build(rng):
    k = rng.randint(2, 8)
    base = rng.choice([1 << 53, (1 << 53) - 4, 1 << 55, 1 << 60, (1 << 62) - 100, 1000003, 7])
    if rng.random() < 0.3:
        base = -base
    outcomes = []
    seen = set()
    while len(outcomes) < k:
        is_int = rng.random() < 0.5
        off = rng.randint(-6, 6)
        if is_int:
            v = base + off
            key = ("i", v)
        else:
            # a Float near the base: the nearest Float to base, then a few steps of its own size
            f = float(base)
            step = math.ulp(f)
            v = f + off * step
            key = ("f", v)
        if key in seen:
            if len(seen) > 40:
                break
            continue
        seen.add(key)
        outcomes.append((is_int, v, rng.randint(1, 9)))
    return outcomes


def exact(v):
    return Fraction(v)


def reference(outcomes):
    total = sum(w for _, _, w in outcomes)
    probs = [Fraction(w, total) for _, _, w in outcomes]
    vals = [exact(v) for _, v, _ in outcomes]
    mean = sum(p * v for p, v in zip(probs, vals))
    var = sum(p * (v - mean) ** 2 for p, v in zip(probs, vals))
    order = sorted(range(len(outcomes)), key=lambda i: (vals[i], 0 if outcomes[i][0] else 1))
    quantiles = []
    cum = Fraction(0)
    for i in order:
        mid = cum + probs[i] / 2
        quantiles.append((mid, nearest(vals[i])))
        cum += probs[i]
    lo = min(vals)
    hi = max(vals)
    return {
        "mean": nearest(mean),
        "var": nearest(var),
        "std": math.sqrt(nearest(var)) if var > 0 else 0.0,
        "min": nearest(lo),
        "max": nearest(hi),
        "q": quantiles,
        "scale": float(max(abs(v) for v in vals)),
    }, probs


def case_source(n, outcomes):
    ref, probs = reference(outcomes)
    k = len(outcomes)
    out = []
    out.append("\tfunction : Case%d() ~ Nil {" % n)
    out.append("\t\tweights := Float->New[%d];" % k)
    out.append("\t\tkinds := Bool->New[%d];" % k)
    out.append("\t\tints := Int->New[%d];" % k)
    out.append("\t\tfloats := Float->New[%d];" % k)
    for i, (is_int, v, w) in enumerate(outcomes):
        out.append("\t\tweights[%d] := %s;" % (i, lit(w)))
        if is_int:
            out.append("\t\tkinds[%d] := true;" % i)
            out.append("\t\tints[%d] := %s;" % (i, inum(v)))
        else:
            out.append("\t\tkinds[%d] := false;" % i)
            out.append("\t\tfloats[%d] := %s;" % (i, fnum(v)))
    out.append("\t\tp := Infer->Enumerate(Model(weights, kinds, ints, floats));")
    out.append("\t\tCheckSize(p, %d, %d);" % (n, k))
    out.append("\t\tCheckValue(\"%d mean\", p->Mean(), %s, %s);" % (n, fnum(ref["mean"]), lit(1.0e-12 * ref["scale"])))
    var = ref["var"]
    out.append("\t\tCheckValue(\"%d variance\", p->Variance(), %s, %s);" % (n, lit(var), lit(1.0e-9 * var)))
    out.append("\t\tCheckValue(\"%d deviation\", p->StdDev(), %s, %s);" % (n, lit(ref["std"]), lit(1.0e-9 * ref["std"])))
    out.append("\t\tCheckValue(\"%d min\", p->Min(), %s, 0.0);" % (n, fnum(ref["min"])))
    out.append("\t\tCheckValue(\"%d max\", p->Max(), %s, 0.0);" % (n, fnum(ref["max"])))
    for j, (q, v) in enumerate(ref["q"]):
        out.append("\t\tCheckValue(\"%d quantile %d\", p->Quantile(%s), %s, 0.0);" % (n, j, lit(float(q)), fnum(v)))
    for i, (is_int, v, w) in enumerate(outcomes):
        # an Int is asked for as an Int, and only an Int of that value counts
        if is_int:
            share = float(sum(probs[j] for j, o in enumerate(outcomes) if o[0] and o[1] == v))
            out.append("\t\tCheckValue(\"%d P(Int %d)\", p->Probability(%s), %s, %s);" % (n, i, inum(v), lit(share), lit(1.0e-12)))
        # a range that is a single Float holds every result of exactly that value, Int or Float
        at = float(v)
        share = float(sum(probs[j] for j, o in enumerate(outcomes) if Fraction(o[1]) == Fraction(at)))
        out.append("\t\tCheckValue(\"%d P(at %d)\", p->ProbabilityBetween(%s, %s), %s, %s);" % (n, i, fnum(at), fnum(at), lit(share), lit(1.0e-12)))
    out.append("\t}")
    return "\n".join(out)


HEADER = '''# EXTRA_LIBS: ai
# TIMEOUT: 30
#~
GENERATED by gen_prob_mixed_numeric.py; do not edit by hand (gen_prob_mixed_numeric.py --check fails if the file differs).

Posteriors whose results are Ints and Floats together, within a few units of a base up to 2^62 where an Int cannot be
rounded to a Float and compared: the mean, variance, deviation, minimum, maximum, quantiles and probabilities
against exact rational arithmetic. The same checks are made with results that are not a number, below.
~#
use System.AI;

class ProbMixedNumericTest {
	@fails : static : Int;

	function : Main(args : String[]) ~ Nil {
		@fails := 0;
		Fixed();
		NotANumber();
'''

FOOTER = '''
		if(@fails = 0) {
			"OK"->PrintLine();
		}
		else {
			"FAIL: prob mixed numeric ({$@fails})"->PrintLine();
			Runtime->Exit(1);
		};
	}

	function : Model(weights : Float[], kinds : Bool[], ints : Int[], floats : Float[]) ~ ProbModel {
		return ProbModel->New("mixed", \\(ProbTrace) ~ ProbValue : (t) => {
			i := Categorical->New(weights)->Draw(t, 0);
			if(kinds[i]) {
				return ProbValue->Of(ints[i]);
			};
			return ProbValue->Of(floats[i]);
		});
	}

	function : CheckSize(p : Posterior, which : Int, expected : Int) ~ Nil {
		if(p->Outcomes()->Size() <> expected) {
			"FAIL case {$which}: {$p->Outcomes()->Size()} results, expected {$expected}"->PrintLine();
			@fails += 1;
		};
	}

	function : CheckValue(what : String, got : Float, want : Float, tolerance : Float) ~ Nil {
		if((got - want)->Abs() > tolerance) {
			"FAIL {$what}: {$got}, expected {$want}"->PrintLine();
			@fails += 1;
		};
	}

	function : Check(ok : Bool, what : String) ~ Nil {
		if(<>ok) {
			"FAIL {$what}"->PrintLine();
			@fails += 1;
		};
	}

	# --- the cases the generator is built from, by hand

	function : Pair(a : ProbValue, b : ProbValue) ~ Posterior {
		return Infer->Enumerate(ProbModel->New("pair", \\(ProbTrace) ~ ProbValue : (t) => {
			if(Bernoulli->New(0.5)->Draw(t, 0)) {
				return a;
			};
			return b;
		}));
	}

	function : Fixed() ~ Nil {
		# 2^53 + 1 and the Float 2^53 are 1 apart, and neither is the other
		p := Pair(ProbValue->Of(9007199254740993), ProbValue->Of(9007199254740992.0));
		CheckValue("pair variance", p->Variance(), 0.25, 1.0e-15);
		CheckValue("pair deviation", p->StdDev(), 0.5, 1.0e-15);
		CheckValue("pair min", p->Min(), 9007199254740992.0, 0.0);
		CheckValue("pair max", p->Max(), 9007199254740992.0, 0.0);
		Check(p->Outcomes()->Size() = 2, "the Int and the Float are two results");
		CheckValue("pair P(Int)", p->Probability(9007199254740993), 0.5, 1.0e-15);
		CheckValue("pair P(at the Float)", p->ProbabilityBetween(9007199254740992.0, 9007199254740992.0), 0.5, 1.0e-15);
		CheckValue("pair P(Int 2^53)", p->Probability(9007199254740992), 0.0, 0.0);
		CheckValue("pair P(range from 2^53 + 2)", p->ProbabilityBetween(9007199254740994.0, 1.0e19), 0.0, 0.0);

		# the Float above, and the Int below it
		q := Pair(ProbValue->Of(9007199254740993), ProbValue->Of(9007199254740994.0));
		CheckValue("above variance", q->Variance(), 0.25, 1.0e-15);
		CheckValue("above quantile 0.25", q->Quantile(0.25), 9007199254740992.0, 0.0);
		CheckValue("above quantile 0.75", q->Quantile(0.75), 9007199254740994.0, 0.0);

		# a Float 2^63 and the largest Int are not equal, and the Int is below it
		r := Pair(ProbValue->Of(9223372036854775807), ProbValue->Of(9223372036854775808.0));
		CheckValue("limit variance", r->Variance(), 0.25, 1.0e-15);
		CheckValue("limit min", r->Min(), 9223372036854775808.0, 0.0);
		CheckValue("limit quantile 0.25", r->Quantile(0.25), 9223372036854775808.0, 0.0);

		# an Int and a Float far apart, and of opposite signs
		s := Pair(ProbValue->Of(-9223372036854775807), ProbValue->Of(9.0e18));
		CheckValue("opposite mean", s->Mean(), 0.0 - 111686018427387903.5, 64.0);
		CheckValue("opposite min", s->Min(), 0.0 - 9223372036854775807.0, 0.0);
		CheckValue("opposite max", s->Max(), 9.0e18, 0.0);
	}
'''


def notanumber_source():
    return '''
	# --- results that are not a number, and a Bool beside an Int

	function : Nan() ~ Float {
		return Float->Inf() - Float->Inf();
	}

	function : Weighted(share : Float, a : ProbValue, b : ProbValue) ~ Posterior {
		return Infer->Enumerate(ProbModel->New("weighted", \\(ProbTrace) ~ ProbValue : (t) => {
			if(Bernoulli->New(share)->Draw(t, 0)) {
				return a;
			};
			return b;
		}));
	}

	function : IsNan(x : Float) ~ Bool {
		return x <> x;
	}

	function : NotANumber() ~ Nil {
		# not a number on a path that can happen: every summary says so, whatever the share
		each(k : 3) {
			share := k = 0 ? 0.5 : (k = 1 ? 1.0e-9 : 0.999999);
			p := Weighted(share, ProbValue->Of(Nan()), ProbValue->Of(2.0));
			Check(IsNan(p->Min()), "{$k}: Min of a posterior that holds NaN");
			Check(IsNan(p->Max()), "{$k}: Max of a posterior that holds NaN");
			Check(IsNan(p->Mean()), "{$k}: Mean of a posterior that holds NaN");
			Check(IsNan(p->Variance()), "{$k}: Variance of a posterior that holds NaN");
			Check(IsNan(p->StdDev()), "{$k}: StdDev of a posterior that holds NaN");
			Check(IsNan(p->Quantile(0.0)), "{$k}: Quantile(0) of a posterior that holds NaN");
			Check(IsNan(p->Quantile(1.0)), "{$k}: Quantile(1) of a posterior that holds NaN");
			Check(IsNan(p->Quantile(0.3)), "{$k}: Quantile(0.3) of a posterior that holds NaN");
			Check(IsNan(p->Quantile(0.99)), "{$k}: Quantile(0.99) of a posterior that holds NaN");
			Check(p->Outcomes()->Size() = 2, "{$k}: NaN is a result, and so is 2.0");
			CheckValue("{$k}: P(2.0)", p->ProbabilityBetween(2.0, 2.0), 1.0 - share, 1.0e-12);
			CheckValue("{$k}: P(between)", p->ProbabilityBetween(0.0, 10.0), 1.0 - share, 1.0e-12);
			CheckValue("{$k}: P(everything)", p->ProbabilityBetween(0.0 - 1.0e308, 1.0e308), 1.0 - share, 1.0e-12);
		};

		# not a number on a path that was ruled out is no result
		ruled := ProbModel->New("ruled", \\(ProbTrace) ~ ProbValue : (t) => {
			if(Bernoulli->New(0.5)->Draw(t, 0)) {
				t->Condition(false);
				return ProbValue->Of(Nan());
			};
			return ProbValue->Of(2.0);
		});
		r := Infer->Enumerate(ruled);
		CheckValue("ruled-out NaN: Min", r->Min(), 2.0, 0.0);
		CheckValue("ruled-out NaN: Max", r->Max(), 2.0, 0.0);
		CheckValue("ruled-out NaN: Mean", r->Mean(), 2.0, 0.0);
		CheckValue("ruled-out NaN: Quantile", r->Quantile(0.5), 2.0, 0.0);
		CheckValue("ruled-out NaN: Variance", r->Variance(), 0.0, 0.0);
		Check(r->Outcomes()->Size() = 1, "ruled-out NaN is not an outcome");

		# the ends of a range cannot be NaN
		said := "";
		try {
			r->ProbabilityBetween(Nan(), 1.0);
		}
		on(e : ProbError) {
			said := e->GetMessage();
		};
		Check(said->Has("not a number"), "a range with a NaN end is refused: '{$said}'");

		# a Bool and an Int are ordered as 0 and 1 and 2
		mixed := Weighted(0.5, ProbValue->Of(true), ProbValue->Of(2));
		CheckValue("bool and int: min", mixed->Min(), 1.0, 0.0);
		CheckValue("bool and int: max", mixed->Max(), 2.0, 0.0);
		CheckValue("bool and int: mean", mixed->Mean(), 1.5, 1.0e-15);
	}
'''


def source():
    rng = random.Random(53)
    cases = []
    for n in range(CASES):
        cases.append(case_source(n, build(rng)))
    parts = [HEADER]
    for n in range(CASES):
        parts.append("\t\tCase%d();\n" % n)
    parts.append(FOOTER)
    parts.append(notanumber_source())
    for c in cases:
        parts.append("\n" + c + "\n")
    parts.append("}\n")
    return "".join(parts)


def main():
    text = source()
    if "--check" in sys.argv:
        with open(OUT, encoding="utf-8", newline="") as f:
            have = f.read()
        if have != text:
            print("prob_mixed_numeric_test.obs is not what gen_prob_mixed_numeric.py makes")
            sys.exit(1)
        return
    with open(OUT, "w", encoding="utf-8", newline="") as f:
        f.write(text)


if __name__ == "__main__":
    main()
