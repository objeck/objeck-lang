# Streaming JSON parser

**In plain words:** Read a very large JSON file a piece at a time instead of loading it all. New to Objeck? [Start here](../GETTING_STARTED.md).

Process a JSON file too large to hold in memory: read it one token at a time and keep only what you need.
When the document fits in memory, [`JsonParser`](json.md) is simpler.

| | |
|---|---|
| `use` | `Data.JSON.Stream` |
| Compile with | `-lib json_stream` |
| Needs | nothing |

## Example

The program writes a small document, then reads it twice. Source: [`json_stream.obs`](../../programs/examples/libraries/json_stream.obs).

```ruby
use System.IO.Filesystem;
use Data.JSON.Stream;

class JsonStreamExample {
  function : Main(args : String[]) ~ Nil {
    # a small document: an object holding a list of two readings
    text := "{\"station\": \"KDEN\", \"readings\": [";
    text += "{\"hour\": 9, \"temp\": 41.5}, {\"hour\": 12, \"temp\": 55}";
    text += "]}";
    # a sample file for this example; one that is already there is left alone
    path := "tmp_example_readings.json";
    if(File->Exists(path)) {
      "{$path} is already here: move it, then run this again"->PrintLine();
      return;
    };

    FileWriter->WriteFile(path, text);

    # first pass: every token with its nesting level; using closes the file
    using(file := FileReader->New(path)) {
      parser := StreamParser->New(file);
      # each Next() moves to one token: a bracket, a label or a value
      while(parser->Next()) {
        "{$(parser->GetLevel())}  {$(parser->GetTypeName())}  {$(parser->GetTypeValue())}"->PrintLine();
      };
      # Next() also stops on bad input, so ask which it was
      if(parser->HasError()) {
        parser->GetError()->PrintLine();
      };
    };

    # second pass: skip straight to the fields you want
    using(file := FileReader->New(path)) {
      parser := StreamParser->New(file);
      while(parser->FindElement("temp")) {
        # the label was found; one more step reaches its value
        parser->Next();
        "temp: {$(parser->GetTypeValue())}"->PrintLine();
      };
    };

    # remove the sample file
    File->Delete(path);
  }
}
```

```text
$ obc -src json_stream.obs -lib json_stream
$ obr json_stream.obe
1  (+) object-start  {
1  label  station
1  string  KDEN
1  label  readings
2  (+) array-start  [
3  (+) object-start  {
3  label  hour
3  number  9
3  label  temp
3  number  41.5
2  (-) object-end  }
3  (+) object-start  {
3  label  hour
3  number  12
3  label  temp
3  number  55
2  (-) object-end  }
1  (-) array-end  ]
0  (-) object-end  }
temp: 41.5
temp: 55
```

The numbered lines are every token with its nesting level. The `temp:` lines come from the second pass,
which skipped everything else.

How it works:

1. `StreamParser->New(input)` reads from an open file, socket or pipe.
2. Each `Next()` moves to one token; `GetTypeName()`, `GetTypeValue()` and `GetLevel()` describe it.
3. `FindElement("temp")` skips to the next label with that name; one more `Next()` reaches its value.
4. `Next()` returns false both at the end and on bad input, so check `HasError()`.

## Total one field across many records

Only the current token is held, so the size of the file does not matter:

```ruby
use System.IO.Filesystem;
use Data.JSON.Stream;

class Total {
  function : Main(args : String[]) ~ Nil {
    # a sample file for this example; one that is already there is left alone
    path := "tmp_example_orders.json";
    if(File->Exists(path)) {
      "{$path} is already here: move it, then run this again"->PrintLine();
      return;
    };

    # three records, written so there is something to read
    FileWriter->WriteFile(path, "[{\"total\": 12.5}, {\"total\": 7}, {\"total\": 30.25}]");

    using(file := FileReader->New(path)) {
      parser := StreamParser->New(file);
      sum := 0.0;
      count := 0;
      # jump from one "total" to the next; only the current token is in memory
      while(parser->FindElement("total")) {
        # the label was found; the next token is its value
        parser->Next();
        sum += parser->GetTypeValue()->ToFloat();
        count += 1;
      };
      "{$count} orders, {$sum:.2} in all"->PrintLine();
    };

    File->Delete(path);
  }
}
```

```text
$ obc -src total.obs -lib json_stream
$ obr total.obe
3 orders, 49.75 in all
```

The same loop works on a file of any length.

## Detect a damaged document

A download cut short must not pass as a complete one:

```ruby
use System.IO.Filesystem;
use Data.JSON.Stream;

class Refused {
  function : Main(args : String[]) ~ Nil {
    # a sample file for this example; one that is already there is left alone
    path := "tmp_example_cut.json";
    if(File->Exists(path)) {
      "{$path} is already here: move it, then run this again"->PrintLine();
      return;
    };

    # the closing bracket is missing
    FileWriter->WriteFile(path, "[1, 2");

    using(file := FileReader->New(path)) {
      parser := StreamParser->New(file);
      # tokens before the fault are still reported
      while(parser->Next()) {
        parser->GetTypeValue()->PrintLine();
      };
      # Next() also returns false on bad input, so always ask
      if(parser->HasError()) {
        "refused: {$(parser->GetError())}"->PrintLine();
      };
    };

    File->Delete(path);
  }
}
```

```text
$ obc -src cut_off.obs -lib json_stream
$ obr cut_off.obe
[
1
2
refused: unexpected end of input, expected ',' or ']'
```

The parser prints nothing of its own: `GetError()` gives the reason, and `GetErrorLine()` and
`GetErrorColumn()` give where it was found. `SetMaxLineSize` changes the longest line the parser accepts, 16 MiB by default.

## Main classes

| Class | What you do with it |
|---|---|
| `StreamParser` | walk a document (`Next`, `FindElement`), read the current token (`GetType`, `GetTypeName`, `GetTypeValue`, `GetLevel`, `AtLevel`), check for bad input (`HasError`, `GetError`) and set limits (`Strict`, `SetMaxLineSize`) |

## More

- [JSON](json.md): the tree parser
- [JSON, XML and regular expressions guide](../guides/data_and_text.md)
- [`json_14.obs`](../../programs/deploy/json_14.obs): both parsers in one program
- [`stream_example.obs`](../../programs/frameworks/json/stream_example.obs): print every token of a file with its depth and value
- [API reference: `StreamParser`](https://www.objeck.org/api/latest/data.json.stream-streamparser.html)
- Source: [`json_stream.obs`](../../core/compiler/lib_src/json_stream.obs)
