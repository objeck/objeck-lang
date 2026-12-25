# Web.Server

**In plain words:** A web server answers requests from browsers. You write the method that decides what to send back. New to Objeck? [Start here](../GETTING_STARTED.md).

Serve HTTP from your program by writing one method: it receives every request and fills in the response. For
routes, query parameters and multipart forms, use the [`Web.HTTP.Server` engine](../guides/http.md) it runs
on.

| | |
|---|---|
| `use` | `Web.Server` |
| Compile with | `-lib web_server,net,net_server,json,cipher` |
| Needs | nothing |

## Example

The program starts a server on a free local port, calls it three times with the HTTP client and stops it. Source: [`web_server.obs`](../../programs/examples/libraries/web_server.obs).

```ruby
use System.Concurrency;
use Web.Server;

class Api from Web.Server.Handler {
  New() {
    Parent();
  }

  # every request, whatever its path or verb, arrives here
  method : public : Process(request : Request, response : Response) ~ Bool {
    # route on the path; check the verb where it matters
    path := request->GetRequestUrl();
    if(path->Equals("/hello")) {
      response->SetContentType("text/plain");
      response->WriteBody("hello");
    }
    else if(path->Equals("/echo") & request->GetMethod() = Request->Method->POST) {
      # send back exactly the bytes that were posted
      response->SetContentType("text/plain");
      response->WriteBody(request->ReadBody());
    }
    else {
      response->SetContentType("text/plain");
      response->WriteBody("nothing at {$path}");
    };
    # false means the response is complete
    return false;
  }
}

class WebServerExample {
  function : Main(args : String[]) ~ Nil {
    # Serve() blocks, so run it on a thread; port 0 picks a free port
    server := Thread->New() {
      New() {
        Parent();
      }

      method : public : Run(arg : System.Base) ~ Nil {
        Web.HTTP.Server.WebServer->Serve(Api->New()->GetClass(), "127.0.0.1", 0);
      }
    };
    server->Execute(Nil);

    # wait until it is listening, then ask which port it got
    # stop with an error if it cannot start, rather than wait for ever
    waited := 0;
    while(Web.HTTP.Server.WebServer->GetBoundPort() = 0) {
      if(waited >= 5000) {
        "the server could not start"->ErrorLine();
        Runtime->Exit(1);
      };
      Thread->Sleep(25);
      waited += 25;
    };
    base := "http://127.0.0.1:{$(Web.HTTP.Server.WebServer->GetBoundPort())}";

    # call it three ways: a GET, a POST with a body and an unknown path
    client := Web.HTTP.HttpClient->New();
    hello := client->Get(Web.HTTP.Url->New("{$base}/hello"));
    "GET /hello: {$(hello->GetCode())} {$(hello->GetContentText())}"->PrintLine();

    body := "ping"->ToByteArray();
    echo := client->Post(Web.HTTP.Url->New("{$base}/echo"), body, "text/plain");
    "POST /echo: {$(echo->GetCode())} {$(echo->GetContentText())}"->PrintLine();

    missing := client->Get(Web.HTTP.Url->New("{$base}/missing"));
    "GET /missing: {$(missing->GetCode())} {$(missing->GetContentText())}"->PrintLine();

    # ends Serve, so the server thread can finish
    Web.HTTP.Server.WebServer->Stop();
  }
}
```

```text
$ obc -src web_server.obs -lib web_server,net,net_server,json,cipher
$ obr web_server.obe
GET /hello: 200 hello
POST /echo: 200 ping
GET /missing: 200 nothing at /missing
```

An unknown path still answers 200, because the handler chose the body and left the status alone.

How it works:

1. Inherit from `Web.Server.Handler` and override `Process(request, response)`.
2. Branch on `request->GetRequestUrl()` and `request->GetMethod()`.
3. Set the content type, write the body and return `false`.
4. `Web.Server.Handler->Serve(class, port)` blocks while it serves; `Web.HTTP.Server.WebServer->Stop()`
   ends it.

## Read a query string and answer with JSON

`ParseUrlEncoding` decodes the part after `?` into names and values:

```ruby
use System.Concurrency;
use Web.Server;

class Api from Web.Server.Handler {
  New() {
    Parent();
  }

  method : public : Process(request : Request, response : Response) ~ Bool {
    url := request->GetRequestUrl();
    if(url->StartsWith("/search?")) {
      # decode the query string into names and values
      query := url->SubString(8, url->Size() - 8);
      args := Request->ParseUrlEncoding(query);
      response->SetContentType("application/json");
      term := args->Find("q");
      response->WriteBody("{\"searched\":\"{$term}\"}");
    }
    else if(url->Equals("/quit")) {
      response->WriteBody("bye");
      # stop the server from inside a request
      Web.HTTP.Server.WebServer->Stop();
    };
    return false;
  }
}

class Query {
  function : Main(args : String[]) ~ Nil {
    # Serve() blocks, so run it on a thread; port 0 picks a free port
    server := Thread->New() {
      New() {
        Parent();
      }

      method : public : Run(arg : System.Base) ~ Nil {
        Web.HTTP.Server.WebServer->Serve(Api->New()->GetClass(), "127.0.0.1", 0);
      }
    };
    server->Execute(Nil);
    # wait until it is listening before calling it
    # stop with an error if it cannot start, rather than wait for ever
    waited := 0;
    while(Web.HTTP.Server.WebServer->GetBoundPort() = 0) {
      if(waited >= 5000) {
        "the server could not start"->ErrorLine();
        Runtime->Exit(1);
      };
      Thread->Sleep(25);
      waited += 25;
    };
    base := "http://127.0.0.1:{$(Web.HTTP.Server.WebServer->GetBoundPort())}";

    # search for two words, then ask the server to stop
    client := Web.HTTP.HttpClient->New();
    found := client->Get(Web.HTTP.Url->New("{$base}/search?q=ada+lovelace"));
    found->GetContentText()->PrintLine();
    bye := client->Get(Web.HTTP.Url->New("{$base}/quit"));
    bye->GetContentText()->PrintLine();

    # returns once Serve has returned
    server->Join();
    "server stopped"->PrintLine();
  }
}
```

```text
$ obc -src query.obs -lib web_server,net,net_server,json,cipher
$ obr query.obe
{"searched":"ada lovelace"}
bye
server stopped
```

The URL holds the path and the query together, so match the start of it. A handler can stop the server, as
`/quit` does here; do not offer that on a public server.

## Main classes

| Class | What you do with it |
|---|---|
| `Handler` | answer requests (`Process`, which you write) and start serving (`Serve(class, port)`) |
| `Request` | inspect a request: `GetMethod`, `GetRequestUrl`, `GetHeader`, `ReadBody`, `GetRemoteAddress`, `ParseUrlEncoding` |
| `Response` | shape the reply: `SetContentType`, `SetHeader`, `RemoveHeader`, `WriteBody`, `Redirect`, `ClearAll` |

## More

- [HTTP client and web server guide](../guides/http.md): routes, query parameters and time limits
- [`web_server_23.obs`](../../programs/deploy/web_server_23.obs): the same idea on `Web.HTTP.Server`
- [`weather_data.obs`](../../programs/frameworks/web/weather/weather_data.obs): turn a weather forecast into an HTML page
- [Design notes](../web_server_design.md)
- [API reference: `Handler`](https://www.objeck.org/api/latest/web.server-handler.html)
- Source: [`web_server.obs`](../../core/compiler/lib_src/web_server.obs)
