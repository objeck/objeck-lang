# Exact arithmetic

**In plain words:** Numbers too big for Int, fractions such as 1/3 that stay exact, and complex numbers. New to Objeck? [Start here](../GETTING_STARTED.md).

Calculate with integers of any size, fractions that never round, and complex numbers. Ordinary `Int` and
`Float` math (square roots, trigonometry, random numbers) is built into the language and needs no library.

| | |
|---|---|
| `use` | `System.Math` |
| Compile with | `-lib math` |
| Needs | nothing |

## Example

The program computes values too large for `Int`, adds two fractions and multiplies two complex numbers. Source: [`math.obs`](../../programs/examples/libraries/math.obs).

```ruby
use System.Math;

class MathExample {
  function : Main(args : String[]) ~ Nil {
    # 30! does not fit in an Int; BigInt grows as needed
    factorial := BigInt->New(1);
    for(i := 2; i <= 30; i += 1;) {
      factorial := factorial->Multiply(BigInt->New(i));
    };
    "30! = {$(factorial->ToString())}"->PrintLine();
    # operations are methods, and each returns a new value
    "2^100 = {$(BigInt->New(2)->Pow(100)->ToString())}"->PrintLine();

    # fractions stay exact and are reduced to lowest terms
    third := Rational->Of(1, 3);
    sum := third->Add(Rational->Of(1, 6));
    "1/3 + 1/6 = {$(sum->ToString())}"->PrintLine();

    # complex numbers: a value times its conjugate is real
    z := Complex->New(1.0, 1.0)->Multiply(Complex->New(1.0, -1.0));
    "(1+i)(1-i) = {$(z->ToString())}"->PrintLine();
  }
}
```

```text
$ obc -src math.obs -lib math
$ obr math.obe
30! = 265252859812191058636308480000000
2^100 = 1267650600228229401496703205376
1/3 + 1/6 = 1/2
(1+i)(1-i) = 2.000000 + 0.000000i
```

`30!` and `2^100` are printed in full, and `1/3 + 1/6` is exactly `1/2`.

How it works:

1. `BigInt->New(int)` or `BigInt->Parse(text)` makes a large integer.
2. `Add`, `Multiply`, `Pow` and the rest take the place of operators and return a new value, so assign it.
3. `Rational->Of(numerator, denominator)` makes a fraction, kept in lowest terms.
4. `Complex->New(real, imaginary)` makes a complex number.

## Add money without rounding drift

Ten dimes as fractions make exactly one dollar:

```ruby
use System.Math;

class Money {
  function : Main(args : String[]) ~ Nil {
    # count in exact fractions of a dollar: ten cents is 10/100
    dime := Rational->Of(10, 100);
    total := Rational->Zero();
    for(i := 0; i < 10; i += 1;) {
      total := total->Add(dime);
    };
    "exact: {$(total->ToString())}"->PrintLine();

    # the same sum in floating point drifts
    drift := 0.0;
    for(i := 0; i < 10; i += 1;) {
      drift += 0.1;
    };
    "Float equals 1.0: {$(drift = 1.0)}"->PrintLine();
  }
}
```

```text
$ obc -src money.obs -lib math
$ obr money.obe
exact: 1
Float equals 1.0: false
```

`0.1` has no exact binary form, which is why the `Float` sum misses.

## Work with numbers from text

Both `BigInt` and `Rational` parse strings, and return `Nil` for text that is not a number:

```ruby
use System.Math;

class BigNumbers {
  function : Main(args : String[]) ~ Nil {
    # read numbers too large for Int from text
    a := BigInt->Parse("123456789012345678901234567890");
    b := BigInt->Parse("98765432109876543210");

    # arithmetic and comparisons are methods
    "remainder: {$(a->Modulo(b)->ToString())}"->PrintLine();
    "a is larger: {$(a->GreaterThan(b))}"->PrintLine();

    # Parse gives Nil for text that is not a number
    bad := BigInt->Parse("12x");
    "bad text is Nil: {$(bad = Nil)}"->PrintLine();

    # a fraction written as text, turned into a Float
    share := Rational->Parse("3/4")->ToFloat();
    "3/4 as a Float: {$share:.2}"->PrintLine();
  }
}
```

```text
$ obc -src big_numbers.obs -lib math
$ obr big_numbers.obe
remainder: 60185185207253086410
a is larger: true
bad text is Nil: true
3/4 as a Float: 0.75
```

`ToFloat` converts a fraction when you need an approximate value.

## Main classes

| Class | What you do with it |
|---|---|
| `BigInt` | large integers: `New`, `Parse`, `Add`, `Subtract`, `Multiply`, `Divide`, `Modulo`, `Pow`, `Gcd`, `Compare`, `ToString` |
| `Rational` | exact fractions: `Of`, `Parse`, `Add`, `Subtract`, `Multiply`, `Divide`, `Pow`, `Floor`, `Ceiling`, `ToFloat`, `ToString` |
| `Complex` | complex numbers: `New`, `Polar`, `Add`, `Subtract`, `Multiply`, `Abs`, `Arg`, `Conjugate`, `ToString` |

## More

- [`math_bigint.obs`](../../programs/regression/math_bigint.obs) and
  [`math_rational.obs`](../../programs/regression/math_rational.obs): the tests, with many more operations
- [API reference: `BigInt`](https://www.objeck.org/api/latest/system.math-bigint.html)
- Source: [`math.obs`](../../core/compiler/lib_src/math.obs)
