# XML

**In plain words:** XML is a way of writing data as text using tags, a lot like the HTML of web pages. New to Objeck? [Start here](../GETTING_STARTED.md).

Parse XML, pull out elements and attributes by name or by path, and write XML of your own.

| | |
|---|---|
| `use` | `Data.XML` |
| Compile with | `-lib xml` |
| Needs | nothing |

## Example

The program reads a two-book library. Source: [`xml.obs`](../../programs/examples/libraries/xml.obs).

```ruby
use Data.XML;

class XmlExample {
  function : Main(args : String[]) ~ Nil {
    text := "<library><book year=\"1984\"><title>Neuromancer</title></book>";
    text += "<book year=\"1992\"><title>Snow Crash</title></book></library>";

    # building the parser reads nothing yet; Parse does, and reports failure
    parser := XmlParser->New(text);
    if(<>parser->Parse()) {
      "parse error: {$(parser->GetError())}"->PrintLine();
      return;
    };

    # start at the root element and ask for children by name
    books := parser->GetRoot()->GetChildren("book");
    each(book in books) {
      # an attribute belongs to the element, a title is a child element
      year := book->GetAttribute("year")->GetValue();
      title := book->GetFirstChild("title")->GetContent();
      "{$title} ({$year})"->PrintLine();
    };

    # or name the whole path and get every match at once
    titles := parser->FindElements("/library/book/title");
    count := titles->Size();
    "titles found: {$count}"->PrintLine();
  }
}
```

```text
$ obc -src xml.obs -lib xml
$ obr xml.obe
Neuromancer (1984)
Snow Crash (1992)
titles found: 2
```

Both ways of finding the books give the same two elements; the path form needs no loop over the root.

How it works:

1. `XmlParser->New(text)` only holds the text. `Parse()` reads it and returns false for bad XML.
2. `GetRoot()` is the top element. `GetChildren(name)` and `GetFirstChild(name)` move down.
3. `GetAttribute(name)->GetValue()` reads an attribute and `GetContent()` the text inside an element.
4. `FindElements("/library/book/title")` names each level from the root.

## Read attributes

Settings often live in attributes of self-closing tags:

```ruby
use Data.XML;

class Attributes {
  function : Main(args : String[]) ~ Nil {
    # two servers, each described by its attributes
    text := "<servers><server name=\"a\" port=\"80\"/><server name=\"b\" port=\"443\"/></servers>";
    parser := XmlParser->New(text);
    if(<>parser->Parse()) {
      parser->GetError()->PrintLine();
      return;
    };

    # each element carries its attributes; a missing one is Nil
    servers := parser->GetRoot()->GetChildren("server");
    each(server in servers) {
      name := server->GetAttribute("name")->GetValue();
      port := server->GetAttribute("port")->GetValue();
      "{$name}: port {$port}"->PrintLine();
    };
  }
}
```

```text
$ obc -src attributes.obs -lib xml
$ obr attributes.obe
a: port 80
b: port 443
```

`GetAttribute` returns `Nil` when the element has no such attribute, so check it for input you do not control.

## Write XML

Start a builder with the root element's name and add elements to it:

```ruby
use Data.XML;

class Write {
  function : Main(args : String[]) ~ Nil {
    # the builder starts with the root element
    builder := XmlBuilder->New("order");
    order := builder->GetRoot();

    # one child element with an attribute and text
    item := XmlElement->New(XmlElement->Type->ELEMENT, "item");
    item->AddAttribute(XmlAttribute->New("qty", "2"));
    # SetEncodedContent escapes <, > and & for you
    item->SetEncodedContent("nuts & bolts");
    # an attribute value is escaped as the element is written
    item->AddAttribute(XmlAttribute->New("note", "say \"when\""));
    order->AddChild(item);

    builder->ToString()->PrintLine();
  }
}
```

```text
$ obc -src write.obs -lib xml
$ obr write.obe
<order><item qty="2" note="say &quot;when&quot;">nuts &amp; bolts</item></order>
```

`SetEncodedContent` escapes text for you, and attribute values are escaped as the element is written; a
reference XML already knows, such as `&amp;`, is left as it is. `SetContent` writes content exactly as
given, so pass untrusted text to `SetEncodedContent`. `GetDecodedContent` and `GetDecodedValue` reverse
the escaping when reading.

## Main classes

| Class | What you do with it |
|---|---|
| `XmlParser` | parse (`Parse`), learn why it failed (`GetError`), get the top element (`GetRoot`) or every match for a path (`FindElements`) |
| `XmlElement` | read (`GetName`, `GetContent`, `GetAttribute`, `GetChildren`, `GetFirstChild`) and build (`AddChild`, `AddAttribute`, `SetEncodedContent`) |
| `XmlAttribute` | a name and a value; `GetValue`, `GetDecodedValue` |
| `XmlBuilder` | start a document (`New(root_name)`), fill `GetRoot()`, write it with `ToString` |

## More

- [JSON, XML and regular expressions guide](../guides/data_and_text.md): the three together, and what each does with missing or broken input
- [`xml_15.obs`](../../programs/deploy/xml_15.obs): a longer program that ships with a release
- [API reference: `XmlParser`](https://www.objeck.org/api/latest/data.xml-xmlparser.html)
- Source: [`xml.obs`](../../core/compiler/lib_src/xml.obs)
