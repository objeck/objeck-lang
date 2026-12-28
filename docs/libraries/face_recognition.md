# Face recognition

**In plain words:** Find the faces in a photo and check whether two photos show the same person. New to Objeck? [Start here](../GETTING_STARTED.md).

Find the faces in a photograph and tell whether two photographs show the same person, on your own machine and with no service involved. One model finds faces and another turns each face into numbers you can compare.

| | |
|---|---|
| `use` | `API.LocalModels` |
| Compile with | `-lib "@local_models"` |
| Needs | the two models below with their descriptions, and your photographs |

## Get the models

The detector and recogniser are part of InsightFace's `buffalo_l` download (about 190 MB). InsightFace publishes these weights for non-commercial research, so read its terms before relying on them.

```bash
curl -L -o buffalo_l.zip https://github.com/deepinsight/insightface/releases/download/v0.7/buffalo_l.zip
unzip buffalo_l.zip det_10g.onnx w600k_r50.onnx -d buffalo_l
```

The models ship no configuration, so each needs a [model description](local_models.md#a-model-description) that says what it takes. Put these two in the same folder:

`det.json`

```json
{ "task": "face-detection", "model": "det_10g.onnx", "decoder": "scrfd",
  "image": { "size": [640, 640], "resize": "letterbox", "pad": 114, "color": "rgb",
             "scale": 1, "mean": [127.5, 127.5, 127.5], "std": [128, 128, 128] } }
```

`rec.json`

```json
{ "task": "face-embedding", "model": "w600k_r50.onnx", "align": "arcface",
  "image": { "color": "rgb", "scale": 1, "mean": [127.5, 127.5, 127.5],
             "std": [127.5, 127.5, 127.5] } }
```

## Example

Compare two photographs. The program is [`face_recognition.obs`](../../programs/examples/libraries/face_recognition.obs):

```ruby
use API.LocalModels, Collection, System.IO.Filesystem;

class FaceExample {
  function : Main(args : String[]) ~ Nil {
    if(args->Size() <> 3) {
      "usage: obr face_recognition.obe <model folder> <image> <image>"->PrintLine();
      return;
    };

    # one model finds faces, the other describes a face as numbers
    detector := FaceDetector->New(args[0], Described("det.json"));
    embedder := FaceEmbedder->New(args[0], Described("rec.json"));
    if(<>detector->IsOpen() | <>embedder->IsOpen()) {
      reason := detector->GetError();
      reason := reason ?? embedder->GetError();
      reason->ErrorLine();
      return;
    };
    leaving { detector->Close(); embedder->Close(); };

    # reduce each photograph to the numbers for its first face
    first := Embedding(detector, embedder, args[1]);
    second := Embedding(detector, embedder, args[2]);
    if(first = Nil | second = Nil) {
      return;
    };

    # cosine similarity: the closer to 1, the more alike; 0.35 is the
    # threshold the repository's demo uses, so tune it for your pictures
    similarity := FaceEmbedder->Similarity(first, second);
    "similarity: {$similarity:.3}"->PrintLine();
    "same person: {$(similarity > 0.35)}"->PrintLine();
  }

  function : Described(name : String) ~ Map<String, String> {
    config := Map->New()<String, String>;
    config->Insert("description", name);
    return config;
  }

  # the embedding of the first face found in a picture
  function : Embedding(detector : FaceDetector, embedder : FaceEmbedder, path : String) ~ Float[] {
    bytes := FileReader->ReadBinaryFile(path);
    if(bytes = Nil) {
      "could not read {$path}"->ErrorLine();
      return Nil;
    };

    # 0.5 is how sure the detector must be that something is a face
    faces := detector->Detect(bytes, 0.5);
    if(faces = Nil) {
      detector->GetError()->ErrorLine();
      return Nil;
    };
    if(faces->Size() = 0) {
      "no face in {$path}"->ErrorLine();
      return Nil;
    };

    return embedder->Embed(bytes, faces[0]);
  }
}
```

```text
$ obc -src face_recognition.obs -lib "@local_models"
$ obr face_recognition.obe buffalo_l first.jpg second.jpg
```

It prints a similarity score and `true` or `false`.

How it works:

- `FaceDetector->Detect` returns a box for each face, best first, with five landmarks: the eyes, the nose and the corners of the mouth.
- `FaceEmbedder->Embed` turns and scales the face so that its landmarks lie where ArcFace was trained to see them, and returns a list of numbers that is alike for the same person.
- `Similarity` gives the cosine similarity of two embeddings. The 0.35 cut is a starting point, not a rule: check it against pictures whose answer you know before trusting it.

## Find faces and draw boxes

With the detector alone you can locate faces without identifying anyone:

```ruby
use API.LocalModels, API.OpenCV, Collection, System.IO.Filesystem;

class Faces {
  function : Main(args : String[]) ~ Nil {
    config := Map->New()<String, String>;
    config->Insert("description", "det.json");
    detector := FaceDetector->New("buffalo_l", config);
    if(<>detector->IsOpen()) {
      detector->GetError()->ErrorLine();
      return;
    };
    leaving { detector->Close(); };

    bytes := FileReader->ReadBinaryFile("group.jpg");
    faces := detector->Detect(bytes, 0.5);
    if(faces = Nil) {
      detector->GetError()->ErrorLine();
      return;
    };
    "{$(faces->Size())} face(s)"->PrintLine();

    # draw a green box round each face and save the picture
    photo := Image->Load("group.jpg");
    green := Scalar->New(0.0, 255.0, 0.0);
    each(face in faces) {
      area := Rect->New(face->GetX()->As(Int), face->GetY()->As(Int), face->GetWidth()->As(Int),
        face->GetHeight()->As(Int));
      photo := photo->DrawRectangle(area, green, 2);
    };
    photo->Save("faces.jpg");
  }
}
```

```text
$ obc -src faces.obs -lib "@local_models"
```

Put a `group.jpg` beside the `buffalo_l` folder before `obr faces.obe`; the result is written to `faces.jpg`.

## Main classes

| Class | What you do with it |
|---|---|
| `FaceDetector` | `Detect` faces; `Close` |
| `ObjectBox` | a face found: `GetX`, `GetY`, `GetWidth`, `GetHeight`, `GetScore`, `GetLandmarks` |
| `FaceEmbedder` | `Embed` one face; `Similarity` of two embeddings; `Close` |

`FaceSession` of `API.Onnx` did this before 2026.12.1. It still works, is deprecated and is removed in the release after; [what replaces each call](local_models.md#moving-from-the-apionnx-classes).

## More

- [Models and where to get them](../MODELS.md#onnx-models), and [the other vision classes](local_models.md#pictures-classification-detection-and-faces)
- Longer programs: [`face_example.obs`](../../programs/frameworks/opencv_onnx/face_example.obs), [`demo_face.obs`](../../programs/frameworks/opencv_onnx/demo_face.obs)
- Measuring how often it is wrong: [face verification with `System.ML.Verification`](../AI.md#face-verification-far-frr-eer-and-clip-embeddings-systemmlverification-systemmlclip)
- Source: [`local_models_vision.obs`](../../core/compiler/lib_src/local_models_vision.obs)
