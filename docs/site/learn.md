# Learn

## Start

- [Get started](start.md)
- [Quick start tour](../web/getting_started.html): the language on one page
- [Examples](../EXAMPLES.md)

## Classes and lambdas

{{example:shapes}}

{{example:lambdas}}

## Probabilistic programs

A `model` makes random choices with `sample`, states what it saw with `observe`, and `infer` runs it many times and reports what the choices were likely to have been. `enumerate()` is exact; `importance` and `rejection` take a number of runs and a seed.

{{example:model}}

The [Probabilistic programs](probabilistic.md) page has the syntax, what a model is rewritten to, the three inference methods and the distributions. The [language reference](../FEATURES.md#probabilistic-models) has the rules, [the AI reference](../AI.md#probabilistic-programs-systemai) the `Posterior` calls, and [`probabilistic_53.obs`](../../programs/deploy/probabilistic_53.obs) a longer example.

## Guides

Each is built around a program that was compiled and run; the output shown is what it printed.

| Guide | Topic |
|---|---|
| [Query.Structured](../guides/query.md) | SQL over typed tables |
| [HTTP](../guides/http.md) | Server, client, connection reuse |
| [JSON, XML, RegEx](../guides/data_and_text.md) | Parsing and bad input |
| [Collections](../guides/collections.md) | Hash, Map, Vector, Set, MultiHash |
| [Game AI](../guides/ai.md) | Minimax, Monte Carlo tree search |
| [Editors](../guides/language_server.md) | Language server, debugger |
| [What is new in v2026.10.3](../guides/whats_new_10_3.md) | Upgrading |

## Agents, AI and ML

- [Agents](agents.md): tools, MCP servers and clients, agents with limits, record and replay, local models
- [Probabilistic programs](probabilistic.md): `model`, `sample`, `observe` and `infer`
- [AI and ML guide](../web/ai_guide.html)
- [Which models run](../MODELS.md)
- [AI reference](../AI.md)
- [MCP walkthrough](../MCP_WALKTHROUGH.md)

## Reference

- [Language reference](../FEATURES.md)
- [Collections guide](../COLLECTIONS_GUIDE.md)
- [Error conventions](../ERROR_CONVENTIONS.md)
- [Libraries](../web/libraries.html)
- [API reference](https://www.objeck.org/api/latest/index.html)
- [Command-line options](../cli_options.md)

## Inside

- [Architecture](../architecture.md)
- [Performance](../performance.md)
- [Security model](../SECURITY_MODEL.md)

## More

- [Objeck on Rosetta Code](https://rosettacode.org/wiki/Category:Objeck)
- [Internals video](https://www.youtube.com/watch?v=jToZaCETby8) (AI-generated overview, v2026.9)
- [Video overview](https://www.objeck.org/video/objeck_edge_architecture.mp4) (7 min)
