# RSS reader

**In plain words:** RSS is how news sites and blogs publish a list of new articles that programs can read. New to Objeck? [Start here](../GETTING_STARTED.md).

Read an RSS feed from a web address or a file, and list, search or filter its items.

| | |
|---|---|
| `use` | `Web.RSS` |
| Compile with | `-lib rss,xml,net,cipher` |
| Needs | nothing for a file; network access for a URL |

## Example

The program writes a two-item feed to a file and reads it back, so it runs offline. Source: [`rss.obs`](../../programs/examples/libraries/rss.obs).

```ruby
use Collection;
use System.IO.Filesystem;
use Web.RSS;

class RssExample {
  function : Main(args : String[]) ~ Nil {
    # a small feed: one channel and two items, the second without a date
    feed := "<rss version=\"2.0\"><channel>";
    feed += "<title>Objeck News</title><link>https://www.objeck.org</link>";
    feed += "<description>Sample feed</description>";
    feed += "<item><title>First post</title><link>https://www.objeck.org/1</link>";
    feed += "<description>Hello</description><pubDate>Mon, 05 Jan 2026 10:00:00 GMT</pubDate></item>";
    feed += "<item><title>Second post</title><link>https://www.objeck.org/2</link>";
    feed += "<description>Again</description></item>";
    feed += "</channel></rss>";
    # a sample file for this example; one that is already there is left alone
    path := "tmp_example_feed.xml";
    if(File->Exists(path)) {
      "{$path} is already here: move it, then run this again"->PrintLine();
      return;
    };

    # written to a file so the program needs no network
    FileWriter->WriteFile(path, feed);

    # reads and parses in one step; a URL works here too
    reader := RSSReader->New(path);
    # check before asking for anything: the read may have failed
    if(reader->IsOk()) {
      # the channel describes the feed as a whole
      channel := reader->GetChannel();
      "{$(channel->GetTitle())} - {$(channel->GetDescription())}"->PrintLine();

      # the items, in the order the feed lists them
      posts := reader->GetPosts()<RSSPost>;
      each(post in posts) {
        "* {$(post->GetTitle())} ({$(post->GetLink())})"->PrintLine();
        # a date is optional in RSS, so it may be Nil
        date := post->GetDate();
        if(date <> Nil) {
          "  {$date}"->PrintLine();
        };
      };
    }
    else {
      "not a readable RSS feed"->PrintLine();
    };

    # remove the sample file
    File->Delete(path);
  }
}
```

```text
$ obc -src rss.obs -lib rss,xml,net,cipher
$ obr rss.obe
Objeck News - Sample feed
* First post (https://www.objeck.org/1)
  Mon, 05 Jan 2026 10:00:00 GMT
* Second post (https://www.objeck.org/2)
```

The second item has no publication date, so no date line follows it.

How it works:

1. `RSSReader->New` takes an `http` or `https` URL, or a file path, then fetches and parses it.
2. `IsOk()` is false when the feed cannot be read or is not RSS.
3. `GetChannel()` describes the feed; `GetPosts()` returns the items in feed order. An item is listed when
   it has a title, a link and a description.

## Find items about a topic

The items are ordinary objects in a `Vector`, so filter them with string methods:

```ruby
use Collection;
use System.IO.Filesystem;
use Web.RSS;

class Search {
  function : Main(args : String[]) ~ Nil {
    # a two-item feed, written to a file so this runs offline
    feed := "<rss version=\"2.0\"><channel><title>Feed</title><link>x</link><description>d</description>";
    feed += "<item><title>Release notes</title><link>/a</link><description>Version 2 is out</description></item>";
    feed += "<item><title>Meetup</title><link>/b</link><description>See you there</description></item>";
    feed += "</channel></rss>";
    # a sample file for this example; one that is already there is left alone
    path := "tmp_example_search.xml";
    if(File->Exists(path)) {
      "{$path} is already here: move it, then run this again"->PrintLine();
      return;
    };

    FileWriter->WriteFile(path, feed);

    # fetch and parse; a URL works the same way
    reader := RSSReader->New(path);
    if(reader->IsOk()) {
      # look for the word in each item's title and description
      posts := reader->GetPosts()<RSSPost>;
      each(post in posts) {
        text := "{$(post->GetTitle())} {$(post->GetDescription())}"->ToLower();
        if(text->Has("release")) {
          title := post->GetTitle();
          link := post->GetLink();
          "{$title} -> {$link}"->PrintLine();
        };
      };
    };

    # a feed that cannot be read is reported, not thrown
    missing := RSSReader->New("no_such_file.xml");
    "missing feed is ok: {$(missing->IsOk())}"->PrintLine();

    File->Delete(path);
  }
}
```

```text
$ obc -src search.obs -lib rss,xml,net,cipher
$ obr search.obe
Release notes -> /a
missing feed is ok: false
```

A reader that failed reports `IsOk()` false, so test it before asking for the channel or the posts.

## Main classes

| Class | What you do with it |
|---|---|
| `RSSReader` | load a feed (`New(url_or_path)`), check it (`IsOk`), then `GetChannel` and `GetPosts` |
| `RSSChannel` | read the feed's `GetTitle`, `GetDescription`, `GetLink` |
| `RSSPost` | read an item's `GetTitle`, `GetDescription`, `GetLink`, `GetDate` (`Nil` when it has none) |

## More

- [`rss_reader_24.obs`](../../programs/deploy/rss_reader_24.obs): reads a live news feed
- [XML](xml.md): for feeds in other XML formats
- [API reference: `RssReader`](https://www.objeck.org/api/latest/web.rss-rssreader.html)
- Source: [`rss.obs`](../../core/compiler/lib_src/rss.obs)
