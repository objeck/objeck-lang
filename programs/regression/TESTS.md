# Regression Test Manifest

This document inventories every test in `programs/regression/`. The suite runs via
`run_regression.sh` (Linux/macOS) or `run_regression.cmd` (Windows) and in CI on
every push; each test compiles with `obc` and runs with `obr`. Tests marked
**(neg)** expect a compile or runtime error (`# EXPECT_COMPILE_ERROR: <message>` /
`# EXPECT_RUNTIME_ERROR` at the start of a line) and pass when that error is
produced; a compile-error test also needs `<message>` in the compiler output.

This file is generated — regenerate it after adding or removing tests with:

```
python gen_manifest.py
```


**Total runtime tests: 1708** (plus 14 debugger tests, see below).


## Tests by Category

| Category | Count |
|----------|-------|
| Other | 743 |
| Negative | 357 |
| System.ML | 111 |
| Core Language | 66 |
| AMD64/JIT | 61 |
| Query.Structured | 52 |
| Generics (neg) | 38 |
| JSON | 32 |
| Collections | 27 |
| System.AI | 25 |
| System.NLP | 22 |
| MCP Server | 20 |
| Strings | 20 |
| Bug Fix | 13 |
| Records | 12 |
| Debugger | 11 |
| Math | 9 |
| Exceptions | 8 |
| AMD64/JIT (neg) | 7 |
| API (network) | 7 |
| Generics | 7 |
| I/O | 7 |
| Other (neg) | 7 |
| Regex | 7 |
| Control Flow | 6 |
| Networking | 6 |
| XML | 6 |
| ARM64 JIT | 5 |
| Functional | 5 |
| ODBC | 4 |
| Date/Time | 3 |
| Concurrency/GC | 1 |
| Core Language (neg) | 1 |
| Debugger (neg) | 1 |
| LSP | 1 |

## Test Inventory

| # | Test | Category | What it validates | Status |
|---|------|----------|-------------------|--------|
| 1 | `actor_agents_test.obs` | Other | Agents as actors (actor_agents): an API.Agent agent behind a ScriptedModel, so no key and no netw... | ✅ |
| 2 | `actor_core_test.obs` | Other | System.Actor core: exit reasons (normal, stopped, failed by a raised error and by each runtime fa... | ✅ |
| 3 | `actor_mailbox_stress_test.obs` | Other | Eight producer threads and one consumer through a Mailbox and through an Actor: every message arr... | ✅ |
| 4 | `actor_mailbox_test.obs` | Other | System.Actor Mailbox: FIFO order, bounded queues with the two overflow policies (BLOCK with a tim... | ✅ |
| 5 | `actor_supervisor_test.obs` | Other | System.Actor Supervisor: ONE_FOR_ONE, ONE_FOR_ALL and REST_FOR_ONE each with a scripted failing c... | ✅ |
| 6 | `agent_ask_errors_test.obs` | Other | A typed question, 'Name->Ask(agent, prompt)', that cannot be answered raises a System.Error that... | ✅ |
| 7 | `agent_backend_test.obs` | Other | The four provider adapters of API.Agent, run against recorded response bodies and the requests th... | ✅ |
| 8 | `agent_bounded_model_cancel_test.obs` | Other | A bounded model call hands back no reply after a cancel, however fast the reply was (API.Agent),... | ✅ |
| 9 | `agent_bounded_tool_cancel_test.obs` | Other | A tool that cancels the run and returns still ends the run cancelled (API.Agent), against a scrip... | ✅ |
| 10 | `agent_cancel_shared_parents_test.obs` | Other | AgentCancel with two parents (API.Agent), against a scripted fake model (no key, no network). A s... | ✅ |
| 11 | `agent_control_test.obs` | Other | Run control for API.Agent, against a scripted fake model (no key, no network): the cancellation t... | ✅ |
| 12 | `agent_deadline_clock_test.obs` | Other | A run's deadline is a point on the clock, however often the token is polled (API.Agent), against... | ✅ |
| 13 | `agent_deadline_origin_test.obs` | Other | A run has one deadline, from its own clock (API.Agent), against a scripted fake model (no key, no... | ✅ |
| 14 | `agent_decl_test.obs` | Other | Agent declarations (docs/design/AGENT_SYNTAX.md, section 3): 'agent Name(...) { model : ...; ...... | ✅ |
| 15 | `agent_http_test.obs` | Other | The agent's provider adapters over the wire, against a local HTTPS server that answers in the Ant... | ✅ |
| 16 | `agent_json_replay_test.obs` | Other | A typed question, 'Weather->Ask(agent, prompt)', asked of an agent that has a log: the call is re... | ✅ |
| 17 | `agent_loop_test.obs` | Other | The agent loop (API.Agent) against a scripted fake model, so no key and no network are needed: a... | ✅ |
| 18 | `agent_reaper_first_use_test.obs` | Other | Two threads that use the reaper of abandoned workers for the first time at the same moment lose n... | ✅ |
| 19 | `agent_reaper_idle_test.obs` | Other | Abandoned workers are joined when no agent ever runs again (API.Agent), against a scripted fake m... | ✅ |
| 20 | `agent_replay_test.obs` | Other | TIMEOUT: 150 Record and replay for API.Agent (AiLog): a run is recorded against a scripted model... | ✅ |
| 21 | `agent_scope_bounded_worker_test.obs` | Other | An AgentScope reaches the worker thread of a bounded tool or model call (API.Agent), against scri... | ✅ |
| 22 | `agent_scope_late_worker_test.obs` | Other | A bounded worker whose thread starts late does not act for a run that is over, and does not escap... | ✅ |
| 23 | `agent_scope_outlived_parent_test.obs` | Other | A child scope that outlives the scope above it keeps the limits further up (API.Agent), against a... | ✅ |
| 24 | `agent_scope_reentered_parent_test.obs` | Other | A child scope is limited by what its parent was inside when the child was entered, not by what th... | ✅ |
| 25 | `agent_scope_test.obs` | Other | AgentScope (API.Agent): limits for every agent run inside a block, against a scripted fake model... | ✅ |
| 26 | `agent_scope_threads_test.obs` | Other | AgentScope and Redactor under threads (API.Agent), against scripted fake models (no key, no netwo... | ✅ |
| 27 | `agent_shadowed_names_test.obs` | Other | The names in the class an 'agent' becomes are classes, whatever the agent's own parameters are ca... | ✅ |
| 28 | `agent_tape_safety_test.obs` | Other | TIMEOUT: 90 What a tape of API.Agent may not do. A key is recorded as a mark of that key, so a pr... | ✅ |
| 29 | `agent_trace_buffer_threads_test.obs` | Other | AgentTraceBuffer under threads (API.Agent). A scope with SetTrace(true) gives one buffer to every... | ✅ |
| 30 | `agent_ui_test.obs` | Other | GENERATED by programs/tests/agent_ui/make_regression_test.py from the agent_ui_*.obs files in pro... | ✅ |
| 31 | `agent_worker_reaper_test.obs` | Other | A bounded worker that outlives a one-shot agent is still joined (API.Agent), against a scripted f... | ✅ |
| 32 | `agent_worker_release_test.obs` | Other | A bounded worker is not lost when the wait for it ends in an error (API.Agent), against a scripte... | ✅ |
| 33 | `ai_backlog_fixes_test.obs` | System.AI | TIMEOUT: 180 Fixes in API.AI from the backlog, against a loopback server and recorded bodies. No... | ✅ |
| 34 | `ai_bad_server_test.obs` | System.AI | TIMEOUT: 300 One table of hostile server replies (an error after a success, a repeated JSON membe... | ✅ |
| 35 | `ai_client_fixes_test.obs` | System.AI | TIMEOUT: 180 Small fixes in API.AI and API.OpenAI, against a loopback server and recorded bodies.... | ✅ |
| 36 | `ai_embedder_test.obs` | System.AI | The providers' embedders of API.AI (OpenAIEmbedder, GeminiEmbedder, OllamaEmbedder) against a ser... | ✅ |
| 37 | `ai_error_shapes_test.obs` | System.AI | TIMEOUT: 1200 The shapes in which a server's error can arrive in a body that was received whole,... | ✅ |
| 38 | `ai_game_test.obs` | System.AI | Regression tests for System.AI adversarial search using tic-tac-toe: Minimax takes a win-in-1, bl... | ✅ |
| 39 | `ai_hub_client.obs` | System.AI | HubClient: Hugging Face Hub downloads into a verified local cache Two in-process servers stand in... | ✅ |
| 40 | `ai_key_echo_test.obs` | System.AI | TIMEOUT: 180 No error message of an AI client holds the key the request went out with, however sh... | ✅ |
| 41 | `ai_key_tls_policy_off_test.obs` | System.AI | Every AI client library (Anthropic, OpenAI, Gemini and the agent backends) refuses to hand its AP... | ✅ |
| 42 | `ai_key_tls_policy_on_test.obs` | System.AI | Control for ai_key_tls_policy_off_test.obs: certificate checking is on at the first TLS connectio... | ✅ |
| 43 | `ai_log_test.obs` | System.AI | TIMEOUT: 120 The one log of API.AI (AiLog): the calls a program makes on a model itself are recor... | ✅ |
| 44 | `ai_model_test.obs` | System.AI | TIMEOUT: 120 The provider-neutral model layer, API.AI (library ai_api), without a provider: no ke... | ✅ |
| 45 | `ai_mutation_test.obs` | System.AI | TIMEOUT: 300 Every good reply of ai_bad_server_test, whole and streamed, with every JSON node of... | ✅ |
| 46 | `ai_optimize_test.obs` | System.AI | Regression tests for System.AI optimization: GeneticAlgorithm solves OneMax (all-ones chromosome)... | ✅ |
| 47 | `ai_records_gemini_test.obs` | System.AI | The records that the Gemini library reads from a whole (not streamed) reply: models, embeddings,... | ✅ |
| 48 | `ai_records_ollama_test.obs` | System.AI | The records that the Ollama library reads from a whole (not streamed) reply: model lists, show re... | ✅ |
| 49 | `ai_records_test.obs` | System.AI | The records that the OpenAI library reads from a whole (not streamed) reply, other than a chat co... | ✅ |
| 50 | `ai_redaction_gaps_test.obs` | System.AI | TIMEOUT: 120 Keys and credentials in API.AI's logs, replies and replays, against recorded bodies... | ✅ |
| 51 | `ai_request_refused_test.obs` | System.AI | TIMEOUT: 180 A request the AI library cannot send as written is a CONFIG failure that says why, a... | ✅ |
| 52 | `ai_request_test.obs` | System.AI | TIMEOUT: 180 The request and reply types of API.AI beyond text and tools: options, parts, hosted... | ✅ |
| 53 | `ai_rl_test.obs` | System.AI | Regression tests for System.AI reinforcement learning using a 6-state chain world (move right to... | ✅ |
| 54 | `ai_search_test.obs` | System.AI | Regression tests for System.AI graph search: Dijkstra finds the minimum-cost path even when a dir... | ✅ |
| 55 | `ai_speech_local_test.obs` | System.AI | SKIP_ALLOWED: libobjk_onnx is not deployed API.AI's local speech adapters. LocalSynthesizer, the... | ✅ |
| 56 | `ai_speech_test.obs` | System.AI | API.AI speech: AiAudio, the cloud transcribers and synthesizers against a local stub server (no k... | ✅ |
| 57 | `ai_uat_limits_test.obs` | System.AI | TIMEOUT: 180 Limits that a program sets or relies on, each against a mock server or a scripted mo... | ✅ |
| 58 | `anthropic_http_test.obs` | Other | AnthropicModel over the wire, against a local HTTPS server that speaks the Messages API shape: th... | ✅ |
| 59 | `anthropic_parse_test.obs` | Other | AnthropicModel's request body and its reading of replies, run against recorded payloads so no ser... | ✅ |
| 60 | `api_gemini_test.obs` | API (network) | SKIP_ALLOWED: No Gemini API key | ✅ |
| 61 | `api_key_environment_test.obs` | API (network) | TIMEOUT: 120 Where each AI library finds its API key (gate 77): the key the program set (on the e... | ✅ |
| 62 | `api_key_insecure_tls_anthropic.obs` | API (network) | AnthropicModel does not send its API key while TLS certificate checking is off. OBJECK_TLS_INSECU... | ✅ |
| 63 | `api_key_insecure_tls_gemini.obs` | API (network) | A Gemini API key is not sent while TLS certificate checking is off. OBJECK_TLS_INSECURE_SKIP_VERI... | ✅ |
| 64 | `api_key_insecure_tls_openai.obs` | API (network) | OpenAI client's API key is not handed out while TLS certificate checking is off. OBJECK_TLS_INSEC... | ✅ |
| 65 | `api_ollama_test.obs` | API (network) | SKIP_ALLOWED: Ollama not running | ✅ |
| 66 | `api_openai_test.obs` | API (network) | TIMEOUT: 120 | ✅ |
| 67 | `argument_read_through_holder.obs` | Other | Regression: the calls after a holder's Get(), in an argument. 1. In 'F(IntRef->New(-5)->Get()->Ab... | ✅ |
| 68 | `arm64_bitwise.obs` | ARM64 JIT | ARM64 Bitwise Operations Test Tests bitwise AND, OR, XOR operations | ✅ |
| 69 | `arm64_char_arrays.obs` | ARM64 JIT | ARM64 Character Array Test Tests STRH/LDRH instruction encoding (16-bit operations) | ✅ |
| 70 | `arm64_imm64_ops.obs` | ARM64 JIT | 64-bit immediate operands in the ARM64 JIT. Windows is LLP64, so 'long' is 32 bits there while Li... | ✅ |
| 71 | `arm64_large_immediates.obs` | ARM64 JIT | ARM64 Large Immediate Test Tests add_imm_reg/sub_imm_reg with values > 4095 | ✅ |
| 72 | `arm64_multiply_constants.obs` | ARM64 JIT | ARM64 Multiply-by-Constant Test Tests multiply-by-constant optimization (especially multiply-by-6) | ✅ |
| 73 | `array_copy_range.obs` | Other | A range that is not inside its arrays copies nothing. Runtime->Copy checked it with 32-bit number... | ✅ |
| 74 | `array_index_expression_values.obs` | Other | One value is an index whatever kind of expression yields it, now that a whole array is refused as... | ✅ |
| 75 | `array_index_nested.obs` | Other | An array index that is itself a subscript. Every index was analyzed twice by the compiler, so 'a[... | ✅ |
| 76 | `array_index_nested_call_chain.obs` | Other | An array index that is both a subscript and a call chain. Two fixes changed how the compiler read... | ✅ |
| 77 | `array_index_scalar_forms.obs` | Other | Every way one value is written as an index still is one, now that a whole array is refused as an... | ✅ |
| 78 | `array_literal_dims.obs` | Other | Multi-dimensional array literals have the shape they are written in. A String literal's dimension... | ✅ |
| 79 | `array_literal_expressions.obs` | Other | Array literals with expressions (#1245; docs/ARRAY_LITERALS_DESIGN.md). A literal used to accept... | ✅ |
| 80 | `array_literal_generic_mix.obs` | Other | An array literal of one generic class with other type arguments is a mix. '[cd, cc]', a Cell<Dog>... | ✅ |
| 81 | `array_receiver_order.obs` | Other | A call written on a whole array, 'a->Fill(7)', is a static function on the element type's hidden... | ✅ |
| 82 | `assert_statement.obs` | Other | assert statement: 'assert E : "label";' (docs/design/ASSERT_STATEMENT.md). Every assertion here h... | ✅ |
| 83 | `bad_agent_budget_limit.obs` | Negative | A limit a budget does not have is a compile error at the limit, and the message lists the limits... | ✅ |
| 84 | `bad_agent_hidden_name.obs` | Negative | The names the compiler gives an agent's settings are not a program's to read in a string interpol... | ✅ |
| 85 | `bad_agent_malformed_values.obs` | Negative | Values of an agent's settings that do not parse, each with something after the part that did not:... | ✅ |
| 86 | `bad_agent_model_type.obs` | Negative | A value of an agent declaration is checked where it is written: a model that is not a AiModel is... | ✅ |
| 87 | `bad_agent_no_model.obs` | Negative | An agent declaration must say which model the agent talks to: one without a model is a compile er... | ✅ |
| 88 | `bad_agent_tool_class.obs` | Negative | A class named in the tools of an agent declaration must have a function marked as a tool. The cla... | ✅ |
| 89 | `bad_agent_truncated.obs` | Negative | The file ends in the middle of a setting of an agent. | ✅ |
| 90 | `bad_agent_unknown_setting.obs` | Negative | A setting an agent declaration does not have is a compile error at the setting, and the message l... | ✅ |
| 91 | `bad_agent_without_mcp_agent.obs` | Negative | A declared agent with 'tools' compiled without the mcp_agent library: the error says which librar... | ✅ |
| 92 | `bad_alias_type_incomplete.obs` | Negative | A type that starts with a backslash is an alias, '\Group->Name'. With the '->Name' left out no ty... | ✅ |
| 93 | `bad_ambiguous_bundle_class_enum.obs` | Negative | Two classes of one bundle each declare 'enum Mood'; a third class of the bundle writes 'Mood'. It... | ✅ |
| 94 | `bad_ambiguous_use_alias.obs` | Negative | Two bundles in scope both declare 'alias Funcs'. An alias was named without its bundle, so the tw... | ✅ |
| 95 | `bad_ambiguous_use_alias_member.obs` | Negative | An alias's member type names a class two used bundles both declare. The name was copied to each p... | ✅ |
| 96 | `bad_ambiguous_use_class.obs` | Negative | Two bundles in scope both declare 'class Shape'. The unqualified name silently resolved to whiche... | ✅ |
| 97 | `bad_ambiguous_use_enum.obs` | Negative | Two bundles in scope both declare 'enum Tint'. The unqualified name silently resolved to whicheve... | ✅ |
| 98 | `bad_ambiguous_use_lib_program.obs` | Negative | A program bundle and a library bundle, both 'use'd, each declare 'JsonElement'. The program's cla... | ✅ |
| 99 | `bad_ambiguous_use_parent.obs` | Negative | A class inherits 'from Root' while two bundles in scope both declare 'class Root'. The parent sil... | ✅ |
| 100 | `bad_ambiguous_use_row_type.obs` | Negative | A jagged array's row type (#1246) on a class two used bundles both declare: 'rows : Shape[][]' to... | ✅ |
| 101 | `bad_arith_mul_zero_trap.obs` | Negative | Multiplying by a literal zero must still evaluate the other operand. The optimizer rewrites `x *... | ✅ |
| 102 | `bad_array_copy_classes.obs` | Negative | 'Runtime->Copy' between arrays of different classes said only "Undefined function/method call". ~... | ✅ |
| 103 | `bad_array_literal_2d_expressions.obs` | Negative | Array literals with expressions (#1245): expressions are one-dimensional for now; ragged rows are... | ✅ |
| 104 | `bad_array_literal_enum_mix.obs` | Negative | An enum value is an Int at run time. Mixed with a primitive in an array literal, it was taken for... | ✅ |
| 105 | `bad_array_literal_generic_mix_declared.obs` | Negative | An array literal of a Cell<Dog> and a Cell<Cat> is no Cell<Dog>[]: read through the array, the Ca... | ✅ |
| 106 | `bad_array_literal_generic_mix_element.obs` | Negative | An element of '[cd, cc]', a Cell<Dog> and a Cell<Cat>, is a Base: nothing says which cell it is u... | ✅ |
| 107 | `bad_array_literal_generic_mix_rows.obs` | Negative | The rows of an array literal are of one type, type arguments included: a Cell<Dog>[] beside a Cel... | ✅ |
| 108 | `bad_array_literal_mixed_primitives.obs` | Negative | Array literals with expressions (#1245): an Int and a Float in one literal: there is no implicit... | ✅ |
| 109 | `bad_array_literal_nil_element.obs` | Negative | Array literals with expressions (#1245): Nil takes its type from the literal's other elements (co... | ✅ |
| 110 | `bad_array_narrowing.obs` | Negative | An array of a class is an array of that class alone, whichever way the two classes are related (b... | ✅ |
| 111 | `bad_array_operators.obs` | Negative | Arrays are compared with '=' and '<>'; no other operator takes one. | ✅ |
| 112 | `bad_array_overload_class.obs` | Negative | An array of a class that fits no overload: the failed call says that a 'Dog[]' is no 'Animal[]',... | ✅ |
| 113 | `bad_array_too_many_dimensions.obs` | Negative | rejects array too many dimensions | ✅ |
| 114 | `bad_array_widening.obs` | Negative | An array of a class is not an array of its parent or of an interface it implements: through the w... | ✅ |
| 115 | `bad_assert_label_type.obs` | Negative | rejects assert label type | ✅ |
| 116 | `bad_assert_missing_expr.obs` | Negative | rejects assert missing expr | ✅ |
| 117 | `bad_assert_not_bool.obs` | Negative | rejects assert not bool | ✅ |
| 118 | `bad_assert_undefined.obs` | Negative | rejects assert undefined | ✅ |
| 119 | `bad_assign_type_detail.obs` | Negative | "Invalid cast with classes: Int and String" said neither that this was an assignment, nor to what... | ✅ |
| 120 | `bad_bang_operator.obs` | Negative | '!' is not an Objeck operator; the message says what to write instead ('<>' for not). The stateme... | ✅ |
| 121 | `bad_bitwise_float_operand.obs` | Negative | A bitwise operator or a shift with a Float operand is refused by the compiler. `(m or 0) = 5.0` w... | ✅ |
| 122 | `bad_boxing_ambiguous_overload.obs` | Negative | Two methods take the call once an argument is boxed, and neither fits every argument at least as... | ✅ |
| 123 | `bad_boxing_array_for_holder.obs` | Negative | An array is not boxed, and one value is not an array of holders. Neither call fits its function,... | ✅ |
| 124 | `bad_boxing_bool_from_int_ref.obs` | Negative | A holder where a primitive is wanted is its value, converted as that value would be: an Int is no... | ✅ |
| 125 | `bad_boxing_bool_ref_argument.obs` | Negative | An argument is unboxed only into a primitive its value converts to. A BoolRef does not fit an Int... | ✅ |
| 126 | `bad_boxing_float_ref_index.obs` | Negative | An index is unboxed from an IntRef, a CharRef or a ByteRef. A FloatRef is not an index, as a Floa... | ✅ |
| 127 | `bad_boxing_int_for_bool_ref.obs` | Negative | A primitive is boxed only into a holder it converts to: an Int is not a Bool, so it does not beco... | ✅ |
| 128 | `bad_boxing_int_from_bool_ref.obs` | Negative | A BoolRef is never a number: returned from a method that returns an Int it is refused, at the 're... | ✅ |
| 129 | `bad_call_arguments_unclosed.obs` | Negative | A call missing its ')' produced four errors (Expected expression, twice; Expected ')'; Expected '... | ✅ |
| 130 | `bad_call_overload_detail.obs` | Negative | A call that matches no overload shows how it was called and the overloads there are. | ✅ |
| 131 | `bad_call_receiver_inherited.obs` | Negative | A method the class inherits is found on the way up: the report still names the class the call was... | ✅ |
| 132 | `bad_call_receiver_instance.obs` | Negative | The same for a method called on an object: the report names the class of the object, and lists th... | ✅ |
| 133 | `bad_call_receiver_no_method.obs` | Negative | The second line of the same report: the class that has no such method is the one the call was mad... | ✅ |
| 134 | `bad_call_receiver_own.obs` | Negative | A call with no class before it is still reported against the class it stands in. | ✅ |
| 135 | `bad_call_receiver_static.obs` | Negative | A call of a function another class does not have is reported against that class. The search for t... | ✅ |
| 136 | `bad_call_tie_one_class.obs` | Negative | Two overloads of one class take a call equally, and no parent has a method of the name. It was "U... | ✅ |
| 137 | `bad_call_undefined.obs` | Negative | rejects call undefined | ✅ |
| 138 | `bad_cast_array_in_parentheses.obs` | Negative | An array is not one value, nor an array of another kind of elements. | ✅ |
| 139 | `bad_cast_float_to_enum.obs` | Negative | An enum's value is an Int. A Float was stored in one bit by bit. | ✅ |
| 140 | `bad_cast_in_parentheses.obs` | Negative | A cast in parentheses is held to the same rule as one without: '(s->As(Float))->ToString()' print... | ✅ |
| 141 | `bad_cast_text_to_class.obs` | Negative | A literal and a '+' of text are Strings: a cast of one to a class that is none was not checked. | ✅ |
| 142 | `bad_char_literal_hex_long.obs` | Negative | A \x escape of a character literal takes exactly two hex digits. Up to four were taken. | ✅ |
| 143 | `bad_char_literal_two_chars.obs` | Negative | A character literal with more than one character used to be "Invalid expression: unexpected token... | ✅ |
| 144 | `bad_char_literal_unicode_empty.obs` | Negative | A \u with no digit after it was the NUL character. | ✅ |
| 145 | `bad_char_literal_unicode_short.obs` | Negative | A \u escape of a character literal takes exactly four hex digits. One to three were taken. | ✅ |
| 146 | `bad_char_literal_unknown_escape.obs` | Negative | An escape the language does not have in a character literal used to leave the token's type unset.... | ✅ |
| 147 | `bad_choice_type_parameter.obs` | Negative | A '?:' given where a type parameter is asked for, with a value that is not of the parameter. 'x :... | ✅ |
| 148 | `bad_choice_unrelated_classes.obs` | Negative | A '?:' of two classes neither of which is the other's parent, with no class asked for that both a... | ✅ |
| 149 | `bad_class_enum_other_bundle.obs` | Negative | A class's enum is in scope in its class, the class's children and the other classes of its bundle... | ✅ |
| 150 | `bad_class_scope_initializer.obs` | Negative | A declaration with a value written between two methods is refused, and its value is not analyzed:... | ✅ |
| 151 | `bad_collection_literal_box_bool.obs` | Negative | The numbers of a collection literal for a Vector of a holder are boxed by the rule for an argumen... | ✅ |
| 152 | `bad_collection_literal_method_ref.obs` | Negative | An element of a collection literal that names a function is a method reference, with a reference'... | ✅ |
| 153 | `bad_collection_literal_type.obs` | Negative | The literal is typed by the target, so elements of the wrong type are the same error as the long... | ✅ |
| 154 | `bad_compound_assignment_types.obs` | Negative | A compound assignment takes what its operator takes. 'thing += thing' added two addresses. | ✅ |
| 155 | `bad_cond_expr_branch_bail.obs` | Negative | A '??' in a branch of '?:' takes a value. '?? return' leaves the statement, which a branch of an... | ✅ |
| 156 | `bad_cond_expr_dimension_mismatch.obs` | Negative | Guards #867's companion check. Once a conditional keeps its branches' dimension, an array branch... | ✅ |
| 157 | `bad_cond_expr_row_and_scalar.obs` | Negative | A jagged array's row is an array, so it cannot be one branch of '?' when the other is a single va... | ✅ |
| 158 | `bad_cond_expr_scalar_or_nil.obs` | Negative | Nil is a value of every class and of every array (cond_expr_array_or_nil.obs), and of nothing els... | ✅ |
| 159 | `bad_conditional_receiver_type_arguments.obs` | Negative | A call on a '?:' of two Cell<Num> is a call on a Cell<Num> (conditional_receiver_type_arguments):... | ✅ |
| 160 | `bad_constructor_missing.obs` | Negative | 'Shapeless->New()' on a class with no constructor at all resolved to System.Base's New: it built... | ✅ |
| 161 | `bad_constructor_missing_library.obs` | Negative | A library class with no constructor, System.Runtime, resolved 'Runtime->New()' to System.Base's N... | ✅ |
| 162 | `bad_constructor_not_inherited.obs` | Negative | A constructor is not inherited. 'Kid->New()', on a class that declares no 'New' of its own, walke... | ✅ |
| 163 | `bad_consts_value_type_parameter.obs` | Negative | A consts value is a number, and neither it nor an array of them is given to a type parameter. Ref... | ✅ |
| 164 | `bad_ctor_promotion_syntax.obs` | Negative | A constructor with a promoted field ('New(@x : Int)') whose first statement does not parse is a s... | ✅ |
| 165 | `bad_ctor_promotion_type.obs` | Negative | A promoted parameter takes the field's value, so the types must agree (the assignment is checked... | ✅ |
| 166 | `bad_curried_call_not_function.obs` | Negative | `Foo(2)(5)` is a curried call (#1184): it calls the value Foo(2) returns. Foo returns an Int, so... | ✅ |
| 167 | `bad_decl_inside_body.obs` | Negative | A method missing its closing '}' ran into the next 'function', reported as "Expected expression,... | ✅ |
| 168 | `bad_div_zero_folded.obs` | Negative | A constant division by zero must still trap at runtime, at every optimization level. The constant... | ✅ |
| 169 | `bad_dot_without_name.obs` | Negative | A '.' with nothing after it used to stay on the end of the name, which then failed far from the c... | ✅ |
| 170 | `bad_duplicate_class.obs` | Negative | rejects duplicate class | ✅ |
| 171 | `bad_each_over_number.obs` | Negative | An element that is a number is no collection: it was taken for the size of one, and the compiler... | ✅ |
| 172 | `bad_enum_array_conditional.obs` | Negative | The branches of '?:' cannot be an enum's array and an Int[]: the value would be one or the other,... | ✅ |
| 173 | `bad_enum_array_runtime_copy.obs` | Negative | Runtime->Copy for arrays of objects is one generic method, 'Copy<T>(dest : T[], ..)', and an arra... | ✅ |
| 174 | `bad_enum_array_sort.obs` | Negative | 'Int->Sort' takes an Int[], and an array of an enum is not one: the call is refused. bad_enum_arr... | ✅ |
| 175 | `bad_enum_array_text.obs` | Negative | The functions of an array of objects read its elements as objects, and an enum's are numbers. | ✅ |
| 176 | `bad_enum_array_to_int_array.obs` | Negative | An array of an enum is not an Int[], though its elements are numbers at run time: an Int stored t... | ✅ |
| 177 | `bad_enum_array_to_object_array.obs` | Negative | An array of an enum is not a Base[]: it is an array of numbers, and code that takes a Base[] read... | ✅ |
| 178 | `bad_enum_array_type_argument.obs` | Negative | An array of an enum is an array of numbers, and a 'T[]' is an array of objects, whether a written... | ✅ |
| 179 | `bad_enum_array_type_parameter.obs` | Negative | An array of an enum is an array of numbers, and is not given to a 'T[]': T was bound to the enum,... | ✅ |
| 180 | `bad_enum_function_return_type_parameter.obs` | Negative | A function value that returns an enum, given for a '() ~ T', loads, and the body then holds a num... | ✅ |
| 181 | `bad_enum_order_compare.obs` | Negative | The order of two enum values is not compared; converted to numbers, 'm1->As(Int) < m2->As(Int)',... | ✅ |
| 182 | `bad_enum_value_type_parameter.obs` | Negative | An enum value is a number, and is not given to a 'T': T was bound to the enum, and the loader ref... | ✅ |
| 183 | `bad_error_raise_unhandled.obs` | Negative | Runtime->Raise with no ?-> region to recover from (#1247): the program reports "Unhandled <class>... | ✅ |
| 184 | `bad_expression_too_long.obs` | Negative | A statement chaining thousands of operators crashed the compiler (the tree it builds is as deep a... | ✅ |
| 185 | `bad_field_accessor_local.obs` | Negative | A local is not a field (line 7). | ✅ |
| 186 | `bad_field_accessor_static.obs` | Negative | Accessors are for instance fields (line 6). | ✅ |
| 187 | `bad_field_typo_compound_assign.obs` | Negative | A misspelt field in a compound assignment is an error (#1184). Any unknown name used to become a... | ✅ |
| 188 | `bad_float_div_zero_dead_store.obs` | Negative | A Float division by zero must raise even when its result is never read (#1178). Dead-store elimin... | ✅ |
| 189 | `bad_float_div_zero_folded.obs` | Negative | A constant Float division by zero must raise at every optimization level (#1178). The VM raises "... | ✅ |
| 190 | `bad_float_literal_negative_overflow.obs` | Negative | A negated float literal just past the largest double is rejected too; it compiled silently as neg... | ✅ |
| 191 | `bad_float_literal_overflow.obs` | Negative | A float literal past the largest double must be rejected. It was parsed with wcstod, whose range... | ✅ |
| 192 | `bad_float_literal_underflow.obs` | Negative | A nonzero float literal below the smallest subnormal double rounds to zero and must be rejected r... | ✅ |
| 193 | `bad_float_literal_underflow_edge.obs` | Negative | 2.4e-324 is below half the smallest subnormal double (4.9e-324), so it rounds to zero and is reje... | ✅ |
| 194 | `bad_function_field_call_static.obs` | Negative | A function has no instance, so it cannot call through a function value its class keeps in an inst... | ✅ |
| 195 | `bad_function_result_uses.obs` | Negative | What a function value returns is held to the rules of any other result. | ✅ |
| 196 | `bad_function_types.obs` | Negative | A function value is called with what the variable's type says: nothing is converted on the way. A... | ✅ |
| 197 | `bad_function_value_operators.obs` | Negative | A function value can be called, assigned, passed and returned; no operator takes one. '=' and the... | ✅ |
| 198 | `bad_function_value_uses.obs` | Negative | Other places that take no function value: a compound assignment, a condition, '??' and the end of... | ✅ |
| 199 | `bad_function_variable_as_method.obs` | Negative | A call written on a receiver is a method of the receiver. 'x->add(3)' called the variable 'add' a... | ✅ |
| 200 | `bad_generic_arg_mismatch.obs` | Generics (neg) | Guards the generic type-argument compatibility check (and its readable diagnostic). Assigning a V... | ✅ |
| 201 | `bad_generic_array_argument_mismatch.obs` | Generics (neg) | An array of a generic is passed and assigned only where its type arguments fit: a Vector[]<IntRef... | ✅ |
| 202 | `bad_generic_array_for_object_parameter.obs` | Generics (neg) | An array of objects is not given to a plain 'T': T is bound to a class, and an array is none. A m... | ✅ |
| 203 | `bad_generic_array_type_argument.obs` | Generics (neg) | 'Vector->New()<String[]>' was accepted at the declaration, and then every AddBack(String[]) faile... | ✅ |
| 204 | `bad_generic_basic_type_argument.obs` | Generics (neg) | A type argument is a class. 'Vector->New()<Int>' is the common first try; the boxed 'Vector<IntRe... | ✅ |
| 205 | `bad_generic_bound_itself.obs` | Generics (neg) | The bound of a type parameter is a class or an interface. A parameter bounded by itself, or by on... | ✅ |
| 206 | `bad_generic_bounded_param.obs` | Generics (neg) | A bounded parameter (T : Compare) takes the type argument, not any value of the bound: Holder<Str... | ✅ |
| 207 | `bad_generic_call_result_cast_unbounded.obs` | Generics (neg) | What a call returns, cast to a type parameter of the class that has no bound. There is no class t... | ✅ |
| 208 | `bad_generic_class_alone_chain_set.obs` | Generics (neg) | The cast to the class alone as the receiver itself, 'b->As(Cell)->Set(..)': nothing says what the... | ✅ |
| 209 | `bad_generic_class_alone_choice_set.obs` | Generics (neg) | A '?:' of two values cast to the class alone is one more: 'Set(v : T)' is refused on it as on eac... | ✅ |
| 210 | `bad_generic_class_alone_in_class.obs` | Generics (neg) | Inside the class too: a value cast to the class alone, 'x := b->As(Cell)', may be a cell of anyth... | ✅ |
| 211 | `bad_generic_class_alone_returns_array.obs` | Generics (neg) | A method that returns a 'T[]', called on a value cast to the class alone, handed out a Dog[] as a... | ✅ |
| 212 | `bad_generic_class_alone_returns_cell.obs` | Generics (neg) | A method that returns a 'Cell<T>', called on a value cast to the class alone, handed out the same... | ✅ |
| 213 | `bad_generic_class_alone_set.obs` | Generics (neg) | A Cell<Dog> held as a Base and cast to the class alone, 'x := b->As(Cell)', took a Cat: 'Set(v :... | ✅ |
| 214 | `bad_generic_compound_bound.obs` | Generics (neg) | A concrete type argument that satisfies only one of a compound bound (T : A & B) must be rejected... | ✅ |
| 215 | `bad_generic_conditional_arguments.obs` | Generics (neg) | The two branches of '?:' are one generic class with unrelated type arguments: the value has no on... | ✅ |
| 216 | `bad_generic_fbound.obs` | Generics (neg) | A concrete argument that does not satisfy an F-bounded constraint (T : Compare<T>) must be reject... | ✅ |
| 217 | `bad_generic_function_value_arguments.obs` | Generics (neg) | A function value's parameter types are compared with their type arguments: a function of a Cell<A... | ✅ |
| 218 | `bad_generic_function_value_array_literal.obs` | Generics (neg) | A mixed array literal passed through a function value is refused, as it is in a call by name. The... | ✅ |
| 219 | `bad_generic_function_value_raw_cell.obs` | Generics (neg) | A cell cast to its class alone, 'held->As(Cell)', holds nobody knows what. A call by name of a 'C... | ✅ |
| 220 | `bad_generic_infer_ambiguous.obs` | Generics (neg) | Two constructors take one argument, and a Vector<String> fits both: as the value (a Tagged<Vector... | ✅ |
| 221 | `bad_generic_infer_bound.obs` | Generics (neg) | An inferred type argument is checked against the parameter's bound exactly as a written one is: '... | ✅ |
| 222 | `bad_generic_infer_conflict.obs` | Generics (neg) | Two arguments give one type parameter two classes. No common parent is looked for: the call is re... | ✅ |
| 223 | `bad_generic_infer_generic_conflict.obs` | Generics (neg) | Two constructors take two arguments, and these arguments can be passed to both, type arguments in... | ✅ |
| 224 | `bad_generic_infer_mismatch.obs` | Generics (neg) | Written type arguments are never replaced by the target's: a Vector<IntRef> stored into a Vector<... | ✅ |
| 225 | `bad_generic_infer_nil.obs` | Generics (neg) | 'Nil' is a value of every class, so it says nothing about a type parameter. | ✅ |
| 226 | `bad_generic_infer_no_source.obs` | Generics (neg) | Nothing says what the Vector holds: the local has no declared type and the constructor takes no a... | ✅ |
| 227 | `bad_generic_infer_other_target.obs` | Generics (neg) | A declared type gives a constructor call its type arguments only when it is the class being const... | ✅ |
| 228 | `bad_generic_infer_viable_conflict.obs` | Generics (neg) | Two constructors take two arguments, and these arguments can be passed to both: a String and a Wi... | ✅ |
| 229 | `bad_generic_invariant_argument.obs` | Generics (neg) | A generic class is invariant in a type parameter that declares no variance: a Cell<Dog> is no Cel... | ✅ |
| 230 | `bad_generic_library_invariant_assignment.obs` | Generics (neg) | A library's generic class is invariant too: a Vector<Dog> is not assigned to a Vector<Animal>, th... | ✅ |
| 231 | `bad_generic_map_value_argument.obs` | Generics (neg) | The type arguments are compared where a value goes into a library collection too: a Map of Cell<A... | ✅ |
| 232 | `bad_generic_nested_argument_mismatch.obs` | Generics (neg) | The type arguments of a generic are compared at every depth, wherever one generic is given for an... | ✅ |
| 233 | `bad_generic_primitive_array_parameter.obs` | Generics (neg) | An Int[] is not given to a 'T[]': T is bound to a class, and the elements of an Int[] are numbers... | ✅ |
| 234 | `bad_generic_too_many_parameters.obs` | Generics (neg) | A class has at most 64 type parameters: what a class record holds, and what the VM loads (instruc... | ✅ |
| 235 | `bad_generic_typeof_plain_class.obs` | Generics (neg) | 'TypeOf' takes the same type arguments a cast does. Written for a class that has none, they were... | ✅ |
| 236 | `bad_generic_variance.obs` | Generics (neg) | Variance must stay sound: a covariant 'out T' does NOT allow the reverse direction. Producer<Anim... | ✅ |
| 237 | `bad_generic_vector_element_type.obs` | Generics (neg) | A Vector<Dog> takes Dogs: adding a Cat, a sibling class, is refused when the program is compiled,... | ✅ |
| 238 | `bad_index_whole_array.obs` | Negative | An index is one value. An array's type is its element's with a dimension, so a whole Int[] (or Ch... | ✅ |
| 239 | `bad_index_whole_array_expression.obs` | Negative | An index is one value, whatever kind of expression yields it. bad_index_whole_array.obs refuses a... | ✅ |
| 240 | `bad_inherit_unknown.obs` | Negative | rejects inherit unknown | ✅ |
| 241 | `bad_inherited_library_instance_call_lambda.obs` | Negative | A lambda does not capture self (bad_lambda_implicit_self.obs), so inside one an unqualified call... | ✅ |
| 242 | `bad_inherited_library_instance_call_static.obs` | Negative | A function has no instance, so an unqualified call of an instance method the class inherits from... | ✅ |
| 243 | `bad_int64_min_unnegated.obs` | Negative | 9223372036854775808 is Int's minimum only when negated (int64_min_literal). On its own, or as the... | ✅ |
| 244 | `bad_int_array_to_enum_array.obs` | Negative | An Int[] is not an array of an enum: its numbers need not be values of it. | ✅ |
| 245 | `bad_int_literal_negative_range.obs` | Negative | A negated integer literal past Int's range names the problem, with its sign. The negation path ha... | ✅ |
| 246 | `bad_int_literal_overflow.obs` | Negative | An integer literal past the signed range must be rejected. It used to be parsed with a saturating... | ✅ |
| 247 | `bad_int_literal_range.obs` | Negative | An integer literal too large for Int names the problem (#1184); it was reported only as "unexpect... | ✅ |
| 248 | `bad_interp_conditional_half.obs` | Negative | A conditional with one branch inside an interpolation: the same crash, from a tree whose second b... | ✅ |
| 249 | `bad_interp_conditional_open.obs` | Negative | A question mark left at the end of an interpolated expression starts a conditional with no branch... | ✅ |
| 250 | `bad_interp_format_wrapper.obs` | Negative | A format that does not fit the value is one error, at the interpolation, in the program's own wor... | ✅ |
| 251 | `bad_interp_long_excerpt.obs` | Negative | An error about an interpolated expression quotes its first 120 characters. It quoted all of it, s... | ✅ |
| 252 | `bad_interp_nested_quoted.obs` | Negative | A string with an interpolation of its own, written inside an interpolation with escaped quotes. A... | ✅ |
| 253 | `bad_interp_open_twice.obs` | Negative | An interpolation ends at its first '}', so it cannot hold another: a '{$' met while one is open m... | ✅ |
| 254 | `bad_interp_position_format.obs` | Negative | An interpolation with a format, "{$expression:5}", is read twice: once as written, to learn its t... | ✅ |
| 255 | `bad_interp_position_multiline.obs` | Negative | An error about an interpolated expression is placed where the expression is: on its own line of a... | ✅ |
| 256 | `bad_interp_tilde.obs` | Negative | A stray tilde after a call inside an interpolation is read as the start of a function type that n... | ✅ |
| 257 | `bad_interp_too_long.obs` | Negative | An interpolation is parsed by a parser of its own, when the string is analyzed. One with more cha... | ✅ |
| 258 | `bad_invisible_in_name.obs` | Negative | A zero-width space between two halves of a name (here U+200B after 'ab') looks like one word and... | ✅ |
| 259 | `bad_jagged_mixed_rows.obs` | Negative | Jagged arrays (#1246): an Int row and a String row in one literal. | ✅ |
| 260 | `bad_jagged_row_type.obs` | Negative | Jagged arrays (#1246): a Float[] row in an Int[][]. | ✅ |
| 261 | `bad_jagged_second_subscript.obs` | Negative | Jagged arrays (#1246): a second subscript on an Int[]. | ✅ |
| 262 | `bad_jagged_too_many_subscripts.obs` | Negative | Jagged arrays (#1246): a third subscript on an Int[][]. | ✅ |
| 263 | `bad_json_literal_array_close.obs` | Negative | An array in a JSON literal closes with ']'. | ✅ |
| 264 | `bad_json_literal_byte_value.obs` | Negative | A Byte is not a JSON value until the program says it is a number. | ✅ |
| 265 | `bad_json_literal_char_call_indexed.obs` | Negative | An element of an array a call returns, 'name->ToCharArray()[0]', is a Char or a Byte as an elemen... | ✅ |
| 266 | `bad_json_literal_char_element.obs` | Negative | A Char is not a JSON array element either. | ✅ |
| 267 | `bad_json_literal_char_indexed.obs` | Negative | An element read out of a Char[] is a Char, and no more a JSON value than any other. | ✅ |
| 268 | `bad_json_literal_char_value.obs` | Negative | A Char is not a JSON value: it is neither a string nor a number until the program says which. | ✅ |
| 269 | `bad_json_literal_element.obs` | Negative | An element of an array in a JSON literal is one JsonElement has an Add for. | ✅ |
| 270 | `bad_json_literal_name.obs` | Negative | The name of a member is a String. | ✅ |
| 271 | `bad_json_literal_no_colon.obs` | Negative | A member is a name, a colon and a value. | ✅ |
| 272 | `bad_json_literal_no_comma.obs` | Negative | Members are separated by commas. | ✅ |
| 273 | `bad_json_literal_no_value.obs` | Negative | A member needs a value. | ✅ |
| 274 | `bad_json_literal_value.obs` | Negative | A value in a JSON literal is one JsonElement has an Insert for; the error names the value's type,... | ✅ |
| 275 | `bad_keyword_as_var.obs` | Negative | rejects keyword as var | ✅ |
| 276 | `bad_lambda_field_nested.obs` | Negative | A lambda inside a lambda does not capture the instance (documented limit): line 10 (the inner lam... | ✅ |
| 277 | `bad_lambda_field_static.obs` | Negative | A lambda in a function (no instance) cannot name a field: line 10. | ✅ |
| 278 | `bad_lambda_implicit_self.obs` | Negative | Guards the boundary of captured method calls (v2026.10.0 C3). A lambda body may call an instance... | ✅ |
| 279 | `bad_lambda_in_interpolation.obs` | Negative | A lambda inside a {$ } interpolation used to be reported as "Invalid escaped string literal" (the... | ✅ |
| 280 | `bad_lambda_multi_arg.obs` | Negative | A bare lambda is only inferred when it is a call's sole argument. As one of several arguments the... | ✅ |
| 281 | `bad_lambda_ternary.obs` | Negative | A bare lambda `\() => body` gets its type from a FuncRef<R> assignment target, return type or sin... | ✅ |
| 282 | `bad_leading_zero_nine.obs` | Negative | '09' has no octal reading. It was an unknown token, reported as an unexpected token with follow-o... | ✅ |
| 283 | `bad_leading_zero_octal.obs` | Negative | A decimal-looking literal with a leading zero was read as octal, so '010' compiled silently as 8.... | ✅ |
| 284 | `bad_library_function_reference.obs` | Negative | A reference to a library's function with the wrong return type is an error; it ended the compiler. | ✅ |
| 285 | `bad_local_redeclared_in_block.obs` | Negative | A block may hide a name of an enclosing block, but within one block a name is declared once. | ✅ |
| 286 | `bad_local_redeclares_parameter.obs` | Negative | A method's parameters and the locals of its body are declared in one block: a local there cannot... | ✅ |
| 287 | `bad_local_typo_compound_assign.obs` | Negative | Only `name := value` declares a local (#1184). The target of +=, -= and the like must already exi... | ✅ |
| 288 | `bad_loop_unassigned_function_value.obs` | Negative | A function variable declared without a value inside a loop is unassigned (a Nil dereference when... | ✅ |
| 289 | `bad_map_literal_after_nil_coalesce.obs` | Negative | A map literal after '??' is the default value, not the block of a nil-guard ('x := E ?? { ...; re... | ✅ |
| 290 | `bad_map_literal_argument.obs` | Negative | An argument is not a target a map literal takes its type from (the overload is chosen from the ar... | ✅ |
| 291 | `bad_map_literal_constructor_class.obs` | Negative | A constructor call in a map literal's entry takes its type arguments from the map's value type on... | ✅ |
| 292 | `bad_map_literal_duplicate_int_key.obs` | Negative | The same constant key twice, in a Hash keyed by number. | ✅ |
| 293 | `bad_map_literal_duplicate_key.obs` | Negative | The same constant key twice in a map that keeps one value per key would lose the first value with... | ✅ |
| 294 | `bad_map_literal_element_type.obs` | Negative | A map literal's entry whose value is an element of an array: the error names the element's type,... | ✅ |
| 295 | `bad_map_literal_in_conditional.obs` | Negative | Inside another expression a map literal has no target of its own. | ✅ |
| 296 | `bad_map_literal_key_type.obs` | Negative | An entry's key is the map's key type. | ✅ |
| 297 | `bad_map_literal_no_colon.obs` | Negative | An entry is a key, a colon and a value. | ✅ |
| 298 | `bad_map_literal_no_comma.obs` | Negative | Entries are separated by commas. | ✅ |
| 299 | `bad_map_literal_no_type.obs` | Negative | A map literal is typed by its target; an inferred variable gives it none. | ✅ |
| 300 | `bad_map_literal_not_map.obs` | Negative | The target is a map class. | ✅ |
| 301 | `bad_map_literal_value_type.obs` | Negative | An entry's value is the map's value type, as for the Insert the entry stands for. | ✅ |
| 302 | `bad_match_all_nil.obs` | Negative | A value whose every arm is Nil has no type. | ✅ |
| 303 | `bad_match_arm_conversion.obs` | Negative | A Float arm after an Int one would be truncated without a word: it is an error, not a conversion. | ✅ |
| 304 | `bad_match_arm_types.obs` | Negative | The arms of a 'match' used as a value agree in type, as the two branches of '?' do. | ✅ |
| 305 | `bad_match_duplicate_pattern.obs` | Negative | A pattern names one arm. | ✅ |
| 306 | `bad_match_float_subject.obs` | Negative | The subject of a 'match' is what a 'select' takes: an Int, Char, Byte, enum or String. | ✅ |
| 307 | `bad_match_foreign_item.obs` | Negative | An item of another enum would be compared by its number. | ✅ |
| 308 | `bad_match_library_enum_items.obs` | Negative | An enum from a library is checked the same way. | ✅ |
| 309 | `bad_match_missing_arrow.obs` | Negative | A pattern is followed by '=>'. | ✅ |
| 310 | `bad_match_missing_items.obs` | Negative | A 'match' on an enum with no 'other' arm names every item; the error lists the ones it leaves out. | ✅ |
| 311 | `bad_match_negative_offset_enum.obs` | Negative | An enum numbered from a negative value is checked like any other (match_negative_offset_enum.obs)... | ✅ |
| 312 | `bad_match_no_arms.obs` | Negative | A 'match' has at least one arm. | ✅ |
| 313 | `bad_match_number_for_item.obs` | Negative | A number is not an item of the enum the 'match' is on. | ✅ |
| 314 | `bad_match_returns_not_exhaustive.obs` | Negative | A method that ends in a 'match' with no 'other' arm returns on every path only when the match is... | ✅ |
| 315 | `bad_match_statement_arm.obs` | Negative | The first arm of a 'match' that starts a statement decides its form: after a block, every arm is... | ✅ |
| 316 | `bad_match_statement_missing_items.obs` | Negative | The statement form is checked as the value form is. | ✅ |
| 317 | `bad_match_value_needs_other.obs` | Negative | A 'match' used as a value yields one for every subject: on an Int that takes an 'other' arm. | ✅ |
| 318 | `bad_method_generic_bound.obs` | Negative | Method generics (#1242): an argument that does not meet the bound. | ✅ |
| 319 | `bad_method_generic_call.obs` | Negative | A method's own type parameter (#1242) is not a class. 'T->New()' in 'Id<T>' named whatever class... | ✅ |
| 320 | `bad_method_generic_conflict.obs` | Negative | Method generics (#1242): two arguments that bind T to different classes. | ✅ |
| 321 | `bad_method_generic_library_bound.obs` | Negative | Method-level generics in libraries (#1242, phase 2): CompareList's Map<R : Compare> is checked ag... | ✅ |
| 322 | `bad_method_generic_primitive.obs` | Negative | Method generics (#1242): a primitive argument: a type parameter takes an object, as class generic... | ✅ |
| 323 | `bad_method_ref_instance.obs` | Negative | Only functions can be referenced, not instance methods. | ✅ |
| 324 | `bad_method_ref_mismatch.obs` | Negative | The function's own signature is what is taken, so a target of another shape is still a type error... | ✅ |
| 325 | `bad_method_ref_overloaded.obs` | Negative | A method reference without a signature names more than one function: the signature cannot be read... | ✅ |
| 326 | `bad_method_ref_primitive.obs` | Negative | A FuncRef holds class types, so a function over Int cannot be referenced without its signature (l... | ✅ |
| 327 | `bad_missing_semicolon_eol.obs` | Negative | A field declaration missing its ';' was reported at the NEXT line's first token, with a cascade a... | ✅ |
| 328 | `bad_mod_zero.obs` | Negative | Modulus by zero must trap like division by zero does. The interpreter's ModInt had no zero check... | ✅ |
| 329 | `bad_model_dotted_name.obs` | Negative | A model's name is one word; a bundle gives it a longer one. | ✅ |
| 330 | `bad_model_error_in_body.obs` | Negative | A mistake in a model's body is reported where the user wrote it, not at a line of generated code. | ✅ |
| 331 | `bad_model_hidden_name.obs` | Negative | The names the compiler gives what it writes for a model are not a program's to read, in a string... | ✅ |
| 332 | `bad_model_hidden_name_call.obs` | Negative | As bad_model_hidden_name, with a call, a format, an index and an operator after the name: these a... | ✅ |
| 333 | `bad_model_infer_coalesce.obs` | Negative | An 'infer' with the wrong number of settings and then '??': the operator took the expression that... | ✅ |
| 334 | `bad_model_infer_coalesce_return.obs` | Negative | The guard of an 'infer' that did not parse is not a second mistake, and neither is what follows i... | ✅ |
| 335 | `bad_model_infer_enumerate_settings.obs` | Negative | enumerate() takes at most one setting, the most runs allowed. | ✅ |
| 336 | `bad_model_infer_method.obs` | Negative | The methods of 'using' are importance, rejection and enumerate. | ✅ |
| 337 | `bad_model_infer_method_no_paren.obs` | Negative | An inference method takes its settings in parentheses. | ✅ |
| 338 | `bad_model_infer_no_method.obs` | Negative | 'using' is followed by an inference method. | ✅ |
| 339 | `bad_model_infer_no_paren.obs` | Negative | 'infer' calls the model it names. | ✅ |
| 340 | `bad_model_infer_no_using.obs` | Negative | 'infer' must say how to infer: there is no default method. | ✅ |
| 341 | `bad_model_infer_rejection_settings.obs` | Negative | Rejection sampling takes a number of samples and a seed. | ✅ |
| 342 | `bad_model_infer_settings.obs` | Negative | importance(samples, seed) takes both: the seed is not optional, so that a run is reproducible. | ✅ |
| 343 | `bad_model_malformed_infer.obs` | Negative | An 'infer' that did not parse, in every place an expression goes. Each is reported and the rest o... | ✅ |
| 344 | `bad_model_malformed_sample.obs` | Negative | A 'sample' or an 'observe' that did not parse, in every place an expression or a statement goes i... | ✅ |
| 345 | `bad_model_no_result.obs` | Negative | A model says what it returns: a header with no '~ Type' is refused where the '{' is. | ✅ |
| 346 | `bad_model_observe_literal.obs` | Negative | A number is not a condition: it is refused where it is written. | ✅ |
| 347 | `bad_model_observe_no_dist.obs` | Negative | '~' in an observation is followed by a distribution. | ✅ |
| 348 | `bad_model_observe_no_paren.obs` | Negative | The distribution after '~' takes its parameters in parentheses. | ✅ |
| 349 | `bad_model_observe_outside.obs` | Negative | 'observe' is a keyword only in a model's body. | ✅ |
| 350 | `bad_model_params_unclosed.obs` | Negative | A model's parameters are closed before the '~' of its result. | ✅ |
| 351 | `bad_model_reserved_observe_local.obs` | Negative | Variables called 'observe' inside a model: assigned, declared with a type, of the loops, of a lam... | ✅ |
| 352 | `bad_model_reserved_observe_param.obs` | Negative | A model's parameter called 'observe', not the first. | ✅ |
| 353 | `bad_model_reserved_other.obs` | Negative | The rest of bad_model_reserved_sample_local and bad_model_reserved_observe_local: the variable of... | ✅ |
| 354 | `bad_model_reserved_sample_local.obs` | Negative | Variables called 'sample' inside a model: assigned, declared with a type, of the loops, of a lamb... | ✅ |
| 355 | `bad_model_reserved_sample_param.obs` | Negative | A model's parameter called 'sample': it was accepted, and then could not be used, because 'sample... | ✅ |
| 356 | `bad_model_result_array.obs` | Negative | An array is not one of the four result types. | ✅ |
| 357 | `bad_model_result_type.obs` | Negative | A model returns what 'infer' can count: a Bool, an Int, a Float or a String. Another class is ref... | ✅ |
| 358 | `bad_model_return_mismatch.obs` | Negative | A model's return is checked against its declared result type like any function's. | ✅ |
| 359 | `bad_model_sample_no_dist.obs` | Negative | 'sample' is followed by a distribution. | ✅ |
| 360 | `bad_model_sample_no_paren.obs` | Negative | The distribution after 'sample' takes its parameters in parentheses. | ✅ |
| 361 | `bad_model_sample_outside.obs` | Negative | 'sample' is a keyword only in a model's body; in an ordinary function it is refused with the way... | ✅ |
| 362 | `bad_model_sample_unclosed_args.obs` | Negative | The parameters of a sampled distribution are closed with ')'. | ✅ |
| 363 | `bad_model_truncated_infer.obs` | Negative | The file ends in the middle of an 'infer'. | ✅ |
| 364 | `bad_model_truncated_infer_args.obs` | Negative | The file ends in the middle of an 'infer'. | ✅ |
| 365 | `bad_model_truncated_infer_word.obs` | Negative | The file ends in the middle of an 'infer'. | ✅ |
| 366 | `bad_model_truncated_sample.obs` | Negative | The file ends in the middle of a model, after 'sample' and an operator. | ✅ |
| 367 | `bad_model_unclosed.obs` | Negative | A model whose body is never closed is reported at its '{'. | ✅ |
| 368 | `bad_named_argument_function_value.obs` | Negative | Named arguments (#1244): a function value: a function type has no parameter names. | ✅ |
| 369 | `bad_named_argument_library.obs` | Negative | Named arguments (#1244): a name a library method does not have. The error lists the parameter nam... | ✅ |
| 370 | `bad_named_argument_missing_required.obs` | Negative | Named arguments (#1244): skipping a parameter that has no default. | ✅ |
| 371 | `bad_named_argument_no_overload.obs` | Negative | Named arguments (#1244): the names match two overloads and the types neither. It was called ambig... | ✅ |
| 372 | `bad_named_argument_positional_after.obs` | Negative | Named arguments (#1244): a positional argument after a named one. | ✅ |
| 373 | `bad_named_argument_primitive.obs` | Negative | Named arguments (#1244): a call on a primitive value is a static call with the value as a hidden... | ✅ |
| 374 | `bad_named_argument_twice.obs` | Negative | Named arguments (#1244): one parameter given by position and again by name. | ✅ |
| 375 | `bad_named_argument_unknown.obs` | Negative | Named arguments (#1244): a parameter name the method does not have; the error lists the ones it has. | ✅ |
| 376 | `bad_nested_undefined_calls.obs` | Negative | A call to a method that does not exist, nested 30 deep, took exponential time: each call was trie... | ✅ |
| 377 | `bad_nesting_too_deep.obs` | Negative | 400 nested parentheses crashed the compiler with a stack overflow (exit code 0xC00000FD). Nesting... | ✅ |
| 378 | `bad_new_negative_array.obs` | Negative | A negative array size must stop the VM in every mode (#1181). The JIT wrapped the count to 0 and... | ✅ |
| 379 | `bad_new_negative_dim.obs` | Negative | A negative dimension beside a zero one must stop the VM too (#1181): the product is 0, so the siz... | ✅ |
| 380 | `bad_new_on_variable.obs` | Negative | 'New' is called on a class. On a variable it left the variable's value on the stack, and the VM r... | ✅ |
| 381 | `bad_nil_array_argument_ambiguous.obs` | Negative | A literal Nil matches an array parameter as it matches an object one (core_nil_array_argument.obs... | ✅ |
| 382 | `bad_nil_guard_block_syntax.obs` | Negative | A syntax error in the last statement of a nil-guard's block is reported as a syntax error. The ch... | ✅ |
| 383 | `bad_nil_guard_expression.obs` | Negative | '?? return' belongs to an assignment statement, not to an argument (line 9). | ✅ |
| 384 | `bad_nil_guard_falls_through.obs` | Negative | A guard block that can fall through would leave the variable Nil (line 10). | ✅ |
| 385 | `bad_nil_guard_index_position.obs` | Negative | An index that cannot be one, in a guarded element assignment, is reported where the index is writ... | ✅ |
| 386 | `bad_nil_operands.obs` | Negative | An operator with no meaning for Nil ended the compiler. | ✅ |
| 387 | `bad_number_literal_forms.obs` | Negative | Each malformed number is its own error, said in its own words, at its own first character; one ba... | ✅ |
| 388 | `bad_numeric_literal_in_array.obs` | Negative | An out-of-range literal inside an array literal is the only error. Recovery used to skip to the n... | ✅ |
| 389 | `bad_numeric_literal_mid_expression.obs` | Negative | An out-of-range literal in the middle of an expression is the only error. Recovery used to skip t... | ✅ |
| 390 | `bad_otherwise_array_dimension.obs` | Negative | The default of '??' on an array has as many dimensions as the receiver, as the branches of a '?:'... | ✅ |
| 391 | `bad_otherwise_array_element.obs` | Negative | The default of '??' and 'Otherwise()' on an array is held to the receiver's class as the branches... | ✅ |
| 392 | `bad_otherwise_number_types.obs` | Negative | A '??' of two numbers of different types, with neither converted, is still refused: only a receiv... | ✅ |
| 393 | `bad_otherwise_receiver_type_arguments.obs` | Negative | A call on a '??' of two Cell<Dog> is a call on a Cell<Dog> (otherwise_receiver_type_arguments): '... | ✅ |
| 394 | `bad_param_missing_comma.obs` | Negative | A missing ',' between parameters skipped the parser to the next '}', the end of the whole body, a... | ✅ |
| 395 | `bad_parent_call_in_function.obs` | Negative | 'Parent(...)' runs a parent constructor on the current instance, which a function does not have.... | ✅ |
| 396 | `bad_primitive_receiver_arity.obs` | Negative | A call on a primitive passes the receiver as parameter 0 of a function on its $ class, so `255->T... | ✅ |
| 397 | `bad_prompt_brace.obs` | Negative | A closing brace that closes no hole of a prompt literal is a compile error where it stands; a lit... | ✅ |
| 398 | `bad_prompt_hole_empty.obs` | Negative | An empty hole in a prompt literal is a compile error at the hole; a literal brace is written doub... | ✅ |
| 399 | `bad_prompt_hole_object.obs` | Negative | Only a String, Int, Float, Bool, Char or Byte can be written into a prompt: a hole whose variable... | ✅ |
| 400 | `bad_prompt_hole_type.obs` | Negative | A hole declared with a type its variable does not have is a compile error at the hole: no convers... | ✅ |
| 401 | `bad_prompt_hole_undefined.obs` | Negative | A hole of a prompt literal that names no variable in scope is a compile error at the hole, here o... | ✅ |
| 402 | `bad_quote_in_interpolation.obs` | Negative | A quote inside an interpolation ends the string literal there: the scanner stops a string at its... | ✅ |
| 403 | `bad_readonly_record_assignment.obs` | Negative | rejects readonly record assignment | ✅ |
| 404 | `bad_readonly_record_op_assignment.obs` | Negative | rejects readonly record op assignment | ✅ |
| 405 | `bad_ref_argument_expression.obs` | Negative | Reference parameters (#1243): an array element passed as 'ref'; the copy back would evaluate its... | ✅ |
| 406 | `bad_ref_array_param.obs` | Negative | Reference parameters (#1243): a 'ref' parameter of an array type; an array is already shared. | ✅ |
| 407 | `bad_ref_default.obs` | Negative | Reference parameters (#1243): a 'ref' parameter has a default; the caller's cell is its value. | ✅ |
| 408 | `bad_ref_in_condition.obs` | Negative | Reference parameters (#1243): a call with a 'ref' argument in an 'if' condition; its copy back wo... | ✅ |
| 409 | `bad_ref_in_return.obs` | Negative | Reference parameters (#1243): a call with a 'ref' argument in a return; its copy back would never... | ✅ |
| 410 | `bad_ref_no_type.obs` | Negative | A 'ref' parameter whose type did not parse: the check of what 'ref' may be read the type that was... | ✅ |
| 411 | `bad_runtime_bounds.obs` | Negative | VM must not crash (segfault) on array out-of-bounds access — exit 1 with message | ✅ |
| 412 | `bad_runtime_divzero.obs` | Negative | VM must not crash (segfault) on integer division by zero — exit 1 with message | ✅ |
| 413 | `bad_runtime_null.obs` | Negative | VM must not crash (segfault) when dereferencing a nil object — exit 1 with message | ✅ |
| 414 | `bad_runtime_stack.obs` | Negative | VM must not crash (segfault) on call stack overflow — exit 1 with message. NOTE: the recursion MU... | ✅ |
| 415 | `bad_select_label_call.obs` | Negative | A call on a select label was ignored: 'label "B"->ToLower()' was hashed as "B", so this compiled... | ✅ |
| 416 | `bad_select_label_concatenation.obs` | Negative | A select label is one constant, not an expression: a concatenation is refused by the parser. This... | ✅ |
| 417 | `bad_select_label_integer_on_string.obs` | Negative | An integer label in a select on a string compared the hash of the string with the integer: it com... | ✅ |
| 418 | `bad_select_label_interpolated.obs` | Negative | A select label is matched by the hash of its text, which the compiler takes. A label with a value... | ✅ |
| 419 | `bad_select_label_string_on_integer.obs` | Negative | A string label in a select on an integer compared the integer with the hash of the label's text:... | ✅ |
| 420 | `bad_select_subject_bool_chain.obs` | Negative | The subject of a 'select' is typed by its value, the end of its call chain: a chain that starts w... | ✅ |
| 421 | `bad_select_value_block.obs` | Negative | A 'select' where a value is wanted takes a value after each label, not a block. | ✅ |
| 422 | `bad_select_value_missing_items.obs` | Negative | A 'select' used as a value on an enum, with no 'other', names every item. | ✅ |
| 423 | `bad_select_value_needs_other.obs` | Negative | A 'select' used as a value yields one for every subject: on an Int that takes 'other'. | ✅ |
| 424 | `bad_spawn_anonymous_class.obs` | Negative | 'spawn' is written out as an anonymous Thread class, and anonymous classes do not nest: a 'spawn'... | ✅ |
| 425 | `bad_spawn_implicit_self.obs` | Negative | The block of a 'spawn' follows a lambda's rules. It may call an instance method on an object it c... | ✅ |
| 426 | `bad_spawn_return_value.obs` | Negative | The block of a 'spawn' is a thread's body. 'return;' ends the thread; a value has nowhere to go,... | ✅ |
| 427 | `bad_spawn_thread_type.obs` | Negative | 'spawn { ... }' is the started thread, a System.Concurrency.Thread, and is typed as one: it canno... | ✅ |
| 428 | `bad_statements_same_line_assign.obs` | Negative | `x := 1 Foo(3);` compiled as an assignment and a call (#1184). Two statements on one line need a... | ✅ |
| 429 | `bad_statements_same_line_call.obs` | Negative | Semicolons between statements are optional, so `Foo(2) Foo(3);` compiled as two calls without a w... | ✅ |
| 430 | `bad_string_escape_hex_short.obs` | Negative | A \x escape takes exactly two hex digits. One was taken as it came. | ✅ |
| 431 | `bad_string_escape_unicode_empty.obs` | Negative | A \u with no digit after it, at the end of an interpolated string, is refused at the escape. | ✅ |
| 432 | `bad_string_escape_unicode_short.obs` | Negative | A \u escape takes exactly four hex digits. Three were taken as they came. | ✅ |
| 433 | `bad_string_escape_unknown.obs` | Negative | The error names the escape and points at its backslash, with the source line, instead of "Invalid... | ✅ |
| 434 | `bad_string_interp_format.obs` | Negative | An unrecognized interpolation format specifier must be rejected at compile time. | ✅ |
| 435 | `bad_string_interp_format_range.obs` | Negative | An interpolation width or precision too large for an int is an invalid format specifier, reported... | ✅ |
| 436 | `bad_string_interp_literal.obs` | Negative | A malformed literal inside "{$...}" is reported as an invalid expression, not as an undefined var... | ✅ |
| 437 | `bad_string_plus_int_advice.obs` | Negative | Adding a String and an Int says how to convert, and the variable that failed to get a type from t... | ✅ |
| 438 | `bad_string_runs_on_note.obs` | Negative | A string missing its closing quote runs on to the next quote in the file, so the first error was... | ✅ |
| 439 | `bad_string_unterminated.obs` | Negative | A string with no closing quote swallowed the rest of the file, and the only error was "Expected '... | ✅ |
| 440 | `bad_syntax_unclosed.obs` | Negative | rejects syntax unclosed | ✅ |
| 441 | `bad_try_empty.obs` | Negative | try (#1247): a try with neither handles nothing. | ✅ |
| 442 | `bad_try_finally_break.obs` | Negative | try (#1247): a break out of a finally block would drop the error it runs for. | ✅ |
| 443 | `bad_try_finally_return.obs` | Negative | try (#1247): a return out of a finally block would drop the error it runs for. | ✅ |
| 444 | `bad_try_on_enum.obs` | Negative | An enum's value is a number and is never Nil: 'tone?->ToString() ?? "none"' ended in an internal... | ✅ |
| 445 | `bad_try_on_not_error.obs` | Negative | try (#1247): an 'on' clause names a class that is not an Error. | ✅ |
| 446 | `bad_try_on_unreachable.obs` | Negative | try (#1247): a clause for a subclass after one for its parent can never run. | ✅ |
| 447 | `bad_type_arguments_on_plain_result.obs` | Negative | Type arguments written after a call name the type arguments of its result, as in 'Vector->New()<S... | ✅ |
| 448 | `bad_type_test_array_type.obs` | Negative | An array type is not a class to test for. | ✅ |
| 449 | `bad_type_test_more_condition.obs` | Negative | The test is the whole condition: the name it binds exists only in the block, so nothing after it... | ✅ |
| 450 | `bad_type_test_name_after_block.obs` | Negative | The bound name belongs to the block of its 'if'. | ✅ |
| 451 | `bad_type_test_name_in_else.obs` | Negative | In the else block the value is not of the type, so the name is not there either. | ✅ |
| 452 | `bad_type_test_name_taken.obs` | Negative | The bound name is declared in the block as `name : Type` is, so the block cannot declare the name... | ✅ |
| 453 | `bad_type_test_no_name.obs` | Negative | The binding type test names the value it binds; without a name it is `value->TypeOf(Type)`. | ✅ |
| 454 | `bad_type_test_not_class.obs` | Negative | Only a class (or an interface) can be tested for. | ✅ |
| 455 | `bad_type_test_outside_if.obs` | Negative | 'is' tests a type only as the condition of an 'if'. | ✅ |
| 456 | `bad_type_test_unknown_class.obs` | Negative | The type must exist. | ✅ |
| 457 | `bad_type_test_unrelated_class.obs` | Negative | A value can only be tested for a class it could be: the cast the test stands for is checked. | ✅ |
| 458 | `bad_typeof_on_number.obs` | Negative | A number has no class to ask about. The check was compiled, and read the number as a reference. | ✅ |
| 459 | `bad_typeof_on_value.obs` | Negative | Only an object has a class to check. On the number a call returned, 'TypeOf(..)' read it as an ob... | ✅ |
| 460 | `bad_typo_class_suggestion.obs` | Negative | A misspelled class name names the class it is closest to. | ✅ |
| 461 | `bad_typo_method_suggestion.obs` | Negative | An undefined method says what it was called as, which class it was called on, and the method of t... | ✅ |
| 462 | `bad_typo_variable_suggestion.obs` | Negative | A misspelled variable before '->' was "Undefined class: 'cnt'". It is an undefined variable, and... | ✅ |
| 463 | `bad_unassigned_function_value.obs` | Negative | Calling a function variable that was never assigned is a Nil dereference (#1183). It used to run... | ✅ |
| 464 | `bad_unclosed_brace_indentation.obs` | Negative | A '}' missing inside a method was reported only as "Expected '}'" at the end of the file. The err... | ✅ |
| 465 | `bad_undefined_type.obs` | Negative | rejects undefined type | ✅ |
| 466 | `bad_undefined_var.obs` | Negative | A read of a variable that was never declared must be rejected with the undefined-variable diagnos... | ✅ |
| 467 | `bad_undefined_variable_read.obs` | Negative | Reading a name that was never declared (#1184). Inside a method an unknown name silently became a... | ✅ |
| 468 | `bad_unsigned_literal_suffix.obs` | Negative | The 'u' suffix reads a literal across the unsigned range, so a value past 2^64-1 has no represent... | ✅ |
| 469 | `bad_unsigned_suffix_on_float.obs` | Negative | The unsigned suffix is meaningless on a floating-point literal and must not be accepted silently. | ✅ |
| 470 | `bad_use_unlinked_bundle.obs` | Negative | A 'use' of a bundle whose library was not linked names that library. The undefined-bundle error u... | ✅ |
| 471 | `bad_using_equals.obs` | Negative | rejects using equals | ✅ |
| 472 | `bad_using_no_close.obs` | Negative | rejects using no close | ✅ |
| 473 | `bad_using_scope.obs` | Negative | rejects using scope | ✅ |
| 474 | `bad_variable_named_like_class_int.obs` | Negative | Before '->' a name is a variable first, so a function of the class cannot be called where an Int... | ✅ |
| 475 | `bad_variable_named_like_class_lambda.obs` | Negative | A captured variable comes before a class of its name in a lambda too, where the class was called. | ✅ |
| 476 | `bad_variable_named_like_class_string.obs` | Negative | A String with the name of a class has no method of the class: 'Named->Kind()' was compiled, and r... | ✅ |
| 477 | `bad_wrong_return.obs` | Negative | rejects wrong return | ✅ |
| 478 | `base_tostring.obs` | Other | System.Base->ToString (#1248, from #1186). Every object has a ToString now. A Stringify instance... | ✅ |
| 479 | `billing_retry_test.obs` | Other | TIMEOUT: 300 A reply of HTTP 429 or 503 is sent again after a wait, unless its body says the refu... | ✅ |
| 480 | `block_local_shadowing.obs` | Other | A block may declare a name that an enclosing block (or the parameter list) already has: its own v... | ✅ |
| 481 | `bool_array_call_index.obs` | Other | Subscripting a Bool[] returned from a call (#988). A Bool[] is allocated as NEW_BYTE_ARY and a lo... | ✅ |
| 482 | `bool_array_nil_comparison.obs` | Other | Comparing a call that returns Bool[] against Nil. `if(obj->Predict(x) = Nil)` used to fail to com... | ✅ |
| 483 | `boxing_before_after.obs` | Other | The boxing example of docs/FEATURES.md, kept compiling and running: a small tally written with ev... | ✅ |
| 484 | `boxing_overload_array_argument.obs` | Other | An array argument is never boxed, and an overload that would need it boxed does not get in the wa... | ✅ |
| 485 | `byte_array_header_test.obs` | Other | A Byte[] reports one size to Objeck and another to native code. Size() reads header word [2]; nat... | ✅ |
| 486 | `byte_array_hex_string.obs` | Other | Byte[]->ToHexString is a hex digest It returned a bracketed list, "[0x76,0x4f,...]", while the ex... | ✅ |
| 487 | `byte_narrowing.obs` | Other | Regression: a scalar Byte wraps to 8 bits (#1176). A value stored into a Byte local, field or par... | ✅ |
| 488 | `bytes_to_string_length.obs` | Other | String->New(Byte[]) must decode exactly the bytes of the array. A Byte[] is not NUL-terminated. T... | ✅ |
| 489 | `calculated_operand_call_chain.obs` | Other | A CHAIN of method calls attached to a parenthesised calculation, used as an operand of another ca... | ✅ |
| 490 | `calculated_receiver_call.obs` | Other | A method call attached to a calculated expression, used inside another calculated expression. `(1... | ✅ |
| 491 | `call_indices_nested_link.obs` | Other | A subscript on the result of a LATER link of a call chain: 'cells->Get(r)->Get()[c]'. 'GetItems()... | ✅ |
| 492 | `cast_and_typeof_chains.obs` | Other | Regression: a call chain after As(T), and TypeOf(..) at the end of a chain. Found by the Rosetta... | ✅ |
| 493 | `cast_in_parentheses_checked.obs` | Other (neg) | '(v->As(C))->M()' is checked when it runs, as 'v->As(C)->M()' is: M() ran on whatever object the... | ✅ |
| 494 | `cast_receiver_chain_statement.obs` | Other | A statement that casts its receiver and then casts what a call on it returns, 'a->As(Dog)->Self()... | ✅ |
| 495 | `chain_cast_checked_test.obs` | Other | A class cast in the middle of a chain is checked before the call after it, as one on a variable i... | ✅ |
| 496 | `chain_cast_uncaught.obs` | Other (neg) | A cast in the middle of a chain that fails ends the program at the cast, "Invalid object cast: 'T... | ✅ |
| 497 | `chained_cast_parse.obs` | Other | A cast of what a cast yields, 'a->As(B)->As(C)', and a cast on what a call on an element returns,... | ✅ |
| 498 | `char_array_exact_length.obs` | Other | Char[] and Byte[] natives use the array's own length: exact-length arrays and offset/num ranges T... | ✅ |
| 499 | `char_read_embedded_nul.obs` | Other | ReadBuffer(offset, num, Char[]) keeps a zero byte: it is the character U+0000, not the end of the... | ✅ |
| 500 | `char_read_invalid_prefix_wait.obs` | Other | A Char[] read does not wait for the rest of a "character" that can no longer be one ReadBuffer(of... | ✅ |
| 501 | `char_read_invalid_utf8.obs` | Other | ReadBuffer(offset, num, Char[]) and bytes that are not UTF-8: nothing that is a character is lost... | ✅ |
| 502 | `char_read_slice_terminator.obs` | Other | ReadBuffer(offset, num, Char[]) never writes its zero on the element after a full slice A read in... | ✅ |
| 503 | `char_read_whole_characters.obs` | Other | ReadBuffer(offset, num, Char[]) stores whole characters and returns how many A Char[] read of a b... | ✅ |
| 504 | `checkers_engine.obs` | Other | GENERATED by programs/tests/checkers/make_regression_test.py from the checkers_*.obs files in pro... | ✅ |
| 505 | `choice_array_literal.obs` | Other | An element of an array literal that is a '?:' or a '??' is given to the class of the array asked... | ✅ |
| 506 | `choice_asked_class.obs` | Other | A '?:' or a '??' given where a class is asked for: each value it can give is given to that class... | ✅ |
| 507 | `choice_asked_class_generic.obs` | Other | A '?:' or a '??' with a generic class among its values, given where a class is asked for: each va... | ✅ |
| 508 | `choice_value_paths.obs` | Other | A '?:' or a '??' given to a class through every way a value goes somewhere: a call through a valu... | ✅ |
| 509 | `cipher_aes_versioned.obs` | Other | Cipher.Encrypt/Decrypt->AES256 versioned format: AES-256-GCM with a PBKDF2 derived key, random sa... | ✅ |
| 510 | `client_socket_errors.obs` | Other | A client socket that fails says why, and keeps saying it TCPSocket->GetLastError() read the live... | ✅ |
| 511 | `closure_array_param_capture.obs` | Other | Guards #849: a lambda capturing an object array crashed obr (0xC0000005). Inside a lambda a captu... | ✅ |
| 512 | `closure_array_var_index.obs` | Other | A captured array indexed by a variable inside a lambda crashed obc (0xC0000005). Inside a lambda... | ✅ |
| 513 | `closure_bare_lambda.obs` | Other | Regression for bare lambdas `\(...) => body` with the return type inferred from context, auto-wra... | ✅ |
| 514 | `closure_block_body.obs` | Other | Regression for lambda block bodies: `\(...) ~ R : () => { ...; return e; }`. Previously a `{ }` l... | ✅ |
| 515 | `closure_body_call_result.obs` | Other | Regression: a call used as a statement inside a lambda body must discard its result. The context... | ✅ |
| 516 | `closure_capture_calls.obs` | Other | Calls through captured variables inside lambda bodies (v2026.10.0 C3 + C6). C3: an instance metho... | ✅ |
| 517 | `closure_capture_old_holder_g12.obs` | Other | G12: a closure capturing a young object, stored in an object that is already old, must keep the c... | ✅ |
| 518 | `closure_capture_resolution.obs` | Other | Guards #865 and #866: two sites resolved a name inside a lambda body without the lambda's capture... | ✅ |
| 519 | `closure_direct_call.obs` | Other | Regression for direct FuncRef callability `v()` and functional-call result chaining `v()->Method(... | ✅ |
| 520 | `closure_each_captured_array.obs` | Other | Guards the 'each' loop over an array captured by a lambda, which failed to compile with "Cannot r... | ✅ |
| 521 | `closure_enum_array_capture.obs` | Other | Guards enum-typed arrays against being freed while still live (G11). Storing an enum item into an... | ✅ |
| 522 | `closure_lambda_fn_param.obs` | Other | Guards a compiler defect present through v2026.9.4: a typed lambda with a FUNCTION-TYPED paramete... | ✅ |
| 523 | `closure_lambda_many_params.obs` | Other | Regression: lambdas whose parameter list is longer than the scanner's look-ahead buffer. ParseLam... | ✅ |
| 524 | `closure_lambda_params.obs` | Other | Guards two obc crashes (exit 0xC0000005, no diagnostic) present from v2026.6.3 through v2026.9.4:... | ✅ |
| 525 | `closure_multi_capture.obs` | Other | Regression for multiple capturing lambdas in one class. Each lambda's captured variables live in... | ✅ |
| 526 | `closure_nested_capture.obs` | Other | A lambda nested in a lambda could not use a variable its enclosing lambda captured: obc reported... | ✅ |
| 527 | `closure_param_lambda.obs` | Other | Regression: typed lambdas that take parameters, with and without captures. ParseLambda looks past... | ✅ |
| 528 | `coalesce_chain_asked_class.obs` | Other | A chain of '??' given where a class its receivers are not of is asked for: each default is given... | ✅ |
| 529 | `code_formatter_brace.obs` | Other | System.Utility.CodeFormatter: what follows a closing brace, and two operators. The formatter join... | ✅ |
| 530 | `code_formatter_meaning.obs` | Other | System.Utility.CodeFormatter gives back the program it was given. The library's formatter changed... | ✅ |
| 531 | `collect_bimap.obs` | Collections | collect bimap | ✅ |
| 532 | `collect_bloom.obs` | Collections | collect bloom | ✅ |
| 533 | `collect_compare_vector.obs` | Collections | collect compare vector | ✅ |
| 534 | `collect_deque.obs` | Collections | collect deque | ✅ |
| 535 | `collect_each_patterns.obs` | Collections | collect each patterns | ✅ |
| 536 | `collect_fenwick.obs` | Collections | collect fenwick | ✅ |
| 537 | `collect_hash_heap_sort.obs` | Collections | Collection additions from #1186: Hash->Copy, Merge, Each and Filter; the hash-backed MultiHash; H... | ✅ |
| 538 | `collect_hash_open.obs` | Collections | Collection.Hash on open addressing: every public method, growth past one million entries (the old... | ✅ |
| 539 | `collect_hash_ops.obs` | Collections | collect hash ops | ✅ |
| 540 | `collect_map_ops.obs` | Collections | collect map ops | ✅ |
| 541 | `collect_multiset.obs` | Collections | collect multiset | ✅ |
| 542 | `collect_nested_ops.obs` | Collections | collect nested ops | ✅ |
| 543 | `collect_nil_guards.obs` | Collections | collect nil guards | ✅ |
| 544 | `collect_ordered_hash.obs` | Collections | collect ordered hash | ✅ |
| 545 | `collect_pair_compare.obs` | Collections | Collection.Pair->Compare takes the other pair, which is what a sorted collection passes. Pair->Co... | ✅ |
| 546 | `collect_pair_ops.obs` | Collections | collect pair ops | ✅ |
| 547 | `collect_primitive.obs` | Collections | Primitive collections in Collection: IntVector, FloatVector, IntMap, IntSet and BitSet. Covers em... | ✅ |
| 548 | `collect_priority_map.obs` | Collections | collect priority map | ✅ |
| 549 | `collect_queue_ops.obs` | Collections | collect queue ops | ✅ |
| 550 | `collect_set_algebra.obs` | Collections | Set algebra on Collection.Set, HashSet and SetHash, and the method names the three now share (#11... | ✅ |
| 551 | `collect_set_ops.obs` | Collections | collect set ops | ✅ |
| 552 | `collect_sort_stable.obs` | Collections | collect sort stable | ✅ |
| 553 | `collect_stack_deep.obs` | Collections | collect stack deep | ✅ |
| 554 | `collect_stack_ops.obs` | Collections | collect stack ops | ✅ |
| 555 | `collect_trie.obs` | Collections | collect trie | ✅ |
| 556 | `collect_union_find.obs` | Collections | collect union find | ✅ |
| 557 | `collect_vector_ops.obs` | Collections | collect vector ops | ✅ |
| 558 | `collection_literal_boxed.obs` | Other | The numbers of a collection literal for a Vector or CompareVector of a holder are boxed as that h... | ✅ |
| 559 | `collection_literal_method_refs.obs` | Other | In a collection literal for a Vector of function values, an element that names a static function... | ✅ |
| 560 | `collection_literals.obs` | Other | Collection literals typed by the target: `v : Vector<IntRef> := [a, b, c]` is `Vector->New([a, b,... | ✅ |
| 561 | `compile_alias_bundle_scope.obs` | Other | Regression: a bundle's alias is named with its bundle (bad_ambiguous_use_alias.obs). Checks two b... | ✅ |
| 562 | `compile_ambiguous_use_callee_scope.obs` | Other | Regression: a class's declarations resolve in the class's own bundle, wherever they are checked f... | ✅ |
| 563 | `compile_ambiguous_use_names.obs` | Other | Regression: an unqualified name that two 'use'd bundles both declare is a compile error (bad_ambi... | ✅ |
| 564 | `compile_as_call_compare.obs` | Other | Regression: a cast in a call chain used as a comparison operand. `x->As(Kid)->Only() <> "only"`,... | ✅ |
| 565 | `compile_bundle_class_enum_scope.obs` | Other | Regression: a class's enum is in scope in its class, its children and the other classes of its bu... | ✅ |
| 566 | `compile_bundle_enum_same_name.obs` | Other | Regression: bundle-level enums are named with their bundle, as classes are. A bundle-level enum w... | ✅ |
| 567 | `compile_bundle_qualified_enum.obs` | Other | Regression: bundle-qualified enum names. A bundle-level enum is named without its bundle (a class... | ✅ |
| 568 | `compile_class_scoped_enum_names.obs` | Other | Regression: class-scoped enums with the same name in two classes. The parser adds 'ScopedAa#' as... | ✅ |
| 569 | `compile_constructor_own.obs` | Other | Regression: a constructor is not inherited (bad_constructor_not_inherited.obs), so each class ins... | ✅ |
| 570 | `compile_inherited_library_instance_call.obs` | Other | Regression: an instance method calls an instance method its class inherits from a library class w... | ✅ |
| 571 | `compile_method_generic_shadow.obs` | Other | Regression: a method's own type parameter (#1242) shadows a class of the same name that the file'... | ✅ |
| 572 | `compiler_long_add_chain.obs` | Other | A forty-term addition chain. The compiler's AnalyzeCalculation recursed into each calculated oper... | ✅ |
| 573 | `compress_round_trip.obs` | I/O | Byte[] compression round trips: zlib, gzip and raw deflate on empty, one-byte, short and large in... | ✅ |
| 574 | `concurrent_critical_alloc.obs` | Other | Allocating inside a contended critical section (#1186). Eight threads share one ThreadMutex and a... | ✅ |
| 575 | `concurrent_sync_primitives.obs` | Other | System.Concurrency's blocking primitives (#1186): Condition (lang.obl, new COND_NEW/COND_WAIT/CON... | ✅ |
| 576 | `cond_expr_array_or_nil.obs` | Other | One branch of '?' may be Nil when the other is an array of a primitive. Nil is a value of every a... | ✅ |
| 577 | `cond_expr_array_type.obs` | Other | Guards #867: a conditional expression whose branches are primitive arrays was typed as a scalar.... | ✅ |
| 578 | `cond_expr_branch_coalesce.obs` | Other | A '??' in a branch of '?:' needs no parentheses: 'c ? a : b ?? d' is 'c ? a : (b ?? d)'. It was "... | ✅ |
| 579 | `cond_expr_jagged_row.obs` | Other | The branches of '?' keep the dimension of the value they yield when that value comes out of a sub... | ✅ |
| 580 | `cond_expr_receiver.obs` | Other | A conditional expression used as a method receiver -- '(t ? "abcdef" : "xy")-> SubString(1, 2)' -... | ✅ |
| 581 | `conditional_branch_written_cast.obs` | Other | A cast written on a branch of a '?:' runs, whatever the conditional's class. A branch has one cas... | ✅ |
| 582 | `conditional_parent_branch.obs` | Other | A '?:' whose second branch is of a parent of the first's class, given where the parent is asked f... | ✅ |
| 583 | `conditional_receiver_type_arguments.obs` | Other | A call on a '?:' of a generic class is made with the choice's type arguments. '(a > 0 ? c : d)->G... | ✅ |
| 584 | `core_abstract_virtual.obs` | Core Language | core abstract virtual | ✅ |
| 585 | `core_arithmetic.obs` | Core Language | Core Arithmetic Operations Test Tests basic arithmetic operations, type conversions, and operator... | ✅ |
| 586 | `core_array_element_interface_return.obs` | Core Language | Regression: a call on an array element whose result needs a class cast. 'c : Compare := rows[i]->... | ✅ |
| 587 | `core_array_interface_widening.obs` | Core Language | Regression: what an array of a class may be given as. An array of a class is an array of that cla... | ✅ |
| 588 | `core_array_literal_mixed_strings.obs` | Core Language | Regression: an array literal mixing string literals with other expressions. 'v := "xyz"; texts :=... | ✅ |
| 589 | `core_array_literal_nil_element.obs` | Core Language | Regression: Nil as an element of an array literal. 'row := ["a", Nil, "c"];' was refused, "An arr... | ✅ |
| 590 | `core_array_operations.obs` | Core Language | core array operations | ✅ |
| 591 | `core_arrays_simple.obs` | Core Language | Core Array Operations Test (Simplified) Tests basic array creation, access, and modification | ✅ |
| 592 | `core_basic_type_call_statement.obs` | Core Language | A function of a basic type's class called as a statement: 'Int->Clear(a);'. 'Runtime->Copy(..);'... | ✅ |
| 593 | `core_bitwise_ops.obs` | Core Language | core bitwise ops | ✅ |
| 594 | `core_bool_ops.obs` | Core Language | core bool ops | ✅ |
| 595 | `core_bool_short_circuit.obs` | Core Language | Evaluation order and skipping of `&` and `\|`: left operand first, right only when the left did no... | ✅ |
| 596 | `core_boxing_nil_unbox.obs` | Core Language (neg) | A holder that is Nil has no value. Unboxing it is the 'Nil' dereference that calling 'Get()' on i... | ✅ |
| 597 | `core_boxing_rules.obs` | Core Language | Boxing and unboxing at the boundary between a primitive and its holder class (Int/IntRef, Float/F... | ✅ |
| 598 | `core_break_continue.obs` | Core Language | core break continue | ✅ |
| 599 | `core_calc_chain_conversion.obs` | Core Language | A conversion in a calculation is applied to the VALUE of an operand that is a call chain. 'n * 2.... | ✅ |
| 600 | `core_call_depth.obs` | Core Language | Ordinary deep recursion runs: thousands of frames, not 256. The call stack was a fixed array of 2... | ✅ |
| 601 | `core_call_depth_max.obs` | Core Language | The maximum call depth is enforced: a runaway recursion reaches it and stops with "call stack bou... | ✅ |
| 602 | `core_char_methods.obs` | Core Language | core char methods | ✅ |
| 603 | `core_classes.obs` | Core Language | Core Classes Test Tests class instantiation, inheritance, method calls, and select statements Bas... | ✅ |
| 604 | `core_collections_perf.obs` | Core Language | core collections perf | ✅ |
| 605 | `core_control_flow.obs` | Core Language | Core Control Flow Test Tests if/else, loops, and select statements | ✅ |
| 606 | `core_do_while.obs` | Core Language | core do while | ✅ |
| 607 | `core_do_while_post_op.obs` | Core Language | A post-operation in a `do`/`while` condition must run once per iteration. EmitDoWhile chose betwe... | ✅ |
| 608 | `core_each_loop.obs` | Core Language | core each loop | ✅ |
| 609 | `core_enum.obs` | Core Language | core enum | ✅ |
| 610 | `core_enum_interp.obs` | Core Language | Enum and consts values in strings (v2026.10.0 hardening item C4, decision D4). Through v2026.9.4... | ✅ |
| 611 | `core_enum_item_negation.obs` | Core Language | A minus before an enum or consts item negates the item and what is called on it, as it does a met... | ✅ |
| 612 | `core_function_refs.obs` | Core Language | core function refs | ✅ |
| 613 | `core_generic_bounded_return.obs` | Generics | A program's own bounded generic class (T : Compare) returns its type argument, not its bound. The... | ✅ |
| 614 | `core_generic_compound_bounds.obs` | Generics | Compound generic bounds (T : A & B): a concrete type argument must satisfy ALL bounds. Person imp... | ✅ |
| 615 | `core_generic_fbound.obs` | Generics | F-bounded type-parameter constraint (T : Compare<T>): the bound may be generic and self-referenti... | ✅ |
| 616 | `core_generic_inference.obs` | Generics | Type arguments a constructor call leaves out are inferred, in this order: 1. from the declared ty... | ✅ |
| 617 | `core_generic_structural.obs` | Generics | Exercises the structural generic type comparison: deeply nested generic type arguments must round... | ✅ |
| 618 | `core_generic_type_arguments.obs` | Generics | What a generic class or method is given is recorded with every variable, field, capture and resul... | ✅ |
| 619 | `core_generic_variance.obs` | Generics | Declaration-site variance: 'out T' (covariant) lets Producer<Dog> be used where Producer<Animal>... | ✅ |
| 620 | `core_http_server.obs` | Core Language | HTTP Client/Server Loopback Test Tests HTTP GET and POST using raw TCP server + HttpClient. Verif... | ✅ |
| 621 | `core_index_call_chain.obs` | Core Language | An array index that is a call chain is the value its LAST call returns. The index's type was read... | ✅ |
| 622 | `core_inheritance_chain.obs` | Core Language | core inheritance chain | ✅ |
| 623 | `core_int_methods.obs` | Core Language | core int methods | ✅ |
| 624 | `core_interfaces.obs` | Core Language | core interfaces | ✅ |
| 625 | `core_interpolate_nil.obs` | Core Language | An interpolated String or object that is Nil reads as "Nil" instead of stopping the program: "x={... | ✅ |
| 626 | `core_json_escape.obs` | Core Language | core json escape | ✅ |
| 627 | `core_method_overload.obs` | Core Language | core method overload | ✅ |
| 628 | `core_multi_dim_array.obs` | Core Language | core multi dim array | ✅ |
| 629 | `core_net_buffer.obs` | Core Language | Network Buffer Read Test Tests that TCP socket ReadBuffer correctly handles partial reads by veri... | ✅ |
| 630 | `core_nil_array_argument.obs` | Core Language | Regression: a literal Nil passed for an array parameter. With 'function : F(a : String[]) ~ Int',... | ✅ |
| 631 | `core_odbc.obs` | Core Language | Core ODBC Value Classes Test Date, Timestamp and ColumnInfo are pure Objeck. Only Connection, Par... | ✅ |
| 632 | `core_opencv.obs` | Core Language | Core OpenCV Bindings Test Tests helper classes, constants, and VideoWriter FourCC without requiri... | ✅ |
| 633 | `core_paren_method_chain.obs` | Core Language | Verifies a method call on a parenthesized method-call expression chains onto the parenthesized re... | ✅ |
| 634 | `core_records.obs` | Core Language | Core Records Test Exercises record-generated constructors, accessors, mutators, generics, readonl... | ✅ |
| 635 | `core_recursion.obs` | Core Language | Core Recursion Test Tests recursive function calls and tail recursion | ✅ |
| 636 | `core_select_ops.obs` | Core Language | core select ops | ✅ |
| 637 | `core_static_array_literals.obs` | Core Language | Regression test for the static-array literal pool (compiler bug, 2026-06): the bool literal-pool... | ✅ |
| 638 | `core_static_fields.obs` | Core Language | core static fields | ✅ |
| 639 | `core_string_equals_compare_edges.obs` | Core Language | String->Equals and String->Compare edge cases: nil receiver and argument, empty strings, the same... | ✅ |
| 640 | `core_string_escape_esc.obs` | Core Language | String Escape \e Test "\e" in a string literal is ESC (27) on every platform; a Windows-built obc... | ✅ |
| 641 | `core_string_format.obs` | Core Language | core string format | ✅ |
| 642 | `core_string_from_chars.obs` | Core Language | String->New(chars, offset, length) is what Trim, Split and the JSON readers build their strings w... | ✅ |
| 643 | `core_string_interp_expr.obs` | Core Language | Verifies operator expressions inside "{$...}" string interpolation. | ✅ |
| 644 | `core_string_interp_format.obs` | Core Language | Verifies inline format specifiers "{$expr:spec}" in string interpolation. | ✅ |
| 645 | `core_string_interp_literal.obs` | Core Language | Verifies a literal directly inside "{$...}": hex, octal, binary, decimal, float, negative, charac... | ✅ |
| 646 | `core_string_literal_after_branch.obs` | Core Language | A string literal in a condition ('s = "hi"') is consumed by the comparison, so the first literal... | ✅ |
| 647 | `core_string_methods.obs` | Core Language | core string methods | ✅ |
| 648 | `core_strings_simple.obs` | Core Language | Core String Operations Test (Simplified) Tests basic string operations without complex method cha... | ✅ |
| 649 | `core_ternary_call_chain_type.obs` | Core Language | Regression: a '?:' whose first branch is a call chain takes the chain's type. 'return c ? cols->G... | ✅ |
| 650 | `core_thread_gc_stress.obs` | Concurrency/GC | Multithreaded GC stop-the-world stress test. Guards the GC bugs fixed on branch fix/gc-stop-the-w... | ✅ |
| 651 | `core_type_checking.obs` | Core Language | core type checking | ✅ |
| 652 | `core_uninit_loop_local.obs` | Core Language | A local declared without an initializer starts as 0, 0.0, false, Nil or an empty reference every... | ✅ |
| 653 | `cpu_count_affinity.obs` | Other | runtime.cpu.count is the number of CPUs this process may use, not the machine's. A cluster job gi... | ✅ |
| 654 | `critical_exit_unlocks.obs` | Other | Regression: leaving a critical() block by return, break or continue never released its mutex (#11... | ✅ |
| 655 | `critical_recovered_error.obs` | Other | An error that leaves a critical section and is recovered outside it releases the lock. The sectio... | ✅ |
| 656 | `cse_local_exprs.obs` | Other | Common subexpression elimination over local variables a + b computed again reuses the first resul... | ✅ |
| 657 | `csv_median.obs` | Other | CsvRow->Median and CsvColumn->Median return the exact median. Both used to box every value into a... | ✅ |
| 658 | `csv_nil_data.obs` | Other | A CSV file that is not there reports, it does not crash the VM. FileReader->ReadFile returns Nil... | ✅ |
| 659 | `csv_quoting.obs` | Other | Data.CSV reads RFC 4180 quoting and reports malformed rows. CsvTable used to split the text into... | ✅ |
| 660 | `csv_unparsed_table.obs` | Other | An unparsed CsvTable reports, it does not crash the VM. CsvTable->Init only built @header_names w... | ✅ |
| 661 | `ctor_field_promotion.obs` | Other | Constructor field promotion: in a constructor, a parameter written `@name` where the class has al... | ✅ |
| 662 | `ctor_self_construct_test.obs` | Other | A constructor that builds an object of its own class through its own overload. The compiler used... | ✅ |
| 663 | `curried_calls.obs` | Other | Regression: curried calls (#1184). `F(a)(b)` calls the function value F(a) returns with (b); chai... | ✅ |
| 664 | `dap_databreak_test.obs` | Debugger | Fixture for dap_databreak_test.py. Stops once with everything initialized, then mutates two local... | ✅ |
| 665 | `dap_drilldown_test.obs` | Debugger | dap drilldown test | ✅ |
| 666 | `dap_exception_test.obs` | Debugger (neg) | Triggers an uncaught runtime error (Nil dereference) so the DAP test suite can verify exception b... | ✅ |
| 667 | `dap_frame_eval_test.obs` | Debugger | Fixture for frame-scoped DAP evaluation and hit-count breakpoints. The point of the nesting is th... | ✅ |
| 668 | `dap_model_test.obs` | Debugger | Fixture for debugging a probabilistic model over DAP (dap_model_test.py). A 'model' is written ou... | ✅ |
| 669 | `dap_setvar_test.obs` | Debugger | Fixture for DAP setVariable through a drill-down handle. A local named 'count' and an object whos... | ✅ |
| 670 | `dap_values_test.obs` | Debugger | Fixture for dap_values_test.py: what the debugger shows of plain values. A Bool is held as an Int... | ✅ |
| 671 | `date_arithmetic.obs` | Date/Time | date arithmetic | ✅ |
| 672 | `date_basic_ops.obs` | Date/Time | date basic ops | ✅ |
| 673 | `date_gmt_calendar.obs` | Date/Time | Regression: System.Time GMT dates were computed as local time (#1179). - Date->New(day, month, ye... | ✅ |
| 674 | `debugger_coll_test.obs` | Debugger | debugger coll test | ✅ |
| 675 | `debugger_eval_test.obs` | Debugger | Fixture for the debugger's expression evaluator and breakpoint bookkeeping. Separate from debugge... | ✅ |
| 676 | `debugger_model_test.obs` | Debugger | Fixture for the debugger tests of a probabilistic model (run_debugger_tests.sh and .cmd). The com... | ✅ |
| 677 | `debugger_test.obs` | Debugger | debugger test | ✅ |
| 678 | `debugger_thread_test.obs` | Debugger | Fixture for debugging a program with several live threads. Each worker carries its own id and a l... | ✅ |
| 679 | `diag_concurrent_analysis.obs` | Other | Concurrency guard for the diagnostics/LSP analysis path (#659). The LSP server spawns a worker th... | ✅ |
| 680 | `diag_release_lifecycle.obs` | Other | An Analysis after Release(). It kept the address of the freed program: releasing it twice freed t... | ✅ |
| 681 | `dir_list_no_dot_entries.obs` | Other | Directory->List returns the same entries on every platform: the files and directories in the dire... | ✅ |
| 682 | `dirty_list_overflow.obs` | Other | Write-heavy old-to-young pointer workload for the write barrier's overflow path. The write barrie... | ✅ |
| 683 | `discarded_call_result_pop.obs` | Other | Regression: a discarded constructor call statement must pop its result. 'Pad->New(i);' as a state... | ✅ |
| 684 | `draughts_engine.obs` | Other | GENERATED by programs/tests/draughts/make_regression_test.py from the files of programs/examples/... | ✅ |
| 685 | `dtls_accept_handoff.obs` | Other | A DTLS server's Accept() takes its listening socket for the client safely. Driven by run_vm_flag_... | ✅ |
| 686 | `dtls_bind_address.obs` | Other | A DTLS server can listen on one address, and keeps to it DTLSSocketServer->New(cert, key, passwd,... | ✅ |
| 687 | `dtls_close_races.obs` | Other | Closing a DTLS server or a DTLS socket while other threads are using it The DTLS twin of tls_clos... | ✅ |
| 688 | `dtls_concurrent_clients.obs` | Other | A DTLS server serves a second client while its first is still connected One DTLSSocketServer, one... | ✅ |
| 689 | `dtls_socket_test.obs` | Other | DTLSSocket and DTLSSocketServer, end to end Until this test, nothing had ever run a DTLS call. Th... | ✅ |
| 690 | `dual_stack_servers.obs` | Other | Servers are reachable over IPv4 and IPv6 alike A wildcard server should take clients of either fa... | ✅ |
| 691 | `element_target_array_identity.obs` | Other | An element that is read and then written by one operation is one element of one array. 'a[i]++',... | ✅ |
| 692 | `enum_converted_compare.obs` | Other | Two enum values converted to numbers and compared: 'm1->As(Int) < m2->As(Int)'. The order of two... | ✅ |
| 693 | `enum_item_cast_call.obs` | Other | An enum or consts item that is converted and then called, and an item's call used as a value. 'To... | ✅ |
| 694 | `enum_item_cast_statement.obs` | Other | The item of a class's enum, named with its class and converted, starting a statement: 'Holder->In... | ✅ |
| 695 | `enum_receiver_arguments.obs` | Other | A call with arguments on an enum's value: 'e->Pow(3)'. An enum's value is an Int, and its call a... | ✅ |
| 696 | `enum_values_boxed_for_type_parameter.obs` | Other | An enum or consts value is a number, and a type parameter takes an object. 'Count(colors)' for a... | ✅ |
| 697 | `error_raise.obs` | Other | Raising an Error and reading the one a ?-> region recovered from (#1247, phase 1; docs/ERROR_HAND... | ✅ |
| 698 | `exit_with_compiled_thread_running.obs` | Other | number of lines differs from run to run; the exit status is the assertion Main may return while a... | ✅ |
| 699 | `exit_with_live_threads.obs` | Other | Ending the process while other threads are still running must exit cleanly. Guards #877. A runtim... | ✅ |
| 700 | `field_accessors.obs` | Other | Field accessor modifiers: `@x : get : T` writes the getter, `@x : get set : T` the getter and the... | ✅ |
| 701 | `fifo_line_ack.obs` | Other | A line read from a FIFO returns when the line is complete, so the reader can answer it. Driven by... | ✅ |
| 702 | `file_close_while_reading.obs` | Other | A File closed by one thread while others are reading it. Close() freed the FILE under the readers... | ✅ |
| 703 | `file_create_private_test.obs` | Other | TIMEOUT: 60 File->CreatePrivate: a new, empty file that only its owner can open, made with that p... | ✅ |
| 704 | `file_fifo_gc_park.obs` | Other | A read of a FIFO through the file API parks, so a collection elsewhere does not wait for it. Driv... | ✅ |
| 705 | `file_io_edge_cases.obs` | Other | Regression: the smaller File IO defects of #1180. - FileReader->ReadFile returned Nil for an empt... | ✅ |
| 706 | `file_io_flush_eof_delete.obs` | Other | Regression: three file defects (#1180). 1. File->Flush() cleared the file handle before flushing... | ✅ |
| 707 | `file_read_failure.obs` | Other | A file read that fails returns -1, and 0 only at the end of the file Both were 0, so what had bee... | ✅ |
| 708 | `file_read_within_test.obs` | Other | TIMEOUT: 90 File->ReadWithin, which the agent's file reader reads with: the bytes of a regular fi... | ✅ |
| 709 | `file_seek_large.obs` | Other | SKIP_ALLOWED: the file cannot be marked sparse on this volume File->Seek takes offsets of 2 GiB a... | ✅ |
| 710 | `file_time_unreadable.obs` | Other | SKIP_ALLOWED: symbolic links cannot be created here A file time that cannot be read is Nil, and t... | ✅ |
| 711 | `file_write_nil_keeps_file.obs` | Other | FileWriter->WriteFile and FileReaderWriter->WriteFile with Nil content. Both opened the file befo... | ✅ |
| 712 | `filesystem_links.obs` | Other | System.IO.Filesystem.HardLink and SymbolicLink. HardLink->Create had no test and a "TODO: impleme... | ✅ |
| 713 | `fix524_array_cast_chain.obs` | Bug Fix | Fix #524: Cannot chain method calls on array-indexed elements after cast Tests that Get(index)->A... | ✅ |
| 714 | `fix534_substring_crash.obs` | Bug Fix | Fix #534: String->SubString crash on negative or zero length argument Tests that a negative lengt... | ✅ |
| 715 | `fix_array_bounds.obs` | Bug Fix | fix array bounds | ✅ |
| 716 | `fix_chained_calls.obs` | Bug Fix | fix chained calls | ✅ |
| 717 | `fix_deep_recursion.obs` | Bug Fix | fix deep recursion | ✅ |
| 718 | `fix_float_precision.obs` | Bug Fix | fix float precision | ✅ |
| 719 | `fix_int_boundary.obs` | Bug Fix | fix int boundary | ✅ |
| 720 | `fix_large_arrays.obs` | Bug Fix | fix large arrays | ✅ |
| 721 | `fix_nested_generics.obs` | Bug Fix | fix nested generics | ✅ |
| 722 | `fix_nil_chain_ops.obs` | Bug Fix | fix nil chain ops | ✅ |
| 723 | `fix_polymorphic_calls.obs` | Bug Fix | fix polymorphic calls | ✅ |
| 724 | `fix_scope_shadowing.obs` | Bug Fix | fix scope shadowing | ✅ |
| 725 | `fix_string_concat.obs` | Bug Fix | fix string concat | ✅ |
| 726 | `float_constants_abs_binary.obs` | Other | Regression: Float constants, Float->Abs, ToBinaryString and hoisted Float division (#1176, #1178)... | ✅ |
| 727 | `float_literal_range.obs` | Other | Float literals at the edges of the double range compile to exactly the double strtod gives. Out-o... | ✅ |
| 728 | `float_precision_long_lines.obs` | Other | Regression: Float->ToString(v, precision) above 2^63 (#1173) and FileReader->ReadLine on lines lo... | ✅ |
| 729 | `float_tostring_large.obs` | Other | Regression: converting a Float of about 1e57 or more to a String killed the VM. Float->ToString,... | ✅ |
| 730 | `func2ref_apply.obs` | Other | Func2Ref->Apply calls the function the reference holds. It was declared a function, not a method,... | ✅ |
| 731 | `func_closure_field.obs` | Functional | func closure field | ✅ |
| 732 | `func_filter_ops.obs` | Functional | func filter ops | ✅ |
| 733 | `func_higher_order.obs` | Functional | func higher order | ✅ |
| 734 | `func_reduce_ops.obs` | Functional | func reduce ops | ✅ |
| 735 | `func_sort_custom.obs` | Functional | func sort custom | ✅ |
| 736 | `function_result_test.obs` | Other | The result of a function value: its subscript, its cast, its class check and the default after it... | ✅ |
| 737 | `function_types.obs` | Other | Regression: function types (#1183). - An array parameter: `r := Plain(Int[]) ~ Int; r(a)` was "Un... | ✅ |
| 738 | `gc_array_free_cache.obs` | Other | Arrays are allocated in the old generation, and a dead one is found by a major collection, which... | ✅ |
| 739 | `gc_bool_array_declaration.obs` | Other | Bool[] references must be declared as byte arrays. Bool->New[n] allocates a byte array (NEW_BYTE_... | ✅ |
| 740 | `gc_closure_capture_nursery_end.obs` | Other | A closure's captured young object must survive a collection that runs while the closure is being... | ✅ |
| 741 | `gc_closure_ids_stress.obs` | Other | Many distinct closure ids going live on several threads at once, while minor collections run. Thi... | ✅ |
| 742 | `gc_cond_value_root.obs` | Other | A conditional's object value must survive a minor collection that runs before the value is consum... | ✅ |
| 743 | `gc_cond_value_threads.obs` | Other | A conditional's object value must survive another thread's collection that runs while this thread... | ✅ |
| 744 | `gc_conservative_bad_class.obs` | Other | Guards G5: a conservative root that points INTO a young object must not have its "class pointer"... | ✅ |
| 745 | `gc_deep_chain.obs` | Other | A very long chain of objects must not overflow the collector's native stack CheckObject -> CheckM... | ✅ |
| 746 | `gc_fixed_threshold_scales.obs` | Other | A heap threshold set with --gc-threshold is a trigger, not a promise to collect on every allocati... | ✅ |
| 747 | `gc_heap_sizing.obs` | Other | The threshold for a major collection follows the live heap. After each major collection the next... | ✅ |
| 748 | `gc_inline_conditional_temp.obs` | Other | An inlined method's and/or temporary must be declared as what it holds. A conditional ('c ? a : b... | ✅ |
| 749 | `gc_instance_id_stable.obs` | Other | An object's instance ID survives the collector moving it GetInstanceID() was the object's address... | ✅ |
| 750 | `gc_int_not_relocated.obs` | Other | A minor collection leaves an Int alone, whatever its value (#1452). The collector relocated every... | ✅ |
| 751 | `gc_minor_closure_capture.obs` | Other | Guards G12: a minor GC must trace the captures of a closure stored in an OLD object. A closure's... | ✅ |
| 752 | `gc_minor_str_array_literal.obs` | Other | Guards G13: the elements of a String[] literal must survive a minor GC. A string-array literal is... | ✅ |
| 753 | `gc_mt_small_nursery_stress.obs` | Other | Multithreaded GC stress with thread exits overlapping collections. Guards the crash the stress pr... | ✅ |
| 754 | `gc_nursery_knob.obs` | Other | Nursery knob (--nursery / OBJECK_NURSERY) and the GC statistics it is read with. Guards: 1. runti... | ✅ |
| 755 | `gc_roots_jit_bridge.obs` | Other | Compiled code calling back into the interpreter keeps the collector's stack typing honest (#1475,... | ✅ |
| 756 | `gc_scoped_local_slot_types.obs` | Other | Frame slot types must match what the frame's slots actually hold. The collector (and OBJECK_GC_VE... | ✅ |
| 757 | `gc_verify_reflection.obs` | Other | Reflection objects the VM builds while the nursery is full. The VM allocates the Class, Method an... | ✅ |
| 758 | `gc_zero_field_nursery_end.obs` | Other | A zero-field object allocated just before a collection must survive it. An object's address is th... | ✅ |
| 759 | `gemini_delete_test.obs` | Other | The gemini library's DELETE requests (caches, files, batches, File Search stores and documents, w... | ✅ |
| 760 | `gemini_error_message.obs` | Other | gemini error message | ✅ |
| 761 | `gemini_http_test.obs` | Other | TIMEOUT: 180 Gemini over the wire, against a local HTTPS server that records what is sent and ans... | ✅ |
| 762 | `gemini_parse_test.obs` | Other | Gemini response parsing, tested offline from recorded bodies that follow the public API reference... | ✅ |
| 763 | `gemini_query_results.obs` | Other | gemini query results | ✅ |
| 764 | `generic_array_argument_overloads.obs` | Other | Methods and constructors that differ only in the type arguments of an array of a generic are told... | ✅ |
| 765 | `generic_call_result_cast_to_parameter.obs` | Other | What a call returns, cast to a type parameter of the class: 'return @v->Get(0)->As(T);'. The cast... | ✅ |
| 766 | `generic_cast_check.obs` | Other | A cast and a type test hold a generic instance to its type arguments. A 'Cell<Dog>' and a 'Cell<C... | ✅ |
| 767 | `generic_cast_check_parameters.obs` | Other | A type parameter is never taken for its bound in the type an instance is made as. An instance of... | ✅ |
| 768 | `generic_cast_check_threads.obs` | Other | Generic instances made on several threads at once keep the types they were made as. An instance m... | ✅ |
| 769 | `generic_cast_factory_inline.obs` | Other | A factory that uses its class's type parameter stays a call. 'Any->New()<T>' in a 'Box<T>' makes... | ✅ |
| 770 | `generic_cast_getter_inline.obs` | Other | A getter or setter that casts to a type parameter stays a call. A cast to a type parameter, 'valu... | ✅ |
| 771 | `generic_cast_getter_narrowing.obs` | Other (neg) | What the loader's rule is for: a plain getter put in place of its call does not let a value throu... | ✅ |
| 772 | `generic_cast_to_class_alone.obs` | Other | A value cast to a generic class alone, 'b->As(Cell)', is a cell of type arguments that are not kn... | ✅ |
| 773 | `generic_cast_to_parameter.obs` | Other | A cast to a type parameter of a class is held to the instance's type argument. '@v->As(T)' in a '... | ✅ |
| 774 | `generic_chain_cast_to_parameter.obs` | Other | A cast to a type parameter of the class is checked by whatever route the value comes: a chain of... | ✅ |
| 775 | `generic_element_several_method_bounds.obs` | Other | On an element of a call's result, 'Items()[0]->Pick(x)', a method of the first bound with a type... | ✅ |
| 776 | `generic_function_value_arrays.obs` | Other | Arrays of a generic class that are what a function value's parameter says, and the defaults of '?... | ✅ |
| 777 | `generic_inference_before_after.obs` | Other | The type-argument inference example of docs/FEATURES.md, kept compiling and running: one small cl... | ✅ |
| 778 | `generic_inference_generic_arguments.obs` | Other | A constructor is set aside, while a generic class's type arguments are inferred, when an argument... | ✅ |
| 779 | `generic_inference_viable_constructors.obs` | Other | When a generic class has several constructors that take as many arguments, its type arguments are... | ✅ |
| 780 | `generic_instance_type_word.obs` | Other | An instance of a generic class holds its type arguments in a word of its own. A 'Cell<Dog>' and a... | ✅ |
| 781 | `generic_lambda_bounded_parameter.obs` | Other | A lambda written without types, passed to a method of a generic class whose parameter is a '(T) ~... | ✅ |
| 782 | `generic_unbounded_cast_call.obs` | Other | A call on a value cast to a type parameter of the class that has no bound, 't->As(T)->ToString()'... | ✅ |
| 783 | `generics_chained_calls.obs` | Other | Regression: generic type arguments through chained calls, generic returns and self-referential ge... | ✅ |
| 784 | `get_class_height_test.obs` | Other | Base->GetClass() in loops and branches, and in one thread while another collects. GetClass is 'LO... | ✅ |
| 785 | `gl_context_test.obs` | Other | SKIP_ALLOWED: no OpenGL 3.3 core context available on this platform Regression test for OpenGL 3.... | ✅ |
| 786 | `gl_quaternion_test.obs` | Other | Game.OpenGL Quaternion -- arithmetic only, so it needs no window. Every other GL test in this sui... | ✅ |
| 787 | `gl_tessellation_test.obs` | Other | SKIP_ALLOWED: no OpenGL core context available on this platform Regression test for the OpenGL ve... | ✅ |
| 788 | `guarded_receiver_cast.obs` | Other | A cast written on the receiver of '?->' is guarded as the call is: a value of another class gives... | ✅ |
| 789 | `hpc_scale_kernel.obs` | Other | The HPC scaling kernel (tools/hpc/alderaan/bench/workloads/scale_kernel.obs): the checksum it pri... | ✅ |
| 790 | `http_body_limit.obs` | Other | http body limit | ✅ |
| 791 | `http_body_reset.obs` | Other | TIMEOUT: 120 An HTTP body with neither a length nor chunks ends when the server closes the connec... | ✅ |
| 792 | `http_client_fixes.obs` | Other | TIMEOUT: 180 Web.HTTP's clients against scripted servers on loopback, plain and TLS. * A user nam... | ✅ |
| 793 | `http_client_reuse.obs` | Other | HttpClient reuses a kept-alive connection, and retries only what reuse can lose (#1443) A request... | ✅ |
| 794 | `http_deadlines.obs` | Other | HttpClient takes a connect timeout, a read timeout and a deadline for a whole request HttpClient... | ✅ |
| 795 | `http_error_body.obs` | Other | HTTP error-response body test A client that reports a status code but no body for a server error... | ✅ |
| 796 | `http_header_flatten_test.obs` | Other | Request-header flattening (Web.HTTP.HeaderCheck->Flatten). HTTP/2 and HTTP/3 hand the request to... | ✅ |
| 797 | `http_header_validation_test.obs` | Other | Request-header validation (Web.HTTP.HeaderCheck). HttpClient->AddHeader was injectable: HTTP/1.1... | ✅ |
| 798 | `http_persistence_test.obs` | Other | http persistence test | ✅ |
| 799 | `http_query_params.obs` | Other | http query params | ✅ |
| 800 | `http_range_requests.obs` | Other | http range requests | ✅ |
| 801 | `http_redirect_credentials.obs` | Other | Credentials do not follow a redirect to another origin (#1453) HttpClient and HttpsClient follow... | ✅ |
| 802 | `http_request_hardening.obs` | Other | http request hardening | ✅ |
| 803 | `http_server_refusals.obs` | Other | TIMEOUT: 180 What Web.HTTP.Server refuses over HTTPS, and that the refusal is the only answer and... | ✅ |
| 804 | `http_server_uploads.obs` | Other | TIMEOUT: 180 Request bodies on Web.HTTP.Server: large ones arrive whole and several at once, and... | ✅ |
| 805 | `http_status_codes.obs` | Other | http status codes | ✅ |
| 806 | `http_stream_chunked_test.obs` | Other | TIMEOUT: 180 How the stream readers frame a response body: Web.HTTP.HttpStream, and HttpsClient->... | ✅ |
| 807 | `http_stream_to_file.obs` | Other | Large responses: GetToFile streams to disk, and memory reads have no 256 MB cap A model file is h... | ✅ |
| 808 | `http_stream_upload_test.obs` | Other | TIMEOUT: 120 What Web.HTTP.HttpStream puts on the wire for a request body. SendFile declares the... | ✅ |
| 809 | `http_thread_reap.obs` | Other | SKIP_ALLOWED: no /proc/self/maps on this platform | ✅ |
| 810 | `https_deadlines.obs` | Other | HttpsClient takes a connect timeout, a read timeout and a deadline for a whole request The TLS tw... | ✅ |
| 811 | `https_persistence_test.obs` | Other | The exit 139 this test reported on linux-arm64 in nightly run 35027973357 is recorded in docs/PLA... | ✅ |
| 812 | `ieee_float_semantics.obs` | Other | IEEE 754 semantics for NaN and infinity, across the interpreter AND the JIT. Windows had two defe... | ✅ |
| 813 | `indexed_call_result.obs` | Other | Subscripting the result of a method call: 'GetItems()[0]->Name()'. This was never implemented, an... | ✅ |
| 814 | `indexed_target_subscript_once.obs` | Other | The subscript of an element that is read and written by one operation is evaluated once. 'a[F()]... | ✅ |
| 815 | `inference_client_test.obs` | Other | API.Inference: tensor bookkeeping, error reporting, and the two wire formats. EXTRA_LIBS: models,... | ✅ |
| 816 | `inline_funcref_param.obs` | Other | A method that takes a func-ref parameter and is small enough for the compiler to inline: the inli... | ✅ |
| 817 | `int64_min_literal.obs` | Other | Int's minimum is writable as a literal. 9223372036854775808 is out of range on its own, so '-9223... | ✅ |
| 818 | `int_semantics.obs` | Other | Int arithmetic has one meaning in the interpreter, both JITs and at every -opt level (docs/FEATUR... | ✅ |
| 819 | `integer_literal_prefixes.obs` | Other | Integer literal prefixes. Octal is written with a '0o' prefix, as hex takes '0x' and binary '0b'.... | ✅ |
| 820 | `interact_accessors_promotion.obs` | Other | Field accessors and constructor field promotion on the same fields, with what they meet: - 'New(@... | ✅ |
| 821 | `interact_agent_prompt_json.obs` | Other | An agent declaration, a prompt literal and a typed result ('class Name : json') in one program, a... | ✅ |
| 822 | `interact_json_literal_boxing.obs` | Other | A JSON literal is the Insert and Add calls it stands for, so a holder (IntRef, FloatRef, BoolRef)... | ✅ |
| 823 | `interact_literals_inference_boxing.obs` | Other | Collection literals, map literals, type-argument inference and boxing in the same statements, eac... | ✅ |
| 824 | `interact_match_is_nil_guard.obs` | Other | 'match' and 'select' as values, the binding type test and the nil-guard, where they meet: - 'x :=... | ✅ |
| 825 | `interact_method_refs_using_spawn.obs` | Other | Method references, 'using', the nil-guard, 'spawn' and 'match' in one flow: - 'Class->Function' a... | ✅ |
| 826 | `interact_spawn_lambda_self.obs` | Other | 'spawn' and a lambda that names its instance, together (the block of a 'spawn' is compiled to a l... | ✅ |
| 827 | `interact_type_test_shadow.obs` | Other | The binding type test with a name that an enclosing block already has: the bound name is declared... | ✅ |
| 828 | `interact_using_assert_try.obs` | Other | 'using', 'assert' and try/finally in the same methods. A log records the order of the closes, the... | ✅ |
| 829 | `interp_chained_call.obs` | Other | A chained method call inside string interpolation. "{$s->ToUpper()->Size()}" segfaulted the VM: n... | ✅ |
| 830 | `interp_fast_paths.obs` | Other | The interpreter's fast loop runs Float variable, instance-field and class-memory instructions inl... | ✅ |
| 831 | `interp_float_fastpath.obs` | Other | Exercises the interpreter's inlined float fast-path (ADD/SUB/MUL_FLOAT and the six float comparis... | ✅ |
| 832 | `io_create_new_process.obs` | I/O | File->CreateNew creates a file only when none of that name exists, as one step (O_EXCL on POSIX,... | ✅ |
| 833 | `io_file_basic.obs` | I/O | io file basic | ✅ |
| 834 | `io_rename_replaces.obs` | I/O | File->Rename replaces an existing target on every platform, as POSIX rename() does. On Windows th... | ✅ |
| 835 | `io_unicode_paths.obs` | I/O | File and directory names with non-ASCII characters work on every platform. Objeck strings are UTF... | ✅ |
| 836 | `io_write_error_devfull.obs` | I/O | SKIP_ALLOWED: needs Linux /dev/full | ✅ |
| 837 | `io_write_errors.obs` | I/O | io write errors | ✅ |
| 838 | `jagged_arrays.obs` | Other | Jagged arrays (#1246; docs/JAGGED_ARRAYS_DESIGN.md). 'Int[][]' is an array of Int[] rows of any l... | ✅ |
| 839 | `jit_alloc_result_reg.obs` | AMD64/JIT | NEW_OBJ_INST in compiled code, in every shape the AMD64 inline allocator takes since v2026.11.4 (... | ✅ |
| 840 | `jit_array_index_registers.obs` | AMD64/JIT | Multi-dimensional array accesses in JIT-compiled loops: the register that holds a later index is... | ✅ |
| 841 | `jit_array_native.obs` | AMD64/JIT | jit array native | ✅ |
| 842 | `jit_autojit_race.obs` | AMD64/JIT | Auto-JIT concurrency guard. Many threads call the same hot method, crossing the auto-JIT threshol... | ✅ |
| 843 | `jit_bitwise_mem_operand.obs` | AMD64/JIT | Regression for the AMD64 JIT and/or/xor memory-operand encoding (fuzzer F4, seeds 140/48/18/236).... | ✅ |
| 844 | `jit_bounds_message.obs` | AMD64/JIT | An out-of-bounds array index reports the same text from the interpreter and from compiled code: "... | ✅ |
| 845 | `jit_branch_shapes.obs` | AMD64/JIT | Every branch shape the compiler emits for `&`, `\|` and `<>` in conditions, in loops that are JIT-... | ✅ |
| 846 | `jit_bridge_exception.obs` | AMD64/JIT (neg) | A C++ exception thrown inside a call the JIT's bridge made ends the program with the VM's interna... | ✅ |
| 847 | `jit_call_overhead.obs` | AMD64/JIT | SKIP_ALLOWED: call timing below timer resolution F7 guard: a call from compiled code into compile... | ✅ |
| 848 | `jit_class_id_inline.obs` | AMD64/JIT | GetClassID() is the LOAD_CLS_INST_ID instruction. The AMD64 JIT inlines it (two loads and a nil t... | ✅ |
| 849 | `jit_closure_call_in_creating_frame.obs` | AMD64/JIT | JIT: calling a capturing lambda while its creating frame is still on the stack. JitAmd64::Process... | ✅ |
| 850 | `jit_closure_gc_fixup.obs` | AMD64/JIT | Regression for the generational-GC fixup of closure captures (bug B1). The GC mark phase descends... | ✅ |
| 851 | `jit_closure_local_funcvar.obs` | AMD64/JIT | Guards a JIT crash present through v2026.9.4: a capturing lambda stored in a local function varia... | ✅ |
| 852 | `jit_concurrent_compile.obs` | AMD64/JIT | Concurrency guard for the JIT code-page allocator (PageManager::GetPage). Several threads JIT-com... | ✅ |
| 853 | `jit_conditional_native.obs` | AMD64/JIT | jit conditional native | ✅ |
| 854 | `jit_conditional_value_types.obs` | AMD64/JIT | A conditional expression ('c ? a : b') whose value is a Float or a function reference, interprete... | ✅ |
| 855 | `jit_const_char_store.obs` | AMD64/JIT | ARM64 JIT: a constant character stored into a Char[] element was written with a full 8-byte store... | ✅ |
| 856 | `jit_const_division.obs` | AMD64/JIT | n / d and n % d for a constant d give what the divide instruction gives. A compiled method divide... | ✅ |
| 857 | `jit_copy_deferred_load.obs` | AMD64/JIT | Regression for a COPY_*_VAR to a local that an earlier operand still names. The JIT defers a load... | ✅ |
| 858 | `jit_dispatch_native.obs` | AMD64/JIT | jit dispatch native | ✅ |
| 859 | `jit_dynamic_call_shared_site.obs` | AMD64/JIT | One dynamic call site, called from two threads at once with functions the JIT refuses, then with... | ✅ |
| 860 | `jit_dynamic_call_threshold.obs` | AMD64/JIT | A call through a function value is compiled by the auto-JIT on the callee's own call count, whate... | ✅ |
| 861 | `jit_entry_compiled.obs` | AMD64/JIT | jit entry compiled | ✅ |
| 862 | `jit_entry_shapes.obs` | AMD64/JIT | The entry and exit of a compiled method, in the shapes the ARM64 callee work touches (the AMD64 b... | ✅ |
| 863 | `jit_first_call_race.obs` | AMD64/JIT | Auto-JIT first-call race. Several threads make their FIRST call of the same method at once, and t... | ✅ |
| 864 | `jit_float_branch_nan.obs` | AMD64/JIT | Regression: under the x64 JIT, `if(nan = x)` was taken and `if(nan <> x)` was not. The fused comp... | ✅ |
| 865 | `jit_float_compare_store.obs` | AMD64/JIT | A float comparison whose result is STORED must not clobber a live register. `cmov_reg`'s first ac... | ✅ |
| 866 | `jit_float_divide_nan.obs` | AMD64/JIT | Float division by NaN, and division guarded by a Float compare against 0.0, interpreted and JIT-c... | ✅ |
| 867 | `jit_float_equality.obs` | AMD64/JIT | Regression test for float equality compares on array elements (2026-06). The front-end chose EQL_... | ✅ |
| 868 | `jit_float_intensive.obs` | AMD64/JIT | jit float intensive | ✅ |
| 869 | `jit_float_limits.obs` | AMD64/JIT | Float->NaN(), Float->Inf() and Float->NegInf() in JIT-compiled methods. The three are the opcodes... | ✅ |
| 870 | `jit_float_mem_ops.obs` | AMD64/JIT | Float arithmetic and comparison against MEMORY operands, under the JIT. IMPORTANT: must run with... | ✅ |
| 871 | `jit_float_pin_calls.obs` | AMD64/JIT | Pinned Float loop locals survive calls, allocation and a safepoint park. The JIT keeps a loop's h... | ✅ |
| 872 | `jit_float_round_trig.obs` | AMD64/JIT | Exercises two JIT float-codegen bugs that only surface once a method using them is auto-JIT'd (de... | ✅ |
| 873 | `jit_frame_trap_test.obs` | AMD64/JIT | Regression test for the JIT frame-dependent trap crash (2026-06). Traps such as SERL_INT/SERL_FLO... | ✅ |
| 874 | `jit_frame_unreferenced_local.obs` | AMD64/JIT | A compiled method declares a local that no instruction references, ahead of an object-array local... | ✅ |
| 875 | `jit_func_ref_hot.obs` | AMD64/JIT | jit func ref hot | ✅ |
| 876 | `jit_funcref_store_basic_lambda.obs` | AMD64/JIT | JIT: a func-ref store whose two words are different operand kinds. A func-ref variable is two wor... | ✅ |
| 877 | `jit_funcref_store_mixed_words.obs` | AMD64/JIT | JIT: storing a func-ref whose two words have different working-stack shapes. A capturing lambda b... | ✅ |
| 878 | `jit_gc_safepoint.obs` | AMD64/JIT | jit gc safepoint | ✅ |
| 879 | `jit_gc_stress.obs` | AMD64/JIT | JIT + GC interaction stress (2026-06). One CI run on linux-x64 failed with a JIT-to-JIT runtime e... | ✅ |
| 880 | `jit_huge_method_guard_reach.obs` | AMD64/JIT | A method too large for a conditional branch to cross is still run correctly. Big() below is one m... | ✅ |
| 881 | `jit_int_min_immediate.obs` | AMD64/JIT | Adding or subtracting an Int literal in compiled code, at the edges of what an instruction can ho... | ✅ |
| 882 | `jit_loop_dead_code.obs` | AMD64/JIT | Loops with code that nothing reaches, compiled. A compiled loop keeps its busiest locals in regis... | ✅ |
| 883 | `jit_loop_native.obs` | AMD64/JIT | jit loop native | ✅ |
| 884 | `jit_native_call_depth.obs` | AMD64/JIT (neg) | Recursion deeper than the call stack allows, through compiled-to-compiled native calls (the calli... | ✅ |
| 885 | `jit_native_call_error.obs` | AMD64/JIT (neg) | A compiled callee, called straight from compiled code (the calling convention's phase 3), derefer... | ✅ |
| 886 | `jit_native_cls_fields.obs` | AMD64/JIT | JIT Native Class Fields Test Tests object reference storage in class instance fields with GC pres... | ✅ |
| 887 | `jit_native_float_array.obs` | AMD64/JIT | JIT Native Float Array Test Tests native function with float array creation and math operations R... | ✅ |
| 888 | `jit_native_func_ref.obs` | AMD64/JIT | JIT Native Function Reference Test Tests native functions with function reference storage in clas... | ✅ |
| 889 | `jit_native_inline.obs` | AMD64/JIT | jit native inline | ✅ |
| 890 | `jit_native_math.obs` | AMD64/JIT | JIT Native Math Builtins Test Tests native math functions: Factorial, Sinh/Cosh/Tanh/Log2/Cbrt, P... | ✅ |
| 891 | `jit_nil_array_clear.obs` | AMD64/JIT | Clearing a Nil array from compiled code is a runtime error like any other use of Nil: a ?-> regio... | ✅ |
| 892 | `jit_nil_inlined_field.obs` | AMD64/JIT (neg) | An inlined getter called on a Nil object must raise the same Nil-dereference error compiled as in... | ✅ |
| 893 | `jit_nil_inlined_field_float.obs` | AMD64/JIT (neg) | Float sibling of jit_nil_inlined_field.obs: an inlined Float getter on a Nil object. At -opt s3 c... | ✅ |
| 894 | `jit_nil_inlined_field_funcref.obs` | AMD64/JIT (neg) | Func-ref sibling of jit_nil_inlined_field.obs: an inlined getter returning a function-reference f... | ✅ |
| 895 | `jit_nil_inlined_field_object.obs` | AMD64/JIT (neg) | Object sibling of jit_nil_inlined_field.obs: an inlined getter returning an object field, on a Ni... | ✅ |
| 896 | `jit_off_interprets_native.obs` | AMD64/JIT | --jit=off runs the interpreter only, methods declared `native` included. A `native` method used t... | ✅ |
| 897 | `jit_pin_callee_saved.obs` | AMD64/JIT | Pinned integer loop locals survive calls, early exits, recursion and a safepoint park. The JIT ke... | ✅ |
| 898 | `jit_recovery_through_bridge.obs` | AMD64/JIT | Regression: `?->` recovery from a fault several frames below a compiled method (#1171, JIT half).... | ✅ |
| 899 | `jit_refused_site_threads.obs` | AMD64/JIT | Several threads reach one direct call site together while the JIT refuses its callee: every call... | ✅ |
| 900 | `jit_safepoint_pending_values.obs` | AMD64/JIT | A loop's GC safepoint keeps the values an expression still has pending. The JIT polls for a stop-... | ✅ |
| 901 | `jit_stack_value_across_branch.obs` | AMD64/JIT | JIT: a value left on the working stack across a branch (#1256). `f(a <> Nil & a->Kind() = 6, b <>... | ✅ |
| 902 | `jit_string_ops.obs` | AMD64/JIT | jit string ops | ✅ |
| 903 | `jit_tailcall_loop_recovery.obs` | AMD64/JIT | Regression: `?->` recovery from an error inside a method whose tail call the optimizer turned int... | ✅ |
| 904 | `jit_tco_bare_local.obs` | AMD64/JIT | Regression for the TCO deferred-local-load miscompile (both arches). A self-recursive tail call t... | ✅ |
| 905 | `jit_trap_register_pressure.obs` | AMD64/JIT | Calls whose arguments already fill most of the register pool still compile. A call into the VM (a... | ✅ |
| 906 | `jit_virtual_equals.obs` | AMD64/JIT | Issue #722: on ARM64 the JIT miscompiled String->Equals inside a virtual request-handler callback... | ✅ |
| 907 | `json_build_ops.obs` | JSON | json build ops | ✅ |
| 908 | `json_bytes_nul_test.obs` | JSON | TIMEOUT: 240 Bytes that are turned into text before they are read as JSON must hold no NUL and be... | ✅ |
| 909 | `json_class_oracle_test.obs` | JSON | The oracle for 'class Name : json' (docs/design/AGENT_SYNTAX.md): the schema the compiler derives... | ✅ |
| 910 | `json_class_test.obs` | JSON | 'class Name : json' (docs/design/AGENT_SYNTAX.md): the compiler writes JsonSchema, JsonFill, From... | ✅ |
| 911 | `json_codec_escapes.obs` | JSON | JsonElement->Decode and Encode agree on every JSON escape. \b and \f were mapped to 0x10 and 0x14... | ✅ |
| 912 | `json_control_chars.obs` | JSON | A raw control character (U+0000 to U+001F) inside a JSON string is an error, as RFC 8259 section... | ✅ |
| 913 | `json_duplicates_test.obs` | JSON | TIMEOUT: 120 A member that an object gives twice (gate 79). The shared JSON parser keeps the last... | ✅ |
| 914 | `json_escape_test.obs` | JSON | JsonElement must escape on serialization. Format's STRING branch appended the raw value between t... | ✅ |
| 915 | `json_hand_built_escapes.obs` | JSON | JSON that a library builds by hand is valid JSON whatever the text holds. CsvRow->ToJson pasted e... | ✅ |
| 916 | `json_int_reference.obs` | JSON | GENERATED by gen_json_int_reference.py: do not edit, regenerate (the script's --check compares th... | ✅ |
| 917 | `json_is_int.obs` | JSON | IsInt() says whether a number is whole and fits, so GetInt() gives its exact value. | ✅ |
| 918 | `json_literal.obs` | JSON | The JSON literal: `json{"name": value, "list": [a, b], "inner": {"x": 1}}` is a `Data.JSON.JsonEl... | ✅ |
| 919 | `json_nil_string_null.obs` | JSON | A Nil String given to JsonElement is JSON's null. `obj->Insert("name", text)` with `text` Nil mad... | ✅ |
| 920 | `json_number_grammar.obs` | JSON | Data.JSON and Data.JSON.Stream number grammar (RFC 8259): -? (0 \| [1-9][0-9]*) (. [0-9]+)? ([eE]... | ✅ |
| 921 | `json_parse_ops.obs` | JSON | json parse ops | ✅ |
| 922 | `json_parse_strings.obs` | JSON | What JsonParser makes of a document must not depend on how it allocates the strings it reads, or... | ✅ |
| 923 | `json_parser_inputs.obs` | JSON | Every way into Data.JSON.JsonParser reads all of its input or none of it. - JsonParser->New(Char[... | ✅ |
| 924 | `json_parsers_agree.obs` | JSON | TIMEOUT: 180 Data.JSON.JsonParser and Data.JSON.Stream.StreamParser read the same documents: each... | ✅ |
| 925 | `json_python_differential_test.obs` | JSON | The strict mode of the JSON parsers against Python's json.loads. A reply from a server is read wi... | ✅ |
| 926 | `json_rpc_client_id.obs` | JSON | Data.JSON.RPC.Client: every request carries its own id, and the reply must echo it. - The id was... | ✅ |
| 927 | `json_rpc_escapes.obs` | JSON | Data.JSON.RPC over a loopback socket: strings are escaped once on the way out and decoded once on... | ✅ |
| 928 | `json_rpc_framing.obs` | JSON | TIMEOUT: 180 Where a message of Data.JSON.RPC ends. - A read that failed or timed out was taken f... | ✅ |
| 929 | `json_rpc_ids.obs` | JSON | TIMEOUT: 120 Ids, batches and notifications of Data.JSON.RPC, by JSON-RPC 2.0. - The client compa... | ✅ |
| 930 | `json_rpc_limits.obs` | JSON | TIMEOUT: 120 SetMaxMessageSize of the JSON-RPC server and client: a message of the limit exactly,... | ✅ |
| 931 | `json_rpc_nil_handling.obs` | JSON | Data.JSON.RPC must not dereference Nil on a request or a reply that leaves a member out. - A requ... | ✅ |
| 932 | `json_serialize_paths.obs` | JSON | JSON serializing and scanning give the same text whichever path produces it. The serializer appen... | ✅ |
| 933 | `json_stream_limits.obs` | JSON | Data.JSON.Stream.StreamParser->SetMaxLineSize: the most a line may hold, for every kind of source... | ✅ |
| 934 | `json_stream_parser.obs` | JSON | Data.JSON.Stream.StreamParser: the tokens it reports and the documents it refuses. It read the fi... | ✅ |
| 935 | `json_stream_reads.obs` | JSON | TIMEOUT: 180 Data.JSON.Stream.StreamParser over a source read as bytes: how the input may end, an... | ✅ |
| 936 | `json_strict_readers_test.obs` | JSON | TIMEOUT: 600 What a server sends is read as JSON as Python's json.loads reads it: no comment, and... | ✅ |
| 937 | `json_strict_syntax.obs` | JSON | JsonParser refuses what RFC 8259 does not allow. Its object and array loops treated the comma as... | ✅ |
| 938 | `json_string_roundtrip.obs` | JSON | Data.JSON strings: the parser decodes, the serializer escapes, and a round trip is the identity (... | ✅ |
| 939 | `lambda_andor_entry_space.obs` | Other | Interpreter frames were one to two words too small for a method at the compiler's local limit. Th... | ✅ |
| 940 | `lambda_capture_after_func.obs` | Other | Regression: a lambda capture that follows a captured function value. Found by the Rosetta batch-3... | ✅ |
| 941 | `lambda_enum_and_type_parameter.obs` | Other | A lambda whose parameter is a function that names both an enum of the class and a type parameter... | ✅ |
| 942 | `lambda_many_captures_test.obs` | Other | A lambda may use more variables than any class of the program has fields. The loader bounded what... | ✅ |
| 943 | `lambda_self_fields.obs` | Other | Lambdas in an instance method read and write the instance's fields (@x) and name the instance (@s... | ✅ |
| 944 | `lame_encode_test.obs` | Other | SKIP_ALLOWED: libobjk_lame is not deployed Game.SDL2.Aux.Lame->PcmToMp3 encodes PCM to MP3. EXTRA... | ✅ |
| 945 | `lang_array_bytes.obs` | Other | Raw conversion between numeric arrays and bytes, one memcpy each: Int->ToBytes / Byte->ToInts and... | ✅ |
| 946 | `lang_array_copy.obs` | Other | Bulk primitive array moves: Int/Float/Byte/Char->Copy(dest, dest_offset, src, src_offset, count)... | ✅ |
| 947 | `lang_bytebuffer_written_bytes.obs` | Other | System.ByteBuffer covers the bytes written, not its capacity. ToString hex-dumped the whole backi... | ✅ |
| 948 | `lang_compress_deflate.obs` | Other | Byte->CompressDeflate/UncompressDeflate are raw deflate (RFC 1951), and the web server's response... | ✅ |
| 949 | `lang_compress_level.obs` | Other | Byte->CompressZlib(input, level), and Serializer->Serialize compressing at level 1. Serialize use... | ✅ |
| 950 | `lang_float_exact.obs` | Other | Float->ToShortString: the shortest text that reads back as the same Float. Float->ToString prints... | ✅ |
| 951 | `lang_inflate_limit.obs` | Other | Byte->UncompressDeflate(input, limit) and Byte->UncompressGzip(input, limit) inflate at most 'lim... | ✅ |
| 952 | `lang_tofloat_range.obs` | Other | String->ToFloat on out-of-range text, and String->ToInt's prefixes under the JIT. ToFloat went th... | ✅ |
| 953 | `lang_trap_method_returns.obs` | Other | Library methods with a return type return a value. lang.obs is compiled by the bootstrap compiler... | ✅ |
| 954 | `lib_alias_rag.obs` | Other | The -lib alias @rag links: it is closed under its members' dependencies. EXTRA_LIBS: @rag rag_ada... | ✅ |
| 955 | `lib_alias_vision.obs` | Other | The -lib alias @vision links: it is closed under its members' dependencies. EXTRA_LIBS: @vision A... | ✅ |
| 956 | `lib_interface_unqualified.obs` | Other | A library class's interface does not depend on the program's `use` list Inside bundle System.ML,... | ✅ |
| 957 | `lib_uninit_gemini.obs` | Other | A reply part of a kind that is not text is not handed out as a copy of the part before it. The ol... | ✅ |
| 958 | `lib_uninit_nlp_json.obs` | Other | Two library bugs that depended on a local declared without a value inside a loop keeping the prev... | ✅ |
| 959 | `lib_uninit_query.obs` | Other | Query.Structured bugs that depended on a local declared without a value inside a loop keeping the... | ✅ |
| 960 | `library_function_reference_test.obs` | Other | A function of a library as a value: held in a variable, passed to a function and wrapped in a Fun... | ✅ |
| 961 | `library_nil_input_test.obs` | Other | Library entry points that take text must treat Nil, and a document that is not what it should be,... | ✅ |
| 962 | `library_nil_response_test.obs` | Other | A request that gets no answer must not dereference Nil, tested offline against a closed local por... | ✅ |
| 963 | `library_reports_errors.obs` | Other | Library errors that were lost or misreported. - XmlElement wrote attribute values as they were se... | ✅ |
| 964 | `library_response_helpers_test.obs` | Other | TIMEOUT: 120 A reply with no body, or an error reply of an unexpected shape, must not dereference... | ✅ |
| 965 | `line_feed_mark_after_close.obs` | Other | A stream that is closed while a line read on it is finishing leaves nothing behind for the next s... | ✅ |
| 966 | `literal_and_call_indexing.obs` | Other | Regression: subscripting a literal or a call result (#1184). - `["a", "b"][1]` did not parse: the... | ✅ |
| 967 | `llm_util_extract_test.obs` | Other | API.LlmUtil JSON extraction from chatty model replies and the lenient repair. The repair table sh... | ✅ |
| 968 | `llm_util_schema_test.obs` | Other | API.LlmUtil JSON Schema validation, as a table of (schema, value, expected errors). Each expected... | ✅ |
| 969 | `llm_util_structured_test.obs` | Other | API.AI's StructuredCall against a scripted model: a reply that is valid the first time, invalid a... | ✅ |
| 970 | `llm_util_template_test.obs` | Other | API.LlmUtil prompt templates and the prompt builder: every placeholder form, the filters, loops,... | ✅ |
| 971 | `llm_util_tokens_test.obs` | Other | API.LlmUtil token estimation and the context window. The estimator is checked on fixed samples: t... | ✅ |
| 972 | `local_models_ai_model.obs` | Other | TIMEOUT: 300 SKIP_ALLOWED: libobjk_onnx is not deployed LocalTextModel: a model on this machine a... | ✅ |
| 973 | `local_models_chat_template.obs` | Other | TIMEOUT: 300 ChatTemplate: a model's own Jinja chat template, run as written, checked against the... | ✅ |
| 974 | `local_models_embedder.obs` | Other | SKIP_ALLOWED: libobjk_onnx is not deployed BertEmbedder: sentence embeddings from a BERT-shaped O... | ✅ |
| 975 | `local_models_layers.obs` | Other | SKIP_ALLOWED: libobjk_onnx is not deployed (model checks not run) BertEmbedder layer pooling: the... | ✅ |
| 976 | `local_models_normalizer.obs` | Other | TextNormalizer: English numbers, money, dates, times, units, abbreviations and addresses written... | ✅ |
| 977 | `local_models_speech.obs` | Other | SKIP_ALLOWED: libobjk_onnx is not deployed API.LocalModels.SpeechRecognizer on the tiny Whisper f... | ✅ |
| 978 | `local_models_store.obs` | Other | Model management in API.LocalModels: the lock file (ModelStore) and the cache (ModelCache) An in-... | ✅ |
| 979 | `local_models_text_classifier.obs` | Other | SKIP_ALLOWED: libobjk_onnx is not deployed TextClassifier: a fine-tuned classifier opened from it... | ✅ |
| 980 | `local_models_text_generator.obs` | Other | SKIP_ALLOWED: libobjk_onnx is not deployed TextGenerator and API.Onnx.TokenGenerator on a tiny de... | ✅ |
| 981 | `local_models_tokenizer.obs` | Other | TextTokenizer: a model folder's own tokenizer, checked against Hugging Face's. EXTRA_LIBS: @local... | ✅ |
| 982 | `local_models_unigram.obs` | Other | TextTokenizer: Unigram tokenizers and the regular expressions of their clean-up steps. EXTRA_LIBS... | ✅ |
| 983 | `local_models_vision_image.obs` | Other | SKIP_ALLOWED: libobjk_opencv or libobjk_onnx is not deployed How an image becomes a vision model'... | ✅ |
| 984 | `local_models_vision_segment_pose.obs` | Other | SKIP_ALLOWED: libobjk_opencv or libobjk_onnx is not deployed API.LocalModels' ImageSegmenter and... | ✅ |
| 985 | `local_models_vision_tasks.obs` | Other | SKIP_ALLOWED: libobjk_opencv or libobjk_onnx is not deployed API.LocalModels' vision tasks on tin... | ✅ |
| 986 | `local_models_vlm.obs` | Other | SKIP_ALLOWED: libobjk_onnx or libobjk_opencv is not deployed TextGenerator on vision-language mod... | ✅ |
| 987 | `local_models_voice.obs` | Other | SKIP_ALLOWED: libobjk_onnx is not deployed VoiceSynthesizer and API.Onnx.VoiceGenerator on a tiny... | ✅ |
| 988 | `loop_literal_condition.obs` | Other | Loops whose condition is a Bool literal, a Bool variable or a call. A 'for' whose condition was a... | ✅ |
| 989 | `lsp_features.obs` | LSP | lsp features | ✅ |
| 990 | `map_literal.obs` | Other | The map literal: `m : Map<String, IntRef> := {"a": 1, "b": 2};` builds the map where it is writte... | ✅ |
| 991 | `map_literal_inferred_values.obs` | Other | A constructor call that is the value of a map literal's entry takes its type arguments from the m... | ✅ |
| 992 | `masking_providers_test.obs` | Other | TIMEOUT: 120 What the AI libraries and the MCP client keep, print or return of a failure holds ne... | ✅ |
| 993 | `match_exhaustive_returns.obs` | Other | A method may end in a 'match' on an enum that names every item and returns from every arm, with n... | ✅ |
| 994 | `match_name_before_literal.obs` | Other | 'match' before a literal is the keyword only when the '{' of the arms follows before the statemen... | ✅ |
| 995 | `match_name_before_statement.obs` | Other | A variable named 'match' in the last expression of a statement that has no ';' after it. The ';'... | ✅ |
| 996 | `match_negative_offset_enum.obs` | Other | An enum numbered from a negative value is an enum to 'match'. `enum Level := -20 { Low, Mid, High... | ✅ |
| 997 | `match_shared_arm.obs` | Other | An arm that several labels share behaves the same for each of them. `match n { 0 \| 1 => i++, othe... | ✅ |
| 998 | `match_statement.obs` | Other | 'match' as a statement: `match subject { pattern \| pattern => { ... } other => { ... } }`. It is... | ✅ |
| 999 | `match_subject_forms.obs` | Other | What 'match' may be followed by. It is a keyword only where a name could not be followed by what... | ✅ |
| 1000 | `match_subject_postfix.obs` | Other | A postfix update in the subject of a 'match' or 'select' runs once, whichever arm is taken, and t... | ✅ |
| 1001 | `match_value.obs` | Other | 'match' used as a value: `x := match subject { pattern \| pattern => value, other => value };` It... | ✅ |
| 1002 | `match_value_gc.obs` | Other | A 'match' used as a value runs its select in the middle of the enclosing expression, so whatever... | ✅ |
| 1003 | `math_bigint.obs` | Math | System.Math.BigInt: exact integer arithmetic at any size. EXTRA_LIBS: math Objeck's Int is 64-bit... | ✅ |
| 1004 | `math_complex.obs` | Math | System.Math.Complex: complex numbers with Float parts. EXTRA_LIBS: math What is pinned here are t... | ✅ |
| 1005 | `math_float_ops.obs` | Math | math float ops | ✅ |
| 1006 | `math_log_exp.obs` | Math | math log exp | ✅ |
| 1007 | `math_random_ops.obs` | Math | math random ops | ✅ |
| 1008 | `math_rational.obs` | Math | System.Math.Rational: exact fractions, backed by BigInt. EXTRA_LIBS: math Backed by BigInt rather... | ✅ |
| 1009 | `math_rounding.obs` | Math | math rounding | ✅ |
| 1010 | `math_sqrt_ops.obs` | Math | math sqrt ops | ✅ |
| 1011 | `math_trig_funcs.obs` | Math | math trig funcs | ✅ |
| 1012 | `mcp_agent_deadline_test.obs` | MCP Server | The run's deadline reaches a tool that runs on the loop's own thread (API.Agent, API.MCP), agains... | ✅ |
| 1013 | `mcp_agent_test.obs` | MCP Server | Hands declared functions and MCP servers to an agent (McpAgentTools), against a scripted model, s... | ✅ |
| 1014 | `mcp_cancel_before_validation_test.obs` | MCP Server | A tools/call can be cancelled from the moment the server has it, not only once its arguments were... | ✅ |
| 1015 | `mcp_client_bad_reply_test.obs` | MCP Server | TIMEOUT: 240 McpClient over HTTP against a server that answers wrongly, on 127.0.0.1 and a port t... | ✅ |
| 1016 | `mcp_core_test.obs` | MCP Server | The MCP library (API.MCP) with no process and no network beyond loopback: a server in the same pr... | ✅ |
| 1017 | `mcp_debug_test.obs` | MCP Server | DEBUG VERSION of mcp_server_test.obs Identical to programs/regression/mcp_server_test.obs except:... | ✅ |
| 1018 | `mcp_declare_test.obs` | MCP Server | Declaring MCP tools from types (McpToolSpec), the effect annotations, the per-tool counters, the... | ✅ |
| 1019 | `mcp_http_cancel_rejected_call_test.obs` | MCP Server | A tools/call that was cancelled while its arguments were being checked is not answered, also when... | ✅ |
| 1020 | `mcp_http_sessionless_cancel_test.obs` | MCP Server | The streamable HTTP transport with sessions off (McpService->SetSessions(false)): no client can c... | ✅ |
| 1021 | `mcp_res_prompt_tags_test.obs` | MCP Server | Functions marked with a resource line or a prompt line in their doc comment become MCP resources... | ✅ |
| 1022 | `mcp_server_bad_config.obs` | MCP Server | McpServer->Serve with a configuration it cannot use. Serve used to read config->Get("http_port"),... | ✅ |
| 1023 | `mcp_server_bound_port_test.obs` | MCP Server | McpServer->Serve with an "http_port" of 0: the system chooses the port and McpServer->GetBoundPor... | ✅ |
| 1024 | `mcp_server_malformed_requests.obs` | MCP Server | McpRequestHandler->ProcessPost read client-supplied JSON without checks: root_json->Get("method")... | ✅ |
| 1025 | `mcp_server_test.obs` | MCP Server | mcp server test | ✅ |
| 1026 | `mcp_sse_reply_test.obs` | MCP Server | The reply of an MCP server over the streamable HTTP transport, read from an event stream (a text/... | ✅ |
| 1027 | `mcp_stdio_fixture.obs` | MCP Server | The server (and a client) that mcp_stdio_test.py drives over standard input and output. Run by th... | ✅ |
| 1028 | `mcp_tool_argument_range_test.obs` | MCP Server | A tool argument that is a whole number no Int holds is refused, in an argument, in an array and i... | ✅ |
| 1029 | `mcp_tool_dollar_test.obs` | MCP Server | A dollar sign in the doc comment of a function marked as a tool reaches the tool as written. The... | ✅ |
| 1030 | `mcp_tool_tags_scope_test.obs` | MCP Server | Tagged functions whose types and defaults the compiler has to write back as source, and whose typ... | ✅ |
| 1031 | `mcp_tool_tags_test.obs` | MCP Server | Functions marked with an '@tool' line in their doc comment become MCP tools: the compiler writes... | ✅ |
| 1032 | `method_generics.obs` | Other | Method-level generics, phase 1 (#1242; docs/METHOD_GENERICS_DESIGN.md). A function or method decl... | ✅ |
| 1033 | `method_generics_library.obs` | Other | Method-level generics in libraries (#1242, phase 2; docs/METHOD_GENERICS_DESIGN.md). A library's... | ✅ |
| 1034 | `method_ref_sugar.obs` | Other | Method references without ceremony: `Class->Function` where a FuncRef is expected. The signature... | ✅ |
| 1035 | `minor_gc_stress.obs` | Other | Regression for generational MINOR GC: old objects holding young references. 'keep' is an object a... | ✅ |
| 1036 | `ml_activations.obs` | System.ML | Numerical correctness of the System.ML activation functions and scalers. Softmax normalized over... | ✅ |
| 1037 | `ml_adaboost_test.obs` | System.ML | Regression tests for System.ML AdaBoost (overhaul phase 3): boosting over boolean decision stumps... | ✅ |
| 1038 | `ml_api_test.obs` | System.ML | Regression tests for the System.ML estimator API consistency sweep (item 11): RandomForest Fit (r... | ✅ |
| 1039 | `ml_base_rate_groups.obs` | System.ML | Metrics->PrecisionAtBaseRate, ShuffleLabels, RecallByGroup and UnseenGroups. PrecisionAtBaseRate... | ✅ |
| 1040 | `ml_boost_accuracy.obs` | System.ML | System.ML.Boost against scikit-learn and XGBoost. The datasets are generated here with System.ML.... | ✅ |
| 1041 | `ml_boost_hand.obs` | System.ML | System.ML.Boost on cases small enough to work out on paper, so the expected numbers are exact (th... | ✅ |
| 1042 | `ml_boost_perf.obs` | System.ML | System.ML.Boost performance guard: 10,000 rows x 20 features. Fits depth-4 trees (learning rate 0... | ✅ |
| 1043 | `ml_boost_persist.obs` | System.ML | System.ML.Boost model files and strings. Store/Load (a file) and Export/Import (hex text) must gi... | ✅ |
| 1044 | `ml_boost_properties.obs` | System.ML | System.ML.Boost properties that must hold whatever the data: the training loss never goes up (squ... | ✅ |
| 1045 | `ml_clip_encoder.obs` | System.ML | SKIP_ALLOWED: libobjk_onnx or libobjk_opencv is not deployed System.ML.Clip ClipEncoder end to en... | ✅ |
| 1046 | `ml_clip_pairs.obs` | System.ML | System.ML.Clip FacePairs: the LFW pair-list reader, the CSV reader and the list operations. Needs... | ✅ |
| 1047 | `ml_clip_preprocess.obs` | System.ML | SKIP_ALLOWED: libobjk_opencv is not deployed System.ML.Clip ClipPreprocessor against Hugging Face... | ✅ |
| 1048 | `ml_cnn_batchnorm.obs` | System.ML | System.ML.Cnn BatchNorm and GlobalAvgPool (the layers of the Lab 2 chapter 5 network). * the book... | ✅ |
| 1049 | `ml_cnn_cuda.obs` | System.ML | SKIP_ALLOWED: no CUDA device System.ML.Cnn on the GPU, the optional CUDA backend: unit tests. Eve... | ✅ |
| 1050 | `ml_cnn_cuda_bn.obs` | System.ML | SKIP_ALLOWED: no CUDA device BatchNorm and GlobalAvgPool of System.ML.Cnn on the GPU (the optiona... | ✅ |
| 1051 | `ml_cnn_cuda_fallback.obs` | System.ML | SKIP_ALLOWED: a CUDA device is present, so the fallback is not exercised (see ml_cnn_cuda.obs) Sy... | ✅ |
| 1052 | `ml_cnn_cuda_parity.obs` | System.ML | SKIP_ALLOWED: no CUDA device System.ML.Cnn on the GPU (the optional CUDA backend) against PyTorch... | ✅ |
| 1053 | `ml_cnn_dataset.obs` | System.ML | System.ML.Cnn ImageDataset, Augmentation and CnnTrainer. * the synthetic set is the same for one... | ✅ |
| 1054 | `ml_cnn_edges.obs` | System.ML | System.ML.Cnn edge cases and exact-value checks. * parameter counts against the closed form (conv... | ✅ |
| 1055 | `ml_cnn_gradcheck.obs` | System.ML | Finite-difference gradient checks of System.ML.Cnn: every layer type and whole networks. The chec... | ✅ |
| 1056 | `ml_cnn_init.obs` | System.ML | The PYTORCH initializer of System.ML.Cnn: PyTorch's default for convolution and dense layers, wei... | ✅ |
| 1057 | `ml_cnn_kernels.obs` | System.ML | The matrix-product kernel levels of System.ML.Cnn (SSE2/NEON, AVX2 + FMA, AVX-512) agree. The con... | ✅ |
| 1058 | `ml_cnn_loader.obs` | System.ML | System.ML.Cnn image loading: the decoding worker threads and the prefetch of the next batch. * th... | ✅ |
| 1059 | `ml_cnn_parity.obs` | System.ML | System.ML.Cnn against PyTorch. data/cnn_parity/*.txt are written by tools/ml/cnn_parity.py from P... | ✅ |
| 1060 | `ml_cnn_parity64.obs` | System.ML | System.ML.Cnn against PyTorch in float64, at 64 x 64, over 20 Adam steps. The float32 parity test... | ✅ |
| 1061 | `ml_cnn_resident.obs` | System.ML | Resident datasets of System.ML.Cnn: pixels kept in the model's memory (the GPU's for a model move... | ✅ |
| 1062 | `ml_cnn_train.obs` | System.ML | System.ML.Cnn learns: the baseline architecture (three Conv 3x3 + ReLU + MaxPool blocks with 16,... | ✅ |
| 1063 | `ml_column_sum_fractions.obs` | System.ML | Matrix2D->SumColumn and Matrix2D->AverageColumn started their accumulator as an Int (`sum := 0;`)... | ✅ |
| 1064 | `ml_cross_val_oof.obs` | System.ML | CrossValidation: out-of-fold scores, the fold row mapping, stratification by a key other than the... | ✅ |
| 1065 | `ml_dbscan_test.obs` | System.ML | Regression tests for System.ML DBSCAN (overhaul phase 3): two dense blobs plus far-away outliers... | ✅ |
| 1066 | `ml_decision_tree_classifier.obs` | System.ML | DecisionTreeClassifier: continuous splits chosen by Gini. DecisionTree takes Bool[,], so continuo... | ✅ |
| 1067 | `ml_degenerate_ratios.obs` | System.ML | Degenerate inputs must not take the VM down. Float division by zero RAISES in Objeck rather than... | ✅ |
| 1068 | `ml_dense_cross_entropy.obs` | System.ML | DenseNetwork cross-entropy loss: SetCrossEntropy(true) trains a SIGMOID-output network on binary... | ✅ |
| 1069 | `ml_dense_large_products.obs` | System.ML | DenseNetwork with matrix products big enough (rows x inner x columns >= 1,000,000) to take the na... | ✅ |
| 1070 | `ml_dense_sparse_inputs.obs` | System.ML | DenseNetwork on mostly-zero input (a bag-of-words shape). The matrix products skip zero entries,... | ✅ |
| 1071 | `ml_embedding_classifier.obs` | System.ML | EmbeddingClassifier: a logistic or multi-layer head over fixed-size embeddings, trained by miniba... | ✅ |
| 1072 | `ml_experiment_runner.obs` | System.ML | CrossValidation's experiment runner: ScoreModel, Split and Evaluate. Two seams made every experim... | ✅ |
| 1073 | `ml_feature_scaler_stateful.obs` | System.ML | FeatureScaler's stateful Fit/Transform pair. The static StandardScaler standardizes whatever matr... | ✅ |
| 1074 | `ml_forest_lab_params.obs` | System.ML | The random-forest parameters a lab sweeps, on DecisionTreeClassifier and RandomForestClassifier:... | ✅ |
| 1075 | `ml_forest_score_auc.obs` | System.ML | RandomForest->PredictScore (votes_true / ntrees) and AUC against hand-computed values. ml_score_m... | ✅ |
| 1076 | `ml_gbt_classifier.obs` | System.ML | GradientBoostedClassifier: boosting under logistic loss. The regression GradientBoostedTrees fits... | ✅ |
| 1077 | `ml_gbt_test.obs` | System.ML | Regression tests for System.ML gradient boosting (overhaul phase 3 leftover): a RegressionTree le... | ✅ |
| 1078 | `ml_gmm_test.obs` | System.ML | Regression tests for System.ML GaussianMixture (overhaul phase 3): EM on two well-separated blobs... | ✅ |
| 1079 | `ml_input_validation.obs` | System.ML | Fit, Predict, Transform and Score on a Nil, an empty or a wrong-width matrix, or on targets that... | ✅ |
| 1080 | `ml_kdtree_test.obs` | System.ML | Regression tests for System.ML KDTree (overhaul phase 3): for several queries and k values over a... | ✅ |
| 1081 | `ml_kernel_svm_edges.obs` | System.ML | KernelSVM edge cases, parameter semantics and determinism. Bad input is refused with a reason (on... | ✅ |
| 1082 | `ml_kernel_svm_geometry.obs` | System.ML | KernelSVM against known geometry, with the optimality (KKT) conditions checked after every fit fr... | ✅ |
| 1083 | `ml_kernel_svm_reference.obs` | System.ML | KernelSVM against an independent reference, without Python. Generated by tools/ml/svm_reference/g... | ✅ |
| 1084 | `ml_kmeans_group_order.obs` | System.ML | KMeansGrouping lists its groups in a defined order: KMeans->Group keeps the order of its labels (... | ✅ |
| 1085 | `ml_kmeans_groups.obs` | System.ML | KMeans->Group returned empty groups, and GetDunnIndex then divided by zero. Group filed each reco... | ✅ |
| 1086 | `ml_knn_exact.obs` | System.ML | System.ML KNearestNeighbors->Query keeps the best k rows in a heap instead of sorting every row.... | ✅ |
| 1087 | `ml_knn_rounded_ties.obs` | System.ML | System.ML KNearestNeighbors->Query reports a distance (the square root of the squared sum), and r... | ✅ |
| 1088 | `ml_lab_chart_svg.obs` | System.ML | System.ML.Lab.Chart: standalone SVG line, bar and loss-curve charts. Three kinds of check. Struct... | ✅ |
| 1089 | `ml_lab_experiment.obs` | System.ML | System.ML.Lab.Experiment: a sweep over one parameter, with repeats. The Trial here returns predic... | ✅ |
| 1090 | `ml_lab_labels_encoding.obs` | System.ML | System.ML.Lab.Labels, and the NSL-KDD encoding path through TableEncoder and FeatureScaler. The l... | ✅ |
| 1091 | `ml_lab_non_finite.obs` | System.ML | System.ML.Lab non-finite values: a NaN, +Infinity or -Infinity in a ResultTable cell, deviation o... | ✅ |
| 1092 | `ml_lab_resample.obs` | System.ML | System.ML.Lab.Resample: a training set at a requested positive ratio, with the test set left exac... | ✅ |
| 1093 | `ml_lab_result_table.obs` | System.ML | System.ML.Lab.ResultTable: the table a sweep hands in, rendered four ways and read back from two... | ✅ |
| 1094 | `ml_lab_result_table_formats.obs` | System.ML | System.ML.Lab.ResultTable number formats: scientific notation, a "<0.0001" form for tiny p-values... | ✅ |
| 1095 | `ml_lab_split.obs` | System.ML | System.ML.Lab.Partition: a deterministic, stratified hold-out split. The counts are exact, not ap... | ✅ |
| 1096 | `ml_lab_stopwatch.obs` | System.ML | System.ML.Lab.Stopwatch: wall-clock milliseconds that accumulate across Start/Stop pairs until Re... | ✅ |
| 1097 | `ml_library_test.obs` | System.ML | ml library test | ✅ |
| 1098 | `ml_linearclf_test.obs` | System.ML | Regression tests for the System.ML linear classifiers (overhaul phase 2): Perceptron (mistake-dri... | ✅ |
| 1099 | `ml_load_corrupt_model.obs` | System.ML | A model file that exists but is not a model must make Load answer Nil, not end the program. Every... | ✅ |
| 1100 | `ml_load_truncated_model.obs` | System.ML | A model file that is valid zlib but short, or that claims more than it holds, makes Load answer N... | ✅ |
| 1101 | `ml_matrix_reader_columns.obs` | System.ML | MatrixReader's target_offset is the number of target columns, taken from the end of each row. Its... | ✅ |
| 1102 | `ml_matrix_reader_line_endings.obs` | System.ML | MatrixReader reads rows through CsvTable, which used to split on CRLF unless it was handed anothe... | ✅ |
| 1103 | `ml_matrix_shape_mismatch.obs` | System.ML | Matrix2D operations on operands they cannot combine must return Nil, not fault. The native matrix... | ✅ |
| 1104 | `ml_nn_test.obs` | System.ML | Regression tests for the System.ML NeuralNetwork with hidden/output bias vectors (ML overhaul ite... | ✅ |
| 1105 | `ml_one_class_svm.obs` | System.ML | OneClassSVM: the nu property, the optimality conditions, sign conventions and novelty detection.... | ✅ |
| 1106 | `ml_one_class_svm_reference.obs` | System.ML | OneClassSVM against an independent reference, without Python. Generated by tools/ml/svm_reference... | ✅ |
| 1107 | `ml_one_class_svm_tolerance.obs` | System.ML | OneClassSVM: why the flagged training fraction can exceed nu at the default tolerance, and that i... | ✅ |
| 1108 | `ml_outlier_autoencoder.obs` | System.ML | System.ML DenseNetwork and AutoencoderDetector against an independent numpy reference. The refere... | ✅ |
| 1109 | `ml_outlier_dbscan.obs` | System.ML | System.ML DbscanDetector: DBSCAN's noise as an OutlierDetector. The outliers must be exactly the... | ✅ |
| 1110 | `ml_outlier_envelope.obs` | System.ML | System.ML EllipticEnvelope (FastMCD) against independent references. * Chi-square quantiles again... | ✅ |
| 1111 | `ml_outlier_iforest.obs` | System.ML | System.ML IsolationForest. The average path length c(n) is checked exactly against the formula. A... | ✅ |
| 1112 | `ml_outlier_lof.obs` | System.ML | System.ML LocalOutlierFactor against an independent brute-force reference. LOF is deterministic,... | ✅ |
| 1113 | `ml_outlier_mcd.obs` | System.ML | System.ML EllipticEnvelope's MCD search against an independent reference, on 30 contaminated near... | ✅ |
| 1114 | `ml_outlier_ocsvm.obs` | System.ML | System.ML OneClassSvmDetector: OneClassSVM through the OutlierDetector interface. The adapter mus... | ✅ |
| 1115 | `ml_outlier_sweep.obs` | System.ML | System.ML ConfusionMatrix, Metrics->FalsePositiveRate and SensitivitySweep. ConfusionMatrix is ch... | ✅ |
| 1116 | `ml_outlier_zscore.obs` | System.ML | System.ML ZScoreDetector against an independent reference. The expected scores are numpy's (scipy... | ✅ |
| 1117 | `ml_paired_bootstrap.obs` | System.ML | ml paired bootstrap | ✅ |
| 1118 | `ml_pca_gnb_test.obs` | System.ML | Regression tests for System.ML PCA (power-iteration decomposition: dominant diagonal direction re... | ✅ |
| 1119 | `ml_phase1_test.obs` | System.ML | Regression tests for the System.ML correctness fixes (phase 1): seedable PRNG, DotSigmoid dimensi... | ✅ |
| 1120 | `ml_random_forest_classifier.obs` | System.ML | RandomForestClassifier: bootstrapped, feature-sampled continuous trees, averaged. Two properties... | ✅ |
| 1121 | `ml_regularized_test.obs` | System.ML | Regression tests for the System.ML regularized linear models (overhaul phase 2): RidgeRegression... | ✅ |
| 1122 | `ml_report_build.obs` | System.ML | System.ML.Report Report and ResultTables: escaping, numbering, tables, figures, files and the deg... | ✅ |
| 1123 | `ml_report_csv_manifest.obs` | System.ML | System.ML.Report: reading a CSV without ending the program, and the pieces a study report needs b... | ✅ |
| 1124 | `ml_report_golden.obs` | System.ML | System.ML.Report golden files: the miniature assignment of programs/examples/ml/study_report.obs... | ✅ |
| 1125 | `ml_report_replicates.obs` | System.ML | System.ML.Report Replicates: the statistics a hand-in reports, against numpy, scipy and statsmode... | ✅ |
| 1126 | `ml_score_metrics.obs` | System.ML | Score-based metrics: RecallAtFpr, ThresholdAtFpr, AucRoc, AveragePrecision and the two curves. Me... | ✅ |
| 1127 | `ml_sort_depth.obs` | System.ML | System.ML's two hand-written quicksorts: KDTree's SortByDim (sorts row indexes by one coordinate)... | ✅ |
| 1128 | `ml_sparse_logistic.obs` | System.ML | LogisticRegression on a SparseMatrix against the dense path. Both minimise the same objective (me... | ✅ |
| 1129 | `ml_sparse_matrix.obs` | System.ML | System.ML.SparseMatrix against a dense reference: construction (triplets with duplicates, CSR, de... | ✅ |
| 1130 | `ml_sparse_network.obs` | System.ML | DenseNetwork fed a SparseMatrix: the input layer is a sparse x dense product and its gradient a s... | ✅ |
| 1131 | `ml_stratified_kfold.obs` | System.ML | CrossValidation->StratifiedKFold: folds that keep the class ratio, from a seed. The existing KFol... | ✅ |
| 1132 | `ml_table_encoder.obs` | System.ML | TableEncoder: CsvTable to Float[,] with a vocabulary fixed at Fit. Two properties carry this test... | ✅ |
| 1133 | `ml_threshold_bootstrap.obs` | System.ML | Metrics->AtThreshold and Metrics->Bootstrap, plus Percentile underneath them. AtThreshold is chec... | ✅ |
| 1134 | `ml_timeseries_arima.obs` | System.ML | System.ML.TimeSeries: ARIMA(p, d, q) with optional seasonal differencing. Series with known param... | ✅ |
| 1135 | `ml_timeseries_edges.obs` | System.ML | System.ML.TimeSeries: edge cases and invariances. Series shorter than the period, constant series... | ✅ |
| 1136 | `ml_timeseries_eval.obs` | System.ML | System.ML.TimeSeries: accuracy metrics, rolling-origin cross-validation, interval coverage and au... | ✅ |
| 1137 | `ml_timeseries_smoothing.obs` | System.ML | System.ML.TimeSeries: the baseline forecasters and exponential smoothing. Baselines are checked o... | ✅ |
| 1138 | `ml_timeseries_transform.obs` | System.ML | System.ML.TimeSeries: the container, the transforms, autocorrelation and the stationarity test. H... | ✅ |
| 1139 | `ml_trees_test.obs` | System.ML | Regression tests for the System.ML tree models: the real recursive DecisionTree (left/right child... | ✅ |
| 1140 | `ml_vector_edges.obs` | System.ML | System.ML.VectorSearch VectorIndex edges that the reference-comparison test does not reach. Magni... | ✅ |
| 1141 | `ml_vector_exact.obs` | System.ML | System.ML.VectorSearch VectorIndex: Search is exact. For cosine, dot and L2 the top-k ids and sco... | ✅ |
| 1142 | `ml_vector_parallel.obs` | System.ML | System.ML.VectorSearch VectorIndex->SetThreads: a search split over several threads must return e... | ✅ |
| 1143 | `ml_vector_parallel_full.obs` | System.ML | System.ML.VectorSearch VectorIndex->Search over the whole index (k = the number of vectors, and k... | ✅ |
| 1144 | `ml_vector_persist.obs` | System.ML | System.ML.VectorSearch VectorIndex Store and Load. A saved index must load back to an index that... | ✅ |
| 1145 | `ml_vector_validation.obs` | System.ML | System.ML.VectorSearch VectorIndex: bad arguments return a value and never end the program. Check... | ✅ |
| 1146 | `ml_verify_metrics.obs` | System.ML | System.ML.Verification against independent numbers. cases.txt holds 14 sets of scores and same /... | ✅ |
| 1147 | `model_shadowed_classes_test.obs` | Other | Classes of the program with the names of those the compiler writes for a 'model' and an 'infer':... | ✅ |
| 1148 | `model_shadowed_names_test.obs` | Other | 'infer X(...)' is the model X, whatever else is called X where it is written: a variable, a param... | ✅ |
| 1149 | `model_user_names_test.obs` | Other | A name that starts the way the compiler's own names once did is an ordinary name. The code the co... | ✅ |
| 1150 | `model_words_as_names_test.obs` | Other | 'model', 'sample', 'observe', 'infer', 'using', 'agent' and the settings of an agent are words on... | ✅ |
| 1151 | `named_arguments.obs` | Other | Named arguments, phase 1 (#1244; docs/NAMED_ARGUMENTS_DESIGN.md). `name: value` binds an argument... | ✅ |
| 1152 | `named_arguments_library.obs` | Other | Named arguments to library methods (#1244, phase 2; docs/NAMED_ARGUMENTS_DESIGN.md). A library's... | ✅ |
| 1153 | `named_call_array_class.obs` | Other | A named call leaves out an overload whose array parameter is of another class. 'Pick(n : Int, x :... | ✅ |
| 1154 | `named_call_generic_bound.obs` | Other | A named call does not count an overload that its generic bound rules out. A 'Cat' that is no 'Nam... | ✅ |
| 1155 | `native_gc_barrier_test.obs` | Other | SKIP_ALLOWED: libobjk_crypto is not deployed A value returned by a native library must survive a... | ✅ |
| 1156 | `native_gc_leak_test.obs` | Other | SKIP_ALLOWED: libobjk_crypto is not deployed Objects a native library returns must be RECLAIMED,... | ✅ |
| 1157 | `native_lib_gc_park.obs` | Other | Blocking calls in native libraries must park for garbage collection A stop-the-world collection w... | ✅ |
| 1158 | `net_io_gc_park.obs` | Other | Blocking I/O must park for garbage collection: DTLS, HTTP/3, UDP, named pipes and Runtime->Comman... | ✅ |
| 1159 | `net_resolve_failure.obs` | Other | TCPSocket->Resolve failure-path test Resolve() freed its addrinfo result on the FAILURE path, whe... | ✅ |
| 1160 | `new_array_indexed_size.obs` | Other | Regression: `T->New[a[i]]` was compiled as a COPY of the array a, not as an array of a[i] element... | ✅ |
| 1161 | `nil_coalesce_call_arguments.obs` | Other | Regression: words left on the operand stack by `??` chains and by statements with a parenthesised... | ✅ |
| 1162 | `nil_coalesce_default_postfix.obs` | Other | A postfix update in the default of '??' runs only when the default is evaluated. `chosen := curre... | ✅ |
| 1163 | `nil_coalesce_values.obs` | Other | Regression: `??` after a guarded call that yields a value type (#1172). `??` tested its left side... | ✅ |
| 1164 | `nil_coalesce_zero_values.obs` | Other | The default of '??' replaces a '?->' call that was skipped or raised an error, never a value the... | ✅ |
| 1165 | `nil_guard.obs` | Other | Nil-guard-and-bail: `x := E ?? return V;`, `?? break;`, `?? continue;` and the block form `x := E... | ✅ |
| 1166 | `nil_guard_boxed_index.obs` | Other | The nil guard of an element assignment takes every index the plain assignment takes. In 'cells[id... | ✅ |
| 1167 | `nil_guard_element.obs` | Other | The nil guard of an assignment to an array element: 'cells[i] := E ?? return V;' leaves when the... | ✅ |
| 1168 | `nil_safe_call_argument_postfix.obs` | Core Language | A postfix update in an argument of a '?->' call takes effect after the call, as it does for an un... | ✅ |
| 1169 | `nil_safe_call_index.obs` | Core Language | A subscript on a call that follows '?->' or '??' selects the element. `(provider ?? fallback)->It... | ✅ |
| 1170 | `nil_safe_call_index_postfix.obs` | Core Language | A postfix update in the subscript of a '?->' call's result is made only when the subscript was ev... | ✅ |
| 1171 | `nil_safe_cast_chain_statement.obs` | Core Language | A statement with a '?->' that casts its receiver and then what a call returns. 'a->As(Dog)->Self(... | ✅ |
| 1172 | `nil_safe_ops.obs` | Core Language | Nil-safe operators: '??' (nil-coalesce) and '?->' (nil-safe call). Both desugar onto existing int... | ✅ |
| 1173 | `nil_safe_statement.obs` | Core Language | Regression: a `?->` call used as a statement (#1113). `t?->Down();` was emitted link by link as p... | ✅ |
| 1174 | `nil_trap_receiver_recovery.obs` | Other | A library method whose body is a trap, called on Nil, is the Nil runtime error: a ?-> region and... | ✅ |
| 1175 | `nlp_api_sequence.obs` | System.NLP | ApiSequenceTokenizer: a vocabulary of API names built from training traces, and the encodings of... | ✅ |
| 1176 | `nlp_bpe_gpt2_specials.obs` | System.NLP | BpeTokenizer with the caller's special tokens, as GPT-2 needs: its vocabulary has the single spec... | ✅ |
| 1177 | `nlp_bpe_tokenizer.obs` | System.NLP | BpeTokenizer: byte-level BPE (RoBERTa, GPT-2), id for id and offset for offset with Hugging Face'... | ✅ |
| 1178 | `nlp_first_use_threads.obs` | System.NLP | System.NLP lazily built tables under a first-use race. The sentence splitter's abbreviations, the... | ✅ |
| 1179 | `nlp_levenshtein_bounded.obs` | System.NLP | System.NLP TextSimilarity->LevenshteinDistance: the two-row version must equal the textbook full... | ✅ |
| 1180 | `nlp_levenshtein_ceiling.obs` | System.NLP | System.NLP TextSimilarity->LevenshteinDistance with a ceiling: an effectively unbounded ceiling (... | ✅ |
| 1181 | `nlp_porter.obs` | System.NLP | System.NLP Porter stemmer (docs/NLP_DESIGN.md, section 4): the worked examples from Porter's 1980... | ✅ |
| 1182 | `nlp_sentiment.obs` | System.NLP | System.NLP sentiment (docs/NLP_DESIGN.md, section 5): each VADER-style rule on its own (negation,... | ✅ |
| 1183 | `nlp_spell_features.obs` | System.NLP | System.NLP SpellChecker and TextFeatures, with values worked out by hand. SpellChecker: a word li... | ✅ |
| 1184 | `nlp_tfidf.obs` | System.NLP | System.NLP TF-IDF and similarity (docs/NLP_DESIGN.md, sections 6 and 7): a refit starts from an e... | ✅ |
| 1185 | `nlp_tfidf_native.obs` | System.NLP | TF_IDF counts terms in native code (core/lib/matrix/textvec.h) and in Objeck (SetNative(false)):... | ✅ |
| 1186 | `nlp_tfidf_ngrams.obs` | System.NLP | System.NLP TF_IDF n-grams, min_df and max_features, checked against scikit-learn. The expected vo... | ✅ |
| 1187 | `nlp_tfidf_sklearn_options.obs` | System.NLP | System.NLP TF_IDF sublinear_tf and sk_tokens options, checked against scikit-learn (TfidfVectoriz... | ✅ |
| 1188 | `nlp_tokenize.obs` | System.NLP | System.NLP tokenization (docs/NLP_DESIGN.md, sections 2 and 3): contractions, numbers, hyphenated... | ✅ |
| 1189 | `nlp_topics_bson.obs` | System.NLP | System.NLP.Topics BsonReader: the decoder, the streaming reader, field extraction, and what it do... | ✅ |
| 1190 | `nlp_topics_bson_pymongo.obs` | System.NLP | System.NLP.Topics BsonReader against pymongo's bson package. The bytes below were produced by bso... | ✅ |
| 1191 | `nlp_topics_dictionary.obs` | System.NLP | System.NLP.Topics text side: stopword lists, the tokenizer, TokenDictionary (counts, FilterExtrem... | ✅ |
| 1192 | `nlp_topics_lda.obs` | System.NLP | System.NLP.Topics Lda: the model against independently computed values, planted-topic recovery, d... | ✅ |
| 1193 | `nlp_topics_metrics.obs` | System.NLP | System.NLP.Topics TopicMetrics: u_mass, c_npmi and c_v coherence, topic diversity, overlap and st... | ✅ |
| 1194 | `nlp_topics_plots.obs` | System.NLP | System.NLP.Topics TopicPlots: the data behind the static topic report and the SVG itself. Checked... | ✅ |
| 1195 | `nlp_wordpiece.obs` | System.NLP | WordPieceTokenizer: BERT's BasicTokenizer and WordPiece, and the encodings a BERT-family model ta... | ✅ |
| 1196 | `nlp_wordpiece_parity.obs` | System.NLP | WordPieceTokenizer gives the same ids as BERT's own tokenizer on a corpus: 234 texts, each in thr... | ✅ |
| 1197 | `oauth_test.obs` | Networking | oauth test | ✅ |
| 1198 | `obj_size_layout.obs` | Other | Object field layout must fit the object allocation exactly. The compiler records a class's instan... | ✅ |
| 1199 | `odbc_handle_lifecycle.obs` | ODBC | SKIP_ALLOWED: no ODBC data source A connection that is closed frees its statements. Closing a res... | ✅ |
| 1200 | `odbc_prepared_reuse.obs` | ODBC | SKIP_ALLOWED: no objeck_sqlite_test data source A Database.ODBC ParameterStatement runs as many t... | ✅ |
| 1201 | `odbc_sqlite_test.obs` | ODBC | SKIP_ALLOWED: no objeck_sqlite_test data source ODBC SQLite Integration Test Tests live database... | ✅ |
| 1202 | `odbc_whole_values.obs` | ODBC | SKIP_ALLOWED: no objeck_sqlite_test data source Database.ODBC reads and writes whole values, and... | ✅ |
| 1203 | `ollama_api_test.obs` | Other | Ollama against recorded payloads, no server needed: chat tool calling (the tool_calls reply, the... | ✅ |
| 1204 | `ollama_http_status_test.obs` | Other | API.Ollama, OllamaModel and OllamaEmbedder, and the HTTP status of a reply, against a scripted se... | ✅ |
| 1205 | `ollama_http_test.obs` | Other | TIMEOUT: 180 Ollama over the wire: API.AI's OllamaModel (chat and generate, whole and streamed) a... | ✅ |
| 1206 | `ollama_live_captures_test.obs` | Other | Ollama replies recorded from a real server (Ollama 0.40.18; qwen3:8b, llama3.1:8b), read by the p... | ✅ |
| 1207 | `ollama_parse_test.obs` | Other | OllamaModel->ParseCompletion: the response handling behind every completion (/api/generate), on t... | ✅ |
| 1208 | `ollama_progress_tail_test.obs` | Other | TIMEOUT: 300 A pull, push or create that was told "success" and then an error is a failure (gate... | ✅ |
| 1209 | `ollama_stream_paths_test.obs` | Other | TIMEOUT: 120 A recorded Ollama stream (OllamaModel->ParseStream and ParseCompletionStream) and a... | ✅ |
| 1210 | `ollama_tls_policy_off_test.obs` | Other | Ollama's API key is not sent over a TLS connection the VM does not verify, when certificate check... | ✅ |
| 1211 | `ollama_tls_policy_on_test.obs` | Other | Ollama's API key follows the VM's TLS policy when checking is on. The VM keeps the policy it read... | ✅ |
| 1212 | `onnx_audio_input.obs` | Other | SKIP_ALLOWED: libobjk_onnx is not deployed API.Onnx.AudioInput: WAV and raw PCM decoded by the na... | ✅ |
| 1213 | `onnx_concurrency.obs` | Other | SKIP_ALLOWED: libobjk_onnx is not deployed One ONNX Runtime session used by several Objeck thread... | ✅ |
| 1214 | `onnx_concurrency_gpu.obs` | Other | SKIP_ALLOWED: libobjk_onnx is not deployed The same on the GPU: several Objeck threads share one... | ✅ |
| 1215 | `onnx_deprecated_sessions.obs` | Other | SKIP_ALLOWED: libobjk_opencv or libobjk_onnx is not deployed API.Onnx's deprecated sessions, and... | ✅ |
| 1216 | `onnx_face_count.obs` | Other | SKIP_ALLOWED: libobjk_opencv or libobjk_onnx is not deployed FaceSession's results in a program t... | ✅ |
| 1217 | `onnx_failed_session.obs` | Other | SKIP_ALLOWED: libobjk_onnx is not deployed A failed ONNX session is detectable, and inference ref... | ✅ |
| 1218 | `onnx_float16.obs` | Other | SKIP_ALLOWED: libobjk_onnx is not deployed float16, bfloat16 and 8-bit element types in API.Onnx.... | ✅ |
| 1219 | `onnx_generator_whisper_rules.obs` | Other | SKIP_ALLOWED: libobjk_onnx is not deployed API.Onnx.TokenGenerator->SetWhisperRules: a Whisper de... | ✅ |
| 1220 | `onnx_generic_run.obs` | Other | SKIP_ALLOWED: libobjk_onnx is not deployed The generic ONNX run entry point: its refusals, and th... | ✅ |
| 1221 | `onnx_gpu_options.obs` | Other | SKIP_ALLOWED: libobjk_onnx is not deployed GPU provider options: the CUDA and TensorRT option set... | ✅ |
| 1222 | `onnx_iobinding.obs` | Other | SKIP_ALLOWED: libobjk_onnx is not deployed IO binding: DeviceTensor and BoundSession. EXTRA_LIBS:... | ✅ |
| 1223 | `onnx_iobinding_gpu.obs` | Other | SKIP_ALLOWED: libobjk_onnx is not deployed IO binding on the GPU: the checks of onnx_iobinding.ob... | ✅ |
| 1224 | `onnx_phi3_tokenizer.obs` | Other | Phi3Tokenizer on a small tokenizer.json written by the test, so no model is needed and no native... | ✅ |
| 1225 | `onnx_provider_select.obs` | Other | SKIP_ALLOWED: libobjk_onnx is not deployed The ONNX execution provider is chosen per session with... | ✅ |
| 1226 | `onnx_runtime_test.obs` | Other | SKIP_ALLOWED: libobjk_onnx is not deployed API.Onnx.OnnxRuntime->GetProviders() reaches the nativ... | ✅ |
| 1227 | `onnx_session_options.obs` | Other | SKIP_ALLOWED: libobjk_onnx is not deployed Session options in the config map, and the TensorRT pr... | ✅ |
| 1228 | `onnx_tiny_bert_model.obs` | Other | SKIP_ALLOWED: libobjk_onnx is not deployed The tiny BERT-shaped test models under data/bert run o... | ✅ |
| 1229 | `openai_download_large_test.obs` | Other | TIMEOUT: 180 API.OpenAI's File->Retrieve of a file over 256 MiB, the limit a stream puts on a bod... | ✅ |
| 1230 | `openai_features_test.obs` | Other | TIMEOUT: 300 API.OpenAI and API.AI's OpenAI models against a local server (no key, no network bey... | ✅ |
| 1231 | `openai_fixes_test.obs` | Other | Regression checks for defects the OpenAI libraries had, against a local HTTPS server (no key, no... | ✅ |
| 1232 | `openai_http_test.obs` | Other | TIMEOUT: 180 API.AI's OpenAI models over the wire, against a mock on loopback that speaks OpenAI'... | ✅ |
| 1233 | `openai_parse_test.obs` | Other | How OpenAI's replies are read, tested from recorded bodies that follow the public API reference (... | ✅ |
| 1234 | `openai_request_test.obs` | Other | API.AI's OpenAI request bodies, built offline (no key, no network). Defect this guards: the old R... | ✅ |
| 1235 | `openai_tool_calls_test.obs` | Other | API.AI's OpenAIChatModel and its tool calls over the wire, against a local HTTPS server that answ... | ✅ |
| 1236 | `opencv_batch_unload.obs` | Other | opencv batch unload | ✅ |
| 1237 | `opencv_handle_lifecycle.obs` | Other | SKIP_ALLOWED: this OpenCV cannot write a video A VideoCapture and a VideoWriter after Release().... | ✅ |
| 1238 | `opt_arith_compare_fold.obs` | Other | Comparisons and branches on constants are folded by the compiler (-opt s1 and up). Every comparis... | ✅ |
| 1239 | `opt_arith_identities.obs` | Other | Integer identities and multiply-by-a-power-of-two (-opt s2 and s3), checked at the edges. The com... | ✅ |
| 1240 | `opt_dead_store_chain.obs` | Other | Regression: a dead store inside a chained assignment kept its value on the stack. seen := false;... | ✅ |
| 1241 | `opt_dead_store_first_instr.obs` | Other | Regression: a dead store at a method's first instruction kept its value. Found by rosetta_atomic_... | ✅ |
| 1242 | `opt_dead_store_liveness.obs` | Other | Dead-store elimination on the control-flow graph: what goes and what must stay. DeadStore used to... | ✅ |
| 1243 | `opt_dead_store_side_effects.obs` | Other | Regression: dead-store elimination dropped side effects. Found by the differential fuzzer against... | ✅ |
| 1244 | `opt_dead_store_stack_balance.obs` | Other | Regression: optimizer passes that left values on the operand stack. Found by the fuzzer against v... | ✅ |
| 1245 | `opt_funcref_local_slots.obs` | Other | Optimizer slot numbering with a function-reference local. A func-ref local takes two slots, but t... | ✅ |
| 1246 | `opt_inline_and_or_slots.obs` | Other | An object local of a method inlined at -opt s3 must stay a traced root. The inliner appends the c... | ✅ |
| 1247 | `opt_inline_label_collision.obs` | Other | Two inlined bodies must not share a label space (#1037). A method's labels are numbered from its... | ✅ |
| 1248 | `opt_inline_later_class.obs` | Other | Inlining must not depend on which class a callee is in. ItermediateOptimizer::Optimize used to op... | ✅ |
| 1249 | `opt_inline_locals_zeroed.obs` | Other | An inlined call starts with its locals zeroed, as a call does (#1464). A local declared without a... | ✅ |
| 1250 | `opt_int_division.obs` | Other | Integer division must give the same answer at every optimization level. Two -opt rewrites produce... | ✅ |
| 1251 | `opt_licm_cfg.obs` | Other | Loop-invariant code motion on the control-flow graph: what moves and what must not. LICM moves a... | ✅ |
| 1252 | `opt_licm_store_hoist.obs` | Other | Loop-invariant code motion must not hoist a store that did not always run first. The optimizer mo... | ✅ |
| 1253 | `otherwise_converted_number.obs` | Other | A number converted before '??' is of the type it was converted to. 'k->As(Int) ?? k' for a Char k... | ✅ |
| 1254 | `otherwise_default_asked_class.obs` | Other | The default of a '??' is given to the class asked for when the receiver is not of that class as i... | ✅ |
| 1255 | `otherwise_receiver_type_arguments.obs` | Other | A call on a '??' of a generic class is made with the value's type arguments. '(c ?? d)->Get()->I(... | ✅ |
| 1256 | `parent_call_receiver_test.obs` | Other | 'Parent(...)' called from an ordinary method, not only from a constructor. When the parent class... | ✅ |
| 1257 | `parenthesized_chain_cast.obs` | Other | A cast written after a parenthesised call chain converts the chain's value. `(source?->Bytes()[1]... | ✅ |
| 1258 | `parser_gaps.obs` | Other | Regression: parse gaps found by the Rosetta batch-3 tasks (#1184). - An array literal ate the com... | ✅ |
| 1259 | `pipe_close_blocked_read.obs` | Other | Close() of a pipe ends a read that another thread is blocked in (Windows) The end that Pipe->New(... | ✅ |
| 1260 | `pipe_close_readers_stress.obs` | Other | TIMEOUT: 90 Close() of a pipe under several blocked reads, many times over pipe_close_blocked_rea... | ✅ |
| 1261 | `pipe_close_twice.obs` | Other | Pipe->Close() closes the pipe once, and the pipe then knows it is closed Close() closed the pipe'... | ✅ |
| 1262 | `pipe_closed_peer.obs` | Other | A write to a pipe whose other end has closed fails; it does not end the VM On POSIX a Pipe is a U... | ✅ |
| 1263 | `pipe_line_ack.obs` | Other | A line read from a pipe returns when the line is complete, so the reader can answer it The pipe t... | ✅ |
| 1264 | `pipe_line_endings.obs` | Other | A line read from a pipe ends at the first line end, on every platform, and never waits for a byte... | ✅ |
| 1265 | `pipe_read_failure.obs` | Other | A pipe read that fails returns -1, and 0 only when the pipe has ended On Windows both came back a... | ✅ |
| 1266 | `plot_edge_cases.obs` | Other | System.Plot edge cases found by an independent review, each reproduced before it was fixed. The g... | ✅ |
| 1267 | `plot_sdl.obs` | Other | SKIP_ALLOWED: SDL video could not start with the dummy driver System.Plot.SDL: the SDL2 backend,... | ✅ |
| 1268 | `plot_svg.obs` | Other | System.Plot: scatter, histogram, line and bar charts as standalone SVG. Four kinds of check. Stru... | ✅ |
| 1269 | `plot_svg_more.obs` | Other | System.Plot, second set: heatmap, confusion matrix, box plot, ROC and precision-recall curves, te... | ✅ |
| 1270 | `plot_view.obs` | Other | System.Plot interaction model: what a window does with the mouse, tested without one. Zoom and pa... | ✅ |
| 1271 | `post_completion_events_test.obs` | Other | TIMEOUT: 240 After the event that completes a reply, the rest of a framed body is read to its end... | ✅ |
| 1272 | `postfix_update_conditional_operand.obs` | Other | A postfix update written in an operand that only one path evaluates runs when that operand is eva... | ✅ |
| 1273 | `postfix_update_conditional_statement_end.obs` | Other | A postfix update written in an operand that only one path evaluates takes effect at the END of it... | ✅ |
| 1274 | `postfix_update_element_target.obs` | Other | A postfix update of an array element changes the element that was read. 'a[k++]++' reads a[k] and... | ✅ |
| 1275 | `postfix_update_if_condition.obs` | Other | A postfix update in an 'if' condition runs once, whichever branch is taken. `if(i++ = 5) { .. } e... | ✅ |
| 1276 | `postfix_update_loop_condition.obs` | Other | A postfix update in a loop condition takes effect every time the condition is tested. `while(i++... | ✅ |
| 1277 | `postfix_update_statement_end.obs` | Other | Every postfix update written in a statement has run when the statement ends. An update ('i++', 'i... | ✅ |
| 1278 | `primitive_receiver_call_result.obs` | Other | Regression: a primitive method called on a CALL RESULT got its arguments reversed. Found by the R... | ✅ |
| 1279 | `primitive_receiver_order.obs` | Other | Argument order for instance-style calls on primitives. Writing `v->Pow(10)` on a primitive does n... | ✅ |
| 1280 | `primitive_receiver_resolution.obs` | Other | Calls on primitive receivers resolve to the $-class function that takes the receiver as parameter... | ✅ |
| 1281 | `prob_api_test.obs` | Other | The parts of System.AI probabilistic execution that are called directly rather than through 'infe... | ✅ |
| 1282 | `prob_enumerate_test.obs` | Other | Infer->Enumerate follows every combination of a model's choices, so its answers are exact: each e... | ✅ |
| 1283 | `prob_errors_test.obs` | Other | A distribution with parameters it cannot be built from, a trace asked for the impossible, and a p... | ✅ |
| 1284 | `prob_limits_test.obs` | Other | TIMEOUT: 120 past the 180 s default on a hosted runner The edges of what a Float holds, where a p... | ✅ |
| 1285 | `prob_log_weights_test.obs` | Other | Observations that each weigh a Float and together weigh more than one holds. 140 random models of... | ✅ |
| 1286 | `prob_mean_exact_test.obs` | Other | The mean and the variance of results of every size on paths of every probability. 300 random mode... | ✅ |
| 1287 | `prob_mixed_numeric_test.obs` | Other | TIMEOUT: 30 GENERATED by gen_prob_mixed_numeric.py; do not edit by hand (gen_prob_mixed_numeric.p... | ✅ |
| 1288 | `prob_model_bundle_test.obs` | Other | A model declared inside a bundle is the class of that name in the bundle, and is inferred by its... | ✅ |
| 1289 | `prob_model_syntax_test.obs` | Other | The 'model', 'sample', 'observe' and 'infer' syntax (docs/design/PROBABILISTIC_SYNTAX.md) against... | ✅ |
| 1290 | `prob_normal_range_test.obs` | Other | Where the logarithm of a Normal density stops being a Float: a grid of 181 (mean, sd, value), z f... | ✅ |
| 1291 | `prob_numerics_test.obs` | Other | Where a probabilistic answer goes wrong without saying so: weights too large or too small to hold... | ✅ |
| 1292 | `prob_quantile_exact_test.obs` | Other | Posterior->Quantile is exact where the posterior is: a level above a cumulative probability by mo... | ✅ |
| 1293 | `prob_random_test.obs` | Other | ProbRandom is the one random stream every probabilistic run draws from. Inference is only reprodu... | ✅ |
| 1294 | `prob_rare_paths_test.obs` | Other | Results made of paths that are each too small to be a Float and together are not. 150 random mode... | ✅ |
| 1295 | `prob_runtime_limits_test.obs` | Other | TIMEOUT: 30 The probabilistic runtime where a run, a choice or a result is not what a model shoul... | ✅ |
| 1296 | `prob_sampling_test.obs` | Other | Importance and rejection sampling against answers known in closed form. Every sampler is seeded,... | ✅ |
| 1297 | `prompt_literal_test.obs` | Other | Prompt literals (docs/design/AGENT_SYNTAX.md, section 2): 'prompt "..."' with {name} and {name :... | ✅ |
| 1298 | `prompt_name_before_string.obs` | Other | A variable named 'prompt' at the end of a statement that has no ';' after it, with a string start... | ✅ |
| 1299 | `query_aggregates.obs` | Query.Structured | Regression tests for Query.Structured (query.obl), which had none: - Average, Sum, Min, Max and C... | ✅ |
| 1300 | `query_archives_in_sql.obs` | Query.Structured | Query.Structured: archives and workbooks named in SQL (docs/QUERY_DESIGN.md, "Archives and workbo... | ✅ |
| 1301 | `query_bridges.obs` | Query.Structured | Query.Structured's bridges (docs/QUERY_DESIGN.md section 7, phase 4c): a table or a view out to C... | ✅ |
| 1302 | `query_catalog_concurrent.obs` | Query.Structured | Query.Structured: one Catalog shared by several threads (docs/QUERY_DESIGN.md, "Concurrent reader... | ✅ |
| 1303 | `query_differential.obs` | Query.Structured | Query.Structured differential test (docs/QUERY_DESIGN.md, "Testing"). Random tables (every column... | ✅ |
| 1304 | `query_expr_concurrent.obs` | Query.Structured | Query.Structured: expressions under one Catalog shared by several threads (docs/QUERY_DESIGN.md,... | ✅ |
| 1305 | `query_expr_differential.obs` | Query.Structured | Query.Structured expressions, differentially (docs/QUERY_DESIGN.md, "Expressions in every clause"... | ✅ |
| 1306 | `query_expr_grouped.obs` | Query.Structured | Query.Structured: expressions in grouped queries (docs/QUERY_DESIGN.md, "Expressions in every cla... | ✅ |
| 1307 | `query_expr_join.obs` | Query.Structured | Query.Structured: expressions in JOIN ... ON (docs/QUERY_DESIGN.md, "Expressions in every clause"... | ✅ |
| 1308 | `query_expr_where.obs` | Query.Structured | Query.Structured: expressions in WHERE and ORDER BY (docs/QUERY_DESIGN.md, "Expressions in every... | ✅ |
| 1309 | `query_expr_zone_maps.obs` | Query.Structured | Query.Structured expressions across row-group and batch boundaries (docs/QUERY_DESIGN.md, "Reduct... | ✅ |
| 1310 | `query_file_rewritten.obs` | Query.Structured | Query.Structured: a file rewritten within the second it was read, to the same size, is read again... | ✅ |
| 1311 | `query_index_basic.obs` | Query.Structured | Query.Structured indexes (docs/QUERY_DESIGN.md, section 5, phase 6): hash and sorted indexes on e... | ✅ |
| 1312 | `query_index_concurrent.obs` | Query.Structured | Query.Structured: one table queried from several threads right after a write (docs/QUERY_DESIGN.m... | ✅ |
| 1313 | `query_index_differential.obs` | Query.Structured | Query.Structured indexes, differentially (docs/QUERY_DESIGN.md, sections 5 and "Testing"). For a... | ✅ |
| 1314 | `query_index_plan.obs` | Query.Structured | Query.Structured's rule-based planner (docs/QUERY_DESIGN.md, section 5, phase 6): the plan a view... | ✅ |
| 1315 | `query_nan_compare.obs` | Query.Structured | NaN in Query.Structured conditions and sorts (found by query_index_differential). The comparison... | ✅ |
| 1316 | `query_net_range.obs` | Query.Structured | Query.Structured reading an .otab file over HTTP (docs/QUERY_DESIGN.md, section 10, phase 5), aga... | ✅ |
| 1317 | `query_net_read.obs` | Query.Structured | Query.Structured reading files over HTTP (docs/QUERY_DESIGN.md, section 10, phase 5), against an... | ✅ |
| 1318 | `query_net_serve.obs` | Query.Structured | Query.Structured serving tables (docs/QUERY_DESIGN.md, section 10, phase 5), against an in-proces... | ✅ |
| 1319 | `query_otab_gmt_groups.obs` | Query.Structured | Query.Structured's .otab file: a Date column whose row groups mix GMT and local dates. Each group... | ✅ |
| 1320 | `query_persist_crash.obs` | Query.Structured | Query.Structured's .otab saves are crash safe (docs/OTAB_FORMAT.md, "Writing a file"): Save and A... | ✅ |
| 1321 | `query_persist_indexes.obs` | Query.Structured | Query.Structured: index definitions stored in .otab files (docs/OTAB_FORMAT.md, format 2; docs/QU... | ✅ |
| 1322 | `query_persist_lock.obs` | Query.Structured | Query.Structured's writer lock (QUERY_DESIGN.md, phase 3b): opening a table for writing takes 'pa... | ✅ |
| 1323 | `query_persist_log.obs` | Query.Structured | Query.Structured's durable tables (docs/OTAB_FORMAT.md, "The change log"; QUERY_DESIGN.md, phase... | ✅ |
| 1324 | `query_persist_roundtrip.obs` | Query.Structured | Query.Structured's .otab file (docs/QUERY_DESIGN.md, section 9, phase 3): a table with every colu... | ✅ |
| 1325 | `query_select_expressions.obs` | Query.Structured | Query.Structured: arithmetic in the select list (docs/QUERY_DESIGN.md, section 4, "Expressions in... | ✅ |
| 1326 | `query_serialize_generic.obs` | Query.Structured | Query.Structured tables through the language's own Serializer and Deserializer (docs/QUERY_DESIGN... | ✅ |
| 1327 | `query_server_concurrent.obs` | Query.Structured | Query.Structured's TableServer answering requests at once (docs/QUERY_DESIGN.md, "A server that a... | ✅ |
| 1328 | `query_source_archive.obs` | Query.Structured | Query.Structured ArchiveSource (docs/QUERY_DESIGN.md, section 6, phase 7): a zip, a tar and a gzi... | ✅ |
| 1329 | `query_source_csv.obs` | Query.Structured | Query.Structured CsvSource (docs/QUERY_DESIGN.md, section 6): whole-column typing, empty cells, d... | ✅ |
| 1330 | `query_source_files_in_sql.obs` | Query.Structured | Query.Structured files named in SQL (docs/QUERY_DESIGN.md, section 6, phase 4): a quoted path in... | ✅ |
| 1331 | `query_source_filesystem.obs` | Query.Structured | Query.Structured FilesystemSource and Finder (docs/QUERY_DESIGN.md, section 6): a flat and a recu... | ✅ |
| 1332 | `query_source_gzip.obs` | Query.Structured | Query.Structured reads gzipped sources (docs/QUERY_DESIGN.md, section 6, phase 2): a '.gz' CSV, J... | ✅ |
| 1333 | `query_source_http.obs` | Query.Structured | Query.Structured HttpJsonSource (docs/QUERY_DESIGN.md, sections 6 and 10, phase 5), against an in... | ✅ |
| 1334 | `query_source_json.obs` | Query.Structured | Query.Structured JsonSource (docs/QUERY_DESIGN.md, section 6, phase 4): an array of objects as a... | ✅ |
| 1335 | `query_source_ml.obs` | Query.Structured | Query.Structured's System.ML source, MlResultSource (docs/QUERY_DESIGN.md section 6, tier 2, quer... | ✅ |
| 1336 | `query_source_objects.obs` | Query.Structured | Query.Structured ObjectSource (docs/QUERY_DESIGN.md, section 6): the program's own objects as a t... | ✅ |
| 1337 | `query_source_odbc.obs` | Query.Structured | SKIP_ALLOWED: no objeck_sqlite_test data source Query.Structured's ODBC source, OdbcSource (docs/... | ✅ |
| 1338 | `query_source_text.obs` | Query.Structured | Query.Structured TextSource and JsonLinesSource (docs/QUERY_DESIGN.md, section 6, phase 2): a log... | ✅ |
| 1339 | `query_source_tree.obs` | Query.Structured | Query.Structured over a directory tree (docs/QUERY_DESIGN.md, section 6, phase 4): the recursive... | ✅ |
| 1340 | `query_source_vision.obs` | Query.Structured | Query.Structured's vision source, VisionSource (docs/QUERY_DESIGN.md section 6, tier 2, query_vis... | ✅ |
| 1341 | `query_source_xlsx.obs` | Query.Structured | Query.Structured XlsxSource (docs/QUERY_DESIGN.md, section 6, phase 7): worksheets of an .xlsx wo... | ✅ |
| 1342 | `query_source_xml.obs` | Query.Structured | Query.Structured XmlSource (docs/QUERY_DESIGN.md, section 6, phase 4): row elements found at any... | ✅ |
| 1343 | `query_sql_relational.obs` | Query.Structured | Query.Structured's relational SQL (docs/QUERY_DESIGN.md, sections 4 and 6, phase 4): GROUP BY wit... | ✅ |
| 1344 | `query_storage.obs` | Query.Structured | Query.Structured column storage (docs/QUERY_DESIGN.md, section 1, phase 1): typing and promotion,... | ✅ |
| 1345 | `query_thread_errors.obs` | Query.Structured | Query.Structured: GetError reports the calling thread's last error (docs/QUERY_DESIGN.md, "Concur... | ✅ |
| 1346 | `query_unknown_column.obs` | Query.Structured | Query.Structured: a name that is not a column is an error in every clause. The defect: 'select re... | ✅ |
| 1347 | `query_url_cache_processes.obs` | Query.Structured | Query.Structured's URL download cache shared by several processes (docs/QUERY_DESIGN.md, "One cac... | ✅ |
| 1348 | `query_views.obs` | Query.Structured | Query.Structured predicates, views and prepared statements (docs/QUERY_DESIGN.md, sections 2 and... | ✅ |
| 1349 | `query_vision_local.obs` | Query.Structured | SKIP_ALLOWED: libobjk_opencv or libobjk_onnx is not deployed Query.Structured.Vision's ModelDetec... | ✅ |
| 1350 | `query_zone_map_wide_ints.obs` | Query.Structured | Zone maps keep each row group's minimum and maximum as Floats. An Int above 2^53 rounds when conv... | ✅ |
| 1351 | `rag_adapters_local_test.obs` | Other | SKIP_ALLOWED: libobjk_onnx or libobjk_opencv is not deployed The RAG kit's embedders over the mod... | ✅ |
| 1352 | `rag_chunking_test.obs` | Other | The RAG kit's chunker (System.ML.Rag.RagChunker): windows by size with overlap, whole paragraphs... | ✅ |
| 1353 | `rag_index_test.obs` | Other | The RAG kit's toy embedder, index and persistence (System.ML.Rag). RagHashEmbedder is a hashed ba... | ✅ |
| 1354 | `rag_ollama_test.obs` | Other | A RagPipeline over Ollama (OllamaEmbedder, OllamaModel) against a fake Ollama server on loopback:... | ✅ |
| 1355 | `rag_pipeline_test.obs` | Other | The RAG kit's prompt builder, answer and pipeline (System.ML.Rag), end to end with the toy embedd... | ✅ |
| 1356 | `read_line_zero_byte.obs` | Other | ReadLine() returns the whole line: a zero byte is a character of it, on a file, a pipe, a TCP soc... | ✅ |
| 1357 | `reader_conservation_test.obs` | Other | TIMEOUT: 2400 Conservation of what a stream says (gates 78, 79 and 82; about 15 minutes on Linux,... | ✅ |
| 1358 | `reader_event_tables_test.obs` | Other | TIMEOUT: 510 The kinds of event, step, part and member that the Anthropic, Gemini, Ollama and Ope... | ✅ |
| 1359 | `record_findings_gemini_test.obs` | Records | Records of the Gemini endpoints other than a chat or a reply, one case for each thing that the re... | ✅ |
| 1360 | `record_findings_ollama_test.obs` | Records | Records of the Ollama endpoints other than a chat or a reply, one case for each thing that the re... | ✅ |
| 1361 | `record_findings_openai_test.obs` | Records | Records of the OpenAI endpoints other than a chat or a reply, one case for each thing that the re... | ✅ |
| 1362 | `record_gate82_gemini_test.obs` | Records | Gemini records (gate 82): a listing names its entries by the member of its own endpoint, a list o... | ✅ |
| 1363 | `record_gate82_ollama_test.obs` | Records | Ollama records (gate 82): a duration is a whole number of nanoseconds that the raw reply holds as... | ✅ |
| 1364 | `record_oracle_anthropic_test.obs` | Records | TIMEOUT: 120 A getter-differential oracle over AnthropicModel's reading of a whole reply (the lin... | ✅ |
| 1365 | `record_oracle_gemini_test.obs` | Records | TIMEOUT: 120 A getter-differential oracle over the parsers of Gemini records, whole replies and l... | ✅ |
| 1366 | `record_oracle_mcp_test.obs` | Records | TIMEOUT: 120 A getter-differential oracle over the parsers of MCP records, whole replies and list... | ✅ |
| 1367 | `record_oracle_ollama_test.obs` | Records | TIMEOUT: 120 A getter-differential oracle over the parsers of Ollama records, whole replies and l... | ✅ |
| 1368 | `record_oracle_openai_chat_test.obs` | Records | TIMEOUT: 120 A getter-differential oracle over the parsers of OpenAI chat records, whole replies... | ✅ |
| 1369 | `record_oracle_openai_responses_test.obs` | Records | TIMEOUT: 120 A getter-differential oracle over the parsers of OpenAI Responses records, whole rep... | ✅ |
| 1370 | `record_oracle_openai_test.obs` | Records | TIMEOUT: 120 A getter-differential oracle over the parsers of OpenAI records, whole replies and l... | ✅ |
| 1371 | `recovered_errors.obs` | Other | Reading the error a ?-> region recovered from (#1247; docs/RECOVERED_ERRORS_DESIGN.md). ?-> turns... | ✅ |
| 1372 | `ref_parameter_receiver.obs` | Other | A call on a 'ref' parameter is made on its value. It was made on the cell that holds the value, a... | ✅ |
| 1373 | `ref_parameters.obs` | Other | Reference parameters (#1243; docs/REFERENCE_PARAMETERS_DESIGN.md). function : Swap(ref a : Int, r... | ✅ |
| 1374 | `reflection_signatures.obs` | Other | Regression: reflection over method signatures (#1175). - DataType->GetType() returned -1000..-994... | ✅ |
| 1375 | `regex_bench.obs` | Regex | regex bench | ✅ |
| 1376 | `regex_classes.obs` | Regex | Query.RegEx: character classes (several ranges, negation, punctuation, escapes, literal '-' and '... | ✅ |
| 1377 | `regex_dfa_test.obs` | Regex | regex dfa test | ✅ |
| 1378 | `regex_lazy_dfa.obs` | Regex | Query.RegEx: the lazily built DFA that finds where a match ends. Covers a pattern that needs more... | ✅ |
| 1379 | `regex_repeat_bounds.obs` | Regex | Query.RegEx: the repeat bounds {least} and {least,most}. - a{99999999999} expanded the program at... | ✅ |
| 1380 | `regex_replace_escapes.obs` | Regex | Query.RegEx: ReplaceAll matches against the ORIGINAL input (a replacement can not create or remov... | ✅ |
| 1381 | `regex_threads.obs` | Regex | Query.RegEx shared by several threads: one RegEx per pattern, used at the same time by every thre... | ✅ |
| 1382 | `response_headers_test.obs` | Other | TIMEOUT: 300 A response whose head holds a line that is not a header field is refused, whatever r... | ✅ |
| 1383 | `responses_event_table_test.obs` | Other | TIMEOUT: 450 Every kind of event that the OpenAI Responses reader recognises (gate 76). The reade... | ✅ |
| 1384 | `responses_item_deep_test.obs` | Other | TIMEOUT: 270 An item that is finished in the stream (response.output_item.done) is the item the f... | ✅ |
| 1385 | `responses_reconcile_test.obs` | Other | TIMEOUT: 345 The OpenAI Responses reader holds the finished response to what streamed (gate 77). | ✅ |
| 1386 | `rosetta_additive_primes.obs` | Other | Rosetta Code: Additive primes https://rosettacode.org/wiki/Additive_primes A prime whose digit su... | ✅ |
| 1387 | `rosetta_align_columns.obs` | Other | Rosetta Code: Align columns https://rosettacode.org/wiki/Align_columns Claimed in #1137 Splits th... | ✅ |
| 1388 | `rosetta_anonymous_recursion.obs` | Other | Rosetta Code: Anonymous recursion https://rosettacode.org/wiki/Anonymous_recursion Claimed in #11... | ✅ |
| 1389 | `rosetta_append_a_record_to_the_end_of_a_text_file.obs` | Other | Rosetta Code: Append a record to the end of a text file https://rosettacode.org/wiki/Append_a_rec... | ✅ |
| 1390 | `rosetta_arithmetic_complex.obs` | Other | Rosetta Code: Arithmetic/Complex https://rosettacode.org/wiki/Arithmetic/Complex Claimed in #1164... | ✅ |
| 1391 | `rosetta_associative_array_merging.obs` | Other | Rosetta Code: Associative array/Merging https://rosettacode.org/wiki/Associative_array/Merging Cl... | ✅ |
| 1392 | `rosetta_atomic_updates.obs` | Other | Rosetta Code: Atomic updates https://rosettacode.org/wiki/Atomic_updates EXTRA_LIBS: gen_collect... | ✅ |
| 1393 | `rosetta_balanced_ternary.obs` | Other | Rosetta Code: Balanced ternary https://rosettacode.org/wiki/Balanced_ternary Digits are -1, 0 and... | ✅ |
| 1394 | `rosetta_bell_numbers.obs` | Other | Rosetta Code: Bell numbers https://rosettacode.org/wiki/Bell_numbers The number of ways to partit... | ✅ |
| 1395 | `rosetta_bernoulli_numbers.obs` | Other | Rosetta Code: Bernoulli numbers https://rosettacode.org/wiki/Bernoulli_numbers Claimed in #1166 E... | ✅ |
| 1396 | `rosetta_brace_expansion.obs` | Other | Rosetta Code: Brace expansion https://rosettacode.org/wiki/Brace_expansion Claimed in #1143 Shell... | ✅ |
| 1397 | `rosetta_camel_case_and_snake_case.obs` | Other | Rosetta Code: Camel case and snake case https://rosettacode.org/wiki/Camel_case_and_snake_case Cl... | ✅ |
| 1398 | `rosetta_cartesian_product.obs` | Other | Rosetta Code: Cartesian product of two or more lists https://rosettacode.org/wiki/Cartesian_produ... | ✅ |
| 1399 | `rosetta_catalan_numbers.obs` | Other | Rosetta Code: Catalan numbers https://rosettacode.org/wiki/Catalan_numbers C(n) = C(2n,n)/(n+1).... | ✅ |
| 1400 | `rosetta_checkpoint_synchronization.obs` | Other | Rosetta Code: Checkpoint synchronization https://rosettacode.org/wiki/Checkpoint_synchronization... | ✅ |
| 1401 | `rosetta_church_numerals.obs` | Other | Rosetta Code: Church numerals https://rosettacode.org/wiki/Church_numerals Claimed in #1122 A Chu... | ✅ |
| 1402 | `rosetta_circular_primes.obs` | Other | Rosetta Code: Circular primes https://rosettacode.org/wiki/Circular_primes Every rotation of the... | ✅ |
| 1403 | `rosetta_collapsible.obs` | Other | Rosetta Code: Determine if a string is collapsible https://rosettacode.org/wiki/Determine_if_a_st... | ✅ |
| 1404 | `rosetta_combinations.obs` | Other | Rosetta Code: Combinations https://rosettacode.org/wiki/Combinations The k-subsets of 0..n-1 in a... | ✅ |
| 1405 | `rosetta_convert_seconds_to_compound_duration.obs` | Other | Rosetta Code: Convert seconds to compound duration https://rosettacode.org/wiki/Convert_seconds_t... | ✅ |
| 1406 | `rosetta_count_substring.obs` | Other | Rosetta Code: Count occurrences of a substring https://rosettacode.org/wiki/Count_occurrences_of_... | ✅ |
| 1407 | `rosetta_cuban_primes.obs` | Other | Rosetta Code: Cuban primes https://rosettacode.org/wiki/Cuban_primes Primes of the form (n+1)^3 -... | ✅ |
| 1408 | `rosetta_currying.obs` | Other | Rosetta Code: Currying https://rosettacode.org/wiki/Currying Claimed in #1118 A three-argument ad... | ✅ |
| 1409 | `rosetta_date_manipulation.obs` | Other | Rosetta Code: Date manipulation https://rosettacode.org/wiki/Date_manipulation Claimed in #1157 "... | ✅ |
| 1410 | `rosetta_day_of_the_week.obs` | Other | Rosetta Code: Day of the week https://rosettacode.org/wiki/Day_of_the_week Claimed in #1154 The y... | ✅ |
| 1411 | `rosetta_deepcopy.obs` | Other | Rosetta Code: Deepcopy https://rosettacode.org/wiki/Deepcopy Claimed in #1134 EXTRA_LIBS: gen_col... | ✅ |
| 1412 | `rosetta_detect_division_by_zero.obs` | Other | Rosetta Code: Detect division by zero https://rosettacode.org/wiki/Detect_division_by_zero Claime... | ✅ |
| 1413 | `rosetta_digital_root.obs` | Other | Rosetta Code: Digital root https://rosettacode.org/wiki/Digital_root The additive persistence is... | ✅ |
| 1414 | `rosetta_emirp_primes.obs` | Other | Rosetta Code: Emirp primes https://rosettacode.org/wiki/Emirp_primes A prime whose digit reversal... | ✅ |
| 1415 | `rosetta_enforced_immutability.obs` | Other | Rosetta Code: Enforced immutability https://rosettacode.org/wiki/Enforced_immutability Claimed in... | ✅ |
| 1416 | `rosetta_esthetic.obs` | Other | Rosetta Code: Esthetic numbers https://rosettacode.org/wiki/Esthetic_numbers Adjacent digits of a... | ✅ |
| 1417 | `rosetta_exceptions.obs` | Other | Rosetta Code: Exceptions https://rosettacode.org/wiki/Exceptions Claimed in #1123 Define an excep... | ✅ |
| 1418 | `rosetta_exceptions_catch_an_exception_thrown_in_a_nested_call.obs` | Other | Rosetta Code: Exceptions/Catch an exception thrown in a nested call https://rosettacode.org/wiki/... | ✅ |
| 1419 | `rosetta_extreme_floating_point_values.obs` | Other | Rosetta Code: Extreme floating point values https://rosettacode.org/wiki/Extreme_floating_point_v... | ✅ |
| 1420 | `rosetta_fast_fourier_transform.obs` | Other | Rosetta Code: Fast Fourier transform https://rosettacode.org/wiki/Fast_Fourier_transform Claimed... | ✅ |
| 1421 | `rosetta_flatten_a_list.obs` | Other | Rosetta Code: Flatten a list https://rosettacode.org/wiki/Flatten_a_list Arbitrarily nested lists... | ✅ |
| 1422 | `rosetta_formatted_numeric_output.obs` | Other | Rosetta Code: Formatted numeric output https://rosettacode.org/wiki/Formatted_numeric_output Clai... | ✅ |
| 1423 | `rosetta_fusc_sequence.obs` | Other | Rosetta Code: Fusc sequence https://rosettacode.org/wiki/Fusc_sequence fusc(2n) = fusc(n) and fus... | ✅ |
| 1424 | `rosetta_gapful.obs` | Other | Rosetta Code: Gapful numbers https://rosettacode.org/wiki/Gapful_numbers A gapful number is divis... | ✅ |
| 1425 | `rosetta_gaussian_elimination.obs` | Other | Rosetta Code: Gaussian elimination https://rosettacode.org/wiki/Gaussian_elimination Claimed in #... | ✅ |
| 1426 | `rosetta_generic_swap.obs` | Other | Rosetta Code: Generic swap https://rosettacode.org/wiki/Generic_swap Claimed in #1131 Objeck pass... | ✅ |
| 1427 | `rosetta_gray_code.obs` | Other | Rosetta Code: Gray code https://rosettacode.org/wiki/Gray_code Encode with n XOR (n >> 1) and dec... | ✅ |
| 1428 | `rosetta_hailstone.obs` | Other | Rosetta Code: Hailstone sequence https://rosettacode.org/wiki/Hailstone_sequence The sequence for... | ✅ |
| 1429 | `rosetta_hash_join.obs` | Other | Rosetta Code: Hash join https://rosettacode.org/wiki/Hash_join Claimed in #1151 EXTRA_LIBS: gen_c... | ✅ |
| 1430 | `rosetta_hex_dump.obs` | Other | Rosetta Code: Hex dump https://rosettacode.org/wiki/Hex_dump Claimed in #1158 hexdump -C's canoni... | ✅ |
| 1431 | `rosetta_huffman_coding.obs` | Other | Rosetta Code: Huffman coding https://rosettacode.org/wiki/Huffman_coding Claimed in #1152 EXTRA_L... | ✅ |
| 1432 | `rosetta_infinity.obs` | Other | Rosetta Code: Infinity https://rosettacode.org/wiki/Infinity Claimed in #1129 Float is an IEEE do... | ✅ |
| 1433 | `rosetta_integer_overflow.obs` | Other | Rosetta Code: Integer overflow https://rosettacode.org/wiki/Integer_overflow Claimed in #1125 Obj... | ✅ |
| 1434 | `rosetta_isqrt.obs` | Other | Rosetta Code: Isqrt (integer square root) of X https://rosettacode.org/wiki/Isqrt_(integer_square... | ✅ |
| 1435 | `rosetta_jacobsthal_numbers.obs` | Other | Rosetta Code: Jacobsthal numbers https://rosettacode.org/wiki/Jacobsthal_numbers J(n) = J(n-1) +... | ✅ |
| 1436 | `rosetta_kaprekar.obs` | Other | Rosetta Code: Kaprekar numbers https://rosettacode.org/wiki/Kaprekar_numbers A Kaprekar number's... | ✅ |
| 1437 | `rosetta_largest_proper_divisor.obs` | Other | Rosetta Code: Largest proper divisor of n https://rosettacode.org/wiki/Largest_proper_divisor_of_... | ✅ |
| 1438 | `rosetta_last_friday_of_each_month.obs` | Other | Rosetta Code: Last Friday of each month https://rosettacode.org/wiki/Last_Friday_of_each_month Cl... | ✅ |
| 1439 | `rosetta_leonardo_numbers.obs` | Other | Rosetta Code: Leonardo numbers https://rosettacode.org/wiki/Leonardo_numbers L(n) = L(n-1) + L(n-... | ✅ |
| 1440 | `rosetta_longest_common_subsequence.obs` | Other | Rosetta Code: Longest common subsequence https://rosettacode.org/wiki/Longest_common_subsequence... | ✅ |
| 1441 | `rosetta_look_and_say.obs` | Other | Rosetta Code: Look-and-say sequence https://rosettacode.org/wiki/Look-and-say_sequence Each term... | ✅ |
| 1442 | `rosetta_mertens.obs` | Other | Rosetta Code: Mertens function https://rosettacode.org/wiki/Mertens_function The running sum of t... | ✅ |
| 1443 | `rosetta_metered_concurrency.obs` | Other | Rosetta Code: Metered concurrency https://rosettacode.org/wiki/Metered_concurrency Claimed in #11... | ✅ |
| 1444 | `rosetta_mobius.obs` | Other | Rosetta Code: Möbius function https://rosettacode.org/wiki/M%C3%B6bius_function 0 when a square d... | ✅ |
| 1445 | `rosetta_modular_exponentiation.obs` | Other | Rosetta Code: Modular exponentiation https://rosettacode.org/wiki/Modular_exponentiation EXTRA_LI... | ✅ |
| 1446 | `rosetta_modular_inverse.obs` | Other | Rosetta Code: Modular inverse https://rosettacode.org/wiki/Modular_inverse The extended Euclidean... | ✅ |
| 1447 | `rosetta_motzkin_numbers.obs` | Other | Rosetta Code: Motzkin numbers https://rosettacode.org/wiki/Motzkin_numbers M(n) = M(n-1)*(2n+1)/(... | ✅ |
| 1448 | `rosetta_munchausen.obs` | Other | Rosetta Code: Munchausen numbers https://rosettacode.org/wiki/Munchausen_numbers A Munchausen num... | ✅ |
| 1449 | `rosetta_natural_sorting.obs` | Other | Rosetta Code: Natural sorting https://rosettacode.org/wiki/Natural_sorting Claimed in #1139 The t... | ✅ |
| 1450 | `rosetta_negative_base_numbers.obs` | Other | Rosetta Code: Negative base numbers https://rosettacode.org/wiki/Negative_base_numbers A negative... | ✅ |
| 1451 | `rosetta_optional_parameters.obs` | Other | Rosetta Code: Optional parameters https://rosettacode.org/wiki/Optional_parameters Claimed in #11... | ✅ |
| 1452 | `rosetta_partial_function_application.obs` | Other | Rosetta Code: Partial function application https://rosettacode.org/wiki/Partial_function_applicat... | ✅ |
| 1453 | `rosetta_pascals_triangle.obs` | Other | Rosetta Code: Pascal's triangle https://rosettacode.org/wiki/Pascal%27s_triangle Each entry is th... | ✅ |
| 1454 | `rosetta_pell_numbers.obs` | Other | Rosetta Code: Pell numbers https://rosettacode.org/wiki/Pell_numbers P(n) = 2*P(n-1) + P(n-2). Th... | ✅ |
| 1455 | `rosetta_permutations.obs` | Other | Rosetta Code: Permutations https://rosettacode.org/wiki/Permutations All n! orderings, in lexicog... | ✅ |
| 1456 | `rosetta_pernicious.obs` | Other | Rosetta Code: Pernicious numbers https://rosettacode.org/wiki/Pernicious_numbers A pernicious num... | ✅ |
| 1457 | `rosetta_population_count.obs` | Other | Rosetta Code: Population count https://rosettacode.org/wiki/Population_count The count of set bit... | ✅ |
| 1458 | `rosetta_power_set.obs` | Other | Rosetta Code: Power set https://rosettacode.org/wiki/Power_set All 2^n subsets, enumerated by tre... | ✅ |
| 1459 | `rosetta_priority_queue.obs` | Other | Rosetta Code: Priority queue https://rosettacode.org/wiki/Priority_queue Claimed in #1146 EXTRA_L... | ✅ |
| 1460 | `rosetta_range_expansion.obs` | Other | Rosetta Code: Range expansion https://rosettacode.org/wiki/Range_expansion Claimed in #1144 Expan... | ✅ |
| 1461 | `rosetta_read_a_specific_line_from_a_file.obs` | Other | Rosetta Code: Read a specific line from a file https://rosettacode.org/wiki/Read_a_specific_line_... | ✅ |
| 1462 | `rosetta_reflection_list_methods.obs` | Other | Rosetta Code: Reflection/List methods https://rosettacode.org/wiki/Reflection/List_methods Claime... | ✅ |
| 1463 | `rosetta_remove_lines_from_a_file.obs` | Other | Rosetta Code: Remove lines from a file https://rosettacode.org/wiki/Remove_lines_from_a_file Clai... | ✅ |
| 1464 | `rosetta_same_characters.obs` | Other | Rosetta Code: Determine if a string has all the same characters https://rosettacode.org/wiki/Dete... | ✅ |
| 1465 | `rosetta_set.obs` | Other | Rosetta Code: Set https://rosettacode.org/wiki/Set Claimed in #1148 EXTRA_LIBS: gen_collect Creat... | ✅ |
| 1466 | `rosetta_sieve.obs` | Other | Rosetta Code: Sieve of Eratosthenes https://rosettacode.org/wiki/Sieve_of_Eratosthenes The sieve... | ✅ |
| 1467 | `rosetta_square_but_not_cube.obs` | Other | Rosetta Code: Square but not cube https://rosettacode.org/wiki/Square_but_not_cube The squares th... | ✅ |
| 1468 | `rosetta_squeezable.obs` | Other | Rosetta Code: Determine if a string is squeezable https://rosettacode.org/wiki/Determine_if_a_str... | ✅ |
| 1469 | `rosetta_stern_brocot.obs` | Other | Rosetta Code: Stern-Brocot sequence https://rosettacode.org/wiki/Stern-Brocot_sequence Built by a... | ✅ |
| 1470 | `rosetta_symmetric_difference.obs` | Other | Rosetta Code: Symmetric difference https://rosettacode.org/wiki/Symmetric_difference Claimed in #... | ✅ |
| 1471 | `rosetta_tau_function.obs` | Other | Rosetta Code: Tau function https://rosettacode.org/wiki/Tau_function The count of a number's divi... | ✅ |
| 1472 | `rosetta_tokenize_a_string_with_escaping.obs` | Other | Rosetta Code: Tokenize a string with escaping https://rosettacode.org/wiki/Tokenize_a_string_with... | ✅ |
| 1473 | `rosetta_topological_sort.obs` | Other | Rosetta Code: Topological sort https://rosettacode.org/wiki/Topological_sort Claimed in #1147 EXT... | ✅ |
| 1474 | `rosetta_totient.obs` | Other | Rosetta Code: Totient function https://rosettacode.org/wiki/Totient_function Euler's totient, cou... | ✅ |
| 1475 | `rosetta_truncatable_primes.obs` | Other | Rosetta Code: Truncatable primes https://rosettacode.org/wiki/Truncatable_primes Left- and right-... | ✅ |
| 1476 | `rosetta_twos_complement.obs` | Other | Rosetta Code: Two's complement https://rosettacode.org/wiki/Two%27s_complement Claimed in #1126 T... | ✅ |
| 1477 | `rosetta_unique_characters.obs` | Other | Rosetta Code: Determine if a string has all unique characters https://rosettacode.org/wiki/Determ... | ✅ |
| 1478 | `rosetta_utf8_encode_and_decode.obs` | Other | Rosetta Code: UTF-8 encode and decode https://rosettacode.org/wiki/UTF-8_encode_and_decode Claime... | ✅ |
| 1479 | `rosetta_van_eck.obs` | Other | Rosetta Code: Van Eck sequence https://rosettacode.org/wiki/Van_Eck_sequence Each term is the gap... | ✅ |
| 1480 | `rosetta_variadic_function.obs` | Other | Rosetta Code: Variadic function https://rosettacode.org/wiki/Variadic_function Claimed in #1132 O... | ✅ |
| 1481 | `rosetta_word_wrap.obs` | Other | Rosetta Code: Word wrap https://rosettacode.org/wiki/Word_wrap Claimed in #1138 The minimum-lengt... | ✅ |
| 1482 | `rosetta_y_combinator.obs` | Other | Rosetta Code: Y combinator https://rosettacode.org/wiki/Y_combinator Claimed in #1120 The applica... | ✅ |
| 1483 | `rosetta_zeckendorf.obs` | Other | Rosetta Code: Zeckendorf number representation https://rosettacode.org/wiki/Zeckendorf_number_rep... | ✅ |
| 1484 | `rosetta_zero_to_the_zero_power.obs` | Other | Rosetta Code: Zero to the zero power https://rosettacode.org/wiki/Zero_to_the_zero_power Claimed... | ✅ |
| 1485 | `rss_fetch_failure.obs` | Other | Web.RSS: a feed that cannot be fetched leaves the reader not-OK; it does not raise. The defect: R... | ✅ |
| 1486 | `runtime_feature_test.obs` | Other | Regression tests for the "runtime.feature.*" properties, which report which optional protocol eng... | ✅ |
| 1487 | `runtime_gc_stats.obs` | Other | The runtime.* GC statistics must stay inside their own stated ranges. runtime.gc.nursery.occupanc... | ✅ |
| 1488 | `sdl2_bindings.obs` | Other | SKIP_ALLOWED: SDL video could not start with the dummy driver Regression test for the Game.SDL2 b... | ✅ |
| 1489 | `sdl_game_sprite_clips.obs` | Other | SKIP_ALLOWED: SDL video could not start with the dummy driver Game.Framework: AnimatedImageSprite... | ✅ |
| 1490 | `sdl_handle_lifecycle.obs` | Other | SKIP_ALLOWED: SDL video could not start with the dummy driver SDL frees things of its own accord:... | ✅ |
| 1491 | `secret_masking_test.obs` | Other | TIMEOUT: 120 A secret that a server quotes back is struck out of what the AI libraries keep or pr... | ✅ |
| 1492 | `select_dispatch_test.obs` | Control Flow | Single-case, linear (2-5 cases), jump-table (dense >=6), and binary-tree (sparse) paths | ✅ |
| 1493 | `select_label_constants.obs` | Control Flow | The label forms a select accepts: each is a constant of the same kind as the value. The compiler... | ✅ |
| 1494 | `select_label_order.obs` | Control Flow | Select statements of 1, 2, 3, 4, 5 and 7 sparse cases compile to the same jump labels on every pl... | ✅ |
| 1495 | `select_string_expressions.obs` | Control Flow | A select on a string takes any string expression, not only a variable or a literal. The compiler... | ✅ |
| 1496 | `select_subject_call_chain.obs` | Control Flow | The subject of 'select' and 'match' is typed by its value: what the whole expression pushes, the... | ✅ |
| 1497 | `select_value.obs` | Control Flow | 'select' used as a value, a table of values: `x := select(subject) { label a, b: value label c: v... | ✅ |
| 1498 | `self_typeof_as_chain.obs` | Other | `@self->TypeOf(T)` and `@self->As(T)->M()` (found adding Base->ToString, #1248). EmitVariable ret... | ✅ |
| 1499 | `serial_nil_array_element.obs` | Other | A Nil element inside a serialized object array must come back as Nil in that array, and must not... | ✅ |
| 1500 | `serialize_float_array_type.obs` | Other | A Float[] field read back by the Deserializer is a Float[] to the VM. ObjectDeserializer::Deseria... | ✅ |
| 1501 | `serialize_legacy_string.obs` | Other | A String saved by 2026.12.0 or earlier can still be read, printed and appended to The serializer... | ✅ |
| 1502 | `serialize_other_platform_string.obs` | Other | A String saved on one platform reads whole on another A character above U+FFFF is two elements of... | ✅ |
| 1503 | `serialize_string_nul.obs` | Other | A serialized String or Char[] comes back whole The serializer wrote a Char array as a C string, u... | ✅ |
| 1504 | `serializer_bool_array.obs` | Other | Serializer->Write(Bool[]) and Deserializer->ReadBoolArray(). A Bool[] is a byte array, one byte p... | ✅ |
| 1505 | `serializer_multidim_arrays.obs` | Other | Regression: the Serializer dropped the tail of multi-dimensional arrays (#1174). An array's heade... | ✅ |
| 1506 | `server_bind_address.obs` | Other | A server can listen on one address instead of every interface TCPSocketServer->New(port) binds th... | ✅ |
| 1507 | `server_listen_error.obs` | Other | A server that cannot listen reports why When a server's port was already taken, Listen failed but... | ✅ |
| 1508 | `server_port_readback.obs` | Other | A server bound to port 0 reports the port the system chose The regression tests used to listen on... | ✅ |
| 1509 | `signal_dispatch.obs` | Other | Signal handlers registered with Runtime->SetSignal run on a VM thread, not inside the operating s... | ✅ |
| 1510 | `socket_accept_class.obs` | Other | An accepted socket is the kind of socket its server makes The VM caches the class ids it allocate... | ✅ |
| 1511 | `socket_accept_closed_server.obs` | Other | Accept() on a TCPSocketServer that is not open answers Nil; it used to end the process The VM's a... | ✅ |
| 1512 | `socket_close_races.obs` | Other | One thread closes a plain TCP socket while another is using it A TCPSocket or TCPSocketServer obj... | ✅ |
| 1513 | `socket_count_range.obs` | Other | A socket read or write whose count does not fit the socket call is refused, not cut down and done... | ✅ |
| 1514 | `socket_graceful_close_peer_eof.obs` | Other | CloseGracefully() does not keep a peer that reads to the end waiting CloseGracefully() waited for... | ✅ |
| 1515 | `socket_graceful_close_test.obs` | Other | TCPSocket->CloseGracefully() must not lose the data it just wrote (#669). The shape this guards i... | ✅ |
| 1516 | `socket_line_cr_reply.obs` | Other | A line that ends in a bare carriage return is read at once, on a TCP and on a TLS socket A line r... | ✅ |
| 1517 | `socket_line_cr_select.obs` | Other | Select() does not call a socket readable for the line feed that completes a line end A line read... | ✅ |
| 1518 | `socket_port_zero_distinct.obs` | Other | A server that asks for "any free port" (port 0) is given one nobody else listens on Every server... | ✅ |
| 1519 | `socket_readline_bare_cr.obs` | Other | ReadLine on a socket: after a carriage return, only a line feed is part of the line end A line re... | ✅ |
| 1520 | `socket_select_reader_race.obs` | Other | Select() on one thread and a read on another, after a line that ended at a bare CR, lose no byte... | ✅ |
| 1521 | `socket_server_stop_exit_time.obs` | Other | Stopping a server ends its accept thread, so the program leaves at once Closing a listening socke... | ✅ |
| 1522 | `sort_primitive_arrays.obs` | Other | Primitive array sorting: Int, Float, Char and Byte. Int->Sort and its Byte, Char and Float counte... | ✅ |
| 1523 | `spawn_before_after.obs` | Other | The 'spawn' example of docs/FEATURES.md, kept compiling and running: the same work written the wa... | ✅ |
| 1524 | `spawn_gc_stress.obs` | Other | 'spawn' under collection: threads started by 'spawn { ... }' read what they captured while every... | ✅ |
| 1525 | `spawn_thread_body.obs` | Other | 'spawn { ... }': a block that runs on a new thread; the expression is the started System.Concurre... | ✅ |
| 1526 | `sse_stream_test.obs` | Other | TIMEOUT: 180 Web.HTTP.SSEStream, the reader behind every streamed LLM reply, fed from files and f... | ✅ |
| 1527 | `static_files_test.obs` | Other | static files test | ✅ |
| 1528 | `stats_corr_ols.obs` | Other | System.Stats Pearson correlation (p value and Fisher interval from scipy.stats.pearsonr) and the... | ✅ |
| 1529 | `stats_degenerate.obs` | Other | System.Stats with bad input: Nil, a single value, zero variance, mismatched lengths, NaN and infi... | ✅ |
| 1530 | `stats_dist.obs` | Other | System.Stats distributions against scipy: Student t (p-value, CDF, quantile) at small and large d... | ✅ |
| 1531 | `stats_ttest.obs` | Other | System.Stats t-tests against scipy.stats.ttest_ind (equal and unequal variance), ttest_rel and tt... | ✅ |
| 1532 | `stream_call_order_test.obs` | Other | TIMEOUT: 300 The order in which a stream's calls are made. A stream is read, finished, drained, c... | ✅ |
| 1533 | `stream_cut_tail_test.obs` | Other | TIMEOUT: 300 What follows the end of a reply is judged whole, even when the wait for it is cut of... | ✅ |
| 1534 | `stream_members_strict_test.obs` | Other | TIMEOUT: 420 The members of the events a reader recognises, and the status that an event and the... | ✅ |
| 1535 | `stream_pending_event_test.obs` | Other | TIMEOUT: 300 An event that a body ends inside of, with no blank line after it, is judged as what... | ✅ |
| 1536 | `string_concat_chained_call.obs` | Strings | Regression: '+' concatenation with a chained method call appended the wrong overload. Found by th... | ✅ |
| 1537 | `string_concat_chains.obs` | Strings | String building: '+' chains and "{$x}" interpolation append literal parts straight from a Char[]... | ✅ |
| 1538 | `string_concat_nesting.obs` | Strings | Nested string concatenation. The compiler lowers a concatenation to "allocate a System.String, st... | ✅ |
| 1539 | `string_concat_receiver_and_interp_index.obs` | Strings | Regression: a call on a parenthesised concatenation, and an indexed array in {$...}. Found by the... | ✅ |
| 1540 | `string_dollar_escape.obs` | Strings | The escape \$ in a string is a dollar sign. The scanner accepted it and the escape was not read,... | ✅ |
| 1541 | `string_edge_cases.obs` | Strings | Regression: String library edge cases (#1177), checked against Python. - Split(String) completed... | ✅ |
| 1542 | `string_embedded_nul.obs` | Strings | A String may hold a NUL. SubString, ToUpper, ToLower, Reverse, the copy constructor and ToByteArr... | ✅ |
| 1543 | `string_escape_digits.obs` | Strings | An escape of a string takes its own digits and leaves the rest as text \u took every hex digit th... | ✅ |
| 1544 | `string_find_ops.obs` | Strings | string find ops | ✅ |
| 1545 | `string_format_ops.obs` | Strings | Verifies String->Format() positional substitution. | ✅ |
| 1546 | `string_interp_concat.obs` | Strings | An interpolated string as the LEFT operand of a concatenation. "{$a}" + "{$b}" printed AAB. The c... | ✅ |
| 1547 | `string_literal_long_test.obs` | Strings | String array literals longer than a method's operand stack. GENERATED by gen_string_literal_long_... | ✅ |
| 1548 | `string_literal_nul.obs` | Strings | A string literal may hold a NUL. On Windows a program with one did not load ("literal copy larger... | ✅ |
| 1549 | `string_literal_pending_test.obs` | Strings | A String array literal as the innermost argument of nested calls. GENERATED by gen_string_literal... | ✅ |
| 1550 | `string_literal_receiver_nested_call.obs` | Strings | A method call whose receiver is already on the stack when its arguments are emitted -- a string l... | ✅ |
| 1551 | `string_number_conv.obs` | Strings | string number conv | ✅ |
| 1552 | `string_replace_ops.obs` | Strings | string replace ops | ✅ |
| 1553 | `string_split_ops.obs` | Strings | string split ops | ✅ |
| 1554 | `string_trim_set.obs` | Strings | Trim(), TrimFront() and TrimBack() remove every white space character they name The tests in lang... | ✅ |
| 1555 | `string_wrap_center_split.obs` | Strings | String additions from #1186: SplitWhitespace, Split(delim, escape), Center, Wrap and WrapLines, a... | ✅ |
| 1556 | `stw_watchdog.obs` | Other | Fixture for the stop-the-world watchdog (OBJECK_STW_WATCHDOG_MS), driven by run_vm_flag_tests.py... | ✅ |
| 1557 | `sweep_alias_fn.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1558 | `sweep_arrays.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1559 | `sweep_boxing.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1560 | `sweep_casts.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1561 | `sweep_closure_types.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1562 | `sweep_closures.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1563 | `sweep_collections.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1564 | `sweep_ctor_defaults.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1565 | `sweep_custom_keys.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1566 | `sweep_enums.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1567 | `sweep_generic_array_store.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1568 | `sweep_generic_bounds.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1569 | `sweep_generic_box.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1570 | `sweep_generic_casts.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1571 | `sweep_generic_inherit.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1572 | `sweep_generic_opt.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1573 | `sweep_generic_through.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1574 | `sweep_getset_inline.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1575 | `sweep_getter_shapes.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1576 | `sweep_hot_numeric.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1577 | `sweep_inline_methods.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1578 | `sweep_interfaces.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1579 | `sweep_method_generics.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1580 | `sweep_nilsafe_nesting.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1581 | `sweep_overloads.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1582 | `sweep_select_kinds.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1583 | `sweep_self_flow.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1584 | `sweep_state_machine.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1585 | `sweep_static_consts.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1586 | `sweep_statics_lambda.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1587 | `sweep_string_build.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1588 | `sweep_strings.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1589 | `sweep_sugar.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1590 | `sweep_try_nil.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1591 | `sweep_try_shapes.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1592 | `sweep_virtual.obs` | Other | Language sweep before v2026.12.1 (ordinary programs run at -opt s0..s3, interpreted and compiled,... | ✅ |
| 1593 | `sys_env_command_vars.obs` | Other | Runtime->CommandOutput(command, variables) runs the command with the variables set and puts the e... | ✅ |
| 1594 | `task_scope.obs` | Other | Regression for a structured-concurrency nursery (TaskScope) built purely on the existing System.C... | ✅ |
| 1595 | `tco_receiver.obs` | Other | Tail-call optimization must respect the receiver. TCO used to fire on matching class-id and metho... | ✅ |
| 1596 | `telemetry_contention.obs` | Other | System.Telemetry ContentionRunner with scripted workers: K threads, each calling a function refer... | ✅ |
| 1597 | `telemetry_energy_writers.obs` | Other | System.Telemetry EnergyEstimator with several writers at once: three threads add samples in a tig... | ✅ |
| 1598 | `telemetry_profile.obs` | Other | System.Telemetry profiles: the recorder and its handles, aggregation by model, device and batch,... | ✅ |
| 1599 | `telemetry_profile_nul.obs` | Other | A telemetry profile is loaded from all of its file or not at all. ReadFile() ends the text at a N... | ✅ |
| 1600 | `telemetry_sampler.obs` | Other | System.Telemetry resource samplers and the energy estimator, with no GPU and no network: - the nv... | ✅ |
| 1601 | `telemetry_sketch.obs` | Other | System.Telemetry LatencySketch: a quantile estimate must be within the stated relative error of t... | ✅ |
| 1602 | `telemetry_stats.obs` | Other | System.Telemetry SeriesStats and SampleRing against numbers worked out by hand: count, minimum, m... | ✅ |
| 1603 | `text_body_test.obs` | Other | A body that is read as text holds no NUL byte and is UTF-8 (the same rule that JsonParser->BytesT... | ✅ |
| 1604 | `thread_accept_exit_test.obs` | Other | A thread parked in accept() must not take the VM down when Main returns (#681). The shape: one th... | ✅ |
| 1605 | `thread_exit_before_start.obs` | Other | Main may return while threads it has just started have not begun to run. The shape is the smalles... | ✅ |
| 1606 | `thread_fault_isolation.obs` | Other | Thread-fault isolation: an uncaught runtime error in a spawned thread ends THAT THREAD, not the p... | ✅ |
| 1607 | `thread_fault_join_many.obs` | Other | Thread-fault isolation: no Join of a faulted thread reads "no fault", however many faulted thread... | ✅ |
| 1608 | `thread_fault_join_own.obs` | Other | Thread-fault isolation: a Join reports the fault of the thread it joined, and of no other, while... | ✅ |
| 1609 | `thread_fault_registry.obs` | Other | What the thread-fault registry keeps is bounded by the threads that can still be joined, not by t... | ✅ |
| 1610 | `thread_join_handles.obs` | Other | SKIP_ALLOWED: runtime.process.handles is not available here | ✅ |
| 1611 | `thread_raise_exit.obs` | Other | Threads that caught an error end while Main returns An Error a thread raises (or the one GetLastE... | ✅ |
| 1612 | `thread_restart_join.obs` | Other | A Thread started again on the same object is joined, and its fault reported, whatever a Join of t... | ✅ |
| 1613 | `thread_restart_unjoined.obs` | Other | A Thread object started again after its earlier run has ended, without a Join in between, does no... | ✅ |
| 1614 | `time_strings_code_points.obs` | Other | Regression: Date strings (#1179, library half) and code points above U+FFFF (#1185). - Date->GetT... | ✅ |
| 1615 | `time_thread_safe.obs` | Other | Dates and file times read from several threads at once. Eight threads each move the same date (1... | ✅ |
| 1616 | `time_timer_wall_clock.obs` | Other | System.Time.Timer measures wall-clock time on every platform. The VM implemented the timer traps... | ✅ |
| 1617 | `tls_accept_deadline.obs` | Other | SetDeadline holds on an accepted TLS connection TCPSecureSocket->SetDeadline(ms) stores the deadl... | ✅ |
| 1618 | `tls_accept_recv_timeout.obs` | Other | A read on an accepted TLS connection does not wait for a silent peer for good A connection accept... | ✅ |
| 1619 | `tls_byte_read_eof.obs` | Other | A Byte[] read of a TLS socket at the end of the stream returns 0 and stores nothing. Driven by ru... | ✅ |
| 1620 | `tls_byte_read_partial.obs` | Other | A TLS Byte[] read that ends early returns the bytes it has, as a TCP read does TCPSecureSocket->R... | ✅ |
| 1621 | `tls_client_recv_timeout.obs` | Other | A TLS client socket times out on a peer that goes quiet; it does not block forever A plain TCP cl... | ✅ |
| 1622 | `tls_close_races.obs` | Other | Closing a TLS server or a TLS socket while other threads are using it A TLS server object and a T... | ✅ |
| 1623 | `tls_concurrent_connections.obs` | Other | TLS connections made at the same time, from several threads, all work A TLS server gives each con... | ✅ |
| 1624 | `tls_connect_gc_park.obs` | Other | TLS and HTTP/2 connects must park for garbage collection A stop-the-world collection waits until... | ✅ |
| 1625 | `tls_connection_cap.obs` | Other | tls connection cap | ✅ |
| 1626 | `tls_errors_and_verify.obs` | Other | TLS failures are reported, and verification cannot be switched off per socket TCPSecureSocket->Ge... | ✅ |
| 1627 | `tls_ip_san.obs` | Other | A client connecting by IP address verifies a certificate that names it A certificate names an IP... | ✅ |
| 1628 | `tls_listen_close_race.obs` | Other | Closing a TLS or DTLS server while another thread is inside its Listen(). Driven by run_vm_flag_t... | ✅ |
| 1629 | `tls_read_order.obs` | Other | Two threads reading one TLS socket get its bytes in the order they were sent. Driven by run_vm_fl... | ✅ |
| 1630 | `tls_select_before_handshake.obs` | Other | Select(false) on an accepted TLS connection does not make the handshake An accepted TLS connectio... | ✅ |
| 1631 | `tls_select_read.obs` | Other | Select on a TLS socket while another thread is reading it. Driven by run_vm_flag_tests.py (check_... | ✅ |
| 1632 | `tls_select_records.obs` | Other | Select(false) on a TLS socket answers for what a read would return, not for bytes on the socket T... | ✅ |
| 1633 | `tls_server_cert_names.obs` | Other | TCPSecureSocketServer->GetIssuer and GetSubject report the server's own certificate The socket an... | ✅ |
| 1634 | `tls_stalled_handshake.obs` | Other | tls stalled handshake | ✅ |
| 1635 | `tls_verify_test.obs` | Other | TLS certificate verification must REFUSE. https_persistence_test proves the happy path (a pinned... | ✅ |
| 1636 | `tls_write_byte_result.obs` | Other | TCPSecureSocket->WriteByte and DTLSSocket->WriteByte say whether they wrote Both are documented "... | ✅ |
| 1637 | `trap_args_leave_stack.obs` | Other | A trap consumes the stack words its bytecode declares (#1457). A TRAP or TRAP_RTRN instruction na... | ✅ |
| 1638 | `trap_array_barrier_test.obs` | Other | SKIP_ALLOWED: could not list the working directory A String[] returned by a VM trap must survive... | ✅ |
| 1639 | `trap_array_mt_barrier_test.obs` | Other | SKIP_ALLOWED: could not list the working directory A trap-returned array must survive ANOTHER THR... | ✅ |
| 1640 | `try_blocks.obs` | Exceptions | try / on / finally blocks (#1247, phases 2 and 3; docs/ERROR_HANDLING_DESIGN.md). try { ... } on(... | ✅ |
| 1641 | `try_chain_inline_compare.obs` | Exceptions | A recovered '?->' value compares the same way inline as it does through a local. 1067. The chain... | ✅ |
| 1642 | `try_otherwise.obs` | Exceptions | Try/Otherwise Error Handling Test Tests the Try() and Otherwise() intrinsic methods for error han... | ✅ |
| 1643 | `try_recovers_bounds_mid_args.obs` | Exceptions | Regression: a recovered array-bounds error corrupted the operand stack when the caller had alread... | ✅ |
| 1644 | `try_recovers_cast.obs` | Exceptions | Try() -- and '?->', which is Try() on the chain -- recovers from an invalid object cast, whether... | ✅ |
| 1645 | `try_recovers_depth.obs` | Exceptions | Try() -- and '?->', which is Try() on the chain -- recovers from a full call stack, as it does fr... | ✅ |
| 1646 | `try_recovers_jit_call.obs` | Exceptions | Try() -- and '?->', which is Try() on the chain -- recovers when a COMPILED method calls a COMPIL... | ✅ |
| 1647 | `try_recovery_stack_balance.obs` | Exceptions | Regression: `?->` recovery left the operand stack unbalanced, and `?->` after a call result or a... | ✅ |
| 1648 | `type_test_binding.obs` | Other | The binding type test: `if(value is Type name) { ... }` runs the block when the value is a `Type`... | ✅ |
| 1649 | `typeof_nil_is_false.obs` | Other | `value->TypeOf(Type)` on a Nil value is false, in the interpreter and under the JIT alike. The in... | ✅ |
| 1650 | `udp_close_under_read.obs` | Other | Closing a UDP socket ends a read another thread has in flight, and frees nothing under it Close()... | ✅ |
| 1651 | `udp_departed_client.obs` | Other | A UDP server outlives a departed client; a client hears its peer's refusal A reply to a client th... | ✅ |
| 1652 | `udp_failover.obs` | Other | A UDP client tries each address its name resolves to UDPSocket->New used the first address a name... | ✅ |
| 1653 | `udp_fallback_close.obs` | Other | Closing a UDP client that is moving to its next address ends every call in flight A UDPSocket mad... | ✅ |
| 1654 | `udp_host_names.obs` | Other | A UDP socket takes a host name or an IPv6 address, and a UDP server hears both UDPSocket->New(add... | ✅ |
| 1655 | `udp_long_line.obs` | Other | ReadLine on a UDP socket takes a datagram longer than 8191 bytes whole The VM received a ReadLine... | ✅ |
| 1656 | `udp_short_read.obs` | Other | A UDP read into a buffer smaller than the datagram It returns the bytes that fit and drops the re... | ✅ |
| 1657 | `unary_minus_operand_only.obs` | Other | A unary '-' before a parenthesis negates the parenthesis, not what follows it. `-(2) + x` with x... | ✅ |
| 1658 | `unary_minus_parenthesised.obs` | Other | Regression: unary minus on a parenthesised operand (#1099). `-(x)`, `-(F())` and `-(3 + 4)` repor... | ✅ |
| 1659 | `unsigned_literals.obs` | Other | Unsigned integer literals: the 'u'/'U' suffix, and hex/binary read as bit patterns. The suffix ch... | ✅ |
| 1660 | `unsigned_ops.obs` | Other | The '>>>' operator and the unsigned helpers on Int. Objeck stores every integer in a signed 64-bi... | ✅ |
| 1661 | `url_encode_utf8.obs` | Other | url encode utf8 | ✅ |
| 1662 | `using_block.obs` | Other | using(w := E) { ... } (docs/design/USING_BLOCK.md): w->Close() runs when the body ends and before... | ✅ |
| 1663 | `using_block_errors.obs` | Other | using(w := E) { ... } is exception safe (docs/design/USING_BLOCK.md): when an error unwinds past... | ✅ |
| 1664 | `using_block_reassign.obs` | Other | using(w := E) { ... } closes the value E gave (docs/design/USING_BLOCK.md), whatever the body doe... | ✅ |
| 1665 | `utf8_invalid_bytes_substituted.obs` | Other | Bytes that are not UTF-8 become U+FFFD, and the text around them is kept, on every system Text is... | ✅ |
| 1666 | `utf8_prefix_test.obs` | Other | TIMEOUT: 300 What a wait of ours may leave unjudged at the end of a body it cut (gate 69): a trai... | ✅ |
| 1667 | `value_conversion_test.obs` | Other | What is done with a value before a call on it: a check of its class, a cast, a conversion to text... | ✅ |
| 1668 | `variable_named_like_class_test.obs` | Other | A variable that has the name of a class (docs/FEATURES.md, "A variable with the name of a class")... | ✅ |
| 1669 | `verifier_andor_slot_closure.obs` | Other | Load-time verifier false refusal: the and/or slot reused for a closure and a literal. The compile... | ✅ |
| 1670 | `verifier_nil_coalesce_own_default.obs` | Other | Load-time verifier false refusal: `found := F(x) ?? found;` in a function. A function has no inst... | ✅ |
| 1671 | `virtual_dispatch_threads.obs` | Other | Virtual calls from several threads at once resolve to the right override. A class caches the over... | ✅ |
| 1672 | `virtual_first_call_threads.obs` | Other | Threads making the first virtual calls on a class at the same moment A class keeps, per virtual d... | ✅ |
| 1673 | `vm_call_depth_limit.obs` | Other | Fixture for run_vm_flag_tests.py section 16 (--call-depth and OBJECK_CALL_DEPTH). With arguments,... | ✅ |
| 1674 | `vm_callback_depth.obs` | Other | A call back into Objeck from inside the VM's C++ runs on the thread's own call stack, bounded lik... | ✅ |
| 1675 | `vm_error_exit.obs` | Other (neg) | A program that dies inside the VM must leave obr with a non-zero exit status. Execute (core/vm/vm... | ✅ |
| 1676 | `vm_error_exit_with_threads.obs` | Other (neg) | A C++ exception that leaves the MAIN thread's interpreter while other threads are running must en... | ✅ |
| 1677 | `vm_exit_flush.obs` | Other | Output printed just before the VM ends the process must reach the reader. Driven by run_vm_flag_t... | ✅ |
| 1678 | `vm_gc_verify_inject.obs` | Other | Fixture for the heap verifier (OBJECK_GC_VERIFY, core/vm/arch/memory_verify.cpp). On its own it i... | ✅ |
| 1679 | `vm_jit_equiv.obs` | Other | The interpreter and the JIT must agree. This program is run twice by run_vm_flag_tests.py -- once... | ✅ |
| 1680 | `vm_lib_path_native.obs` | Other | Fixture for run_vm_flag_tests.py: --lib-path must reach the VM's native-library loader. SHA256 is... | ✅ |
| 1681 | `vm_locale_wide.obs` | Other | Fixture for run_vm_flag_tests.py: obr must run, and write wide characters as UTF-8, under a local... | ✅ |
| 1682 | `vm_parse_ranges.obs` | Other | A float-formatting precision that is not an int is refused where it is set, with an error a ?-> h... | ✅ |
| 1683 | `vm_set_locale_refused.obs` | Other | Runtime->SetLocale with a name the system cannot supply. The VM switched the C library's locale a... | ✅ |
| 1684 | `vm_set_property_first.obs` | Other | A program whose first property access is a set still gets the runtime's own properties. The runti... | ✅ |
| 1685 | `vm_set_property_overwrite.obs` | Other | A runtime property set twice reads back the second value. StackProgram::SetProperty stored with s... | ✅ |
| 1686 | `vm_thread_error_exit.obs` | Other (neg) | A C++ exception that escapes the interpreter on a SPAWNED thread must end the program the way one... | ✅ |
| 1687 | `vm_thread_fault_modes.obs` | Other | Fixture for run_vm_flag_tests.py (check_thread_fault_isolation): what an error nothing catches do... | ✅ |
| 1688 | `vm_thread_stack_pages.obs` | Other | Fixture for run_vm_flag_tests.py section 19: transparent huge pages stay off the stacks of the th... | ✅ |
| 1689 | `vm_trace_fn_param_format.obs` | Other (neg) | The stack trace names each method the way its source declares it, including function-typed parame... | ✅ |
| 1690 | `vm_unicode_args_env.obs` | Other | Fixture for run_vm_flag_tests.py (section 14): arguments, environment variables and command outpu... | ✅ |
| 1691 | `vm_write_char_buffer.obs` | Other | Console->WriteBuffer(Char[]) wrote the buffer twice-encoded, and ignored num. The trap (STD_OUT_C... | ✅ |
| 1692 | `web_downloader_groups.obs` | Other | WebDownloader->Download fetches every URL it is given, however many groups it needs. The download... | ✅ |
| 1693 | `web_server_test.obs` | Other | Web.Server end-to-end coverage. Every method on Web.Server.Request and Response used to call a na... | ✅ |
| 1694 | `websocket_fragments.obs` | Networking | Messages a WebSocket server sends in fragments (RFC 6455 section 5.4), read by WebSocket and by S... | ✅ |
| 1695 | `websocket_handshake.obs` | Networking | The WebSocket client checks the reply to its opening handshake (RFC 6455 section 4.1) and the fra... | ✅ |
| 1696 | `websocket_secure_frames.obs` | Networking | SecureWebSocket (wss) against a scripted TLS server on loopback: the checks of websocket_handshak... | ✅ |
| 1697 | `websocket_test.obs` | Networking | websocket test | ✅ |
| 1698 | `websocket_url_targets.obs` | Networking | What WebSocket and SecureWebSocket ask a server for, read by scripted servers on loopback that an... | ✅ |
| 1699 | `write_string_nul.obs` | Other | WriteString writes the whole string, NULs included Every WriteString handed the VM the characters... | ✅ |
| 1700 | `written_cast_before_conversion.obs` | Other | A cast written on a value is checked whatever conversion follows it. A value has one class to be... | ✅ |
| 1701 | `written_cast_before_promotion.obs` | Other | A cast written on a number is made before a conversion of it to another numeric type. A value has... | ✅ |
| 1702 | `written_type_overload_choice.obs` | Other | A type written after a call chooses among the overloads that could take it. - 'Pick(1)<Cat>' is n... | ✅ |
| 1703 | `xml_attribute_order.obs` | XML | XmlElement serializes its attributes in the order they were added, and a parsed element keeps doc... | ✅ |
| 1704 | `xml_build_ops.obs` | XML | xml build ops | ✅ |
| 1705 | `xml_encoding_ops.obs` | XML | Unit tests for the 2026-06 Data.XML improvements: truncated/garbage input is rejected (previously... | ✅ |
| 1706 | `xml_parse_ops.obs` | XML | xml parse ops | ✅ |
| 1707 | `xml_path_position.obs` | XML | Data.XML: in a FindElements path, '[n]' is the n-th match (1-based), as in XPath. The defect: the... | ✅ |
| 1708 | `xml_self_closing_root.obs` | XML | Data.XML: a document whose root element is self-closing parses, and its attributes read. The defe... | ✅ |

## Debugger Tests (`run_debugger_tests.sh`)

| # | Test | What it validates |
|---|------|-------------------|
| 1 | `help` | Help command displays all commands |
| 2 | `breakpoints` | Set, list, and delete breakpoints |
| 3 | `run_break` | Run program and hit breakpoint |
| 4 | `print_vars` | Print Int, array, and object variables |
| 5 | `step_into` | Step into method calls |
| 6 | `step_over` | Step over method calls |
| 7 | `stack_trace` | Call stack display |
| 8 | `list_source` | Source code listing |
| 9 | `memory` | Memory allocation stats |
| 10 | `info` | Program/class information |
| 11 | `print_self` | Print `@self` and instance variables |
| 12 | `step_out` | Step out of method (jump) |
| 13 | `full_run` | Full program execution without breakpoints |
| 14 | `clear_breaks` | Clear all breakpoints |

The DAP (Debug Adapter Protocol) tests run separately via `run_dap_tests.sh`.

## Running the Suite

```
cd programs/regression
./run_regression.sh x64            # or arm64; run_regression.cmd on Windows
TEST_TIMEOUT=120 ./run_regression.sh x64   # per-test wall-clock cap (seconds)
```

The runner compiles and runs every `*.obs`, reports a `PASS`/`FAIL` per test, and
prints a final `Results: N passed, M failed` summary (and a GitHub Actions step
summary in CI). Network-dependent tests (`api_*`, `oauth_*`, `mcp_*`) may be
skipped or quarantined in CI when the target service is unavailable.
