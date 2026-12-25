# Streaming JSON demo

A program for `Data.JSON.Stream.StreamParser`, which reads a document token by token so that a large file need not fit in memory. Read [docs/libraries/json_stream.md](../../../docs/libraries/json_stream.md) first; for the ordinary tree parser see [docs/libraries/json.md](../../../docs/libraries/json.md).

```text
obc -src stream_example.obs -lib json_stream
obr stream_example.obe sample.json
```

| File | What it is for |
|---|---|
| [`stream_example.obs`](stream_example.obs) | print every token of a JSON file with its depth and value |
| `sample.json` | an input file |
