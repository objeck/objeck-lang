# Face recognition

**In plain words:** Find the faces in a photo and check whether two photos show the same person. New to Objeck? [Start here](../GETTING_STARTED.md).

Find the faces in a photograph and tell whether two photographs show the same person, on your own machine and with no service involved. One model finds faces and another turns each face into numbers you can compare.

| | |
|---|---|
| `use` | `API.Onnx`, `API.OpenCV` |
| Compile with | `-lib models,opencv,cipher,json,onnx` |
| Needs | the two models below, and your photographs |

## Get the models

The detector and recogniser are part of InsightFace's `buffalo_l` download (about 190 MB). InsightFace sets the terms under which its models may be used, so read them before relying on this.

```bash
curl -L -o buffalo_l.zip https://github.com/deepinsight/insightface/releases/download/v0.7/buffalo_l.zip
unzip buffalo_l.zip det_10g.onnx w600k_r50.onnx
```

## Example

Compare two photographs. The program is [`face_recognition.obs`](../../programs/examples/libraries/face_recognition.obs):

```ruby
use API.Onnx, API.OpenCV;

class FaceExample {
  function : Main(args : String[]) ~ Nil {
    if(args->Size() <> 4) {
      "usage: obr face_recognition.obe <detector.onnx> <recognizer.onnx> <image> <image>"->PrintLine();
      return;
    };

    # one model finds faces, the other describes a face as numbers
    session := FaceSession->New(args[0], args[1]);
    if(<>session->IsOpen() | <>session->IsRecognizerOpen()) {
      "could not load the models"->ErrorLine();
      return;
    };
    leaving { session->Close(); };

    # reduce each photograph to the numbers for its first face
    first := Embedding(session, args[2]);
    second := Embedding(session, args[3]);
    if(first = Nil | second = Nil) {
      return;
    };

    # cosine similarity: the closer to 1, the more alike; 0.35 is the
    # threshold the repository's demo uses, so tune it for your pictures
    similarity := FaceSession->Compare(first, second);
    "similarity: {$similarity:.3}"->PrintLine();
    "same person: {$(similarity > 0.35)}"->PrintLine();
  }

  # the embedding of the first face found in a picture
  function : Embedding(session : FaceSession, path : String) ~ Float[] {
    image := Image->Load(path);
    if(image = Nil | image->IsEmpty()) {
      "could not read {$path}"->ErrorLine();
      return Nil;
    };

    # the session takes encoded image bytes, not the decoded picture;
    # 0.5 is how sure the detector must be that something is a face
    result := session->Recognize(image->Convert(Image->Format->JPEG), 0.5);
    if(result = Nil | result->GetSize() = 0) {
      "no face in {$path}"->ErrorLine();
      return Nil;
    };

    faces := result->GetResults();
    return faces[0]->GetEmbedding();
  }
}
```

```text
$ obc -src face_recognition.obs -lib models,opencv,cipher,json,onnx
$ obr face_recognition.obe det_10g.onnx w600k_r50.onnx first.jpg second.jpg
```

It compiles with this release. Running it needs the models and two photographs, so no output is shown; it prints a similarity score and `true` or `false`.

How it works:

- `FaceSession` is opened with both models. `IsOpen` covers the detector and `IsRecognizerOpen` the recogniser.
- `Recognize` returns each face with its embedding, a list of numbers that is alike for the same person.
- `Compare` gives the cosine similarity of two embeddings. The 0.35 cut is a starting point, not a rule: check it against pictures whose answer you know before trusting it.

## Find faces and draw boxes

With the detector alone you can locate faces without identifying anyone:

```ruby
use API.Onnx, API.OpenCV;

class Faces {
  function : Main(args : String[]) ~ Nil {
    # the detector alone is enough to find faces
    session := FaceSession->New("det_10g.onnx");
    if(<>session->IsOpen()) {
      "could not load the detector"->ErrorLine();
      return;
    };
    leaving { session->Close(); };

    photo := Image->Load("group.jpg");
    if(photo = Nil | photo->IsEmpty()) {
      "could not read group.jpg"->ErrorLine();
      return;
    };
    result := session->Detect(photo->Convert(Image->Format->JPEG), 0.5);
    if(result = Nil) {
      "detection failed"->ErrorLine();
      return;
    };
    "{$(result->GetSize())} face(s)"->PrintLine();

    # draw a green box round each face and save the picture
    faces := result->GetDetections();
    green := Scalar->New(0.0, 255.0, 0.0);
    each(i : faces) {
      photo := photo->DrawRectangle(faces[i]->GetBounds(), green, 2);
    };
    photo->Save("faces.jpg");
  }
}
```

```text
$ obc -src faces.obs -lib models,opencv,cipher,json,onnx
```

Put `det_10g.onnx` and a `group.jpg` in the folder before `obr faces.obe`; the result is written to `faces.jpg`.

## Main classes

| Class | What you do with it |
|---|---|
| `FaceSession` | `Detect` faces; `Recognize` them; `Compare` two embeddings; `Close` |
| `FaceDetectionResult` | `GetSize`, `GetDetections` |
| `FaceDetection` | `GetBounds`, `GetScore`, `GetLandmarks` |
| `FaceRecognitionResult` | `GetSize`, `GetResults` |
| `FaceResult` | `GetDetection`, `GetEmbedding` |

## More

- [Models and where to get them](../MODELS.md#onnx-models), and [the other ONNX sessions](onnx.md)
- Longer programs: [`face_example.obs`](../../programs/frameworks/opencv_onnx/face_example.obs), [`demo_face.obs`](../../programs/frameworks/opencv_onnx/demo_face.obs)
- Measuring how often it is wrong: [face verification with `System.ML.Verification`](../AI.md#face-verification-far-frr-eer-and-clip-embeddings-systemmlverification-systemmlclip)
- [API reference: `FaceSession`](https://www.objeck.org/api/latest/api.onnx-facesession.html)
- Source: [`onnx.obs`](../../core/compiler/lib_src/onnx.obs)
