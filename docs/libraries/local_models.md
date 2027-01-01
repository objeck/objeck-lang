# Local models and model management

**In plain words:** run trained models on your own computer, chat with them or have them continue a text, name what is in a picture, find objects, faces and poses in it and say what each pixel is part of, write down what is said in a recording, turn text into the tokens and chat prompts they expect, and write down exactly which model files your project uses, so that every machine gets the same ones. New to Objeck? [Start here](../GETTING_STARTED.md).

Several things live here. `TextGenerator` runs a text model from its folder. The vision classes classify and segment pictures and find objects, faces and poses. `SpeechRecognizer` transcribes speech and `VoiceSynthesizer` speaks. The task classes turn a BERT-family ONNX model into text embeddings or a text classifier. A model folder's own tokenizer and chat template are run as the model was trained with them. Model management pins a project's models in a lock file and lists, verifies and removes what the model cache holds.

| | |
|---|---|
| `use` | `API.LocalModels` |
| Compile with | `-lib "@local_models"` |
| Needs | network access to fetch a model the first time; ONNX Runtime to run one (not for tokenizers or chat templates); OpenCV for pictures |

`@local_models` names `local_models` and everything it links: `gen_collect`, `models`, `onnx`, `opencv`, `cipher`, `json`, `net`, `nlp` and `ai_hub`.

## Example

Lock a model the first time, fetch it afterwards, and check the cache. The program is [`model_store.obs`](../../programs/examples/libraries/model_store.obs); its core is:

```ruby
use API.LocalModels;

class Models {
  function : Main(args : String[]) ~ Nil {
    store := ModelStore->New("models.lock.json");
    repo := "Xenova/distilbert-base-uncased-finetuned-sst-2-english";

    folder : String;
    if(store->GetCommit("sentiment") = Nil) {
      # the first time: resolve, download, and write the lock file
      folder := store->Add("sentiment", repo, ["config.json", "tokenizer.json", "tokenizer_config.json", "onnx/model.onnx"]);
    }
    else {
      # afterwards: exactly the locked files, or an error
      folder := store->Fetch("sentiment");
    };

    if(folder = Nil) {
      store->GetError()->PrintLine();
      return;
    };
    folder->PrintLine();

    cache := ModelCache->New();
    models := cache->List();
    each(model in models) {
      model->ToString()->PrintLine();
    };
  }
}
```

```text
$ obc -src model_store.obs -lib "@local_models"
$ obr model_store.obe
```

No output is shown: the program downloads from huggingface.co, and it was checked here against a local stand-in only.

## The lock file

Commit it to the project. No model bytes go in the repository.

```json
{
  "version": 1,
  "models": {
    "chat": {
      "repo": "microsoft/Phi-3-mini-4k-instruct-onnx",
      "revision": "main",
      "commit": "<40 hex digits>",
      "license": "mit",
      "variants": {
        "dml": {
          "root": "directml/directml-int4-awq-block-128",
          "files": [ { "path": "model.onnx", "size": 0, "sha256": "<64 hex digits>" } ]
        }
      }
    },
    "faces": { "folder": "models/buffalo_l", "description": "faces.model.json" }
  }
}
```

Writers of one lock file take turns through a folder beside it, `models.lock.json.writers`, so two jobs with different caches cannot lose each other's entries. It has its own `.gitignore`.

A model is a Hub repository at a commit, with a variant for each execution provider the project runs on, or a local folder. `root` is the folder of the repository a variant's files are in, and each `path` is relative to it. `folder` and `description` are relative to the lock file's own folder. A `description` may be given for a Hub model too; `GetDescription` returns its path after `Fetch`. You write `folder` and `description` by hand.

| Call | What it does |
|---|---|
| `Add(name, repo, files)` | locks a model at `main` as the `cpu` variant, from files at the repository's root |
| `Add(name, repo, revision, provider, root, files)` | the same, with every choice; a second provider's variant is taken at the locked commit |
| `Fetch(name)`, `Fetch(name, provider)` | returns the folder of the locked files; the provider's variant, else `cpu` |
| `Update(name)` | moves a model to the commit its revision is at now, all variants or none |
| `GetNames`, `GetCommit`, `GetLicense` | what the lock file says |

- **Name every file.** `Add` downloads the files you list, the graph and its external weights (`model.onnx.data`) included, and computes each one's SHA-256 itself.
- **A file that differs is refused.** `Fetch` checks each locked file's size and SHA-256, wherever it came from, a mirror included. A locked file without a hash, or without a size, is refused. A download that differs from the lock file is not kept, and replaces nothing.
- **Only locked files.** `Fetch`, `Add` and `Update` fail when the folder they would hand out holds something the task classes open that the lock file does not hold as it is: any graph (`.onnx`, `.ort`, `.onnx.data`), the files of any other name that an ONNX graph in the folder keeps its weights in (`weights.bin`, say: the graph's external-data entries say where, and each such file must be there and locked; a file the graph merely mentions in a comment is not one), and the settings the classes read: `config.json`, `generation_config.json`, `genai_config.json`, `preprocessor_config.json`, `processor_config.json`, `tokenizer.json`, `vocab.txt`, `tokenizer_config.json`, `special_tokens_map.json`, `chat_template.jinja`, `chat_template.json` and `objeck_model.json`, with the labels and the graph it names; a graph that `objeck_model.json` or `genai_config.json` names under another ending; and a speech model's voices, `voices/voices.jsonl` and every `voices/*.bin`. So name those in the lock along with the graph. To add a file to a variant already locked, delete the variant from the lock file and `Add` it again with the file in its list. A file is taken to be named when the last part of its path is written anywhere in a graph, whatever the case of its letters, so a file a graph only mentions is held to the lock too. Other files are not looked at, and a local folder is not checked. Weights that a graph keeps outside the variant's folder are not looked for.
- **Variants that share a folder.** `Add` refuses a second variant whose `model.onnx` or `tokenizer.json` would be read in place of the first's. Give each variant its own `root`, or lock the second under a name of its own.
- **Only `Update` moves a commit.** `Fetch` never asks what `main` is at.
- **A damaged lock file is refused and never written over.** A missing one is an empty store: `Add` creates it.
- **Licences are recorded and shown, not enforced.** Nothing is accepted on your behalf: a gated repository still needs your own acceptance and `HF_TOKEN`.

`Fetch` hashes every locked file each time, which takes a few seconds for a model of several gigabytes. Keep the folder it returns; do not call it for each request.

To choose the variant for the machine:

```ruby
folder := store->Fetch("chat", API.Onnx.OnnxRuntime->GetDefaultProvider());
```

## Work without a network

A cache that already holds the locked files is used without a request. For a machine with no network, run `Fetch` on a connected one, copy the cache folder and the lock file, and set `OBJECK_HUB_OFFLINE=1`. `Add` and `Update` need the Hub.

The cache folder, the token, a mirror and offline mode are [`HubClient`](ai_hub.md)'s, from the same environment variables. To set them in the program, pass your own client: `ModelStore->New("models.lock.json", hub)`.

## The model cache

```ruby
cache := ModelCache->New();
models := cache->List();
each(model in models) {
  model->ToString()->PrintLine();     # repository, commit, bytes, licence
  if(<>cache->Verify(model->GetRepo(), model->GetCommit())) {
    cache->GetError()->PrintLine();   # what is missing, changed or added
  };
};
cache->Remove("test-org/model", "0123456789012345678901234567890123456789");
```

Each snapshot the cache downloads gets a manifest: every file's size and SHA-256.

- `Verify` hashes the snapshot again and compares it with the manifest.
- A snapshot cached by an earlier release has no manifest. It is listed as `(unverified)`, and is not removed, until it is fetched again or matched against a lock file.
- `Remove` deletes a snapshot's files, its manifest and any ref that names it. It removes nothing while Windows has a file of the snapshot open, or when the snapshot holds a file or a folder link that the manifest does not list (the reason names them; an interrupted download can leave a `.download` file), when the repository's folders are reached through a link, or when the snapshot is also in Python's `huggingface_hub` cache.
- The cache folder is trusted: these checks find damaged and partial files, not a program that rewrites both a file and its manifest.

## Embeddings and classification

```ruby
use API.LocalModels;

# the folder a Fetch returned, holding model.onnx, a tokenizer and config.json
classifier := TextClassifier->New(folder);
if(classifier->IsOpen()) {
  each(p in classifier->Classify(["a fine film"])) {
    p->GetLabel()->PrintLine();
    p->GetScore()->PrintLine();
  };
  classifier->Close();
};
```

`BertEmbedder` gives one vector per text. The [AI guide](../AI.md#bert-tokens-and-sentence-embeddings) covers both.

Both classes were in the library `nlp_onnx`, under `System.NLP.Onnx`, before 2026.12.1. In such a program change `use System.NLP.Onnx;` to `use API.LocalModels;` and compile with `-lib "@local_models"`.

## Pictures: classification, detection and faces

Each class opens a model folder, reads from it what the model takes and takes the bytes of an image file (JPEG, PNG and the others OpenCV reads). A photograph's EXIF orientation is applied first, so the model sees it upright, and boxes and landmarks are in that upright picture's pixels.

| Class | Gives | Models it was checked with |
|---|---|---|
| `ImageClassifier` | the likeliest labels of a picture | ResNet-34 (ONNX Model Zoo), ResNet-50, DeiT-tiny, MobileViT-small |
| `ImageEmbedder` | a picture as numbers, near those of pictures like it | DINOv2-small |
| `ObjectDetector` | boxes around objects, with labels and scores | YOLO11n (Ultralytics export) |
| `FaceDetector` | boxes around faces, with five landmarks | SCRFD `det_10g` (InsightFace `buffalo_l`) |
| `FaceEmbedder` | a face as numbers, near those of the same person | ArcFace `w600k_r50` (InsightFace `buffalo_l`) |

```ruby
use API.LocalModels, System.IO.Filesystem;

bytes := FileReader->ReadBinaryFile("street.jpg");

classifier := ImageClassifier->New("models/resnet-50");
if(classifier->IsOpen()) {
  each(hit in classifier->Classify(bytes, 5)) {
    hit->ToString()->PrintLine();       # label and score
  };
}
else {
  classifier->GetError()->ErrorLine();
};
classifier->Close();

detector := ObjectDetector->New("models/yolo11n");
if(detector->IsOpen()) {
  boxes := detector->Detect(bytes, 0.5);
  if(boxes <> Nil) {                    # Nil on failure, empty when nothing is found
    each(box in boxes) {
      box->ToString()->PrintLine();     # label, score and [x, y, width, height]
    };
  };
};
detector->Close();
```

Two faces of one person or two:

```ruby
faces := FaceDetector->New("models/buffalo_l", det);    # det and rec name the descriptions, below
embedder := FaceEmbedder->New("models/buffalo_l", rec);
if(faces->IsOpen() & embedder->IsOpen()) {
  first := faces->Detect(a, 0.5);
  second := faces->Detect(b, 0.5);
  if(first <> Nil & second <> Nil) {
    if(first->Size() > 0 & second->Size() > 0) {
      x := embedder->Embed(a, first[0]);
      y := embedder->Embed(b, second[0]);
      if(x <> Nil & y <> Nil) {
        FaceEmbedder->Similarity(x, y)->PrintLine();    # with ArcFace, above 0.35: one person
      };
    };
  };
};
faces->Close();
embedder->Close();
```

`det` is a `Map<String, String>` with `det->Insert("description", "det.json")`, and `rec` likewise: one folder that holds two models names its two descriptions that way.

For several faces of one picture, `EmbedAll` takes the faces `Detect` gave and reads the image once. It returns a `Vector<FloatArrayRef>`, a row for each face in the faces' order:

```ruby
found := faces->Detect(a, 0.5);
rows := embedder->EmbedAll(a, found);
if(rows <> Nil) {
  each(i : rows) {
    numbers := rows->Get(i)->Get();    # the face found[i]
  };
};
```

### What is read from the folder

| What | From |
|---|---|
| the graph | the `model` setting, else the description's `model`, else `model.onnx`, else `onnx/model.onnx` |
| how an image becomes the input | `preprocessor_config.json`; the description's `image` overrides it, field by field |
| the labels | the description's `labels`, else `config.json`'s `id2label`, else `LABEL_0`, `LABEL_1`, ... |
| how a classifier's numbers become scores | the description's `activation`, else softmax, or a sigmoid where `config.json`'s `problem_type` says multi-label or the model gives one score |

A folder a Hugging Face export wrote (`config.json`, `preprocessor_config.json`, `onnx/model.onnx`) needs nothing more for classification. Its resizing is done with Pillow's filters, so the model gets the pixels it would get from `transformers`' Pillow image processors with Pillow 13 (earlier Pillow releases differ by at most one level, on some tall pictures). The processors read are ViT, DeiT, Beit, Siglip, CLIP, Bit, ConvNext, MobileNetV1, MobileNetV2, MobileViT, SegFormer and ViTPose; for another, describe the input. A description that says how to `resize` stands in for a processor that is not read (another type, `do_pad`, a `longest_edge`), never for one with a value that is wrong. `image_mean` and `image_std` are each three numbers, or one for all three channels.

Any other setting passed with `model` and `description` is a session option, such as `ep` for the execution provider (`cpu`, `dml`, `cuda`, ...). With none, a model that does not open on the default provider is opened on the CPU. An `ep` that is an empty string, as an unset environment variable gives, is the same as none; that holds for every class of this library.

### A model description

A model that ships no configuration needs one: `objeck_model.json` in the folder, or a file the `description` setting names, relative to the folder. **A fact that nothing gives is an error that names it**, never a default borrowed from another model. Unknown settings are refused, so a misspelt one is not ignored.

```json
{
  "task": "object-detection",
  "model": "yolo11n.onnx",
  "labels": "labels.txt",
  "decoder": "yolo-v8",
  "image": { "size": [640, 640], "resize": "letterbox", "pad": 114,
             "color": "rgb", "scale": 0.00392156862745098 }
}
```

| Setting | For | Meaning |
|---|---|---|
| `task` | all | `image-classification`, `image-embedding`, `object-detection`, `face-detection` or `face-embedding`; a class refuses another task's file |
| `model` | all | the graph, a file of the folder |
| `labels` | classifier, object detector | a list of names, or a file with one on each line |
| `activation` | classifier | `softmax`, `sigmoid` or `none` |
| `output` | classifier, embedders | the graph's output to read |
| `pooling` | image embedder | for an output with a row per patch: `cls` or `mean`; a graph with several outputs then needs `output` |
| `normalize` | embedders | `false` keeps the numbers as the model gives them |
| `decoder` | detectors | `yolo-v8` or `scrfd` |
| `iou` | detectors | the overlap above which the weaker of two boxes is dropped (0.45; faces 0.4) |
| `class_agnostic` | object detector | `true` drops overlapping boxes across classes too |
| `align` | face embedder | `arcface`, or the ten numbers of where the model expects the five landmarks |
| `image` | all | how an image becomes the input, below |

A switch (`normalize`, `class_agnostic`, and the `do_...` ones of `preprocessor_config.json`) is `true` or `false`: written any other way, as `"false"` or 0, it is an error and not its default. `null` is an error too in `objeck_model.json`; in `preprocessor_config.json` it means the processor's default, as it does to `transformers`.

The `yolo-v8` decoder reads `[1, 4 + classes, candidates]` or the two turned round. The labels say which way; without them it is the way whose class scores are all from 0 to 1, and a head that reads both ways is refused: name its `labels`. The labels may name only the first of the model's classes, the rest being `LABEL_` and their numbers. The boxes of an end-to-end or NMS export, `[1, boxes, 6]`, are refused: export the model without NMS. The class scores are probabilities, as an Ultralytics export gives them; a graph that gives logits is refused, and is read with a `DetectionDecoder` of your own or exported again with its sigmoid. The `scrfd` decoder needs an input whose width and height are multiples of 32.

| `image` setting | Meaning |
|---|---|
| `size` | `[width, height]`; without it, the graph's own. With `shortest-edge` or `none` the input is the `crop`, and a `size` that is not the `crop` is refused |
| `resize` | `stretch`, `letterbox` (keep the shape, fill the rest), `shortest-edge` (with `shortest_edge`) or `none`, where the picture is taken at its own size (a graph of one size refuses another). With `shortest-edge` and a graph that fixes a side, a picture whose side comes out another size is refused; a graph that fixes both opens only when `shortest_edge` is the lesser of the two |
| `crop` | `[width, height]` cut from the middle |
| `pad` | the gray a letterbox is filled with, required for one |
| `filter` | `opencv-linear` (the default), or Pillow's `nearest`, `bilinear`, `bicubic`, `box`, `hamming`, `lanczos` |
| `color` | `rgb` or `bgr`, required |
| `scale`, `mean`, `std` | the input is (pixel * `scale` - `mean`) / `std`; `scale` is required |
| `layout` | `nchw` or `nhwc`, where the graph's shape does not say |

A picture is read as 8 bits a channel. A PNG of 16 bits is converted as Pillow's `convert("RGB")` converts it, which is what a `transformers` pipeline feeds a model: a gray one is clipped at 255, one with color or alpha keeps the high byte. Any other file deeper than 8 bits (a 16-bit TIFF or PGM, say) is refused; save it as 8 bits, scaled the way your data means.

The descriptions for the InsightFace models:

```json
{ "task": "face-detection", "model": "det_10g.onnx", "decoder": "scrfd",
  "image": { "size": [640, 640], "resize": "letterbox", "pad": 114, "color": "rgb",
             "scale": 1, "mean": [127.5, 127.5, 127.5], "std": [128, 128, 128] } }
```

```json
{ "task": "face-embedding", "model": "w600k_r50.onnx", "align": "arcface",
  "image": { "color": "rgb", "scale": 1, "mean": [127.5, 127.5, 127.5],
             "std": [127.5, 127.5, 127.5] } }
```

InsightFace publishes these weights for non-commercial research.

### A decoder of your own

For a detector whose outputs are neither YOLOv8's nor SCRFD's, implement `DetectionDecoder` and pass it to `ObjectDetector->New(folder, decoder)`. `Decode` gets the graph's outputs and returns boxes in the pixels of the model's input; the detector maps them onto the picture, drops overlapping ones and names them.

```ruby
use API.LocalModels, API.Models, Collection;

# outputs [1, n, 6]: left, top, right, bottom, score, class
class BoxDecoder implements DetectionDecoder {
  New() {}

  method : public : Decode(outputs : Vector<Tensor>, input_width : Int, input_height : Int,
      threshold : Float) ~ ObjectBox[] {
    values := outputs->Get(0)->GetFloats();
    found := Vector->New()<ObjectBox>;
    for(i := 0; i + 6 <= values->Size(); i += 6;) {
      score := values[i + 4];
      if(score >= threshold) {
        found->AddBack(ObjectBox->New(values[i + 5]->As(Int), score, values[i], values[i + 1],
          values[i + 2] - values[i], values[i + 3] - values[i + 1]));
      };
    };

    boxes := ObjectBox->New[found->Size()];
    each(i : boxes) {
      boxes[i] := found->Get(i);
    };
    return boxes;
  }

  method : public : GetError() ~ String {
    return Nil;
  }
}
```

A graph of your own that is not a detector can be fed with `ImagePreprocessor`, which makes the input tensor from an image's bytes, and run with `API.Onnx.Session`.

### With `Query.Structured`

`ModelDetector`, of the library `query_vision_local`, is a `Query.Structured.Vision.Detector` over an `ObjectDetector`, so the [image tables](../guides/query.md) can be filled by any detector in a model folder. Compile with `-lib "@local_models,misc,regex,csv,xml,query,query_vision,query_vision_local"`:

```ruby
use Query.Structured, Query.Structured.Vision;

detector := ModelDetector->New("models/yolo11n", 0.5);
if(<>detector->IsOpen()) {
  detector->GetError()->ErrorLine();
  return;
};
source := VisionSource->New("camera_dumps", detector);
catalog := Catalog->New();
catalog->Load(source);
catalog->Query("select label, count(*) as n from detections group by label")->ToCsv()->PrintLine();
detector->Close();
```

For settings or a decoder of your own, open the `ObjectDetector` yourself and pass it: `ModelDetector->New(ObjectDetector->New(folder, config), 0.5)`. Boxes are rounded to whole pixels, and one narrower than a pixel is one pixel. The table's `width` and `height` are the picture's as shown, its EXIF orientation applied, which is what the boxes are in. `YoloDetector`, of `query_vision`, is built on the deprecated `YoloSession`.

### Moving from the `API.Onnx` classes

`ResNetSession`, `YoloSession`, `FaceSession`, `DeepLabSession` and `OpenPoseSession`, with their result classes, are deprecated. They still work in 2026.12.1 and are removed in the release after.

| Before | Now |
|---|---|
| `ResNetSession->Inference(bytes, 224, 224, labels)` | `ImageClassifier->Classify(bytes)` |
| `YoloSession->Inference(bytes, 640, 640, 0.5, labels)` | `ObjectDetector->Detect(bytes, 0.5)` |
| `FaceSession->Detect(bytes, 0.5)` | `FaceDetector->Detect(bytes, 0.5)` |
| `FaceSession->Recognize(bytes, 0.5)` | `FaceDetector->Detect`, then `FaceEmbedder->EmbedAll(bytes, faces)` |
| `FaceSession->Compare(a, b)` | `FaceEmbedder->Similarity(a, b)` |
| `DeepLabSession->Inference(bytes, labels)` | [`ImageSegmenter->Segment(bytes)`](#pictures-segmentation-and-pose) |
| `OpenPoseSession->Inference(bytes, labels)` | [`PoseEstimator->Estimate`](#pictures-segmentation-and-pose) |

Boxes are now `Float` pixels held to the picture, not whole pixels that can reach past it.

`YoloSession` takes each class's score for a probability, as a standard Ultralytics export gives it, and applies nothing to it. A model that gives logits needs `ObjectDetector` with a `DetectionDecoder` of your own, or an export with its sigmoid: the built-in `yolo-v8` decoder refuses numbers outside 0 to 1. Neither reads the boxes of an end-to-end or NMS export, `[1, boxes, 6]`: both refuse them.

`ObjectDetector` can give other boxes than `YoloSession` for the same picture and model:

- It suppresses overlapping boxes of one class at a time, as Ultralytics does, where `YoloSession` suppresses across classes (`class_agnostic` in the description does the same).
- It suppresses before a box is cut to the picture, where `YoloSession` cuts and rounds first, so two boxes that lie mostly outside the picture can both be kept.
- Its letterbox rounds a resized side as Python does and pads by whole pixels, and boxes are mapped back by the size actually made, as Ultralytics does. `YoloSession` can differ by a pixel of the model's input.

Four differences for faces:

- `FaceSession` maps a face back from the letterbox half an input pixel off where the padding is odd. `FaceDetector` uses the pixel the picture was pasted at, so boxes, landmarks and, through them, embeddings differ a little (cosine 0.987 or more against the old ones in the sample pictures).
- The number of faces can differ where two overlap by about the threshold: `FaceSession` measures the overlap on boxes cut to whole pixels, `FaceDetector` on the boxes as they are. Of two 10 by 10 faces 4.8 pixels apart, at 10.1 and 14.9, the first sees an overlap of 0.43 and drops the weaker one, the second 0.35 and keeps both.
- `FaceDetector` rounds a resized side as Python does, a half to the even number: a 1280x721 picture is resized to 640x360, where `FaceSession` makes 640x361. The model sees slightly other pixels, so scores and landmarks can differ a little.
- `FaceDetector` cuts a box to the picture, as `ObjectDetector` does. `FaceSession` moves a box's left or top edge to 0 and keeps its size, so at the frame's edge its box reaches further: a face from 90 to 120 across a picture of 100 is 10 wide here and 30 there. Landmarks are not moved by either.

## Pictures: segmentation and pose

| Class | Gives | Models it was checked with |
|---|---|---|
| `ImageSegmenter` | what every pixel of a picture is part of | SegFormer-B0 (ADE20K), DeepLabV3 with MobileViT-small, FCN-ResNet50 (ONNX Model Zoo) |
| `PoseEstimator` | where the joints of each person are | YOLOv8n-pose, ViTPose-base |

They open a model folder as the classes above do, and take the bytes of an image file.

```ruby
use API.LocalModels, System.IO.Filesystem;

bytes := FileReader->ReadBinaryFile("street.jpg");

segmenter := ImageSegmenter->New("models/segformer-b0");
mask := segmenter->Segment(bytes);              # Nil on failure: GetError says why
if(mask <> Nil) {
  each(region in mask->GetRegions()) {
    region->ToString()->PrintLine();            # label and share of the picture
  };
  mask->GetClassId(10, 20)->PrintLine();        # the class of one pixel
  painted := mask->Paint(bytes, 0.5);           # an API.OpenCV.Image
};
segmenter->Close();
```

`SegmentationMask` has the class of each pixel at the picture's own size (`GetClasses`, row after row), the labels, the classes found with their pixel counts, the outlines of each class's areas (`GetOutlines`; holes have none, and an area a pixel wide gives just its ends) and the picture painted with them (`Paint`). The model's scores are interpolated to where each pixel falls (bilinear, as `torch` does it), then the highest wins.

**A pixel the model did not see has the class -1.** A processor that cuts the middle out of the picture, as MobileViT's does, leaves a border the model was never shown: about a third of a 16:9 picture. `transformers` stretches the scores of the middle over the whole picture instead, which puts them in the wrong places. To show the model the whole picture, say how in `objeck_model.json`; it then sees it squeezed:

```json
{ "image": { "resize": "stretch", "size": [512, 512] } }
```

### Poses

A pose model is one of two kinds. `FindsPeople` says which a folder holds.

| Kind | `decoder` | Call |
|---|---|---|
| finds every person and their points in one pass (Ultralytics YOLOv8-pose and later) | `yolo-v8-pose` | `Estimate(image, threshold)` |
| reads the points of one person, in a box it is given (ViTPose; other heatmap models with a `KeypointDecoder`) | `heatmap` | `Estimate(image, box)` |

```ruby
# people and their points at once
estimator := PoseEstimator->New("models/yolov8n-pose");
poses := estimator->Estimate(bytes, 0.5);
if(poses <> Nil) {
  each(pose in poses) {
    pose->GetBox()->ToString()->PrintLine();
    pose->GetKeypoint("nose")->ToString()->PrintLine();
  };
};
estimator->Close();

# or the people from a detector, and each one's points
detector := ObjectDetector->New("models/yolo11n");
estimator := PoseEstimator->New("models/vitpose-base-simple");
boxes := detector->Detect(bytes, 0.5);
if(boxes <> Nil) {
  each(box in boxes) {
    if(box->GetLabel()->Equals("person")) {
      pose := estimator->Estimate(bytes, box);
      if(pose <> Nil) {
        pose->ToString()->PrintLine();
      };
    };
  };
};
detector->Close();
estimator->Close();
```

A `Pose` has the person's box, a score and its `Keypoint`s (name, `Float` pixels, score); `GetSkeleton` gives the pairs of points a drawing joins. A point that is hidden or out of the picture scores low, and where it is put then means little. A box of `Nil` is the whole picture, for a picture of one person.

**Boxes and points are in the upright picture.** A JPEG's EXIF orientation is applied when it is read, as for the other vision classes, so a photo from a camera held sideways has its width and height the other way round from the pixels the file stores. `Pose->GetImageWidth` and `GetImageHeight` (and `SegmentationMask->GetWidth` and `GetHeight`) give that frame. A box from `ObjectDetector` is already in it; a box from a tool that read the stored pixels must be turned the same way before `Estimate`.

### A decoder of your own

A graph whose outputs have another layout is read by a decoder of the program's own, as for a detector. The built-in decoders sit behind the same interfaces.

| Interface | `Decode` returns | Built in | Given to |
|---|---|---|---|
| `SegmentationDecoder` | `ClassScores`: a score for each class at each place of a grid over the input | `class-scores` | `ImageSegmenter->New(folder, decoder)` |
| `PoseDecoder` | the people it found, each a `Pose` of a box and `Keypoint`s | `yolo-v8-pose` | `PoseEstimator->New(folder, decoder)` |
| `KeypointDecoder` | one person's `Keypoint`s, for a model that is given each person's box | `heatmap` | `PoseEstimator->New(folder, decoder)` |

A decoder answers in the pixels of the model's input, and the library does the rest: it maps the answer onto the picture, picks each pixel's class or drops overlapping people, cuts to the picture and names what was found. `Decode` gets every output of the graph, in the graph's order, or the one the description's `output` names. With a decoder of your own the description's `decoder` is not read, and `keypoints` are optional. A model that reads one person still needs `box_padding`, unless the folder is a ViTPose export. A place or a score that is not a number, or has no end, is an error, whichever decoder gave it.

For a graph that already says the class of each place, `[1, height, width]`:

```ruby
use API.LocalModels, API.Models, Collection;

class ClassIdDecoder implements SegmentationDecoder {
  @classes : Int;

  New(classes : Int) {
    @classes := classes;
  }

  method : public : Decode(outputs : Vector<Tensor>, input_width : Int, input_height : Int) ~ ClassScores {
    output := outputs->Get(0);
    shape := output->GetShape();
    ids := output->AsFloats();
    cells := shape[1] * shape[2];
    scores := Float->New[@classes * cells];
    for(i := 0; i < cells; i += 1;) {
      id := ids[i]->As(Int);
      if(id >= 0 & id < @classes) {
        scores[id * cells + i] := 1.0;
      };
    };
    return ClassScores->New(scores, @classes, shape[1], shape[2], true);
  }

  method : public : GetError() ~ String {
    return Nil;
  }
}
```

For a model that reads one person and gives `[1, points, 3]`, x and y from 0 to 1 across its input, then a score:

```ruby
class FractionsDecoder implements KeypointDecoder {
  New() {}

  method : public : Decode(outputs : Vector<Tensor>, input_width : Int, input_height : Int) ~ Keypoint[] {
    values := outputs->Get(0)->AsFloats();
    points := Keypoint->New[values->Size() / 3];
    each(k : points) {
      points[k] := Keypoint->New(values[k * 3] * (input_width - 1)->ToFloat(),
        values[k * 3 + 1] * (input_height - 1)->ToFloat(), values[k * 3 + 2]);
    };
    return points;
  }

  method : public : GetError() ~ String {
    return Nil;
  }
}
```

### Their folders and descriptions

A Hugging Face export of SegFormer, MobileViT or a ViTPose whose graph takes the picture alone needs no description (a ViTPose++ export, which also takes `dataset_index`, is not read): `preprocessor_config.json` says how the input is made, and `config.json` names the classes or the points (`id2label`) and the skeleton (`edges`). The settings of `objeck_model.json` are those above (`task` is `image-segmentation` or `pose-estimation`, with `model` and `image`), and:

| Setting | For | Meaning |
|---|---|---|
| `labels` | segmenter, `yolo-v8-pose` | the classes' names, or a file with one on each line; without them `config.json`'s (segmenter), else `LABEL_0`, ... |
| `output` | both | the graph's output to read, for a graph with several |
| `decoder` | both | `class-scores` for a segmenter, which needs none; `yolo-v8-pose` or `heatmap` for a pose model, and a ViTPose export needs none |
| `keypoints` | pose | the points' names, a list; else `config.json`'s `id2label`. A `yolo-v8-pose` model needs them |
| `skeleton` | pose | pairs of point numbers, `[[0, 1], ...]`; else `config.json`'s `edges` |
| `iou` | `yolo-v8-pose` | the overlap above which the weaker of two people is dropped (0.45) |
| `box_padding` | `heatmap` | how much wider and higher than the person's box the model looks; 1.25 for ViTPose, and required unless the folder is a ViTPose export |
| `codec` | `heatmap` | `vitpose`: the model is read as Hugging Face's ViTPose processor reads it, the only way built in. Required unless the folder is a ViTPose export or the decoder is your own. MMPose's `UDPHeatmap` and `MSRAHeatmap` exports (many HRNet and SimpleBaseline ones) are not read. A joint whose map has no positive value has a score of 0 or less and a place above and left of the box, which means nothing |

A known difference from some Ultralytics releases, for boxes and points of a letterboxed picture: the library maps them back through the whole pixels the picture was resized to and pasted at, which is what the model was given. Ultralytics 8.4.264 does the same, and the two agree to a ten-thousandth of a pixel on the pose parity pictures. A release that maps points back with one ratio and unrounded padding approximates those pixels, and its points differ by less than one pixel of the model's input: a 4032x2260 photo letterboxed to 640x640 has a point at input row 320 at 1133.15 here and at 1130.00 there.

An Ultralytics pose model (`yolo export model=yolo11n-pose.pt format=onnx`) is described as [`pose.json`](../../programs/frameworks/opencv_onnx/data/pose.json) does, and torchvision's FCN from the ONNX Model Zoo as [`segmentation.json`](../../programs/frameworks/opencv_onnx/data/segmentation.json). A description's resize is OpenCV's unless it names a `filter`: a model trained with Pillow's (torchvision's transforms) needs `"filter": "bilinear"` to be given the same pixels. A `heatmap` model's person box is always sampled bilinearly, as these models' processors do it: `filter` can only be `bilinear` there, `resize` only `stretch`, and `crop`, `pad` and `shortest_edge` are refused.

The `yolo-v8-pose` decoder reads `[1, 4 + classes + 3 x points, candidates]` or the two last turned round. `labels` settle which is which; without them it is the dimension large enough for a candidate, and when both are, the one whose class scores are all between 0 and 1. A graph that reads both ways is refused: name its classes. The labels may name only the first of the model's classes, the rest being `LABEL_` and their numbers. The people of an end-to-end or NMS export, `[1, people, 6 + 3 x points]`, are refused: export the model without NMS. Ultralytics' models are AGPL-3.0, and SegFormer's published weights are for non-commercial research; check a model's licence before using it.

Not read: instance segmentation (YOLO-seg, Mask R-CNN), a mask of one class (a graph with one number at each place), and OpenPose's part affinity fields, which group points into several people.

## Tokenizers

`TextTokenizer` reads a model folder's `tokenizer.json` and gives the ids Hugging Face's `tokenizers` library gives for it. `tokenizer_config.json`, when it is there, names the beginning and end tokens.

```ruby
tokenizer := TextTokenizer->New(folder);
if(<>tokenizer->IsOpen()) {
  tokenizer->GetError()->ErrorLine();
  return;
};
ids := tokenizer->Encode("Hello world");
tokenizer->Decode(ids)->PrintLine();   # Hello world
```

| Call | What it does |
|---|---|
| `Encode(text)`, `Encode(text, add_special_tokens)` | the ids; the tokens the tokenizer puts around a text are added unless you say `false` |
| `Decode(ids)`, `Decode(ids, skip_special_tokens)` | the text; special tokens are left out unless you say `false` |
| `GetVocabularySize`, `GetId(token)`, `GetToken(id)` | the vocabulary |
| `GetBosId`, `GetEndId`, `IsSpecial(id)` | the beginning, end and special tokens |

It runs two kinds of tokenizer: BPE with byte fallback (the byte-level tokenizers of Qwen, Llama 3, SmolLM and SmolVLM, and the metaspace tokenizer of Phi-3) and Unigram with Metaspace, as the Phonon 31M speech model uses. A tokenizer that needs anything else (WordPiece, an unknown normalizer or decoder) is refused by name; `System.NLP` has WordPiece.

A Unigram tokenizer's clean-up rules may hold regular expressions. They are run by a small matcher of their own, in time that grows with the length of the text, and it accepts only this: literal characters, escaped punctuation, `\n` `\r` `\t`, `\s` `\S`, `\p{Cc}` `\p{N}` `\p{Alphabetic}`, character classes (not negated), `(?:...)`, `|`, a greedy `+`, `^` and `$` (line ends, as in the `tokenizers` library), and lookarounds of one character. Anything else refuses the tokenizer by name.

A Unigram tokenizer has two limits. A vocabulary token or a literal `Replace` pattern longer than 256 characters refuses the tokenizer. `Replace` steps may make a text at most 16 times as long, plus 1,024 characters; past that `Encode` returns `Nil` and `GetError` says why. A decoder step that can make a text longer (a `Replace` that writes more than it matches, or one by a regular expression) may write at most 4,194,304 characters of one text, whichever tokenizer it is. The count is over all the tokens, the same decoded at once or streamed, and past it `Decode` returns `Nil` and a `TextGenerator`'s reply fails. A model with `"unk_id": null` encodes what its tokens cover, and `Encode` fails the same way on a text that needs an unknown token.

- **A special token written in the input is read as that token**, as Hugging Face reads it. Do not paste untrusted text into a prompt and expect its `<|im_end|>` to stay text.
- **One thread per object.** A tokenizer caches the pieces it has merged.
- **Load it once.** A large `tokenizer.json` takes a few seconds.
- **No padding or truncation.** The `padding` and `truncation` settings saved in `tokenizer.json` are ignored: `Encode` gives every id of the text and adds no pad tokens. `transformers` ignores them too unless a call asks for them; the `tokenizers` library on its own applies them.
- **It follows `tokenizer.json`.** Some `transformers` tokenizer classes rebuild a tokenizer instead of reading that file, and can differ from it: transformers 5.23 does for SmolLM2, where digits are split differently.

## Speech recognition

`SpeechRecognizer` turns speech into text with a [Whisper](https://github.com/openai/whisper) model on this machine's CPU. It reads WAV, FLAC and MP3 files, and raw PCM.

```ruby
use API.LocalModels, Collection, System.IO.Filesystem;

class Hear {
  function : Main(args : String[]) ~ Nil {
    recognizer := SpeechRecognizer->New("models/whisper-base");
    if(<>recognizer->IsOpen()) {
      recognizer->GetError()->ErrorLine();
      return;
    };
    leaving { recognizer->Close(); };

    heard := recognizer->Transcribe(FileReader->ReadBinaryFile("meeting.wav"));
    if(<>heard->IsOk()) {
      heard->GetError()->ErrorLine();
      return;
    };
    segments := heard->GetSegments();
    each(segment in segments) {
      "{$(segment->GetStartMs())}-{$(segment->GetEndMs())}: {$(segment->GetText())}"->PrintLine();
    };
  }
}
```

```bash
obc -src hear.obs -lib "@local_models" -dest hear.obe
obr hear.obe
```

**The folder** is one of the [`onnx-community`](https://huggingface.co/onnx-community) Whisper repositories as published (Optimum's layout): `onnx/encoder_model.onnx`, `onnx/decoder_model_merged.onnx` (with their data files, if any), `config.json`, `generation_config.json`, `preprocessor_config.json`, `tokenizer.json` and `tokenizer_config.json`. A quantized pair is used only when named:

```ruby
config := Map->New()<String, String>;
config->Insert("encoder", "onnx/encoder_model_q4.onnx");
config->Insert("decoder", "onnx/decoder_model_merged_q4.onnx");
recognizer := SpeechRecognizer->New("models/whisper-large-v3-turbo", config);
```

Other layouts are refused by name: a `decoder_model.onnx` and `decoder_with_past_model.onnx` pair without the merged decoder, whisper.cpp `ggml` files, CTranslate2 and PyTorch weights. An English-only model (`.en`), multilingual models and the 128-bin `large-v3` family are supported.

| `SpeechOptions` | What it does |
|---|---|
| `SetLanguage("fr")` | the language spoken; without it a multilingual model detects it from the first 30 seconds. An English-only model takes `en` only |
| `SetTranslate(true)` | write the speech in English (multilingual models) |
| `SetTimestamps(false)` | no timestamps: one segment for each 30 second window |
| `SetTemperature(t)`, `SetSeed(n)` | 0 (the default) is greedy; above 0, up to 2, the tokens are drawn |
| `SetDeadlineMs(ms)` | give up after this long, looked at between tokens and windows |

`SpeechTranscript` gives `IsOk`, `GetError` and `GetFailure` (`AUDIO`, `OPTION`, `TIMEOUT` or `MODEL`), `GetText`, `GetSegments`, `GetLanguage`, `IsLanguageDetected`, `GetLanguageProbability`, `GetDurationMs`, `GetWindows`, `GetPromptTokens`, `GetOutputTokens` and `GetSeed`. A `SpeechSegment` has its start and end in milliseconds, its text and token ids, and two scores of its window: `GetAverageLogProbability` and `GetNoSpeechProbability`.

- **Long audio** is read in 30 second windows, each starting where the last timestamp of the one before said. The text of one window is not fed to the next.
- **Nothing is retried or dropped.** There is no temperature fallback, no beam search and no silence filter, so silence can come back as a stray word ("you" from five seconds of it with `tiny.en`) and noise can make the model repeat itself. Use the scores: `openai/whisper` treats a window as silent when the no-speech probability is above 0.6 and the average log probability is below -1.
- **No prompt, keywords or word timestamps.**
- **Audio already in memory:** `Transcribe(API.Onnx.AudioInput->New(data, rate, channels, bits, is_float), options)` takes raw PCM; the audio stays open for the caller to close.
- **Limits:** 1 to 32 channels, 1000 to 384000 Hz, at most 4 hours (about 920 MB once decoded). A FLAC or MP3 file of more than 10 minutes must also not decode to over 1024 samples at 16 kHz for each of its bytes, which only long stretches of digital silence come near. Ogg, Opus, M4A and AAC are not read.
- **Damaged files:** a FLAC file that does not decode to the length it states is refused, and so is an MP3 file whose sample rate changes part way. An MP3 file states no sure length, so one cut short is read as far as it goes, and bytes after the last frame that are no tag can cost that frame (some tens of milliseconds).
- **Threads:** a recognizer may be shared; calls take turns.
- **Trust:** one run of a graph has no deadline and no memory limit, as with any local model: load folders from a source you trust.
- **Memory:** the decoded audio is held whole, as 16 kHz floats (about 230 MB an hour), until the call ends.
- **What has been compared:** on Windows x64 on the CPU the text, tokens and segments matched ONNX Runtime greedy decoding under Python for English-only, multilingual and 128-bin models, on synthetic voices and silence. Recorded human speech, real speech in other languages, a GPU, macOS and ARM64 have not been measured.

`GetIdentity()` gives the SHA-256 of the files the model was opened from (and the repository and commit of a snapshot `ModelStore` fetched), which is what a log records about the model.

**Behind `AiTranscriber`.** `LocalTranscriber` (`API.AI`, compile with `-lib "@ai_api_local"`) is the same model as an [`AiTranscriber`](../AI.md#speech), so a program can change between this and a provider's, and record its calls in an `AiLog`. It takes the folder and settings `SpeechRecognizer` takes. A request takes a language, translation, segment timestamps, a temperature, a seed and `Set("deadline_ms", value)`; a prompt, keywords and word timestamps are `UNSUPPORTED`, and a call with an endpoint set fails. The reply's text has no space before the first word; its segments are given when the request asks for them. A recording holds the audio's type, size and salted hash, never the audio. Calls are taken one at a time, so threads can share it.

## Speech output

`VoiceSynthesizer` speaks English text with [Gradium's Phonon 31M](https://huggingface.co/onnx-community/phonon-31m-en-ONNX) on this machine's CPU. The text is normalised and split into sentences. Short sentences share a chunk of up to 50 tokens; a longer sentence is split at its commas, or between words where it has none. A single word longer than 50 tokens is spoken whole. The audio is 16-bit PCM, one channel, at 24 kHz.

```ruby
use API.LocalModels;

class Say {
  function : Main(args : String[]) ~ Nil {
    synthesizer := VoiceSynthesizer->New("models/phonon-31m-en");
    if(<>synthesizer->IsOpen()) {
      synthesizer->GetError()->ErrorLine();
      return;
    };
    leaving { synthesizer->Close(); };

    reply := synthesizer->Speak("Hello from Objeck. It is 9:30am on Jan. 5.");
    if(reply = Nil) {
      synthesizer->GetError()->ErrorLine();
      return;
    };
    reply->Save("hello.wav");
    "{$(reply->GetDurationMs())} ms"->PrintLine();
  }
}
```

```bash
obc -src say.obs -lib cipher,collect,xml,json,@local_models -dest say.obe
obr say.obe
```

The model's publisher does not disclose its training data or the origin of its voices. Its weights and voices are published under Apache-2.0; read the folder's own license files. The multilingual and 40M Phonon checkpoints are non-commercial and are not supported.

| Call | What it does |
|---|---|
| `Speak(text)` | a `VoiceReply`, or `Nil` with the reason in `GetError` |
| `GetVoices()`, `SetVoice(id or name)`, `GetVoice()` | the voices whose files are in the folder; `default` is set to begin with |
| `SetTemperature(t)` | how much the noise varies, 0 to 4; 0 gives one audio for a text. The folder's default is 0.3 |
| `SetSeed(n)`, `GetSeed()` | one seed gives the same audio again |
| `SetMaxFrames(n)` | cut a chunk at `n` frames of 80 ms; `reply->IsCapped()` says so |
| `GetNormalizer()` | the [text normaliser](#text-normaliser): `SetEnabled(false)` speaks the text as written |

`VoiceReply` gives `GetPcm`, `GetWav`, `Save`, `GetSampleRate`, `GetDurationMs`, `GetFrames`, `IsCapped` and `GetSentences`, the chunks as they were spoken.

**The folder** is the `onnx-community` export as published: `onnx/model.onnx` and `onnx/mimi_decoder.onnx` with their data files, `config.json`, `generation_config.json`, `processor_config.json` (or `preprocessor_config.json`), `tokenizer.json`, and `voices/` with the `.bin` files you want and `voices.jsonl`. Only the fp32 graphs under those names are read; the earlier export with `flow_lm.onnx` is refused by name.

- English only, with no speed control. `New(folder, config)` takes session settings such as `intra_op_threads`; `ep` can only be `cpu`.
- A voice listed in `voices.jsonl` whose file you have not downloaded is not in `GetVoices`, and `SetVoice` names the missing file.
- One thread at a time uses a synthesizer.
- A seed gives the same audio only on the same ONNX Runtime version and thread count. The noise is the same everywhere; the runtime's arithmetic is not.
- One run of a graph has no deadline and no memory limit, as with any local model: load folders from a source you trust.
- A long sentence without punctuation is cut between words into chunks of 50 tokens, which can be heard. Punctuate long text.

**Behind `AiSynthesizer`.** `LocalSynthesizer` (`API.AI`, compile with `-lib "@ai_api_local"`) is the same model as an [`AiSynthesizer`](../AI.md#speech), so a program can change between this and a provider's voice, and record its calls in an `AiLog`. A request takes a voice, a seed, the format `wav` or `pcm`, and `Set("temperature", value)`; instructions and a speed are `UNSUPPORTED`, and a call with an endpoint set fails. A request that names no voice uses `voices/default.bin`. Calls are taken one at a time, so threads can share it.

The lower level, `API.Onnx.VoiceGenerator`, takes token ids and a voice's bytes and gives PCM; `VoiceSynthesizer` is built on it.

## Text normaliser

`TextNormalizer` writes English text the way it is read aloud. It is meant to run before speech synthesis, and can be used alone.

```ruby
normalizer := TextNormalizer->New();
normalizer->Normalize("Dr. Smith paid $5.50 on 3/4/2026.")->PrintLine();
# Doctor Smith paid five dollars and fifty cents on March fourth, twenty twenty-six.
```

| Written | Read |
|---|---|
| `1,250`, `-5`, `3.14`, `50%` | one thousand two hundred fifty; minus five; three point one four; fifty percent |
| `21st`, `1984`, `the 1990s` | twenty-first; nineteen eighty-four; the nineteen nineties |
| `09:30`, `7pm` | nine thirty; seven p.m. |
| `2026-12-28`, `Jan. 5, 2026` | December twenty-eighth, twenty twenty-six; January fifth, twenty twenty-six |
| `$1.01`, `£3.50`, `$5 million` | one dollar and one cent; three pounds and fifty pence; five million dollars |
| `5km`, `100 mph`, `16 kg` | five kilometers; one hundred miles per hour; sixteen kilograms |
| `e.g.`, `etc.`, `Mr. Jones` | for example; et cetera; Mister Jones |
| `a.b@example.org` | a dot b at example dot org |

| Call | What it does |
|---|---|
| `Normalize(text)` | the text as it is read; line breaks and the spaces between words are kept, `Nil` gives `Nil` |
| `SetEnabled(false)` | returns the text as given; it is on by default |
| `SetDayFirst(true)` | reads `3/4/2026` as April third; month first by default |

It reads something only where the writing shows what it is, and otherwise leaves it as written:

- `30s` is a decade only as `'30s`, `early 30s`, `in her 30s` or `in the 30s`; `1990s` also after `the`. The words and the number must be on one line. A bare `30s` may be thirty seconds.
- `3:10` may be a time, a score or a ratio, whatever word stands before it. It is read as a time when `am` or `pm` follows on the same line, when `UTC` or `GMT` follows, or when the hour is written `09`. `am` before `I` on the same line is the verb, except before an `I` with a dash joined to it when `at`, `by`, `until`, `till`, `before`, `after`, `around` or `from` stands before the time, also with a word such as `exactly` or `about` between: `At exactly 5 am I—like everyone—will leave.` **Known limit:** a duration written that way is read as a time too, so `Duration: 09:00 (mm:ss)` becomes `Duration: nine o'clock (mm:ss)`; write `9:00`, or turn the normaliser off.
- `12 500` may be one number: digits in groups of three with a space between are all left.
- A phone number written in groups with spaces is left: one that begins with a country code or a zero (`+44 20 7946 0958`, `020 7946 0958`), or three, three and four digits (`212 555 0123`), of no more than 15 digits. A group such as `3456.78` is a measurement's decimal, unless `phone`, `call`, `fax` or the like comes before the number.
- A month and a number that a word follows count it (`October 12 people`), and so do those before it in a list that ends that way and begins its sentence: `In October 12, in November 15 people enrolled.` Otherwise `The rate starts in October 12.` is a date, and so it is in `The rate starts in October 12, and in November 15 people join.`
- After `March`, `April`, `May`, `June`, `August`, `Jan` or `Mar`, which are words or names too, a number is a day only as `May 5th`, `May 5, 2026`, `on May 5` or `Jan. 5`.
- A currency takes the singular (`a $5 bill`, `a $5 million contract`: five dollar, five million dollar) only between `a` or `an` and a noun from a short list, such as `bill`, `contract`, `deal`, `fee`, `fine`, `note` or `ticket`, for a whole or scaled amount. Elsewhere it stays plural.
- Money is read for `$`, `£` and `€` with its scale and its currency, or not at all. `thousand`, `million`, `billion` and `trillion` are read in any capitals (`$5 Million`: five Million dollars); with any other scale or abbreviation of one (`$5 billion-plus`, `$5 grand`, `$5 bn`, `$20 mln`, `$5 and a half million`), or with anything but closing punctuation stuck to the scale or the currency (`$5 million–$10 million`, `$5 million—a record`) the amount is left as written, also where the scale is in brackets, in quotes or on the next line. `¥` is always left: it is yen or yuan.
- **A sentence with a shared scale keeps all its numbers.** If a sentence has money (`$`, `£`, `€`, `¥`), a scale or its abbreviation anywhere, and also a number without a scale of its own, none of its numbers is rewritten: `$5 to $10 million`, `$5, 10, and 20 million`, `He paid $5 and spent $10 million`, and also `In 2024 they raised $5 million`, where nothing is shared. A number written with `%` cannot take a scale and does not count: `Revenue rose 12% to $5.2 billion` is read. A sentence with no scale (`$5, $10 and $20`), or where every number has its own (`$5 million to $10 million`), is read. A sentence ends at a blank line, or at `.`, `!` or `?` before a capital, abbreviations apart; a single line break does not end one.
- `$5 to $10 USD` names the currency once, so that range is left too.
- **A sentence with money keeps its ambiguous numbers.** A number with three digits after one point, after one to three that do not begin with 0, is left as written if the sentence names money anywhere, by a sign, a code or a word (`€1.250`, `$2.500 million`, `1.250 US dollars`, `The price in euros is 1.250`, and also `$5 for 1.250 kg`): in much of Europe the point separates thousands. `$0.125`, `$1,234.567` and `$1234.567` can only be English and are read, and so is `$1,250`. In a sentence without money the number is an English decimal (`1.250 kg` is one point two five zero kilograms); money named only in another sentence is not seen.
- **A sentence that names another currency keeps its `$` amounts.** `$` is read as the US dollar, so if a sentence has a currency code or word other than the US dollar's anywhere (`Total (MXN): $500.00`, `all in pesos`, `Canadian dollars`, `C$5`, `HK$`), no `$` amount in it is rewritten; this includes an exchange rate or a comparison (`$5 in euros`), and `pound` meaning a weight. `£` and `€` amounts and other numbers are read. A currency named in another sentence is not seen: write `(MXN)` in the same sentence as the amount, or turn the normaliser off.
- A currency word written after the amount on the same line is said once: `$5 million dollars` is five million dollars. The amount is left as written beside another currency's word or code (`$5 million euros`, `$5 MXN`), a code (`$50 USD`, `USD $50`), or its own word behind a qualifier or in a compound (`$5 million US dollars`, `$5 million-dollar`).
- A dash written onto a number is a minus sign only where no number stands before it in the sentence. Otherwise it may be a range's (`$5 -$10`, `5 km -10 km`), and the sentence keeps all its numbers, also where the dash was a sign (`In 2024 growth was -1.5%`). `(-5)` is read either way.
- `No.` is left as written everywhere: it may be the answer. `Dr.` is `Doctor` only where no street's name can stand before it: at the start of a line, after a word in small letters, or after punctuation such as a comma. After a capitalized word or a number it is left (`Elm Dr.`, and also `Ask Dr. Jones`). `Sr.` and `Jr.` are left.

Some readings are still choices, and can be wrong for your text:

- A date written with slashes is month first (US) unless that is impossible.
- A four-digit number without a comma, from 1100 to 1999 or from 2010 to 2099, is read as a year.
- A month and a number (`October 12`) are a date only where the number cannot be counting what follows: it is written `12th`, or a year, punctuation or the end of the text follows. So in `October 12 people` and `July 20 km` the number stays a count, and so it does in `on October 12 we met`, `October 12 (Monday)` and at the end of a line. `March`, `April`, `May`, `June`, `August`, `Jan` and `Mar` also need `12th`, a year or `on` before them. A four-digit number after the day is taken for a year, so `October 12 2000 people` is still read as a date.
- A number is read together with the next word (a unit, `million`, `am`, `UTC`, a month) only on one line, as are a title and its name. A year on the next line belongs to a date only after a comma. A scale or a currency on the next line is not read with an amount; it makes the amount stay as written.

What it does not handle is left exactly as written: fractions, ratios, ranges and scores (`1/2`, `3:1`, `5-10`), version and phone numbers, numbers joined to letters (`A4`, `4K`), times with seconds, units that could mean several things (`m`, `in`, `s`, `min` for minimum, `sec` for section, `mm` for millions, `ft` for featuring, `GB` for Great Britain, `TB` for tuberculosis), `St.`, other currencies, numbers of sixteen digits or more, and every language but English. A voice says those as its model sees fit.

One `TextNormalizer` can be used by several threads at once.

## Chat templates

A chat model expects its conversation written in the format it was trained on, which the model ships as a Jinja template. `ChatTemplate` runs that template as written and gives the text `apply_chat_template` of `transformers` gives.

```ruby
template := ChatTemplate->Load(folder);
if(<>template->IsOpen()) {
  template->GetError()->ErrorLine();
  return;
};
chat := ChatPrompt->New();
chat->AddSystem("Answer in one sentence.");
chat->AddUser("Why is the sky blue?");
text := template->Render(chat, true);   # true: up to where the model's answer starts
if(text = Nil) {
  template->GetError()->ErrorLine();
  return;
};
# the template wrote the special tokens itself, so none are added again
ids := TextTokenizer->New(folder)->Encode(text, false);
```

| Call | What it does |
|---|---|
| `ChatTemplate->Load(folder)` | the folder's template: `chat_template.jinja`, else `tokenizer_config.json`, else `chat_template.json`, with its special tokens |
| `ChatTemplate->New(source)`, `SetSpecialToken(name, value)` | a template of your own |
| `Render(chat, add_generation_prompt)` | renders a `ChatPrompt` |
| `RenderJson(context_json)` | renders with any variables the template reads: `tools`, `enable_thinking`, messages with more members |
| `SetDate(year, month, day)` | fixes what `strftime_now` writes, so a prompt can be repeated on another day |

**What runs:**

- `if`, `for` (with a condition, `else`, `break` and `continue`), `set` (a name, a namespace attribute or a block), `macro`, `raw` and `generation`;
- strings, numbers, lists, tuples and dictionaries; attributes, subscripts and slices; `and`, `or`, `not`, comparisons, `in`, `+ - * / // %`, `~` and `x if c else y`;
- the filters `trim`, `tojson`, `length`, `capitalize`, `upper`, `lower`, `replace`, `join`, `default`, `first`, `last`, `items`, `int`, `string`, `list`, `map`, `select`, `reject`, `selectattr`, `rejectattr`, `reverse` and `safe`;
- the tests `defined`, `undefined`, `none`, `string`, `mapping`, `sequence`, `iterable`, `number`, `integer`, `float`, `boolean`, `true`, `false` and `equalto`;
- the string methods `strip`, `lstrip`, `rstrip`, `split`, `startswith`, `endswith`, `upper`, `lower` and `replace`; `get`, `items`, `keys` and `values` of dictionaries;
- `range`, `namespace`, `raise_exception`, `strftime_now` and the loop variable.

Anything else is refused when the template is loaded, with its name and line. Nothing is skipped, and there is no other format to fall back to.

**Where it is stricter than Jinja:** a list, dictionary, function or namespace cannot be printed or joined as text (use `tojson`), and a `raw` block that is never closed is refused.

**A template is downloaded input.** It runs in an interpreter that can read no file, address or environment variable, and a render fails, naming the limit, past any of these:

| Limit | Most |
|---|---|
| template source | 262,144 bytes |
| nesting | 100 levels |
| macro calls inside macro calls | 20 |
| loop iterations, `range` items, items in a list the template makes | 100,000 |
| evaluation steps | 5,000,000 |
| characters in the output, or in any one string | 8,000,000 |
| characters of text built during a render | 32,000,000 |

## Text generation

`TextGenerator` chats with a text model in a folder, such as Phi-3 Mini or Qwen2.5 in ONNX form. It runs on this machine through ONNX Runtime.

```ruby
use API.LocalModels;

class Ask {
  function : Main(args : String[]) ~ Nil {
    generator := TextGenerator->New(args[0]);   # the model folder
    if(<>generator->IsOpen()) {
      generator->GetError()->ErrorLine();
      return;
    };
    leaving { generator->Close(); };

    chat := ChatPrompt->New();
    chat->AddSystem("Answer in one sentence.");
    chat->AddUser("Why is the sky blue?");

    options := generator->GetDefaultOptions();
    options->SetMaxTokens(128);
    reply := generator->Chat(chat, options);
    if(reply = Nil) {
      generator->GetError()->ErrorLine();
      return;
    };
    reply->GetText()->PrintLine();
  }
}
```

```text
$ obc -src ask.obs -lib "@local_models"
$ obr ask.obe models/qwen2.5-0.5b-instruct
```

A folder whose graph has another name is opened with the `model` setting; the other settings are the [session's](onnx.md), such as `ep`:

```ruby
config := Map->New()<String, String>;
config->Insert("model", "onnx/model_q4.onnx");
config->Insert("ep", "cpu");
generator := TextGenerator->New(folder, config);
```

| Call | What it does |
|---|---|
| `Chat(chat, options)` | answers a conversation, written out by the model's chat template |
| `Complete(text, options)` | continues a text as it is, without the template |
| `Stream(chat, options)` | the same as `Chat`, a piece at a time |
| `GetDefaultOptions()` | the options the folder asks for, a copy to change |
| `SetChatTemplate(source)` | a template of your own, for a folder that has none or one that cannot run |
| `RenderChat(chat)` | what the template writes for a conversation, the prompt `Chat` gives the model, without running it |
| `StreamCompletion(text, options)` | the same as `Complete`, a piece at a time |
| `HasChatTemplate()` | whether the folder gave a template that runs, so that `Chat` can answer |
| `GetContextLength()`, `GetStopTokenIds()`, `GetTokenizer()`, `GetGraphPath()` | what was read from the folder |
| `GetError()` | why the model did not open, or the last call returned `Nil` |

`options` may be `Nil` for the folder's defaults.

### Options

| Setter | Meaning | A new `TextOptions` |
|---|---|---|
| `SetMaxTokens(n)` | the most tokens of the reply, the stop token included | until the context is full; the folder's default options also stop at its [`max_length`](#the-folders-max_length), which `SetMaxTokens` replaces |
| `SetTemperature(t)` | 0 is greedy: always the likeliest token | 0 |
| `SetTopK(k)` | draw from the `k` likeliest; 0 is no limit | 0 |
| `SetTopP(p)` | draw from the likeliest that together have probability `p` | 1 |
| `SetRepetitionPenalty(r)` | the score of a token already in the prompt or reply is divided by `r` | 1 |
| `SetSeed(n)` | the same seed gives the same draws | drawn for each call |
| `SetStop(strings)` | the reply ends before any of them; one may hold a special token's text, such as `<\|im_start\|>`, which the reply never shows | none |

The setters return the options, so they chain. A new `TextOptions` is greedy; `GetDefaultOptions` gives what the folder asks for, which for many chat models is sampling (Qwen2.5 asks for temperature 0.7, top-k 20, top-p 0.8 and a penalty of 1.1). For a result you can repeat, set the temperature to 0 or set a seed.

#### The folder's `max_length`

A `max_length` in the folder's sampling defaults counts the prompt and the reply together. What a long prompt gets depends on the file the value is from, each read as its own library reads it:

| The prompt | `generation_config.json` (`transformers`) | `genai_config.json` `search` (ONNX Runtime GenAI) |
|---|---|---|
| under `max_length` | `max_length` less the prompt's tokens | the same |
| `max_length` tokens or more | a reply of up to `max_length` tokens (`transformers` raises an error here) | refused, as there is no budget left for a reply |
| any, where `max_length` is 20 | a reply of up to 20 tokens: `transformers` writes 20 where none was set, and reads it as the length of the reply | 20 is a budget like any other |

The context limits the reply in every case, and a `max_length` of the context or more limits nothing. A prompt just under `max_length` gets a short reply that stops with `length`. `SetMaxTokens(n)` (a request's max tokens, for an `AiModel`) replaces the folder's `max_length`, also a budget, and is kept as given. A prompt that fills the context is refused.

The order of the sampling steps is that of Hugging Face's `transformers`: repetition penalty, temperature, top-k, top-p. A folder that asks for something else, such as `min_p` while sampling or `no_repeat_ngram_size`, does not open.

### The reply, and what to report

| `TextReply` | |
|---|---|
| `GetText()` | the text, without the stop token or stop string |
| `GetPrompt()` | what the model was given, as the template wrote it |
| `GetInputTokens()`, `GetOutputTokens()`, `GetTokenIds()` | the counts and the ids written |
| `GetStopReason()` | `end` (a stop token or stop string) or `length` (max tokens, the folder's `max_length` or a full context) |
| `GetStopString()` | the stop string that ended it, or `Nil` |
| `GetSeed()` | the seed of the draws, set or drawn |
| `IsKvCacheUsed()` | false when the graph has no KV cache and ran the whole sequence for each token |

For an experiment, record the model's commit (`ModelStore`), the prompt, the options, the seed and the execution provider. A reply is repeated by the same model, prompt, options and seed on the same ONNX Runtime and provider. Another runtime version, provider or machine can differ in the last bits of a score, and so take the other of two nearly equal tokens.

### Streaming

```ruby
stream := generator->Stream(chat, options);
if(stream <> Nil) {
  while(stream->HasNext()) {
    stream->Next()->Print();
  };
  if(stream->GetError() <> Nil) {
    stream->GetError()->ErrorLine();
  };
  stream->Close();
};
```

The pieces joined are the text `Chat` gives. A character made of several tokens is given whole, and text that a later token could still change, or that may be the start of a stop string, is held until it is certain. `GetReply()` gives the `TextReply` once the stream has ended, and `GetPrompt()` what the model was given, from the start.

A model can have token ids its tokenizer has no text for. A reply that writes one fails, naming the id.

### What is read from the folder

| What | From |
|---|---|
| the graph | the `model` setting, else `model.onnx`, else `onnx/model.onnx`, else the file `genai_config.json` names, else `onnx/model_q4.onnx` |
| the tokenizer | `tokenizer.json`, with `tokenizer_config.json` |
| the chat template | as [`ChatTemplate->Load`](#chat-templates) |
| the context length | `config.json`, else `genai_config.json`; less for a vision-language model with wide embeddings, [as below](#pictures-in-a-conversation) |
| stop tokens | `eos_token_id` of `generation_config.json` and `genai_config.json`, and the tokenizer's end token |
| default options | `generation_config.json` (its sampling, `max_new_tokens`, `max_length` and `stop_strings`), else the `search` part of `genai_config.json`, else greedy. For the sampling, a key `generation_config.json` names is its own, `null` included; when it does not name `do_sample`, the search fills the `do_sample`, `temperature`, `top_k`, `top_p` and `repetition_penalty` it leaves out. A `null` or missing setting is the default of transformers and of ONNX Runtime GenAI: `top_k` 50, `top_p` 1, `temperature` 1 and no penalty (`top_k` 0 is no limit). A folder that does not sample keeps its `top_k` and `top_p`, 50 and 1 when it names none, for a call that sets a temperature: with `top_k` 1, as in Microsoft's Phi-3 ONNX folders, such a call stays greedy until it sets `top_k` too. A new `TextOptions` has no `top_k` limit. Beside a `generation_config.json` with no `max_new_tokens` and no `max_length`, the search's length limit is taken, and its `stop_strings` when the first has none. A `max_length` of the context or more limits nothing (see [the folder's `max_length`](#the-folders-max_length)) |

A fact that is needed and missing, or a file that is damaged, fails the open with the reason. So does `do_sample` with a `temperature` under 0.000001, where no draw is made. So does a generation setting that would change the reply and is not applied here, named in the reason: `min_new_tokens`, `min_length` above 1, beam search (`num_beams`, `num_beam_groups`, `num_return_sequences` above 1), `no_repeat_ngram_size`, banned, forced or biased tokens (`bad_words_ids`, `suppress_tokens`, `sequence_bias`, `forced_eos_token_id` and the like), `penalty_alpha`, `guidance_scale`, `max_time`, `token_healing` true, and, with `do_sample`, `min_p`, `typical_p` and the other cutoffs (without `do_sample` the folder opens, and a call that sets a temperature is refused). A value that says nothing (`num_beams` 1, `min_length` 0, an empty list) is let be. The graph has the inputs `input_ids` and, where it declares them, `attention_mask`, `position_ids`, `use_cache_branch` and `past_key_values.*` (FP32 or FP16). Its `logits` may cover every position fed or only the last. Refused by name: a graph that wants another input, an encoder-decoder, three-dimensional position ids, a fixed batch other than 1 and other cache types. A folder with a vision graph [takes pictures](#pictures-in-a-conversation).

- **On the CPU with a DirectML build (the Windows release),** set `intra_op_threads` to the number of physical cores, as `config->Insert("intra_op_threads", "16")`. The default uses every logical processor, which was three times slower on a 16-core machine with Phi-3 Mini.
- **In-place KV buffers, and Phi-3 on DirectML.** A folder whose `genai_config.json` says `past_present_share_buffer`, as Microsoft's Phi-3 ONNX folders do, has a graph built to read and write its KV cache in one buffer. `TextGenerator` runs it that way on the CPU and on DirectML, by opening its session with `kv_share_buffer` set to the context length (see [the session's settings](onnx.md)). On DirectML that is what lets these graphs keep their KV cache: with a cache that grows they write wrong text and report nothing (next bullet). There the buffer is fixed at the context length, 1.6 GB of GPU memory for each reply or open stream of Phi-3 Mini 4k, and the prompt is run a token at a time. Put a smaller number in `kv_share_buffer` yourself to use less: a prompt and reply that would pass it fail with the two numbers, and `GetContextLength()` still says the folder's. Use the folder made for the provider: Microsoft's DirectML folder on `dml`, its CPU folder on `cpu`. Phi-3 Mini 4k wrote 245 tokens a second on an RTX 4090 this way. On the CPU the buffer grows with the reply, and `kv_share_buffer` `0` gives the cache that grows instead. On DirectML a `0` runs such a graph without a KV cache. DirectML also needs every length of the graph fixed. Microsoft's folders name their dimensions as onnxruntime-genai does and are fixed without more; for a graph that names one otherwise, the attention mask's for instance, the generator does not open and the error names the setting to add, such as `free_dimension.mask_length` set to the context length. The folder's word is about the decoder `genai_config.json` names (a folder that names none turns nothing on): a different graph chosen with the `model` option is run as it would be in any folder, without the buffer unless you set `kv_share_buffer` yourself. The named decoder is recognised however its path is written (`./model.onnx`, a full path, and on Windows any case). On another provider the setting does nothing. A vision-language model's decoder takes embeddings, which are not run this way: its folder's word is not read, and a `kv_share_buffer` of your own is refused.
- **DirectML and GroupQueryAttention.** With ONNX Runtime 1.22.1, a graph that uses the `GroupQueryAttention` operator, as Microsoft's Phi-3 ONNX folders do, gives wrong output on DirectML, without an error, when its KV cache grows. Unless its cache is written in place (the bullet above, for text models), such a graph is run there without the cache: the whole sequence for each token, so a long reply slows down as it grows. `IsKvCacheUsed()` is false. Set `ep` to `cpu` to keep the cache.
- **CoreML compiles the graph at each open.** `TextGenerator` turns off the cache of compiled models that other ONNX sessions keep on disk: it is keyed by the graph's path, so a replaced `model.onnx` would run what was compiled from the earlier one. A `ModelCacheDirectory` of your own in the settings is used, with that fault: clear it when the model's files change, or a model replaced at the same path can run what was compiled from the earlier one while a log names the new file.
- **One thread per generator.** Its tokenizer caches what it has merged.
- **One reply or many.** Each call has its own KV cache, freed when the reply is done or the stream is closed.
- **It replaces `Phi3Session`,** `Phi3Result` and `Phi3Tokenizer` of `API.Onnx`, which still work in 2026.12.1 and are removed in the release after.

## Pictures in a conversation

The same `TextGenerator` opens a vision-language model, such as Phi-3 Vision or SmolVLM, from its folder. `AddImage` puts a picture (the bytes of a PNG or JPEG file) before the text of the user's last message:

```ruby
use API.LocalModels, System.IO.Filesystem;

class Look {
  function : Main(args : String[]) ~ Nil {
    generator := TextGenerator->New(args[0]);   # the model folder
    if(<>generator->IsOpen()) {
      generator->GetError()->ErrorLine();
      return;
    };
    leaving { generator->Close(); };
    if(<>generator->AcceptsImages()) {
      "this model takes text only"->ErrorLine();
      return;
    };

    chat := ChatPrompt->New();
    chat->AddUser("What is in this picture?");
    chat->AddImage(FileReader->ReadBinaryFile(args[1]));

    reply := generator->Chat(chat, generator->GetDefaultOptions()->SetMaxTokens(128));
    if(reply = Nil) {
      generator->GetError()->ErrorLine();
      return;
    };
    reply->GetText()->PrintLine();
  }
}
```

```text
$ obc -src look.obs -lib "@local_models"
$ obr look.obe models/phi3v street.jpg
```

- `AddImage` returns false when the last message is not the user's or was not added (`AddUser` adds nothing when given `Nil`), or there are no bytes; `Chat` and `Stream` on that conversation then fail with the reason.
- **A picture is read upright.** A photograph's EXIF orientation is applied, so the model sees it as a person does. The publishers' Python processors do not apply it; to compare with one, pass it `ImageOps.exif_transpose(image)`.
- **What is transparent is white.** A PNG, WebP or GIF with transparency is put over white before anything else, as the publishers' processors do through `transformers`' `convert_to_rgb`. `transformers` before the version that composites there (4.38, for one) drops the alpha instead, which shows whatever colour the file holds under it.
- **GIF needs OpenCV 4.12 or later.** The release packages have it. A build against an older OpenCV, such as Ubuntu 24.04's 4.6, refuses a GIF with `an image could not be decoded`; PNG, JPEG and WebP are read by every build.
- A message may have several pictures, and earlier messages keep theirs. `GetImageCount()` and `GetImage(message, number)` give them back.
- Do not write a picture mark such as `<|image_1|>` or `<image>` in a message: the generator writes them, and a message that holds one is refused.
- Streaming, options and the reply are as for text. `GetInputTokens()` counts the picture's tokens, which are many: about 1,000 to 2,500 for one photograph. A prompt longer than the context is refused before the vision graph runs.
- The pictures are prepared and run one at a time, so memory does not grow with the pixels of every picture at once.
- A picture given to a text-only model is an error.
- Each call runs the vision graph again for every picture in the conversation.
- In a conversation of more than one message, an `idefics3` chat template has to write each message's pictures beside that message's text: its picture marks do not say whose they are. A template that writes the pictures at another turn, reorders the messages or leaves out the text of a message that has pictures is refused. A Phi-3 Vision template that writes a picture's message twice is refused too.
- A prompt and its reply also have their embeddings held, at most 2^28 numbers. Where that is fewer tokens than the model's own context, it is the context, and `GetContextLength()` says it: Phi-3 Vision, with 3,072 numbers a token, has 87,381 rather than 131,072. A longer prompt is refused before any graph runs.
- The pictures' features are held together until the reply starts, at most 2^28 numbers (1 GB). A conversation past that is refused once the first picture has shown how wide they are.
- A folder that would need more than 2^26 numbers (512 MB) for one picture's tensor, by its `crop_size` and `num_crops` or its tile size, is refused when it is opened.
- An embedding graph that takes `image_features` itself has to put each row at its own image position. This is checked at the start of every reply, and a graph that does otherwise is refused.

### The folders that work

| Processor | Models | What happens to a picture |
|---|---|---|
| `phi3v` | Phi-3 Vision | scaled to at most `num_crops` tiles of 336 pixels, padded with white, plus one view of the whole picture |
| `idefics3` | SmolVLM, Idefics3 | longest edge resized, cut into tiles (512 pixels for SmolVLM), plus one view of the whole picture |

Any other `image_processor_type` is refused by name. Proven on Phi-3 Vision 128K (the ONNX CPU and DirectML INT4 exports) and SmolVLM-256M-Instruct.

| What | From |
|---|---|
| vision, embedding and decoder graphs | the model description's `graphs` (`vision`, `embedding`, `decoder`), else `genai_config.json`, else `onnx/vision_encoder.onnx`, `onnx/embed_tokens.onnx` and `onnx/decoder_model_merged.onnx` |
| the processor | `image_processor_type` in `preprocessor_config.json` or `processor_config.json`, or the `Phi3ImageTransform` of an ONNX Runtime GenAI folder |
| sizes, mean, deviation, filter | the same files |
| image token, tokens for each tile | `config.json`, the processor config and the tokenizer |

The publisher's Phi-3 Vision processor fixes the tile at 336 pixels and uses CLIP's mean and deviation; its exports do not say so, and these are the values used unless `preprocessor_config.json` sets `crop_size`, `image_mean` or `image_std`. A model description may name other graph files:

```json
{"graphs": {"vision": "vision_fp16.onnx", "embedding": "embed_fp16.onnx", "decoder": "decoder_q4.onnx"}}
```

Such a description has `graphs` and nothing else: another setting, or another graph, is refused, so an `image` block does not pass for a change of the picture's size.

The `model` setting names the decoder alone, and the folder's own is then not looked for. Where the decoder it names takes `input_ids` and not `inputs_embeds`, it is a text model's: the folder opens as that text model, and no vision file is looked for. A folder with `onnx/vision_encoder.onnx` but not all three graphs, and with a text decoder (`model.onnx`, `onnx/model.onnx`, the one `genai_config.json` names or `onnx/model_q4.onnx`), is opened as a text model.

The session settings (`ep`, `intra_op_threads` and the rest) apply to all three graphs. With none, a graph that does not open on the default provider is opened on the CPU, for a text model too, and `kv_cache` set to `off` (a vision-language model's setting; a text model is refused with it) runs the whole sequence for each token, to compare with.

- **Choose the export for the device.** Microsoft's `cpu-int4` Phi-3 Vision export runs on the CPU only: on DirectML its decoder fails with an ONNX Runtime error. Open it with `ep` set to `cpu`, or use the `directml-int4` export.
- **It replaces `Phi3VisionSession`** of `API.Onnx`, which still works in 2026.12.1 and is deprecated. The replies are not identical: the old class resizes pictures differently from the model's publisher, and this one follows the publisher.

## A local model as an `AiModel`

`LocalTextModel` (`API.AI`) is a model folder behind the same calls as [a provider's model](ai_api.md): `Generate`, `Stream`, `AiChat`, `StructuredCall`, `AiLog` and [`Agent`](agent.md). Nothing is sent anywhere and no key is needed. It is in a library of its own, `ai_api_local`, so that a program that only calls providers does not link ONNX Runtime. The program is [`local_model.obs`](../../programs/examples/libraries/local_model.obs):

```ruby
use API.AI;

class Ask {
  function : Main(args : String[]) ~ Nil {
    model := LocalTextModel->New(args[0]);   # the model folder
    if(<>model->IsOpen()) {
      model->GetError()->ErrorLine();
      return;
    };
    leaving { model->Close(); };

    chat := AiChat->New(model);
    chat->SetSystem("Answer in one short sentence.");
    chat->SetOptions(AiOptions->New()->SetTemperature(0.0)->SetMaxTokens(80));

    reply := chat->Send("Why is the sky blue?");
    text := reply->IsOk() ? reply->GetText() : reply->GetError();
    text->PrintLine();
  }
}
```

```text
$ obc -src ask.obs -lib "@ai_api_local"
$ obr ask.obe models/qwen2.5-0.5b-instruct
```

`LocalTextModel->New(folder, config)` takes `TextGenerator`'s settings, such as `model`, `ep` and `intra_op_threads`. `SetMaxTokens` and `SetTemperature` set values for every call, and `SetChatTemplate` a template of your own. `Close()` frees the model; a stream that is open can still be read.

A setting that would not be applied stops the open: ONNX Runtime's cpu provider takes no options, so with `ep` `cpu` (or a build whose default is the cpu) only the session's own settings are taken (`intra_op_threads`, `inter_op_threads`, `graph_optimization`, `execution_mode`, `mem_pattern`, `cpu_mem_arena` and `session_config.` entries). A switch among those entries, such as `session_config.session.disable_prepacking`, takes `"0"` or `"1"` and no other value; ONNX Runtime passes over a key it does not know, so a misspelled one does nothing. On macOS with no `ep`, a graph that CoreML cannot open is opened on the cpu, with those settings, and `GetSettings` says `cpu`. A session that fails for a provider you named, or with a provider's options, is not tried again without them; an empty `ModelCacheDirectory` is not such an option, as it only turns a cache off.

| It takes | |
|---|---|
| options | `max_tokens`, `temperature`, `top_p`, `top_k` (at most that many candidates: of equal scores at the cut, the lower token ids), `seed`, `stop`, and the repetition penalty as `Set("repetition_penalty", value)` |
| conversations | a system prompt, user and assistant turns, text parts (a message with parts is sent as its parts, not as its `GetText()`) |
| completions | `AiRequest->Completion(text)`, which needs no chat template; with `SetRaw(true)`, without the start token the tokenizer puts in front of a text |
| replies | whole and streamed, with the same text, stop reason and token counts |

An option that is not set is the folder's own, as for `TextGenerator`. A reply stops with `end` at a stop token or stop string, and with `length` at `max_tokens`, the folder's `max_length` or a full context; `GetRawStopReason()` is `stop_token`, `stop_string`, `max_tokens`, `max_length` or `context_length`. `GetRaw()` holds the seed of the draws, whether the KV cache was used, and the stop string that ended the reply.

What it can't do fails, and the model is not run:

- **Tools.** A model folder does not say how a tool call is read back, so a request with tools, or a conversation with tool calls or results, fails as `UNSUPPORTED`. An `Agent` with no tools runs; one with tools fails.
- **Schemas** are not sent to the model: `SetSchema` fails as `UNSUPPORTED`. `StructuredCall`, which puts the schema into the system prompt and checks the answer, works, and so does `reply->GetJson()` with a lenient request.
- **Images, audio and documents**, and every option not in the table above. `SetLenient(true)` leaves out options only.
- **A conversation that the chat template does not write whole.** Every turn's words reach the model, or the call fails. The template is run twice, on the conversation and on the same one with a number in place of each message; the prompt sent has to be the second with each message's words put back where its number stands. The words may be as they are (with or without the spaces and new lines around them), as JSON writes them (`tojson`, with or without `ensure_ascii`), or, for an earlier answer, without the reasoning before its `</think>` (one that starts its line, or the only one of an answer that opens with `<think>`). A system prompt set to `""` is an empty system turn, as a provider is sent it; only an unset one is left out. So a template fails that leaves a turn out, cuts it, changes it (capitals, HTML escapes, new lines replaced, reasoning marked some other way), or writes other text around a turn depending on what it says. Use a completion, or `TextGenerator`, which checks none of this.
- **`top_p` or `top_k` at a temperature of 0**, or one under 0.000001, which counts as 0, whether that is the folder's own, the model's or the request's: the likeliest token is always taken, so they would do nothing (`top_k` 1 and `top_p` 1 say the same, and are accepted). That is `UNSUPPORTED`. Set a temperature above 0, or `SetLenient(true)` to leave them out; `GetDropped()` on the reply names them.

A generation that breaks is a `PROTOCOL` failure, never a short reply that looks finished; a score from the graph that is NaN or +Inf breaks it. A deadline (`SetDeadlineMs`, which `Agent` sets) is looked at before and after each token, so a reply whose last token is made too late is a `TIMEOUT`; one that has its last token is done, however late its stream is read, and closing it keeps the reply when that token was also its last piece of text. With a log, the time counts from the call: reading an earlier stream to its end and identifying the model are part of it (an `Agent` with a log identifies the model before the time of its first call starts). Time spent waiting for another call's token counts too. A token that is being made is not interrupted, the first of which reads the whole prompt.

One model can be shared by several threads; their tokens are written one at a time.

**Which model answered.** `GetSettings()`, which an `AiLog` records, identifies the model by the SHA-256 of the graph, of the files the graph names as holding its weights, and of the tokenizer and configuration files; for a vision-language folder also of its vision and embedding graphs and their weights, its model description and the picture processor's settings, since they shape the reply to text too; a snapshot that `ModelStore` fetched has its repository and commit too. The execution provider that ran (`cpu` where the build's own could not open the decoder, and `ep_vision` or `ep_embedding` for a picture graph that alone ran there), the session's other settings and whether an endpoint is set are recorded beside it. That names the provider the session was opened with, not where each operation ran: ONNX Runtime may place some nodes of a `dml` or `cuda` session on the CPU, and a log does not see it. Such a folder is chatted with in text: `LocalTextModel` refuses pictures. Which files the model is made of is settled when it opens, so changing the current folder afterwards does no harm. They are read once, the first time a call is recorded or replayed (some seconds for a model of a few GB), and if one had changed by then since the model opened, that call fails. That is told by each file's size and bytes, not its time; of a file over 16 MiB, the open looks at 64 blocks spread over it. Files changed after that first reading are not looked at again: the log goes on naming what the model opened, which is what answers. A replay does not run the model, and a model opened on other files does not replay it. `SetChatTemplate` reads the folder's special tokens again; if their files have changed since the open, it returns false, keeps the template it had, and recorded and replayed calls fail from then on.

**What a log holds of a reply.** `GetResponseBody()`, kept while a log records, holds the text, the stop reason and the seed, but no token ids: a log takes [keys](ai_api.md) out of the text, and the ids would spell them out again. A call whose reply held a key can't be replayed: the replay stops and says why, since it would hand back a `[REDACTED:...]` mark in place of what the model said.

## Main classes

| Class | What you do with it |
|---|---|
| `ModelStore` | `Add`, `Fetch`, `Update` a project's models; `GetNames`, `GetCommit`, `GetLicense`, `GetVariant`, `GetDescription`, `GetError` |
| `ModelCache`, `CachedModel` | `List`, `Verify`, `Remove`; `GetCacheDir`, `GetError` |
| `TextGenerator`, `TextOptions` | chat with a text or vision-language model, or have it continue a text |
| `TextReply`, `TextStream` | what it wrote, at once or a piece at a time |
| `TextClassifier`, `Prediction` | classify text with a fine-tuned BERT-family model |
| `ImageClassifier`, `ImageEmbedder` | name what is in a picture; a picture as numbers |
| `ObjectDetector`, `ObjectBox`, `DetectionDecoder` | find objects in a picture |
| `FaceDetector`, `FaceEmbedder` | find faces and compare people |
| `ImageSegmenter`, `SegmentationMask`, `SegmentRegion`, `SegmentationDecoder`, `ClassScores` | say what each pixel of a picture is part of |
| `PoseEstimator`, `Pose`, `Keypoint`, `PoseDecoder`, `KeypointDecoder` | find the joints of a body |
| `ImagePreprocessor`, `ImageInput` | make an image a graph's input tensor |
| `BertEmbedder` | turn text into vectors |
| `TextTokenizer` | a model folder's tokenizer: `Encode`, `Decode` |
| `TextNormalizer` | write English numbers, dates, money and the like as they are read |
| `SpeechRecognizer`, `SpeechOptions`, `SpeechTranscript`, `SpeechSegment` | turn speech into text with a Whisper model on this machine |
| `VoiceSynthesizer`, `VoiceReply`, `VoiceInfo` | speak English text with a voice model on this machine |
| `ChatTemplate`, `ChatPrompt` | write a conversation in a model's own format |
| `LocalTextModel` (`API.AI`, library `ai_api_local`) | use a model folder as an `AiModel` |
| `LocalSynthesizer` (`API.AI`, library `ai_api_local`) | use a voice model folder as an `AiSynthesizer` |
| `LocalTranscriber` (`API.AI`, library `ai_api_local`) | use a Whisper model folder as an `AiTranscriber` |

## More

- [Model downloads (`HubClient`)](ai_hub.md)
- [Which models the bindings expect](../MODELS.md)
- [API reference](https://www.objeck.org/api/latest/)
- Source: [`local_models_store.obs`](../../core/compiler/lib_src/local_models_store.obs), [`local_models_bert.obs`](../../core/compiler/lib_src/local_models_bert.obs), [`local_models_tokenizer.obs`](../../core/compiler/lib_src/local_models_tokenizer.obs), [`local_models_template.obs`](../../core/compiler/lib_src/local_models_template.obs), [`local_models_template_run.obs`](../../core/compiler/lib_src/local_models_template_run.obs), [`local_models_text.obs`](../../core/compiler/lib_src/local_models_text.obs), [`local_models_image.obs`](../../core/compiler/lib_src/local_models_image.obs), [`local_models_vision.obs`](../../core/compiler/lib_src/local_models_vision.obs), [`local_models_segment_pose.obs`](../../core/compiler/lib_src/local_models_segment_pose.obs), [`query_vision_local.obs`](../../core/compiler/lib_src/query_vision_local.obs), [`local_models_voice.obs`](../../core/compiler/lib_src/local_models_voice.obs), [`local_models_speech.obs`](../../core/compiler/lib_src/local_models_speech.obs), [`ai_api_local.obs`](../../core/compiler/lib_src/ai_api_local.obs)
