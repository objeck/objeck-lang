# Regular expressions

**In plain words:** A regular expression is a pattern that describes text, such as "three digits, a dash, four digits". New to Objeck? [Start here](../GETTING_STARTED.md).

Check that text has a given shape, pull the parts you want out of it, and replace every match.

| | |
|---|---|
| `use` | `Query.RegEx` |
| Compile with | `-lib regex` |
| Needs | nothing |

## Example

The program finds dates in a sentence and masks digits. Source: [`regex.obs`](../../programs/examples/libraries/regex.obs).

```ruby
use Query.RegEx;

class RegexExample {
  function : Main(args : String[]) ~ Nil {
    # a backslash is written twice inside an Objeck string
    date := RegEx->New("(\\d{4})-(\\d{2})-(\\d{2})");
    text := "released 2026-10-31, patched 2026-11-02";

    # every match, with the parts captured by the parentheses
    found := date->Find(text);
    each(match in found) {
      whole := match->GetValue();
      month := match->GetGroup(2);
      "{$whole} is in month {$month}"->PrintLine();
    };

    # just the first match
    first := date->FindFirst(text);
    if(first <> Nil) {
      year := first->GetGroup(1);
      "first year: {$year}"->PrintLine();
    };

    # rewrite every match
    digit := RegEx->New("\\d");
    digit->ReplaceAll("call 555-0199", "#")->PrintLine();
  }
}
```

```text
$ obc -src regex.obs -lib regex
$ obr regex.obe
2026-10-31 is in month 10
2026-11-02 is in month 11
first year: 2026
call ###-####
```

`GetGroup(1)` is the first pair of parentheses, the year; `GetGroup(2)` the month.

How it works:

1. `RegEx->New(pattern)` compiles the pattern. Write each backslash twice inside an Objeck string.
2. `Find` returns every match as a `Result`; `FindFirst` returns one, or `Nil`.
3. `ReplaceAll` returns a new string with each match replaced.

## Validate input

`MatchExact` answers whether the whole string fits:

```ruby
use Query.RegEx;

class Validate {
  function : Main(args : String[]) ~ Nil {
    # MatchExact is true only when the whole string fits the pattern
    pin := RegEx->New("\\d{4}");
    candidates := ["1234", "12345", "12a4"];
    each(candidate in candidates) {
      ok := pin->MatchExact(candidate);
      "{$candidate}: {$ok}"->PrintLine();
    };

    # a pattern typed by a user may be invalid: ask before using it
    typed := RegEx->New("(unclosed");
    valid := typed->IsOk();
    "valid pattern: {$valid}"->PrintLine();
  }
}
```

```text
$ obc -src validate.obs -lib regex
$ obr validate.obe
1234: true
12345: false
12a4: false
valid pattern: false
```

A pattern that cannot be compiled gives `IsOk()` false and matches nothing, so check patterns that come
from a user.

## Capture and replace

Parentheses mark the parts to read back:

```ruby
use Query.RegEx;

class Extract {
  function : Main(args : String[]) ~ Nil {
    # parentheses capture the parts you want to read back
    pattern := RegEx->New("(\\w+)=(\\w+)");
    found := pattern->FindFirst("user=ada id=7");
    if(found <> Nil) {
      key := found->GetGroup(1);
      value := found->GetGroup(2);
      start := found->GetStart();
      "{$key} is {$value}, found at {$start}"->PrintLine();
    };

    # ReplaceAll rewrites every match
    spaces := RegEx->New("\\s+");
    spaces->ReplaceAll("too    many   spaces", " ")->PrintLine();
  }
}
```

```text
$ obc -src extract.obs -lib regex
$ obr extract.obe
user is ada, found at 0
too many spaces
```

`GetStart` is the position of the match in the input, counting from 0.

## Main classes

| Class | What you do with it |
|---|---|
| `RegEx` | test (`IsOk`, `MatchExact`), search (`Find`, `FindFirst`, `Match`) and rewrite (`ReplaceFirst`, `ReplaceAll`) |
| `Result` | read a match: `GetValue`, `GetGroup`, `GroupCount`, `GetStart`, `GetLength`, `GetGroupStart` |

## More

- [JSON, XML and regular expressions guide](../guides/data_and_text.md): the three together, and what each does with missing or broken input; its section on [RegEx behaviour](../guides/data_and_text.md#regex-behaviour-worth-knowing) lists the supported syntax and limits
- [`regex_17.obs`](../../programs/deploy/regex_17.obs): a longer program that ships with a release
- [API reference: `RegEx`](https://www.objeck.org/api/latest/query.regex-regex.html)
- Source: [`regex.obs`](../../core/compiler/lib_src/regex.obs)
