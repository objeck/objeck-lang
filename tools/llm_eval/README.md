# llm_eval

Measure how well a language model writes Objeck. The harness gives the model 40 small programming tasks, compiles and runs what it writes, checks the result against the expected output, and writes a report. Use it to compare two models, or to see whether a primer or a change to the language helps.

It is a research tool that is compiled from source. It is not a shipped library.

## What is here

| Path | What it is |
|---|---|
| `tasks/*.task` | the 40 tasks: a prompt, the expected output and a reference solution |
| `llm_eval.obs` | the harness library (`System.LLM.Eval`) |
| `eval.obs` | runs the tasks against one model and writes the report |
| `compare.obs` | compares the results of two runs |
| `adapter_*.obs` | one per way of reaching a model: `anthropic`, `openai`, `gemini`, `ollama`, `command` |
| `verify_references.obs` | checks that every task's own solution passes |
| `tests/`, `run_tests.py` | tests of the harness |

## Try it without a key

Run these from this folder, with an Objeck release on your path.

Check that all 40 reference solutions pass:

```text
$ obc -src llm_eval.obs,verify_references.obs -lib ml,csv,json,gen_collect -dest verify_references.obe
$ obr verify_references.obe
40 of 40 reference solutions pass
```

The output above is its last line. To list the tasks:

```text
$ obc -src llm_eval.obs,eval.obs,adapter_command.obs -lib ml,csv,json,gen_collect -dest eval_command.obe
$ obr eval_command.obe --list
```

## Evaluate a model

Pick an adapter and compile it in:

| Model | Adapter and extra libraries | Needs |
|---|---|---|
| Claude | `adapter_anthropic.obs`, `net,cipher,misc,ai_api,llm_util,regex` | `ANTHROPIC_API_KEY` |
| OpenAI | `adapter_openai.obs`, `net,cipher,misc,ai_api,llm_util,regex` | `OPENAI_API_KEY` |
| Gemini | `adapter_gemini.obs`, `net,cipher,misc,ai_api,llm_util,regex` | `GOOGLE_API_KEY` or `GEMINI_API_KEY` |
| Ollama | `adapter_ollama.obs`, `net,cipher,misc,ai_api,llm_util,regex` | a local server |
| Anything else | `adapter_command.obs`, none | a command that reads the prompt and prints the answer |

For example, a local model:

```text
$ obc -src llm_eval.obs,eval.obs,adapter_ollama.obs -lib ml,csv,json,gen_collect,net,cipher,misc,ai_api,llm_util,regex -dest eval_ollama.obe
$ obr eval_ollama.obe --model llama3.2 --n 5 --k 1,5
```

`--model` names the model. With `adapter_command.obs`, give `--command "your command"` in its place. The run compiles and executes the code the model writes, so use a machine or container you are willing to let it run on.

| Option | What it does |
|---|---|
| `--n N` | attempts per task (default 1) |
| `--k 1,5` | which pass@k figures to report; needs `--n` at least k |
| `--ids a,b`, `--categories x,y` | run only some tasks |
| `--out PREFIX` | where to write the report (`.md`) and the results (`PREFIX_results.json`) |
| `--system-file FILE` | replace the system prompt, for example with a language primer |
| `--keep-files` | keep the programs the model wrote |

The header of [`eval.obs`](eval.obs) lists every option and the build line for each adapter.

## Compare two runs

```text
$ obc -src llm_eval.obs,compare.obs -lib ml,csv,json,gen_collect -dest compare.obe
$ obr compare.obe a_results.json b_results.json
```

The difference is B minus A, so a positive number means the second run did better. A paired bootstrap says whether the difference is more than chance.

## Test the harness

```text
$ python3 run_tests.py <release bin folder>
```
