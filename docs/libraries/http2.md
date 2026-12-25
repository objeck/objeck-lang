# HTTP/2 client

**In plain words:** Fetch data from a web site, the way a browser does, using the HTTP/2 protocol. New to Objeck? [Start here](../GETTING_STARTED.md).

Call web services over HTTP/2: send GET, POST, PUT, PATCH and DELETE requests, and run several on one
connection. There is no HTTP/2 server class.

| | |
|---|---|
| `use` | `Web.HTTP` |
| Compile with | `-lib net_h2,net,cipher,json` |
| Needs | a server that speaks HTTP/2 over TLS (the examples call httpbin.org) |

## Example

Two requests share a connection, then a third is made in one line. Source: [`http2.obs`](../../programs/examples/libraries/http2.obs).

```ruby
use Web.HTTP;
use Data.JSON;

class Http2Example {
  function : Main(args : String[]) ~ Nil {
    # one client is one connection, opened to port 443 here
    client := Http2Client->New("httpbin.org");
    if(<>client->IsConnected()) {
      "could not connect to httpbin.org"->PrintLine();
      return;
    };
    # a header added here goes with every request on this client
    client->AddHeader("x-demo", "objeck");

    # both requests travel on the same TLS connection; Nil means no response came
    got := client->Get("/get");
    if(got <> Nil) {
      "GET /get: {$(got->GetCode())}"->PrintLine();
    };

    # a POST takes the body as bytes and says what kind of data it is
    body := "{\"lang\":\"objeck\"}"->ToByteArray();
    posted := client->Post("/post", body, "application/json");
    if(posted <> Nil) {
      "POST /post: {$(posted->GetCode())}"->PrintLine();
      # httpbin echoes the JSON it received, which shows the body arrived
      reply := JsonParser->TextToElement(posted->GetContentText());
      if(reply <> Nil) {
        sent := reply->Get("json")->ToString();
        "the server read: {$sent}"->PrintLine();
      };
    };
    # give the connection back once the requests are done
    client->Close();

    # for a single request, one call connects, sends and closes
    quick := Http2Client->QuickGet(Url->New("https://httpbin.org/status/204"));
    if(quick <> Nil) {
      "QuickGet /status/204: {$(quick->GetCode())}"->PrintLine();
    };
  }
}
```

```text
$ obc -src http2.obs -lib net_h2,net,cipher,json
$ obr http2.obe
GET /get: 200
POST /post: 200
the server read: {"lang":"objeck"}
QuickGet /status/204: 204
```

Each line reports the status code the server answered with; the third shows the server received the
posted JSON.

How it works:

1. `Http2Client->New(host)` connects with TLS; `IsConnected()` says whether it worked.
2. `Get` and `Post` take a path and return a `Response`, or `Nil` if the request failed.
3. `Close()` ends the connection. `QuickGet` does all of this for one request.

## Send your own headers

The one-line form takes a `Map` of headers:

```ruby
use Web.HTTP;
use Data.JSON;
use Collection;

class Headers {
  function : Main(args : String[]) ~ Nil {
    # the headers to send with this one request
    headers := Map->New()<String, String>;
    headers->Insert("x-demo", "objeck");

    response := Http2Client->QuickGet(Url->New("https://httpbin.org/headers"), headers);
    # Nil means the request never got an answer
    if(response = Nil) {
      "no response"->PrintLine();
      return;
    };

    # httpbin sends the headers it received back as JSON
    reply := JsonParser->TextToElement(response->GetContentText());
    if(reply <> Nil) {
      seen := reply->Get("headers")->Get("X-Demo")->GetString();
      "{$(response->GetCode())}: the server saw x-demo = {$seen}"->PrintLine();
    };
  }
}
```

```text
$ obc -src headers.obs -lib net_h2,net,cipher,json
$ obr headers.obe
200: the server saw x-demo = objeck
```

`QuickPost`, `QuickPut`, `QuickPatch` and `QuickDelete` accept headers the same way.

## Handle a server you cannot reach

Connection failures are reported through the client, not thrown:

```ruby
use Web.HTTP;

class Failure {
  function : Main(args : String[]) ~ Nil {
    # nothing listens on port 1, so the connection is refused
    client := Http2Client->New("127.0.0.1", 1);
    if(client->IsConnected()) {
      "connected"->PrintLine();
    }
    else {
      "not connected"->PrintLine();
    };
    client->Close();
  }
}
```

```text
$ obc -src refused.obs -lib net_h2,net,cipher,json
$ obr refused.obe
not connected
```

Check `IsConnected()` before the first request, and test each `Response` for `Nil` after it.

## Main classes

| Class | What you do with it |
|---|---|
| `Http2Client` | connect (`New(host, port)`, port 443 by default, `IsConnected`), set headers (`AddHeader`, `RemoveHeader`), send (`Get`, `Post`, `Put`, `Patch`, `Delete`) and `Close` |
| `Http2Client` functions | send one request without managing a client: `QuickGet`, `QuickPost`, `QuickPut`, `QuickPatch`, `QuickDelete` |
| `Response` | read the reply: `GetCode`, `GetType`, `GetContent` (bytes), `GetContentText` (`Nil` if the body is not text) |

## More

- [HTTP client and web server guide](../guides/http.md): the HTTP/1.1 client and server. The time limits
  described there (`SetDeadline` and friends) do not apply to the HTTP/2 client.
- [HTTP/2 and HTTP/3 on macOS](../macos_http2_http3.md)
- [HTTP/3 client](http3.md)
- [API reference: `Http2Client`](https://www.objeck.org/api/latest/web.http-http2client.html)
- Source: [`net_h2.obs`](../../core/compiler/lib_src/net_h2.obs)
