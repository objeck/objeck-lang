# Class maps: finding your way through the libraries

Diagrams of how the main library classes fit together, each with the source file every class is written in. The sources are the Objeck files in [`core/compiler/lib_src`](../core/compiler/lib_src/README.md); how to *use* a library is on its page under [libraries](libraries/README.md). For what runs in Objeck and what runs in native code, see [Objeck and native code](NATIVE_BOUNDARY.md).

**Reading the diagrams**

| Mark | Meaning |
|---|---|
| hollow triangle, solid line | `from`: the lower class inherits the one the triangle touches |
| hollow triangle, dashed line | `implements` an interface |
| plain arrow | a field: the class holds one |
| dotted arrow | takes, returns or uses it |
| diamond | a field holding a collection of them |
| italic method | `virtual`: each subclass supplies it |
| `private` | a class only its own library can use |

A diagram shows a few methods, not all of them; the [API reference](https://www.objeck.org/api/latest/) lists everything. Click a class to open its source file, or use the table under the diagram.

## Start here

```mermaid
flowchart TB
    P["Your program"]
    P --> AI["Ask a model service<br/>Claude, OpenAI, Gemini, Ollama<br/>API.AI and API.Agent"]
    P --> LM["Run a model in your process<br/>API.LocalModels and API.Onnx"]
    P --> WEB["Serve or call the web<br/>Web.HTTP and Web.Server"]
    P --> DEV["Vision, graphics, audio,<br/>databases, crypto"]
    AI -->|"HTTP"| WEB
    WEB -->|"sockets and TLS"| VM["Built into the VM, obr"]
    LM --> NAT["Native modules<br/>libobjk_*"]
    DEV --> NAT
    click AI href "https://github.com/objeck/objeck-lang/blob/master/docs/CLASS_MAP.md#the-ai-provider-api" "The AI provider API"
    click LM href "https://github.com/objeck/objeck-lang/blob/master/docs/CLASS_MAP.md#local-models" "Local models"
    click WEB href "https://github.com/objeck/objeck-lang/blob/master/docs/CLASS_MAP.md#web-servers-and-clients" "Web servers and clients"
    click DEV href "https://github.com/objeck/objeck-lang/blob/master/docs/NATIVE_BOUNDARY.md#library-by-library" "Libraries with a native module"
    click VM href "https://github.com/objeck/objeck-lang/blob/master/docs/NATIVE_BOUNDARY.md#networking-tls-and-compression-built-into-the-vm" "Built into the VM"
    click NAT href "https://github.com/objeck/objeck-lang/blob/master/docs/NATIVE_BOUNDARY.md#two-ways-into-native-code" "How a native module is called"
```

| You want to | Read | Library page |
|---|---|---|
| Ask a model, stream a reply, record and replay | [The AI provider API](#the-ai-provider-api) | [AI models](libraries/ai_api.md) |
| Let a model call your functions | [Agents](#agents) | [Agent](libraries/agent.md) |
| Answer from your own documents | [Retrieval](#retrieval-rag) | [RAG kit](libraries/rag.md) |
| Run a model on your machine | [Local models](#local-models) | [Local models](libraries/local_models.md) |
| Serve HTTP, or call it | [Web servers and clients](#web-servers-and-clients) | [Web.Server](libraries/web_server.md) |
| Know which part is C++ | [Objeck and native code](NATIVE_BOUNDARY.md) | |

## The AI provider API

The bundle `API.AI` is one way to ask any model. All of it is in one file, [`ai_api.obs`](../core/compiler/lib_src/ai_api.obs), and all of it is Objeck: requests are built as JSON and sent with the [HTTP client](#web-servers-and-clients). Design: [DESIGN_AI_API.md](DESIGN_AI_API.md).

### A request and its reply

```mermaid
classDiagram
    direction TB
    class AiChat {
        +Send(prompt) AiReply
        +Stream(prompt) AiStream
    }
    class AiModel {
        +Generate(request) AiReply
        +Stream(request) AiStream
    }
    class AiRequest {
        +AddTool(tool) AiRequest
        +GetOptions() AiOptions
    }
    class AiConversation {
        +AddUser(text)
        +AddToolResult(result)
    }
    class AiReply {
        +GetText() String
        +GetToolCalls() Vector
    }
    AiChat --> AiModel
    AiChat --> AiConversation
    AiRequest --> AiConversation
    AiRequest --> AiOptions
    AiRequest o-- AiToolSpec
    AiModel ..> AiRequest : takes
    AiModel ..> AiReply : returns
    AiStatus <|-- AiReply
    AiReply o-- AiPart
    click AiChat href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click AiModel href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click AiRequest href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click AiConversation href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click AiReply href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click AiOptions href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click AiToolSpec href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click AiStatus href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click AiPart href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
```

| Source | Classes in the diagram |
|---|---|
| [`ai_api.obs`](../core/compiler/lib_src/ai_api.obs) | `AiChat`, `AiModel`, `AiRequest`, `AiConversation`, `AiReply`, `AiOptions`, `AiToolSpec`, `AiStatus`, `AiPart` |

A reply is always returned: check `IsOk()` and, when it fails, `GetKind()` says why (`CONFIG`, `TRANSPORT`, `TIMEOUT`, `HTTP`, `PROTOCOL`, `REFUSED`, `UNSUPPORTED`). There is no exception to catch.

### One class per provider

A provider class supplies `Exchange`: it writes the provider's JSON, sends it to its `AiEndpoint` and reads the answer back into an `AiReply`. `Generate`, streaming, options and logging are in `AiModel` and work the same for all of them.

```mermaid
classDiagram
    direction LR
    class AiModel {
        +Generate(request) AiReply
        +Exchange(request)* AiReply
        +Supports(field) Bool
    }
    class AiEndpoint {
        +Anthropic()$ AiEndpoint
        +Ollama()$ AiEndpoint
        +SetKey(key) AiEndpoint
    }
    AiModel <|-- AnthropicModel
    AiModel <|-- OpenAIChatModel
    AiModel <|-- GeminiModel
    AiModel <|-- GeminiInteractionModel
    AiModel <|-- OllamaModel
    AiModel <|-- ScriptedModel
    AiModel --> AiEndpoint
    click AiModel href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click AiEndpoint href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click AnthropicModel href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click OpenAIChatModel href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click GeminiModel href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click GeminiInteractionModel href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click OllamaModel href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click ScriptedModel href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
```

| Source | Classes in the diagram |
|---|---|
| [`ai_api.obs`](../core/compiler/lib_src/ai_api.obs) | `AiModel`, `AiEndpoint`, `AnthropicModel`, `OpenAIChatModel`, `GeminiModel`, `GeminiInteractionModel`, `OllamaModel`, `ScriptedModel` |

`ScriptedModel` answers from a list you give it, for tests with no network and no key. A model of your own is one more subclass.

A model on this machine is one too: `LocalTextModel`, in the library `ai_api_local` ([`ai_api_local.obs`](../core/compiler/lib_src/ai_api_local.obs)), over [`TextGenerator`](#text). It is its own library, so `ai_api` links no ONNX Runtime.

### Streaming

A stream hands out parts as they arrive. Behind it, each provider has a private reader of its wire format that implements `AiSource`.

```mermaid
classDiagram
    direction LR
    class AiStream {
        +HasNext() Bool
        +Next() AiPart
        +GetReply() AiReply
        +Close()
    }
    class AiSource {
        <<interface>>
        +Next()* AiPart
        +GetReply()* AiReply
        +Close()*
    }
    class AnthropicSource {
        <<private>>
    }
    class GeminiSource {
        <<private>>
    }
    class InteractionSource {
        <<private>>
    }
    class OllamaSource {
        <<private>>
    }
    AiStream --> AiSource
    AiSource <|.. AnthropicSource
    AiSource <|.. GeminiSource
    AiSource <|.. InteractionSource
    AiSource <|.. OllamaSource
    click AiStream href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click AiSource href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click AnthropicSource href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click GeminiSource href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click InteractionSource href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click OllamaSource href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
```

| Source | Classes in the diagram |
|---|---|
| [`ai_api.obs`](../core/compiler/lib_src/ai_api.obs) | `AiStream`, `AiSource`, `AnthropicSource`, `GeminiSource`, `InteractionSource`, `OllamaSource` |

### Embeddings

```mermaid
classDiagram
    direction LR
    class AiEmbedder {
        +Embed(texts) AiEmbeddings
        +Exchange(request)* AiEmbeddings
    }
    class AiEmbeddings {
        +GetSize() Int
        +GetVector(index) Float[]
    }
    AiEmbedder <|-- OpenAIEmbedder
    AiEmbedder <|-- GeminiEmbedder
    AiEmbedder <|-- OllamaEmbedder
    AiEmbedder ..> AiEmbeddings : returns
    AiStatus <|-- AiEmbeddings
    click AiEmbedder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click AiEmbeddings href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click OpenAIEmbedder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click GeminiEmbedder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click OllamaEmbedder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click AiStatus href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
```

| Source | Classes in the diagram |
|---|---|
| [`ai_api.obs`](../core/compiler/lib_src/ai_api.obs) | `AiEmbedder`, `AiEmbeddings`, `OpenAIEmbedder`, `GeminiEmbedder`, `OllamaEmbedder`, `AiStatus` |

### Typed answers

`StructuredCall` asks a model for JSON that matches a schema, checks it, and asks again with the errors when it does not.

```mermaid
classDiagram
    direction LR
    class StructuredCall {
        +Ask(prompt) StructuredOutcome
        +SetMaxRetries(retries) StructuredCall
    }
    class StructuredOutcome {
        +IsOk() Bool
        +GetValue() JsonElement
    }
    StructuredCall --> AiModel
    StructuredCall --> JsonSchema
    StructuredCall ..> StructuredOutcome : returns
    click StructuredCall href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click StructuredOutcome href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click AiModel href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click JsonSchema href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/llm_util.obs" "llm_util.obs"
```

| Source | Classes in the diagram |
|---|---|
| [`ai_api.obs`](../core/compiler/lib_src/ai_api.obs) | `StructuredCall`, `StructuredOutcome`, `AiModel` |
| [`llm_util.obs`](../core/compiler/lib_src/llm_util.obs) | `JsonSchema` |

### Recording and replay

An `AiLog` set on a model, an embedder or an agent records each call. Saved and loaded again, it answers the same calls with no network and no key.

```mermaid
classDiagram
    direction LR
    class AiLog {
        +Load(path)$ AiLog
        +Save(path) Bool
        +SetAutoSave(path, every) AiLog
        +IsReplaying() Bool
    }
    AiModel --> AiLog : SetLog
    AiEmbedder --> AiLog : SetLog
    Agent --> AiLog : SetLog
    click AiLog href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click AiModel href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click AiEmbedder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click Agent href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/agent.obs" "agent.obs"
```

| Source | Classes in the diagram |
|---|---|
| [`ai_api.obs`](../core/compiler/lib_src/ai_api.obs) | `AiLog`, `AiModel`, `AiEmbedder` |
| [`agent.obs`](../core/compiler/lib_src/agent.obs) | `Agent` |

```mermaid
flowchart TB
    CALL["Generate, Stream or Embed"] --> Q{"Log loaded<br/>from a file?"}
    Q -->|"no"| NET["Ask the provider"]
    NET --> REC["Append to the log,<br/>if one is set"]
    Q -->|"yes"| REP["Answer from the log<br/>nothing is sent"]
    click CALL href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click REP href "https://github.com/objeck/objeck-lang/blob/master/docs/libraries/ai_api.md" "AI models"
```

[`ai_api.obs`](../core/compiler/lib_src/ai_api.obs) holds both paths.

### The provider's other services

Files, caches, model management and the like are not part of `API.AI`. They are separate libraries: [`openai.obs`](../core/compiler/lib_src/openai.obs) ([page](libraries/openai.md)), [`gemini.obs`](../core/compiler/lib_src/gemini.obs) ([page](libraries/gemini.md)) and [`ollama.obs`](../core/compiler/lib_src/ollama.obs) ([page](libraries/ollama.md)).

## Agents

An agent sends a conversation to a model, runs the tools the model asks for, sends the results back, and repeats until the model answers or a limit is reached.

### The loop

```mermaid
classDiagram
    direction LR
    class Agent {
        +Run(prompt) AgentResult
        +SetBudget(budget) Agent
        +SetApprover(approver) Agent
    }
    class AgentResult {
        +GetText() String
        +IsCompleted() Bool
        +GetSteps() Vector
    }
    Agent --> AiModel
    Agent --> ToolRegistry
    Agent --> AiConversation
    Agent --> AgentBudget
    Agent --> AgentCancel
    Agent ..> AgentResult : returns
    AgentResult o-- AgentStep
    AgentStep --> AiReply
    AgentStep o-- AgentToolResult
    click Agent href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/agent.obs" "agent.obs"
    click AgentResult href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/agent.obs" "agent.obs"
    click AiModel href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click ToolRegistry href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/agent.obs" "agent.obs"
    click AiConversation href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click AgentBudget href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/agent.obs" "agent.obs"
    click AgentCancel href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/agent.obs" "agent.obs"
    click AgentStep href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/agent.obs" "agent.obs"
    click AiReply href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click AgentToolResult href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/agent.obs" "agent.obs"
```

| Source | Classes in the diagram |
|---|---|
| [`agent.obs`](../core/compiler/lib_src/agent.obs) | `Agent`, `AgentResult`, `ToolRegistry`, `AgentBudget`, `AgentCancel`, `AgentStep`, `AgentToolResult` |
| [`ai_api.obs`](../core/compiler/lib_src/ai_api.obs) | `AiModel`, `AiConversation`, `AiReply` |

### Tools

```mermaid
classDiagram
    direction TB
    class ToolRegistry {
        +Add(tool) ToolRegistry
        +Allow(name) ToolRegistry
        +Deny(name) ToolRegistry
    }
    class AgentTool {
        +SetDangerous(dangerous) AgentTool
        +Invoke(arguments) String
    }
    class AgentToolHandler {
        <<interface>>
        +Run(arguments)* String
    }
    class AgentCancelableHandler {
        <<interface>>
        +Run(arguments, cancel)* String
    }
    AiToolSpec <|-- AgentTool
    ToolRegistry o-- AgentTool
    AgentTool --> AgentToolHandler
    AgentTool --> AgentCancelableHandler
    AgentToolHandler <|.. McpAgentRemote
    AgentCancelableHandler <|.. McpAgentLocal
    click ToolRegistry href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/agent.obs" "agent.obs"
    click AgentTool href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/agent.obs" "agent.obs"
    click AgentToolHandler href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/agent.obs" "agent.obs"
    click AgentCancelableHandler href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/agent.obs" "agent.obs"
    click AiToolSpec href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click McpAgentRemote href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/mcp_agent.obs" "mcp_agent.obs"
    click McpAgentLocal href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/mcp_agent.obs" "mcp_agent.obs"
```

| Source | Classes in the diagram |
|---|---|
| [`agent.obs`](../core/compiler/lib_src/agent.obs) | `ToolRegistry`, `AgentTool`, `AgentToolHandler`, `AgentCancelableHandler` |
| [`ai_api.obs`](../core/compiler/lib_src/ai_api.obs) | `AiToolSpec` |
| [`mcp_agent.obs`](../core/compiler/lib_src/mcp_agent.obs) | `McpAgentRemote`, `McpAgentLocal` |

`McpAgentTools` turns [MCP](ai_sections/mcp.md) tools, local or on a server, into `AgentTool`s; the two `McpAgent` handlers are what it puts inside them.

### Limits, watching and actors

```mermaid
classDiagram
    direction LR
    class AgentScope {
        +Run(scope, body)$
        +Child() AgentScope
        +SetMaxTokens(limit) AgentScope
    }
    class AgentTraceSink {
        <<interface>>
        +OnEvent(event)*
    }
    class AgentApprover {
        <<interface>>
        +Approve(call, tool)* Bool
    }
    class AgentObserver {
        <<interface>>
        +OnReply(step_index, reply)*
    }
    AgentScope --> AgentTraceBuffer
    AgentTraceSink <|.. AgentTraceBuffer
    Agent --> AgentTraceSink
    Agent --> AgentApprover
    Agent --> AgentObserver
    ActorBehavior <|.. AgentActorBehavior
    AgentActorBehavior --> Agent
    click AgentScope href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/agent.obs" "agent.obs"
    click AgentTraceSink href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/agent.obs" "agent.obs"
    click AgentApprover href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/agent.obs" "agent.obs"
    click AgentObserver href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/agent.obs" "agent.obs"
    click AgentTraceBuffer href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/agent.obs" "agent.obs"
    click Agent href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/agent.obs" "agent.obs"
    click ActorBehavior href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/actor.obs" "actor.obs"
    click AgentActorBehavior href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/actor_agents.obs" "actor_agents.obs"
```

| Source | Classes in the diagram |
|---|---|
| [`agent.obs`](../core/compiler/lib_src/agent.obs) | `AgentScope`, `AgentTraceSink`, `AgentApprover`, `AgentObserver`, `AgentTraceBuffer`, `Agent` |
| [`actor.obs`](../core/compiler/lib_src/actor.obs) | `ActorBehavior` |
| [`actor_agents.obs`](../core/compiler/lib_src/actor_agents.obs) | `AgentActorBehavior` |

## Retrieval (RAG)

```mermaid
classDiagram
    direction LR
    class RagPipeline {
        +AddText(source, text) RagAdded
        +Retrieve(question) RagRetrieved
        +Answer(question) RagAnswer
    }
    RagPipeline --> AiEmbedder
    RagPipeline --> AiModel
    RagPipeline --> RagChunker
    RagPipeline --> RagIndex
    RagIndex --> VectorIndex
    AiStatus <|-- RagAnswer
    click RagPipeline href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/rag.obs" "rag.obs"
    click AiEmbedder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click AiModel href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click RagChunker href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/rag.obs" "rag.obs"
    click RagIndex href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/rag.obs" "rag.obs"
    click VectorIndex href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ml_vector.obs" "ml_vector.obs"
    click AiStatus href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click RagAnswer href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/rag.obs" "rag.obs"
```

| Source | Classes in the diagram |
|---|---|
| [`rag.obs`](../core/compiler/lib_src/rag.obs) | `RagPipeline`, `RagChunker`, `RagIndex`, `RagAnswer` |
| [`ai_api.obs`](../core/compiler/lib_src/ai_api.obs) | `AiEmbedder`, `AiModel`, `AiStatus` |
| [`ml_vector.obs`](../core/compiler/lib_src/ml_vector.obs) | `VectorIndex` |

Any `AiEmbedder` and any `AiModel` fit. The library adds stand-ins that need nothing, and adapters for local models:

```mermaid
classDiagram
    direction LR
    AiEmbedder <|-- RagHashEmbedder
    AiEmbedder <|-- RagBertEmbedder
    AiEmbedder <|-- RagClipImageEmbedder
    AiModel <|-- RagStubGenerator
    RagBertEmbedder --> BertEmbedder
    RagClipImageEmbedder --> ClipEncoder
    click AiEmbedder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click RagHashEmbedder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/rag.obs" "rag.obs"
    click RagBertEmbedder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/rag_adapters.obs" "rag_adapters.obs"
    click RagClipImageEmbedder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/rag_adapters.obs" "rag_adapters.obs"
    click AiModel href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_api.obs" "ai_api.obs"
    click RagStubGenerator href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/rag.obs" "rag.obs"
    click BertEmbedder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_bert.obs" "local_models_bert.obs"
    click ClipEncoder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ml_clip.obs" "ml_clip.obs"
```

| Source | Classes in the diagram |
|---|---|
| [`ai_api.obs`](../core/compiler/lib_src/ai_api.obs) | `AiEmbedder`, `AiModel` |
| [`rag.obs`](../core/compiler/lib_src/rag.obs) | `RagHashEmbedder`, `RagStubGenerator` |
| [`rag_adapters.obs`](../core/compiler/lib_src/rag_adapters.obs) | `RagBertEmbedder`, `RagClipImageEmbedder` |
| [`local_models_bert.obs`](../core/compiler/lib_src/local_models_bert.obs) | `BertEmbedder` |
| [`ml_clip.obs`](../core/compiler/lib_src/ml_clip.obs) | `ClipEncoder` |

## Local models

The bundle `API.LocalModels` runs models in your process over [ONNX Runtime](NATIVE_BOUNDARY.md#onnx-runtime). Its classes are split over several `local_models_*.obs` files that build into one library. Page: [local models](libraries/local_models.md).

### Text

```mermaid
classDiagram
    direction LR
    class TextGenerator {
        +Chat(chat, options) TextReply
        +Complete(prompt, options) TextReply
        +Stream(chat, options) TextStream
        +Close()
    }
    class TextStream {
        +HasNext() Bool
        +Next() String
        +GetReply() TextReply
    }
    TextGenerator --> Session : model
    TextGenerator --> TextTokenizer
    TextGenerator --> ChatTemplate
    TextGenerator --> VisionLanguage : pictures
    TextGenerator ..> ChatPrompt : takes
    TextGenerator ..> TextStream : returns
    TextStream --> TokenGenerator
    TextStream --> TokenizerStream
    click TextGenerator href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_text.obs" "local_models_text.obs"
    click TextStream href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_text.obs" "local_models_text.obs"
    click Session href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/onnx.obs" "onnx.obs"
    click TextTokenizer href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_tokenizer.obs" "local_models_tokenizer.obs"
    click ChatTemplate href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_template.obs" "local_models_template.obs"
    click VisionLanguage href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_vlm.obs" "local_models_vlm.obs"
    click ChatPrompt href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_template.obs" "local_models_template.obs"
    click TokenGenerator href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/onnx.obs" "onnx.obs"
    click TokenizerStream href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_tokenizer.obs" "local_models_tokenizer.obs"
```

| Source | Classes in the diagram |
|---|---|
| [`local_models_text.obs`](../core/compiler/lib_src/local_models_text.obs) | `TextGenerator`, `TextStream` |
| [`onnx.obs`](../core/compiler/lib_src/onnx.obs) | `Session`, `TokenGenerator` |
| [`local_models_tokenizer.obs`](../core/compiler/lib_src/local_models_tokenizer.obs) | `TextTokenizer`, `TokenizerStream` |
| [`local_models_template.obs`](../core/compiler/lib_src/local_models_template.obs) | `ChatTemplate`, `ChatPrompt` |
| [`local_models_vlm.obs`](../core/compiler/lib_src/local_models_vlm.obs) | `VisionLanguage` |

A model that reads pictures also has `VisionLanguage`, with one processor per model family:

```mermaid
classDiagram
    direction LR
    class VisionLanguage {
        <<private>>
    }
    class PictureProcessor {
        <<private>>
        +Prepare(image, pixels)* Picture
    }
    VisionLanguage --> Session
    VisionLanguage --> PictureProcessor
    PictureProcessor <|-- Phi3VProcessor
    PictureProcessor <|-- Idefics3Processor
    click VisionLanguage href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_vlm.obs" "local_models_vlm.obs"
    click PictureProcessor href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_vlm.obs" "local_models_vlm.obs"
    click Session href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/onnx.obs" "onnx.obs"
    click Phi3VProcessor href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_vlm.obs" "local_models_vlm.obs"
    click Idefics3Processor href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_vlm.obs" "local_models_vlm.obs"
```

| Source | Classes in the diagram |
|---|---|
| [`local_models_vlm.obs`](../core/compiler/lib_src/local_models_vlm.obs) | `VisionLanguage`, `PictureProcessor`, `Phi3VProcessor`, `Idefics3Processor` |
| [`onnx.obs`](../core/compiler/lib_src/onnx.obs) | `Session` |

### Text embeddings and classification

```mermaid
classDiagram
    direction LR
    class BertEmbedder {
        +Embed(texts) Float[,]
        +Close()
    }
    class TextClassifier {
        +Classify(text) Prediction
        +Close()
    }
    class SubwordTokenizer {
        <<interface>>
    }
    BertEmbedder --> Session
    BertEmbedder --> WordPieceTokenizer
    TextClassifier --> Session
    TextClassifier --> WordPieceTokenizer
    SubwordTokenizer <|.. WordPieceTokenizer
    click BertEmbedder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_bert.obs" "local_models_bert.obs"
    click TextClassifier href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_bert.obs" "local_models_bert.obs"
    click SubwordTokenizer href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/nlp.obs" "nlp.obs"
    click Session href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/onnx.obs" "onnx.obs"
    click WordPieceTokenizer href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/nlp.obs" "nlp.obs"
```

| Source | Classes in the diagram |
|---|---|
| [`local_models_bert.obs`](../core/compiler/lib_src/local_models_bert.obs) | `BertEmbedder`, `TextClassifier` |
| [`nlp.obs`](../core/compiler/lib_src/nlp.obs) | `SubwordTokenizer`, `WordPieceTokenizer` |
| [`onnx.obs`](../core/compiler/lib_src/onnx.obs) | `Session` |

### Vision

Each vision class holds a `VisionModel`, which reads the model folder, hands the image bytes to native code to be decoded and prepared, and runs the model.

```mermaid
classDiagram
    direction LR
    class ImageClassifier {
        +Classify(image) Prediction
    }
    class ImageEmbedder {
        +Embed(image) Float[]
    }
    class FaceEmbedder {
        +Embed(image, face) Float[]
    }
    class VisionModel {
        <<private>>
        +Run(image, outputs, input) Vector
    }
    ImageClassifier --> VisionModel
    ImageEmbedder --> VisionModel
    FaceEmbedder --> VisionModel
    VisionModel --> Session
    VisionModel --> ImagePreprocessor
    click ImageClassifier href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_vision.obs" "local_models_vision.obs"
    click ImageEmbedder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_vision.obs" "local_models_vision.obs"
    click FaceEmbedder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_vision.obs" "local_models_vision.obs"
    click VisionModel href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_vision.obs" "local_models_vision.obs"
    click Session href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/onnx.obs" "onnx.obs"
    click ImagePreprocessor href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_image.obs" "local_models_image.obs"
```

| Source | Classes in the diagram |
|---|---|
| [`local_models_vision.obs`](../core/compiler/lib_src/local_models_vision.obs) | `ImageClassifier`, `ImageEmbedder`, `FaceEmbedder`, `VisionModel` |
| [`onnx.obs`](../core/compiler/lib_src/onnx.obs) | `Session` |
| [`local_models_image.obs`](../core/compiler/lib_src/local_models_image.obs) | `ImagePreprocessor` |

Models whose output needs reading (boxes, masks, poses) take a decoder. Implement the interface to support a model with a different output.

```mermaid
classDiagram
    direction TB
    class ObjectDetector {
        +Detect(image, threshold) ObjectBox[]
    }
    class FaceDetector {
        +Detect(image, threshold) ObjectBox[]
    }
    class Detecting {
        <<private>>
    }
    class DetectionDecoder {
        <<interface>>
        +Decode(outputs, input_width, input_height, threshold)* ObjectBox[]
    }
    ObjectDetector --> Detecting
    FaceDetector --> Detecting
    Detecting --> VisionModel
    Detecting --> DetectionDecoder
    DetectionDecoder <|.. YoloV8Decoder
    DetectionDecoder <|.. ScrfdDecoder
    click ObjectDetector href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_vision.obs" "local_models_vision.obs"
    click FaceDetector href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_vision.obs" "local_models_vision.obs"
    click Detecting href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_vision.obs" "local_models_vision.obs"
    click DetectionDecoder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_vision.obs" "local_models_vision.obs"
    click VisionModel href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_vision.obs" "local_models_vision.obs"
    click YoloV8Decoder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_vision.obs" "local_models_vision.obs"
    click ScrfdDecoder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_vision.obs" "local_models_vision.obs"
```

| Source | Classes in the diagram |
|---|---|
| [`local_models_vision.obs`](../core/compiler/lib_src/local_models_vision.obs) | `ObjectDetector`, `FaceDetector`, `Detecting`, `DetectionDecoder`, `VisionModel`, `YoloV8Decoder`, `ScrfdDecoder` |

```mermaid
classDiagram
    direction LR
    class ImageSegmenter {
        +Segment(image) SegmentationMask
    }
    class PoseEstimator {
        +Estimate(image, threshold) Pose[]
    }
    ImageSegmenter --> VisionModel
    ImageSegmenter --> SegmentationDecoder
    PoseEstimator --> VisionModel
    PoseEstimator --> PoseDecoder
    PoseEstimator --> KeypointDecoder
    SegmentationDecoder <|.. ClassScoresDecoder
    PoseDecoder <|.. YoloV8PoseDecoder
    KeypointDecoder <|.. HeatmapDecoder
    click ImageSegmenter href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_segment_pose.obs" "local_models_segment_pose.obs"
    click PoseEstimator href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_segment_pose.obs" "local_models_segment_pose.obs"
    click VisionModel href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_vision.obs" "local_models_vision.obs"
    click SegmentationDecoder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_segment_pose.obs" "local_models_segment_pose.obs"
    click PoseDecoder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_segment_pose.obs" "local_models_segment_pose.obs"
    click KeypointDecoder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_segment_pose.obs" "local_models_segment_pose.obs"
    click ClassScoresDecoder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_segment_pose.obs" "local_models_segment_pose.obs"
    click YoloV8PoseDecoder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_segment_pose.obs" "local_models_segment_pose.obs"
    click HeatmapDecoder href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_segment_pose.obs" "local_models_segment_pose.obs"
```

| Source | Classes in the diagram |
|---|---|
| [`local_models_segment_pose.obs`](../core/compiler/lib_src/local_models_segment_pose.obs) | `ImageSegmenter`, `PoseEstimator`, `SegmentationDecoder`, `PoseDecoder`, `KeypointDecoder`, `ClassScoresDecoder`, `YoloV8PoseDecoder`, `HeatmapDecoder` |
| [`local_models_vision.obs`](../core/compiler/lib_src/local_models_vision.obs) | `VisionModel` |

### Getting and keeping model files

```mermaid
classDiagram
    direction LR
    class ModelStore {
        +Add(name, repo, files) String
        +Fetch(name) String
        +Update(name) Bool
    }
    class ModelCache {
        +List() Vector
        +Verify(repo, commit) Bool
        +Remove(repo, commit) Bool
    }
    class HubClient {
        +Download(repo, file) String
        +Snapshot(repo, files) String
    }
    ModelStore --> HubClient
    ModelCache --> HubClient
    ModelCache ..> CachedModel : lists
    click ModelStore href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_store.obs" "local_models_store.obs"
    click ModelCache href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_store.obs" "local_models_store.obs"
    click HubClient href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ai_hub.obs" "ai_hub.obs"
    click CachedModel href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_store.obs" "local_models_store.obs"
```

| Source | Classes in the diagram |
|---|---|
| [`local_models_store.obs`](../core/compiler/lib_src/local_models_store.obs) | `ModelStore`, `ModelCache`, `CachedModel` |
| [`ai_hub.obs`](../core/compiler/lib_src/ai_hub.obs) | `HubClient` |

`ModelStore` keeps a lock file of the exact files a project uses; `HubClient` (bundle `System.AI.Hub`) downloads them from the Hugging Face Hub.

### One engine interface, local or remote

```mermaid
classDiagram
    direction LR
    class Engine {
        <<interface>>
        +Run(inputs)* Vector
        +Close()*
    }
    class OnnxEngine {
        +Run(inputs) Vector
    }
    class HttpEngine {
        +Run(inputs) Vector
    }
    Engine <|.. OnnxEngine
    Engine <|.. HttpEngine
    OnnxEngine --> Session
    click Engine href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/models.obs" "models.obs"
    click OnnxEngine href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/onnx.obs" "onnx.obs"
    click HttpEngine href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/inference.obs" "inference.obs"
    click Session href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/onnx.obs" "onnx.obs"
```

| Source | Classes in the diagram |
|---|---|
| [`models.obs`](../core/compiler/lib_src/models.obs) | `Engine` |
| [`onnx.obs`](../core/compiler/lib_src/onnx.obs) | `OnnxEngine`, `Session` |
| [`inference.obs`](../core/compiler/lib_src/inference.obs) | `HttpEngine` |

`OnnxEngine` runs a model file in your process; `HttpEngine` sends the same tensors to an inference server.

### Speech

Speech recognition and speech synthesis classes are **not built**. [DESIGN_SPEECH.md](DESIGN_SPEECH.md) has the design. What exists in the tree are parts they would use: the `TextNormalizer` class ([`local_models_normalizer.obs`](../core/compiler/lib_src/local_models_normalizer.obs)), which nothing calls yet, and native headers in [`core/lib/onnx/eq`](../core/lib/onnx/eq) that no library function reaches. Audio that does work today is MP3 encoding ([`lame.obs`](../core/compiler/lib_src/lame.obs)) and SDL playback ([`sdl2.obs`](../core/compiler/lib_src/sdl2.obs)).

## Web servers and clients

HTTP/1.1 is written in Objeck over the VM's sockets. See [where the native code starts](NATIVE_BOUNDARY.md#networking-tls-and-compression-built-into-the-vm).

### Server

```mermaid
classDiagram
    direction TB
    class WebServer {
        +Serve(callback, port)$
        +ServeSecure(filename)$
        +Stop()$
    }
    class HttpRequestHandler {
        +ProcessGet(request, response)* Bool
        +ProcessPost(request, response)* Bool
    }
    class Handler {
        +Process(request, response)* Bool
    }
    Thread <|-- HttpRequestHandler
    Thread <|-- HttpsRequestHandler
    HttpRequestHandler <|-- Handler
    HttpRequestHandler <|-- McpRequestHandler
    WebServer ..> HttpRequestHandler : starts
    click WebServer href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/net_server.obs" "net_server.obs"
    click HttpRequestHandler href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/net_server.obs" "net_server.obs"
    click Handler href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/web_server.obs" "web_server.obs"
    click Thread href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/lang.obs" "lang.obs"
    click HttpsRequestHandler href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/net_server.obs" "net_server.obs"
    click McpRequestHandler href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/net_server.obs" "net_server.obs"
```

| Source | Classes in the diagram |
|---|---|
| [`net_server.obs`](../core/compiler/lib_src/net_server.obs) | `WebServer`, `HttpRequestHandler`, `HttpsRequestHandler`, `McpRequestHandler` |
| [`web_server.obs`](../core/compiler/lib_src/web_server.obs) | `Handler` |
| [`lang.obs`](../core/compiler/lib_src/lang.obs) | `Thread` |

You write one subclass. `Web.Server.Handler` has a single `Process` method; `Web.HTTP.Server.HttpRequestHandler` has one per verb; `McpRequestHandler` serves MCP. HTTPS uses a subclass of `HttpsRequestHandler`.

### Client

```mermaid
classDiagram
    direction LR
    class HttpClient {
        +Get(url) Response
        +Post(url, data, content_type) Response
    }
    class HttpsClient {
        +Get(url) Response
        +StreamPost(url, data, content_type) SSEStream
    }
    class Http2Client
    class Http3Client
    HttpClient ..> TCPSocket : uses
    HttpsClient ..> TCPSecureSocket : uses
    HttpsClient ..> SSEStream : returns
    Http2Client --> Http2Session
    Http3Client --> Http3Session
    click HttpClient href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/net.obs" "net.obs"
    click HttpsClient href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/net_secure.obs" "net_secure.obs"
    click Http2Client href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/net_h2.obs" "net_h2.obs"
    click Http3Client href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/net_quic.obs" "net_quic.obs"
    click TCPSocket href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/lang.obs" "lang.obs"
    click TCPSecureSocket href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/lang.obs" "lang.obs"
    click SSEStream href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/net_common.obs" "net_common.obs"
    click Http2Session href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/lang.obs" "lang.obs"
    click Http3Session href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/lang.obs" "lang.obs"
```

| Source | Classes in the diagram |
|---|---|
| [`net.obs`](../core/compiler/lib_src/net.obs) | `HttpClient` |
| [`net_secure.obs`](../core/compiler/lib_src/net_secure.obs) | `HttpsClient` |
| [`net_h2.obs`](../core/compiler/lib_src/net_h2.obs) | `Http2Client` |
| [`net_quic.obs`](../core/compiler/lib_src/net_quic.obs) | `Http3Client` |
| [`lang.obs`](../core/compiler/lib_src/lang.obs) | `TCPSocket`, `TCPSecureSocket`, `Http2Session`, `Http3Session` |
| [`net_common.obs`](../core/compiler/lib_src/net_common.obs) | `SSEStream` |

## Collections

The collections have no class hierarchy to learn: `Vector`, `Hash`, `Map`, `Set` and the rest are separate generic classes in [`gen_collect.obs`](../core/compiler/lib_src/gen_collect.obs). What keyed collections share is the `System.Compare` interface on their keys. To choose one, read the [collections guide](COLLECTIONS_GUIDE.md).
