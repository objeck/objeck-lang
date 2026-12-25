# JSON

**In plain words:** JSON is a way of writing data as text, such as {"name": "Ada"}. Web services use it everywhere. New to Objeck? [Start here](../GETTING_STARTED.md).

Read JSON text into a tree you can walk, check that a document is well formed, change it, and write it back
as text.

| | |
|---|---|
| `use` | `Data.JSON` |
| Compile with | `-lib json` |
| Needs | nothing |

## Example

The program parses a small document, reads fields and an array, adds a field and writes it out. Source: [`json.obs`](../../programs/examples/libraries/json.obs).

```ruby
use Data.JSON;

class JsonExample {
  function : Main(args : String[]) ~ Nil {
    # parse text into a tree; Nil means it was not JSON
    text := "{\"name\": \"Ada\", \"age\": 36, \"langs\": [\"en\", \"fr\"]}";
    root := JsonParser->TextToElement(text);
    if(root = Nil) {
      "not JSON"->PrintLine();
      return;
    };

    # read fields by name, with the getter that matches the type
    name := root->Get("name")->GetString();
    age := root->Get("age")->GetInt();
    "{$name} is {$age}"->PrintLine();

    # walk an array by position
    langs := root->Get("langs");
    for(i := 0; i < langs->Size(); i += 1;) {
      lang := langs->Get(i)->GetString();
      "speaks {$lang}"->PrintLine();
    };

    # change the tree and write it back out as text
    root->Insert("active", true);
    root->ToString()->PrintLine();

    # a document cut short is refused, not half read
    cut := JsonParser->TextToElement("{\"name\": ");
    "cut-off text gives Nil: {$(cut = Nil)}"->PrintLine();
  }
}
```

```text
$ obc -src json.obs -lib json
$ obr json.obe
Ada is 36
speaks en
speaks fr
{"active":true,"age":36,"langs":["en","fr"],"name":"Ada"}
cut-off text gives Nil: true
```

The last line shows that cut-off text is refused. Object fields are written in name order, not the order
they were added.

How it works:

1. `JsonParser->TextToElement` parses the whole text and returns the root element, or `Nil`.
2. `Get(name)` and `Get(index)` move down the tree; `GetString`, `GetInt`, `GetFloat` and `GetBool` read a
   value.
3. `Insert` adds a field to an object, `Add` appends to an array, and `ToString` writes the tree as text.

## Read a file and report what is wrong

Use a `JsonParser` object instead of the one-line function when you want the reason for a failure:

```ruby
use Data.JSON;
use System.IO.Filesystem;

class ReadFile {
  function : Main(args : String[]) ~ Nil {
    # a sample file for this example; one that is already there is left alone
    path := "tmp_example_config.json";
    if(File->Exists(path)) {
      "{$path} is already here: move it, then run this again"->PrintLine();
      return;
    };

    # write a sample file to read
    FileWriter->WriteFile(path, "{\"name\": \"demo\", \"port\": 8080}");

    # FileToText gives Nil when the file cannot be read or is not text
    text := JsonParser->FileToText(path);
    parser := JsonParser->New(text);
    if(<>parser->Parse()) {
      "bad config: {$(parser->GetError())}"->PrintLine();
      return;
    };
    root := parser->GetRoot();

    # check a field is there before reading it
    port := 80;
    if(root->Has("port")) {
      port := root->Get("port")->GetInt();
    };
    "port {$port}"->PrintLine();

    # the same parser says why text was refused
    broken := JsonParser->New("{\"port\": 8080,}");
    if(<>broken->Parse()) {
      "refused: {$(broken->GetError())}"->PrintLine();
    };

    File->Delete(path);
  }
}
```

```text
$ obc -src read_config.obs -lib json
$ obr read_config.obe
port 8080
refused: *** Expected identifier *** 
```

`FileToText` returns `Nil` for a file it cannot read, so a missing file ends up as a parse failure too.
`Has` lets you supply a default for a field that may be absent.

## Build a nested document

Make objects and arrays as elements and put one inside another:

```ruby
use Data.JSON;

class Build {
  function : Main(args : String[]) ~ Nil {
    # an object to hold named values
    order := JsonElement->New(JsonElement->JsonType->OBJECT);
    order->Insert("id", 7);
    order->Insert("paid", true);

    # an array of objects nests inside it
    lines := JsonElement->New(JsonElement->JsonType->ARRAY);
    line := JsonElement->New(JsonElement->JsonType->OBJECT);
    line->Insert("item", "widget");
    line->Insert("qty", 3);
    lines->Add(line);
    order->Insert("lines", lines);

    # write the whole tree as text
    order->ToString()->PrintLine();

    # reach into the tree with a path instead of one Get per level
    first := order->FindElements("lines/[0]/item")->GetString();
    "first item: {$first}"->PrintLine();
  }
}
```

```text
$ obc -src build.obs -lib json
$ obr build.obe
{"id":7,"lines":[{"item":"widget","qty":3}],"paid":true}
first item: widget
```

A path passed to `FindElements` names fields with `/` and array positions as `[0]` or `[last]`.

## Main classes

| Class | What you do with it |
|---|---|
| `JsonParser` | parse text (`TextToElement`, `Parse`, `GetRoot`), learn why it failed (`GetError`), read a file (`FileToText`), tighten or relax the rules (`Strict`, `TextToElementLenient`) |
| `JsonElement` | read values (`Get`, `Has`, `Size`, `GetNames`, `GetString`, `GetInt`, `GetFloat`, `GetBool`, `IsNull`), change them (`Insert`, `Add`), search (`FindElements`) and write (`ToString`, `ToFormattedString`) |
| `JsonBuilder` | build a document as a chain of `PushObject`, `PushArray`, `Add`, `Insert` and `Pop` calls |

## More

- [JSON, XML and regular expressions guide](../guides/data_and_text.md): the three together, and what each does with missing or broken input
- [Streaming JSON](json_stream.md): for documents too large to hold as a tree
- [`json_14.obs`](../../programs/deploy/json_14.obs): a longer program that ships with a release
- [API reference: `JsonElement`](https://www.objeck.org/api/latest/data.json-jsonelement.html)
- Source: [`json.obs`](../../core/compiler/lib_src/json.obs)
