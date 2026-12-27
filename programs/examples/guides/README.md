# Getting-started programs

Short, commented programs that each teach one topic. The top of every file says how to compile and run it, what it needs and what it shows.

```text
obc -src collections_tour.obs
obr collections_tour.obe
```

## The language

| Program | What it shows | `-lib` | Read with |
|---|---|---|---|
| [`readme_tour.obs`](readme_tour.obs) | classes, a closure, a generic collection, string interpolation | | [main README](../../../README.md) |
| [`sugar_classes.obs`](sugar_classes.obs) | accessors and constructor parameters that write themselves | | [shorthand guide](../../../docs/guides/language_sugar.md) |
| [`sugar_flow.obs`](sugar_flow.obs) | collection literals and early exit on a failed lookup | | [shorthand guide](../../../docs/guides/language_sugar.md) |
| [`sugar_functions.obs`](sugar_functions.obs) | passing functions and lambdas | | [shorthand guide](../../../docs/guides/language_sugar.md) |
| [`new_in_11_4.obs`](new_in_11_4.obs) | four behaviours that changed in v2026.11.4 | | [what was new in 11.4](../../../docs/guides/whats_new_11_4.md) |
| [`eof_lines.obs`](eof_lines.obs) | reading input to its end: `obr eof_lines.obe < somefile` | | |

## Collections

| Program | What it shows | `-lib` | Read with |
|---|---|---|---|
| [`collections_tour.obs`](collections_tour.obs) | five collections and when to pick each | | [collections guide](../../../docs/guides/collections.md) |
| [`readme_collections.obs`](readme_collections.obs) | count words with a `Hash`, report them with a `Map` | | [collections guide](../../../docs/guides/collections.md) |

## JSON, XML, regular expressions and SQL

| Program | What it shows | `-lib` | Read with |
|---|---|---|---|
| [`data_basics.obs`](data_basics.obs) | the same facts read as JSON, XML and text | `json,xml,regex` | [data guide](../../../docs/guides/data_and_text.md) |
| [`data_bad_input.obs`](data_bad_input.obs) | what happens when the input is missing or broken | `json,xml,regex` | [data guide](../../../docs/guides/data_and_text.md) |
| [`readme_json.obs`](readme_json.obs) | parse, read typed values, build | `json` | [data guide](../../../docs/guides/data_and_text.md) |
| [`readme_regex.obs`](readme_regex.obs) | find, capture, replace | `regex` | [data guide](../../../docs/guides/data_and_text.md) |
| [`query_start.obs`](query_start.obs) | a table and SQL over it | `query,misc,net,json,regex,xml,csv,cipher` | [query guide](../../../docs/guides/query.md) |
| [`query_join.obs`](query_join.obs) | several tables, joins, prepared statements | `query,misc,net,json,regex,xml,csv,cipher` | [query guide](../../../docs/guides/query.md) |
| [`query_otab.obs`](query_otab.obs) | keeping a table on disk | `query,misc,net,json,regex,xml,csv,cipher` | [query guide](../../../docs/guides/query.md) |
| [`readme_query.obs`](readme_query.obs) | the short SQL sample | `query,misc,net,json,regex,xml,csv,cipher` | [query guide](../../../docs/guides/query.md) |

## Web

| Program | What it shows | `-lib` | Read with |
|---|---|---|---|
| [`readme_http.obs`](readme_http.obs) | a server with one route and a client that calls it | `net,net_server,json,cipher` | [HTTP guide](../../../docs/guides/http.md) |
| [`http_keepalive.obs`](http_keepalive.obs) | connections that stay open between requests | `net,net_server,json,cipher` | [HTTP guide](../../../docs/guides/http.md) |

## AI and agents

| Program | What it shows | `-lib` | Read with |
|---|---|---|---|
| [`readme_ai.obs`](readme_ai.obs) | Minimax and tree search play Nim | `ai` | [game AI guide](../../../docs/guides/ai.md) |
| [`ai_tictactoe.obs`](ai_tictactoe.obs) | two ways to choose a tic-tac-toe move | `ai` | [game AI guide](../../../docs/guides/ai.md) |
| [`mcp_tool.obs`](mcp_tool.obs) | turn a function into an MCP tool: `obr --mcp mcp_tool.obe` | `gen_collect,json,net,net_server,cipher,misc,mcp` | [MCP](../../../docs/libraries/mcp.md) |
| [`agent_local.obs`](agent_local.obs) | an agent on a local model (needs Ollama) | `gen_collect,json,net,net_server,cipher,misc,mcp,agent,ai_api,llm_util,regex,mcp_agent` | [agents](../../../docs/libraries/agent.md) |

More programs: the [examples index](../README.md) and one program per [library](../libraries/).
