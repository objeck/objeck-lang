# CSV

**In plain words:** A CSV file is a table saved as text, one row per line, with commas between the columns. Spreadsheets can save them. New to Objeck? [Start here](../GETTING_STARTED.md).

Load comma-separated data, read it by column name, filter and total it, and write it back.

| | |
|---|---|
| `use` | `Data.CSV` |
| Compile with | `-lib csv` |
| Needs | nothing |

## Example

The program reads a small table, totals a column and writes a row whose fields need quoting. Source: [`csv.obs`](../../programs/examples/libraries/csv.obs).

```ruby
use Data.CSV;

class CsvExample {
  function : Main(args : String[]) ~ Nil {
    # a header line, then data; one city holds a comma, so it is quoted
    text := "name,city,score\nAda,London,92\nGrace,\"New York, NY\",88\nAlan,London,79\n";
    # parse the whole text, and check it was well formed
    table := CsvTable->New(text);
    if(<>table->IsParsed()) {
      "bad CSV: {$(table->GetError())}"->PrintLine();
      return;
    };

    # row 0 is the header, so data rows start at 1
    for(i := 1; i < table->Size(); i += 1;) {
      row := table->Get(i);
      name := row->Get("name");
      city := row->Get("city");
      score := row->Get("score");
      "{$name} | {$city} | {$score}"->PrintLine();
    };

    # a column can total or average itself
    average := table->ColumnValues("score")->Average();
    "average score: {$average:.1}"->PrintLine();
    # count the rows whose column holds a given value
    londoners := table->CountMatches("city", "London");
    "rows from London: {$londoners}"->PrintLine();

    # writing: only the fields that need quotes get them
    CsvTable->FormatRow(["Linus", "says \"hi\", leaves"])->PrintLine();
  }
}
```

```text
$ obc -src csv.obs -lib csv
$ obr csv.obe
Ada | London | 92
Grace | New York, NY | 88
Alan | London | 79
average score: 86.3
rows from London: 2
Linus,"says ""hi"", leaves"
```

`Grace` keeps the comma inside `New York, NY` because that field is quoted. The last line is written the
same way: quotes around the fields that need them.

How it works:

1. `CsvTable->New(text)` parses a string; the first line is the header. `IsParsed()` and `GetError()` report
   bad input.
2. `Get(i)` returns a row. Row 0 is the header, so data starts at 1.
3. `ColumnValues(name)` gives a column to total or average; `CountMatches` counts rows.
4. `FormatRow` turns values into one CSV line.

## Filter a file with another delimiter

Pass the delimiter as a second argument, and use `Matches` to keep the rows you want:

```ruby
use Data.CSV;

class Filter {
  function : Main(args : String[]) ~ Nil {
    # semicolons instead of commas: name the delimiter
    text := "item;region;qty\nwidget;east;10\ngadget;west;4\ngizmo;east;3\n";
    table := CsvTable->New(text, ';');

    # Matches returns a smaller table that keeps the header row
    east := table->Matches("region", "east");
    if(east <> Nil) {
      east->ToString()->Print();
      total := east->ColumnValues("qty")->Sum();
      "units in the east: {$total:.0}"->PrintLine();
    };
  }
}
```

```text
$ obc -src filter.obs -lib csv
$ obr filter.obe
"item";"region";"qty"
"widget";"east";"10"
"gizmo";"east";"3"
units in the east: 13
```

The result of `Matches` is a `CsvTable`, so the same column methods work on it.

## Write a file and export it as JSON

Read a file with `FileReader->ReadFile` and hand the text to `CsvTable`:

```ruby
use Data.CSV;
use System.IO.Filesystem;

class Export {
  function : Main(args : String[]) ~ Nil {
    # build the file one row at a time; FormatRow quotes what needs quoting
    out := CsvTable->FormatRow(["name", "note"]);
    out += "\n";
    out += CsvTable->FormatRow(["Ada", "first, of many"]);
    out += "\n";
    # a sample file for this example; one that is already there is left alone
    path := "tmp_example_notes.csv";
    if(File->Exists(path)) {
      "{$path} is already here: move it, then run this again"->PrintLine();
      return;
    };

    FileWriter->WriteFile(path, out);

    # read it back and turn it into JSON
    table := CsvTable->New(FileReader->ReadFile(path));
    table->ToJson()->PrintLine();

    File->Delete(path);
  }
}
```

```text
$ obc -src export.obs -lib csv
$ obr export.obe
[{"name":"Ada","note":"first, of many"}]
```

`ToJson` returns one object per data row, keyed by the header names.

## Main classes

| Class | What you do with it |
|---|---|
| `CsvTable` | load (`New(text)`, `New(text, delimiter)`, `IsParsed`, `GetError`), read (`Get`, `Size`, `GetHeaders`, `ColumnValues`, `UniqueColumnValues`), select (`Matches`, `Contains`, `CountMatches`) and write (`FormatRow`, `ToString`, `ToJson`) |
| `CsvRow` | read or change one row: `Get` by name or position, `Set`, `Sum`, `Average`, `Median` |
| `CsvColumn` | work on one column: `Get`, `Size`, `Sum`, `Average`, `Median` |

## More

- [`csv_16.obs`](../../programs/deploy/csv_16.obs): a longer tour that also reads a data file
- [Query.Structured](../guides/query.md): run SQL over a CSV file
- [API reference: `CsvTable`](https://www.objeck.org/api/latest/data.csv-csvtable.html)
- Source: [`csv.obs`](../../core/compiler/lib_src/csv.obs)
