# Model downloads (Hugging Face Hub)

**In plain words:** Hugging Face is a web site where people share trained models. This downloads one for you. New to Objeck? [Start here](../GETTING_STARTED.md).

Fetch a model from Hugging Face by name, as `from_pretrained` does in Python, with no Python. Files are checked against the Hub's hashes, kept in a cache, and used from there on later runs, also with no network.

| | |
|---|---|
| `use` | `System.AI.Hub` |
| Compile with | `-lib gen_collect,cipher,json,net,ai_hub` |
| Needs | network access the first time; `HF_TOKEN` only for gated or private models |

## Example

Fetch one file of a model. The program is [`ai_hub.obs`](../../programs/examples/libraries/ai_hub.obs):

```ruby
use System.AI.Hub;
use System.IO.Filesystem;

class Fetch {
  function : Main(args : String[]) ~ Nil {
    # a repository and one file in it, from the command line or a default
    repo := "Xenova/distilbert-base-uncased-finetuned-sst-2-english";
    file := "config.json";
    if(args->Size() > 1) {
      repo := args[0];
      file := args[1];
    };

    # the client keeps a cache, so a file is downloaded once
    hub := HubClient->New();
    path := hub->Download(repo, file);
    if(path = Nil) {
      # no network, no such file, a gated model: the reason is here
      "not fetched: {$(hub->GetError())}"->PrintLine();
      return;
    };

    # the path of the file in the cache, ready to open like any other
    "{$file}: {$(File->Size(path))} bytes"->PrintLine();
    # the commit it came from, and how many files had to be downloaded
    "commit {$(hub->GetCommit())}, downloaded: {$(hub->GetDownloadCount())}"->PrintLine();
  }
}
```

```text
$ obc -src ai_hub.obs -lib gen_collect,cipher,json,net,ai_hub
$ obr ai_hub.obe
```

No output is shown: the program downloads from huggingface.co, and it was checked here against a local stand-in only. It prints the file's size, the commit it came from and the number of files downloaded, which is 0 on the second run.

How it works:

- `Download` asks which commit `main` is at, then fetches the file from that commit. The cache's record of `main` moves only when the files are all there. It is written under a lock that holds across processes, and only if the Hub still names that commit, so a call that finishes late does not move it back. A call fails if it has to move the record and cannot take the lock, for example on a cache it cannot write. A lock left by a process that has ended is taken over at once. A holder on this machine and system that is still running is never taken over, however old its lock: after a minute (`SetLockWait`) the call fails with an error naming the lock file, which you delete if no program is using the cache. A program that could not release its own lock (no room for the file) releases it on its next call for that repository. One lock serves all of a repository's revisions. Only an owner that cannot be checked (another machine or system, or an unreadable file) loses its lock to age, after ten minutes. What remains: such an owner, stalled for over ten minutes while writing, can still put an older commit over a newer one; machines or containers with the same host name that share a cache are taken for one; a dead holder whose process id was given to another program looks alive until the file is deleted; on Linux, where `/proc` cannot be read, so does one that has ended and has not been collected by its parent; and Python's `huggingface_hub` does not take this lock.
- A file already in the cache is not fetched again. The cache is `.objeck/hub` in your home folder, or `OBJECK_HUB_CACHE`.
- A downloaded file that does not match the Hub's size or hash is deleted, and the call returns `Nil`. So does a file the Hub gives no hash for: it is not downloaded, and the error names it.
- Each check is recorded in the cache, with the file's size and modification time. A cached file is checked again when either changes, once more after a download (file times have whole seconds), and on every call if its time cannot be read. A change that keeps both is not noticed. A rejected file is not deleted; if the cache cannot record the rejection, offline use cannot tell. Before a call returns, and right before the record of `main` is written, every file is looked at again: a file that changed during the call fails it, and one with no usable record leaves `main` where it is.
- A cached file that fails its check is not used. It is replaced when the new one has downloaded whole.
- The token is sent over `https://` only. To send it to an `http://` endpoint, set `OBJECK_TLS_INSECURE_ALLOW_API_KEYS` to `1`; no other value does.
- The cache folder is trusted: these checks guard against damaged and partial downloads, not against another program writing into it.
- After an online download each snapshot gets a manifest of its files' sizes and SHA-256, which [`ModelCache`](local_models.md#the-model-cache) uses to list, verify and remove it. `GetLicense` gives the licence the Hub reported and `IsFromCache` says whether the Hub was asked. To pin a project's models to a commit, use [`ModelStore`](local_models.md#the-lock-file).

## Fetch a whole model folder

```ruby
use System.AI.Hub;

class Snapshot {
  function : Main(args : String[]) ~ Nil {
    hub := HubClient->New();

    # fetch several files of one model into one folder
    files := ["config.json", "tokenizer.json", "tokenizer_config.json", "onnx/model.onnx"];
    folder := hub->Snapshot("Xenova/distilbert-base-uncased-finetuned-sst-2-english", files);
    if(folder = Nil) {
      "not fetched: {$(hub->GetError())}"->PrintLine();
      return;
    };
    # the folder is what TextClassifier and the other pipelines open
    folder->PrintLine();
  }
}
```

```text
$ obc -src snapshot.obs -lib gen_collect,cipher,json,net,ai_hub
```

Model files can be large, so check their sizes on the model's page first. The folder that `Snapshot` returns opens like any model folder.

## Work without a network

```ruby
use System.AI.Hub;

class Offline {
  function : Main(args : String[]) ~ Nil {
    hub := HubClient->New();
    # no network at all: use only what is already cached
    hub->SetOffline(true);

    path := hub->Download("test-org/not-downloaded", "config.json");
    if(path = Nil) {
      "not in the cache: {$(hub->GetError())}"->PrintLine();
      return;
    };
    path->PrintLine();
  }
}
```

```text
$ obc -src offline.obs -lib gen_collect,cipher,json,net,ai_hub
$ obr offline.obe
not in the cache: offline: the cache has no complete snapshot of 'test-org/not-downloaded' at 'main' for these files; download them online first (https://huggingface.co/test-org/not-downloaded/tree/main)
```

Setting `OBJECK_HUB_OFFLINE=1` or `HF_HUB_OFFLINE=1` does the same without a code change. Offline, or when the Hub cannot be reached, files that Python's `huggingface_hub` already cached are used too, if they can be checked.

Offline use takes only a file it can check:

| The file was cached by | Offline |
|---|---|
| this release, online | used |
| `huggingface_hub`, as symbolic links (Linux, macOS, Windows developer mode) | used: the content is checked against the blob's name, which is its hash. A link is taken only if it is a relative path into the repository's own `blobs` folder, with no link or junction on the way |
| `huggingface_hub`, as plain files (Windows without developer mode) | refused: an online run downloads it into this cache |
| an earlier release of `HubClient` | refused until one online run |

For an earlier release's file, the online run hashes it where it is against the Hub's hash and does not download it again if it matches.

## Main classes

| Class | What you do with it |
|---|---|
| `HubClient` | `Download` one file or `Snapshot` several; `SetToken`, `SetOffline`, `SetEndpoint` (a mirror), `SetLockWait`; `GetCommit`, `GetDownloadCount`, `GetLicense`, `IsFromCache`, `GetCacheDir`, `GetError` |

## More

- [AI guide: models from the Hugging Face Hub](../AI.md#models-from-the-hugging-face-hub)
- [Local models and model management](local_models.md)
- [Which models the bindings expect](../MODELS.md)
- [API reference: `HubClient`](https://www.objeck.org/api/latest/system.ai.hub-hubclient.html)
- Source: [`ai_hub.obs`](../../core/compiler/lib_src/ai_hub.obs)
