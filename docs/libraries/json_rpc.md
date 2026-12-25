# JSON-RPC

**In plain words:** One program asks another to run a function and send back the result, over a network. New to Objeck? [Start here](../GETTING_STARTED.md).

Let one program call functions in another over TCP, with JSON arguments and results (JSON-RPC 2.0, one
message per line, not HTTP). To offer tools to an AI client, use [MCP](../MCP_WALKTHROUGH.md) instead.

| | |
|---|---|
| `use` | `Data.JSON.RPC` |
| Compile with | `-lib json_rpc,json,net,cipher` |
| Needs | nothing |

## Example

One program runs the server on a thread and calls it: once successfully, once with a method that does not
exist. Source: [`json_rpc.obs`](../../programs/examples/libraries/json_rpc.obs).

```ruby
use Collection;
use System.Concurrency;
use Data.JSON;
use Data.JSON.RPC;

class Methods {
  # a method takes the request's params and returns the result
  function : Add(params : JsonElement) ~ JsonElement {
    a := params->Get("a")->GetInt();
    b := params->Get("b")->GetInt();
    return JsonElement->New(a + b);
  }
}

# Process() blocks, so the server gets a thread of its own
class ServerThread from Thread {
  @server : Server;

  New(server : Server) {
    Parent();
    @server := server;
  }

  method : public : Run(arg : System.Base) ~ Nil {
    @server->Process();    # accepts connections until the program exits
  }
}

class JsonRpcExample {
  function : Main(args : String[]) ~ Nil {
    # methods are registered under the names callers use
    funcs := Hash->New()<String, Func2Ref<JsonElement, JsonElement>>;
    funcs->Insert("add", Func2Ref->New(Methods->Add(JsonElement) ~ JsonElement)<JsonElement, JsonElement>);

    # port 0 picks a free port; GetPort reports which
    server := Server->New(funcs, 0);
    ServerThread->New(server)->Execute(Nil);
    # stop with an error if it cannot listen, rather than wait for ever
    waited := 0;
    while(<>server->IsListening()) {
      if(waited >= 5000) {
        "the server could not start listening"->ErrorLine();
        Runtime->Exit(1);
      };
      Thread->Sleep(10);
      waited += 10;
    };

    # each Call opens a connection, sends one request and reads the reply
    client := Client->New("127.0.0.1", server->GetPort());
    sum := client->Call("add", JsonParser->TextToElement("{\"a\": 3, \"b\": 4}"));
    if(sum <> Nil) {
      "add(3, 4) = {$(sum->GetInt())}"->PrintLine();
    };

    # a failed call returns Nil; GetLastError has the code and message
    missing := client->Call("subtract", JsonParser->TextToElement("{}"));
    if(missing = Nil) {
      error := client->GetLastError();
      "subtract failed: {$(error->GetFirst()->Get())} {$(error->GetSecond())}"->PrintLine();
    };

    # the server thread is still waiting for connections, so end the program
    Runtime->Exit(0);
  }
}
```

```text
$ obc -src json_rpc.obs -lib json_rpc,json,net,cipher
$ obr json_rpc.obe
add(3, 4) = 7
subtract failed: -32601 Method not found
```

The second call shows the standard JSON-RPC error for an unknown method.

How it works:

1. Each method is a function that takes `params` as a `JsonElement` and returns a `JsonElement`.
2. The server receives them by name in a `Hash` of `Func2Ref` values.
3. `Process()` blocks and serves each connection on its own thread.
4. `Client->Call(name, params)` returns the result, or `Nil` with the reason in `GetLastError()`.

The server listens on **every network interface** of the computer, not only `127.0.0.1`, and it has no
authentication and no encryption: anyone who can reach the port can call your functions. Keep the port closed
to other machines (your firewall), or give the server only functions that anyone may run.

## Report failures and limit request size

Return `Nil` from a method to answer with an error:

```ruby
use Collection;
use System.Concurrency;
use Data.JSON;
use Data.JSON.RPC;

class Methods {
  function : Divide(params : JsonElement) ~ JsonElement {
    a := params->Get("a")->GetInt();
    b := params->Get("b")->GetInt();
    # Nil is answered as an internal error (-32603)
    if(b = 0) {
      return Nil;
    };
    return JsonElement->New(a / b);
  }
}

# Process() blocks, so the server gets a thread of its own
class ServerThread from Thread {
  @server : Server;

  New(server : Server) {
    Parent();
    @server := server;
  }

  method : public : Run(arg : System.Base) ~ Nil {
    @server->Process();
  }
}

class Errors {
  function : Main(args : String[]) ~ Nil {
    # register the method under the name callers use
    funcs := Hash->New()<String, Func2Ref<JsonElement, JsonElement>>;
    funcs->Insert("divide", Func2Ref->New(Methods->Divide(JsonElement) ~ JsonElement)<JsonElement, JsonElement>);

    server := Server->New(funcs, 0);
    # refuse requests longer than 4 KiB; call this before Process()
    server->SetMaxMessageSize(4096);
    ServerThread->New(server)->Execute(Nil);
    # stop with an error if it cannot listen, rather than wait for ever
    waited := 0;
    while(<>server->IsListening()) {
      if(waited >= 5000) {
        "the server could not start listening"->ErrorLine();
        Runtime->Exit(1);
      };
      Thread->Sleep(10);
      waited += 10;
    };

    # call it once with good input and once with a zero divisor
    client := Client->New("127.0.0.1", server->GetPort());
    Divide(client, "{\"a\": 12, \"b\": 3}");
    Divide(client, "{\"a\": 12, \"b\": 0}");
    # the server thread is still listening, so end the program
    Runtime->Exit(0);
  }

  function : Divide(client : Client, params : String) ~ Nil {
    result := client->Call("divide", JsonParser->TextToElement(params));
    # Nil means the call failed; GetLastError has the code and message
    if(result = Nil) {
      error := client->GetLastError();
      "error {$(error->GetFirst()->Get())}: {$(error->GetSecond())}"->PrintLine();
    }
    else {
      "result {$(result->GetInt())}"->PrintLine();
    };
  }
}
```

```text
$ obc -src errors.obs -lib json_rpc,json,net,cipher
$ obr errors.obe
result 4
error -32603: Internal error
```

`SetMaxMessageSize` is available on both sides; the default is 16 MiB.

## Main classes

| Class | What you do with it |
|---|---|
| `Server` | offer functions: `New(functions, port)`, `Process` (blocks), `GetPort`, `IsListening`, `SetMaxMessageSize` |
| `Client` | call them: `New(address, port)`, `Call(name, params)`, `GetLastError`, `SetMaxMessageSize` |

## More

- [`json_rpc.obs`](../../programs/frameworks/json_rpc/json_rpc.obs): server and client as two processes
- [JSON](json.md): building the parameters and reading results
- [API reference: `Client`](https://www.objeck.org/api/latest/data.json.rpc-client.html)
- Source: [`json_rpc.obs`](../../core/compiler/lib_src/json_rpc.obs)
