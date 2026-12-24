# MCP (Model Context Protocol)

**In plain words:** MCP is the standard way an AI assistant asks a program to do something. This lets the assistant use your functions. New to Objeck? [Start here](../GETTING_STARTED.md).

Give AI assistants such as Claude your own tools: write a function, mark it `@tool`, and `obr --mcp` serves it. You can also go the other way and call the tools of an MCP server from your program.

It has been checked with Claude Code over standard input and output on Windows, not with Claude Desktop.

| | |
|---|---|
| `use` | `API.MCP` |
| Compile with | `-lib gen_collect,json,net,net_server,cipher,misc,mcp` |
| Needs | nothing |

## Example

One tool, with a server and a client in the same process so you can see both sides. The program is [`mcp.obs`](../../programs/examples/libraries/mcp.obs):

```ruby
use API.MCP, Data.JSON;

class Tools {
  # the doc comment is the whole tool declaration: description, hints and
  # parameters. The names and types become the tool's JSON Schema
  #~
  Add two integers.
  @tool
  @readonly
  @param a first number
  @param b second number
  ~#
  function : Add(a : Int, b : Int) ~ Int {
    return a + b;
  }

  function : Main(args : String[]) ~ Nil {
    # a server has a name and a version; McpTools registers every @tool function
    server := McpService->New("calculator", "1.0.0");
    Tools->McpTools(server);

    # for a demonstration, join a client to the server with no socket
    client := McpClient->InProcess(server);
    # every MCP session starts with this handshake
    client->Initialize("demo", "1.0");
    # what an assistant sees when it asks what it can do
    each(tool in client->ListTools()) {
      "{$tool->GetName()}: {$tool->GetDescription()}"->PrintLine();
    };
    # call a tool by name with JSON arguments
    sum := client->CallTool("add", json {"a": 2, "b": 3});
    "add(2, 3) = {$(sum->GetText())}"->PrintLine();

    # a missing argument is answered for you: the result is marked as an error
    bad := client->CallTool("add", json {"a": 2});
    "error: {$(bad->IsError())}, {$(bad->GetText())}"->PrintLine();
    client->Close();
  }
}
```

```text
$ obc -src mcp.obs -lib gen_collect,json,net,net_server,cipher,misc,mcp
$ obr mcp.obe
add: Add two integers.
add(2, 3) = 5
error: true, Invalid arguments for add: missing required argument 'b'
```

How it works:

- The `@tool` doc comment is the declaration. The compiler writes the name, the JSON Schema and the argument checks.
- `McpTools` registers the tagged functions on a `McpService`.
- A bad call does not crash anything: the client gets a result marked as an error, which a model can read and correct.

## Connect it to Claude or another MCP client

The compiled program is already a server. `obr --mcp` starts it on standard input and output without running `Main`. Point your client at it, for example in `.mcp.json`:

```json
{"mcpServers":{"calc":{"command":"obr","args":["--mcp","/full/path/mcp.obe"]}}}
```

To see it answer, send it two requests by hand (Linux and macOS shell):

```text
$ printf '%s\n' '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25","capabilities":{},"clientInfo":{"name":"t","version":"1"}}}' '{"jsonrpc":"2.0","method":"notifications/initialized"}' '{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"add","arguments":{"a":2,"b":3}}}' | obr --mcp mcp.obe
{"id":1,"jsonrpc":"2.0","result":{"capabilities":{"tools":{"listChanged":false}},"protocolVersion":"2025-11-25","serverInfo":{"name":"Tools","version":"1.0"}}}
{"id":2,"jsonrpc":"2.0","result":{"content":[{"text":"5","type":"text"}],"isError":false}}
```

Under `--mcp` the server takes the class's name, and standard output carries the protocol, so a tool must not print there.

## Call an MCP server from your program

Serve the example over HTTP in one terminal:

```text
$ obr --mcp-http=8931 mcp.obe
```

Then connect to it from a second program:

```ruby
use API.MCP, Data.JSON;

class UseServer {
  function : Main(args : String[]) ~ Nil {
    # any MCP server that speaks streamable HTTP
    client := McpClient->Http("http://127.0.0.1:8931/");
    if(<>client->Initialize("my-app", "1.0")) {
      "could not connect: {$(client->GetError())}"->PrintLine();
      return;
    };
    "connected to {$(client->GetServerName())}"->PrintLine();

    each(tool in client->ListTools()) {
      "{$tool->GetName()}: {$tool->GetDescription()}"->PrintLine();
    };

    result := client->CallTool("add", json {"a": 20, "b": 22});
    result->GetText()->PrintLine();
    client->Close();
  }
}
```

```text
$ obc -src client.obs -lib gen_collect,json,net,net_server,cipher,misc,mcp
$ obr client.obe
connected to Tools
add: Add two integers.
42
```

To hand a server's tools to an [agent](agent.md), use `McpAgentTools->AddAll(registry, client)` from the `mcp_agent` library.

## Main classes

| Class | What you do with it |
|---|---|
| `McpService` | serve tools, resources and prompts: `AddTool`, `ServeStdio`, `ServeHttp` |
| `McpClient` | use a server: `Http` or `InProcess`, then `Initialize`, `ListTools`, `CallTool`, `ListResources`, `ReadResource` |
| `McpCall`, `McpToolResult` | read a call's arguments and answer it, when you write a handler by hand |
| `McpToolBridge` | hand a server's tools to the Claude, OpenAI and Gemini clients |
| `McpAgentTools` (`mcp_agent`) | hand a server's tools to an `API.Agent` agent |

## More

- [MCP walkthrough](../MCP_WALKTHROUGH.md): typed clients, approvals and more
- [AI guide: MCP](../AI.md#model-context-protocol-apimcp)
- Programs that ship with a release: [`mcp_32.obs`](../../programs/deploy/mcp_32.obs), [`mcp_declare_40.obs`](../../programs/deploy/mcp_declare_40.obs), [`mcp_serve_44.obs`](../../programs/deploy/mcp_serve_44.obs)
- [API reference: `McpService`](https://www.objeck.org/api/latest/api.mcp-mcpservice.html)
- Source: [`mcp.obs`](../../core/compiler/lib_src/mcp.obs), [`mcp_agent.obs`](../../core/compiler/lib_src/mcp_agent.obs)
