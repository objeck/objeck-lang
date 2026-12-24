# HTTP/3 (QUIC) client

**In plain words:** Fetch data from a web site, the way a browser does, using the newest version of HTTP. New to Objeck? [Start here](../GETTING_STARTED.md).

Call web services over HTTP/3, which runs on QUIC over UDP. The methods match the HTTP/2 client's. There is
no HTTP/3 server class.

| | |
|---|---|
| `use` | `Web.HTTP` |
| Compile with | `-lib net_quic,net,cipher` |
| Needs | a server that speaks HTTP/3 and outbound UDP (the examples call quic.nginx.org); on Windows, Windows 11 or later |

## Example

The same page is fetched through a client object and through the one-line function. Source: [`http3.obs`](../../programs/examples/libraries/http3.obs).

```ruby
use Web.HTTP;

class Http3Example {
  function : Main(args : String[]) ~ Nil {
    # opens a QUIC connection, which is UDP rather than TCP
    client := Http3Client->New("quic.nginx.org");
    if(<>client->IsConnected()) {
      "could not connect over QUIC"->PrintLine();
      return;
    };
    # a request names only the path; the host was fixed when connecting
    response := client->Get("/");
    if(response <> Nil) {
      "GET /: {$(response->GetCode())}"->PrintLine();
    };
    # release the connection
    client->Close();

    # the one-line form, for a single request to a full URL
    quick := Http3Client->QuickGet(Url->New("https://quic.nginx.org/"));
    if(quick <> Nil) {
      "QuickGet: {$(quick->GetCode())}"->PrintLine();
    };
  }
}
```

```text
$ obc -src http3.obs -lib net_quic,net,cipher
$ obr http3.obe
GET /: 200
QuickGet: 200
```

Both answers are status 200, each received over QUIC.

How it works:

1. `Http3Client->New(host)` opens a QUIC connection on port 443.
2. `Get`, `Post` and the rest take a path and return a `Response`, or `Nil`.
3. `Close()` releases the connection. `QuickGet` does it all for one URL.

## Fall back to HTTPS

Some networks block UDP and many servers offer no HTTP/3, so keep a second way:

```ruby
use Web.HTTP;

class Fallback {
  function : Main(args : String[]) ~ Nil {
    # this host speaks HTTP/3
    Fetch("quic.nginx.org", "/");
    # httpbin.org does not speak HTTP/3
    Fetch("httpbin.org", "/status/200");
  }

  function : Fetch(host : String, path : String) ~ Nil {
    url := Url->New("https://{$host}{$path}");

    # try QUIC first
    response := Http3Client->QuickGet(url);
    if(response <> Nil) {
      "{$host}: HTTP/3 {$(response->GetCode())}"->PrintLine();
      return;
    };

    # UDP may be blocked, or the server may not offer it: use TCP
    response := HttpsClient->QuickGet(url);
    if(response <> Nil) {
      "{$host}: HTTPS {$(response->GetCode())}"->PrintLine();
    };
  }
}
```

```text
$ obc -src fallback.obs -lib net_quic,net,cipher
$ obr fallback.obe
quic.nginx.org: HTTP/3 200
httpbin.org: HTTPS 200
```

`QuickGet` returns `Nil` when no HTTP/3 answer arrives, which is the moment to use `HttpsClient` (in the
`net` library) or [`Http2Client`](http2.md). Trying QUIC first costs a wait on hosts that do not offer it.

## Main classes

| Class | What you do with it |
|---|---|
| `Http3Client` | connect (`New(host, port)`, `IsConnected`), set headers (`AddHeader`, `RemoveHeader`), send (`Get`, `Post`, `Put`, `Patch`, `Delete`) and `Close` |
| `Http3Client` functions | send one request: `QuickGet`, `QuickPost`, `QuickPut`, `QuickPatch`, `QuickDelete` |
| `Response` | read the reply: `GetCode`, `GetType`, `GetContent`, `GetContentText` |

## More

- [HTTP client and web server guide](../guides/http.md). The time limits described there do not apply to
  the HTTP/3 client.
- [HTTP/2 and HTTP/3 on macOS](../macos_http2_http3.md). The transport is WinHTTP over MsQuic on Windows and
  ngtcp2 with nghttp3 on Linux and macOS.
- [HTTP/2 client](http2.md)
- [API reference: `Http3Client`](https://www.objeck.org/api/latest/web.http-http3client.html)
- Source: [`net_quic.obs`](../../core/compiler/lib_src/net_quic.obs)
