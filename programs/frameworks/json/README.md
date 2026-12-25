# Streaming JSON demos

Programs for `Data.JSON.Stream.StreamParser`, which reads a document token by token so that a large file need not fit in memory. Read [docs/libraries/json_stream.md](../../../docs/libraries/json_stream.md) first; for the ordinary tree parser see [docs/libraries/json.md](../../../docs/libraries/json.md).

```text
obc -src stream_example.obs -lib json_stream
obr stream_example.obe sample.json
```

| File | What it is for | Status |
|---|---|---|
| [`stream_example.obs`](stream_example.obs) | print every token of a JSON file with its depth and value | compiles; start here |
| [`test1.obs`](test1.obs) | print the length of each line of a file | compiles |
| [`test0.obs`](test0.obs) | an early `StreamParser` experiment | **does not compile**: the constructor it uses has changed |
| `sample.json`, `tests/` | input files | |
| `test.cmd` | an old build script that refers to files and folders that are gone | do not use |
