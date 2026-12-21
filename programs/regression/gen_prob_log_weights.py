#!/usr/bin/env python3
"""Writes prob_log_weights_test.obs: random models whose observations each weigh a Float and together
weigh more than one holds, with the order and the probabilities that mpmath finds for them.

    python gen_prob_log_weights.py            write the test
    python gen_prob_log_weights.py --check    exit 1 when the committed file is not what this makes

Each model draws x from 0 to k - 1 and, for each of 2 to 5 observations, weighs the runs where x is in a set
by a Normal density (mean 0, sd 1) at a value from 1e100 to 1.8e154: -v^2 / 2 - ln(2 pi) / 2, which is
about -1.6e308 at the top. So a path with two of them is below what a Float holds, and the order of the
results, and the probability of each, is what the exact sums say. The expected values are found with
mpmath at 400 bits from the doubles themselves; a case with a value within 1e-6 (relative) of the point
where a logarithm stops being a Float is not used, which keeps the test off the rounding at that point.
"""
import os
import random
import sys

from mpmath import exp, ldexp, log, mp, mpf, pi

mp.prec = 400
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "prob_log_weights_test.obs")
MAX = 1.7976931348623157e308
LIMIT = mpf(MAX) + ldexp(mpf(1), 970)
CASES = 140


def lit(x):
    r = repr(float(x))
    if "e" not in r:
        return r
    m, e = r.split("e")
    return (m if "." in m else m + ".0") + "e" + str(int(e))


def reference(k, obs):
    """obs: list of (value, set of x). Returns None when a result sits at the edge of the Floats."""
    one = log(2 * pi) / 2
    L = [mpf(0)] * k
    for v, xs in obs:
        w = -(mpf(v) ** 2) / 2 - one
        for x in xs:
            L[x] += w
    top = max(L)
    rel = [l - top for l in L]
    # the points where a logarithm is on the edge of what a Float holds: the paths' (from the best),
    # the results', the evidence's
    norm = log(sum(exp(r) for r in rel))
    edges = [abs(r) for r in rel] + [abs(top - log(k) + norm)]
    for e in edges:
        if abs(e - LIMIT) < LIMIT * mpf("1e-6"):
            return None
    for a in range(k):
        for b in range(a):
            if rel[a] != rel[b] and abs(rel[a] - rel[b]) < 1000:
                return None
    order = sorted(range(k), key=lambda x: (-rel[x], x))
    ranks = [sum(1 for v in set(rel) if v > rel[x]) for x in range(k)]
    probs = [exp(r - norm) for r in rel]
    logs = [r - norm for r in rel]
    evidence = top - log(k) + norm
    return order, probs, logs, evidence, ranks


def build():
    rng = random.Random(20261221)
    cases = []
    while len(cases) < CASES:
        k = rng.randint(2, 5)
        m = rng.randint(2, 5)
        obs = []
        for _ in range(m):
            if rng.random() < 0.8:
                v = 1.8e154 * 10 ** (-rng.uniform(0, 0.3))
            else:
                v = 10 ** rng.uniform(100, 154.25)
            v = min(v, 1.8e154)
            size = rng.randint(1, max(1, k - 1))
            xs = set(rng.sample(range(k), size))
            obs.append((float(v), xs))
        if len(cases) % 7 == 3 and k >= 3:
            # two results that are weighed alike: equal, so they keep the order they were met in
            obs.append((obs[0][0], obs[0][1]))
            if set(range(k)) - obs[0][1]:
                obs.append((obs[0][0], set(range(k)) - obs[0][1]))
        ref = reference(k, obs)
        if ref is None:
            continue
        cases.append((k, obs, ref))

    models = []
    body = []
    calls = []
    for n, (k, obs, ref) in enumerate(cases):
        order, probs, logs, evidence, ranks = ref
        lines = ["model M%d() ~ Int {" % n, "\tx := sample UniformInt(0, %d);" % (k - 1)]
        for v, xs in obs:
            cond = " | ".join("x = %d" % x for x in sorted(xs))
            lines.append("\tif(%s) {" % cond)
            lines.append("\t\tobserve %s ~ Normal(0.0, 1.0);" % lit(v))
            lines.append("\t};")
        lines += ["\treturn x;", "}", ""]
        models.append("\n".join(lines))

        def arr(xs, f):
            return "[" + ", ".join(f(x) for x in xs) + "]"

        deep = [abs(l) >= LIMIT for l in logs]
        mean = sum(x * p for x, p in enumerate(probs))
        var = sum(((x - mean) ** 2) * p for x, p in enumerate(probs))
        ev_err = abs(evidence) >= LIMIT
        calls.append("\t\tCase%d();" % n)
        body.append(
            "\tfunction : Case%d() ~ Nil {\n\t\tp%d := infer M%d() using enumerate();\n"
            "\t\tVerify(\"M%d\", p%d, %s, %s, %s, %s, %s, %s, %s, %s);\n"
            "\t\tq%d := infer M%d() using importance(1500, %d);\n"
            "\t\tRanked(\"M%d sampled\", q%d, %s);\n\t}\n"
            % (
                n, n, n, n, n,
                arr(order, str),
                arr(probs, lit),
                arr(logs, lambda l: "0.0" if abs(l) >= LIMIT else lit(l)),
                arr(deep, lambda d: "true" if d else "false"),
                lit(evidence) if not ev_err else "0.0",
                "true" if ev_err else "false",
                lit(mean), lit(var),
                n, n, n + 1,
                n, n, arr(ranks, str),
            )
        )

    total_obs = sum(len(c[1]) for c in cases)
    deep_cases = sum(1 for c in cases if any(abs(l) >= LIMIT for l in c[2][2]))
    evidence_cases = sum(1 for c in cases if abs(c[2][3]) >= LIMIT)
    head = HEADER % (len(cases), total_obs, deep_cases, evidence_cases)
    middle = MIDDLE[len("\t}\n\n"):]
    return head + "\n".join(calls) + "\n\t}\n\n" + "\n".join(body) + "\n" + middle + "\n".join(models) + FIXED


HEADER = '''# EXTRA_LIBS: ai
#~
Observations that each weigh a Float and together weigh more than one holds. %d random models of 2 to 5
observations (%d in all), each a Normal density at a value from 1e100 to 1.8e154, which is about -1.6e308
at the top, over 2 to 5 results: %d of them have a result whose logarithm is below -1.8e308, and %d have
evidence whose logarithm is. The results must come in the order the exact weights give, the probabilities
and logarithms must be what 400-bit arithmetic gives, and a logarithm that is no Float is a ProbError,
never a stand-in that puts a result above one that is likelier. Enumeration and sampling both.
Generated by gen_prob_log_weights.py: do not edit.
~#
use System.AI;

class ProbLogWeightsTest {
	@fails : static : Int;

	function : Main(args : String[]) ~ Nil {
		@fails := 0;
		Random();
		Fixed();

		if(@fails = 0) {
			"OK"->PrintLine();
		}
		else {
			"FAIL: prob log weights ({$@fails})"->PrintLine();
			Runtime->Exit(1);
		};
	}

	function : Random() ~ Nil {
'''

MIDDLE = '''	}

	# the results in order, their probabilities and logarithms (a logarithm below what a Float holds is
	# an error, marked in 'deep'), the evidence and the mean and variance of the result
	function : Verify(name : String, p : Posterior, order : Int[], probs : Float[], logs : Float[], deep : Bool[], evidence : Float, evidence_deep : Bool, mean : Float, variance : Float) ~ Nil {
		Ordered(name, p, order);
		each(x : probs) {
			Near(p->Probability(x), probs[x], 1.0e-9, "{$name}: probability of {$x}");
			failed := false;
			got := 0.0;
			try {
				got := p->LogProbability(x);
			}
			on(e : ProbError) {
				failed := true;
			};
			if(deep[x]) {
				Check(failed, "{$name}: the logarithm of {$x} is below a Float, got {$got}");
			}
			else {
				Check(<>failed, "{$name}: the logarithm of {$x} is a Float");
				Close(got, logs[x], "{$name}: logarithm of {$x}");
			};
		};

		failed := false;
		got := 0.0;
		try {
			got := p->GetLogEvidence();
		}
		on(e : ProbError) {
			failed := true;
		};
		if(evidence_deep) {
			Check(failed, "{$name}: the logarithm of the evidence is below a Float, got {$got}");
		}
		else {
			Check(<>failed, "{$name}: the logarithm of the evidence is a Float");
			Close(got, evidence, "{$name}: evidence");
		};

		Near(p->Mean(), mean, 1.0e-9, "{$name}: mean");
		Near(p->Variance(), variance, 1.0e-9, "{$name}: variance");
	}

	# sampled: the results as Outcomes() lists them, never a result before one of a smaller rank (rank
	# 0 is the likeliest, and results of one rank are weighed alike, so which comes first is chance)
	function : Ranked(name : String, p : Posterior, ranks : Int[]) ~ Nil {
		outcomes := p->Outcomes();
		Check(outcomes->Size() = ranks->Size(), "{$name}: {$outcomes->Size()} results, not {$ranks->Size()}");
		if(outcomes->Size() = ranks->Size()) {
			each(i : outcomes) {
				if(i > 0) {
					before := ranks[outcomes->Get(i - 1)->GetValue()->AsInt()];
					now := ranks[outcomes->Get(i)->GetValue()->AsInt()];
					Check(before <= now, "{$name}: place {$i}, of rank {$now}, is after one of rank {$before}");
				};
			};
		};
	}

	# the results as Outcomes() lists them, whose order the exact weights decide: a result whose
	# logarithm is not a Float comes after every one whose is, and so on
	function : Ordered(name : String, p : Posterior, order : Int[]) ~ Nil {
		outcomes := p->Outcomes();
		Check(outcomes->Size() = order->Size(), "{$name}: {$outcomes->Size()} results, not {$order->Size()}");
		if(outcomes->Size() = order->Size()) {
			each(i : order) {
				got := outcomes->Get(i)->GetValue()->AsInt();
				Check(got = order[i], "{$name}: place {$i} holds {$got}, not {$order[i]}");
			};
		};
	}

	function : Close(got : Float, want : Float, what : String) ~ Nil {
		Check((got - want)->Abs() <= 1.0e-12 * want->Abs() + 1.0e-12, "{$what}: got {$got}, want {$want}");
	}

	function : Near(got : Float, want : Float, tolerance : Float, what : String) ~ Nil {
		Check((got - want)->Abs() <= tolerance * (1.0 + want->Abs()), "{$what}: got {$got}, want {$want}");
	}

	function : Fail(what : String) ~ Nil {
		"FAIL {$what}"->PrintLine();
		@fails += 1;
	}

	function : Check(ok : Bool, what : String) ~ Nil {
		if(<>ok) {
			Fail(what);
		};
	}

	# the model that was found to put a result with the smaller likelihood first: each of the two
	# observations is a Float (-1.445e308), their sum is not, and -1e308 stood for it
	function : Fixed() ~ Nil {
		p := infer Extreme() using enumerate();
		outcomes := p->Outcomes();
		Check(outcomes->Size() = 3, "Extreme: three results");
		Check(outcomes->Get(0)->GetValue()->AsInt() = 0, "Extreme: 0 first");
		Check(outcomes->Get(1)->GetValue()->AsInt() = 1, "Extreme: 1 above 2");
		Check(outcomes->Get(2)->GetValue()->AsInt() = 2, "Extreme: 2 last");
		Close(p->LogProbability(1), -1.445e308 + 1.0e293, "Extreme: the logarithm of 1");
		failed := false;
		try {
			p->LogProbability(2)->PrintLine();
		}
		on(e : ProbError) {
			failed := true;
		};
		Check(failed, "Extreme: the logarithm of 2 is not a Float, and not -1e308");
		Check(p->Probability(2) = 0.0 & p->Probability(1) = 0.0, "Extreme: both are 0");
		Check(p->ProbabilityBetween(2.0, 2.0) = 0.0, "Extreme: no probability between 2 and 2");
		Check(p->Max() = 2.0 & p->Min() = 0.0, "Extreme: 2 can happen, however unlikely");
		failed := false;
		try {
			p->LogProbabilityBetween(2.0, 2.0)->PrintLine();
		}
		on(e : ProbError) {
			failed := true;
		};
		Check(failed, "Extreme: no logarithm between 2 and 2");
		Close(p->LogProbabilityBetween(1.0, 2.0), p->LogProbability(1), "Extreme: between 1 and 2 is the logarithm of 1");
		sampled := infer Extreme() using importance(900, 5);
		Check(sampled->Outcomes()->Get(0)->GetValue()->AsInt() = 0 & sampled->Outcomes()->Get(1)->GetValue()->AsInt() = 1 & sampled->Outcomes()->Get(2)->GetValue()->AsInt() = 2, "Extreme: sampled, 0, 1, 2");

		# both results weigh the same, together: each path is -2.89e308 less than 0's, and they
		# differ by what the exact sums say
		q := infer Pair() using enumerate();
		order := q->Outcomes();
		Check(order->Get(0)->GetValue()->AsInt() = 0 & order->Get(1)->GetValue()->AsInt() = 2 & order->Get(2)->GetValue()->AsInt() = 1, "Pair: 0, then 2, which is not as far as 1");

		# every result is past what a Float holds, together: the evidence has no Float for a logarithm
		r := infer Everywhere() using enumerate();
		Check(r->Outcomes()->Get(0)->GetValue()->AsInt() = 1, "Everywhere: 1 weighs more");
		failed := false;
		try {
			r->GetLogEvidence()->PrintLine();
		}
		on(e : ProbError) {
			failed := true;
		};
		Check(failed, "Everywhere: the evidence has no logarithm");
		Check(r->GetEvidence() = 0.0, "Everywhere: and is 0");
		Near(r->Probability(1), 1.0, 1.0e-12, "Everywhere: yet 1 is certain beside 0");
	}
}

model Extreme() ~ Int {
	x := sample UniformInt(0, 2);
	if(x > 0) {
		observe 1.7e154 ~ Normal(0.0, 1.0);
	};
	if(x = 2) {
		observe 1.7e154 ~ Normal(0.0, 1.0);
	};
	return x;
}

# 1 weighs -1.445e308 and -2.89e308 less than 0, and 2 as much as 1 and a little less: 1.6999e154 twice
model Pair() ~ Int {
	x := sample UniformInt(0, 2);
	if(x = 1) {
		observe 1.7e154 ~ Normal(0.0, 1.0);
		observe 1.7e154 ~ Normal(0.0, 1.0);
	};
	if(x = 2) {
		observe 1.6999e154 ~ Normal(0.0, 1.0);
		observe 1.6999e154 ~ Normal(0.0, 1.0);
	};
	return x;
}

# 0 and 1 both weigh -2.89e308 and more: 1 less far
model Everywhere() ~ Int {
	x := sample UniformInt(0, 1);
	observe 1.7e154 ~ Normal(0.0, 1.0);
	observe 1.7e154 ~ Normal(0.0, 1.0);
	if(x = 0) {
		observe 1.0e100 ~ Normal(0.0, 1.0);
	};
	return x;
}
'''

# the fixed ones above are after the random models, which come first
FIXED = ""


def main():
    text = build()
    if "--check" in sys.argv:
        have = open(OUT, encoding="utf-8", newline="").read() if os.path.exists(OUT) else ""
        if have != text:
            print("prob_log_weights_test.obs is stale: run gen_prob_log_weights.py")
            return 1
        return 0
    with open(OUT, "w", encoding="utf-8", newline="") as f:
        f.write(text)
    print("wrote", OUT)
    return 0


if __name__ == "__main__":
    sys.exit(main())
