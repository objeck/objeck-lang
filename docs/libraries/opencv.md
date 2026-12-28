# OpenCV

**In plain words:** Open a picture or video, change it (resize, crop, blur, draw on it) and save it. New to Objeck? [Start here](../GETTING_STARTED.md).

Read, change and write pictures and video from Objeck: resize, crop, draw, filter, find edges and outlines, and work through a video or a camera frame by frame. The library wraps [OpenCV](https://opencv.org/) and is the image half of the [ONNX](onnx.md) models.

| | |
|---|---|
| `use` | `API.OpenCV` |
| Compile with | `-lib opencv,cipher,json` |
| Needs | nothing on Windows and macOS; on Linux, GTK 3 and GStreamer (`tools/install_deps.sh`) |

## Example

The program draws a square and a circle, finds them again and saves their edges. It builds its own input picture, so there is nothing to download. The program is [`opencv.obs`](../../programs/examples/libraries/opencv.obs):

```ruby
use API.OpenCV;

class OpenCvExample {
  function : Main(args : String[]) ~ Nil {
    # start from a black picture built in memory, so no input file is needed
    image := Image->Load(Canvas(200, 120));
    if(image = Nil | image->IsEmpty()) {
      "could not decode the picture"->ErrorLine();
      return;
    };

    # every drawing call returns a new image; a thickness of -1 fills the shape
    white := Scalar->New(255.0, 255.0, 255.0);
    drawn := image->DrawRectangle(Rect->New(20, 30, 60, 50), white, -1);
    drawn := drawn->DrawCircle(Point->New(140, 60), 30, white, -1);

    # edge and outline detection work on brightness alone
    gray := drawn->CvtColor(ColorConversionCodes->BGR2GRAY);
    # blur first, so that pixel noise is not reported as an edge
    edges := gray->GaussianBlur(5, 5, 0.0)->Canny(50.0, 150.0);

    # one outline per shape; the first number of the packed result is the count
    contours := gray->FindContours(RetrievalModes->RETR_EXTERNAL, ContourApproximationModes->CHAIN_APPROX_SIMPLE);
    count := contours[0];
    "{$(gray->Columns())}x{$(gray->Rows())} picture, {$count} outlines"->PrintLine();

    # where each shape is, and how much of the picture it covers
    each(i : count) {
      box := Image->BoundingRect(contours, i);
      area := Image->ContourArea(contours, i);
      "  at ({$(box->GetX())}, {$(box->GetY())}), {$(box->GetWidth())}x{$(box->GetHeight())}, area {$area:.0}"->PrintLine();
    };

    # the file extension picks the format
    if(edges->Save("edges.png")) {
      "wrote edges.png"->PrintLine();
    };
  }

  # A black picture as PPM bytes: a text header followed by three zero bytes
  # per pixel, the simplest format OpenCV can decode from memory.
  function : Canvas(width : Int, height : Int) ~ Byte[] {
    header := "P6\n{$width} {$height}\n255\n"->ToByteArray();
    bytes := Byte->New[header->Size() + width * height * 3];
    each(i : header) {
      bytes[i] := header[i];
    };
    return bytes;
  }
}
```

```text
$ obc -src opencv.obs -lib opencv,cipher,json
$ obr opencv.obe
200x120 picture, 2 outlines
  at (110, 30), 61x61, area 2736
  at (20, 30), 60x50, area 2891
wrote edges.png
```

Both shapes are found, each with its bounding box and area. `edges.png` shows the two outlines in white on black.

How it works:

- `Canvas` builds a PPM picture as bytes and `Image->Load` decodes it. `Load` also takes a file name.
- Drawing and filtering calls hand back a new `Image`, so steps chain: blur, then `Canny`.
- `FindContours` returns one packed `Int[]`. Element 0 is the number of outlines, and `BoundingRect` and `ContourArea` read the rest for you.

## Change a picture file

This reads the `edges.png` the example wrote, shrinks it, keeps the left half, mirrors it and saves a JPEG:

```ruby
use API.OpenCV;

class Photo {
  function : Main(args : String[]) ~ Nil {
    # any format OpenCV reads: PNG, JPEG, BMP and more
    photo := Image->Load("edges.png");
    if(photo = Nil | photo->IsEmpty()) {
      "could not read edges.png"->ErrorLine();
      return;
    };
    "read {$(photo->Columns())}x{$(photo->Rows())}"->PrintLine();

    # half the width and half the height
    small := photo->Resize(0.5, 0.5);
    # keep the left half; 0, 0 is the top left corner
    left := small->Crop(Rect->New(0, 0, 50, 60));
    # 1 mirrors left to right, 0 top to bottom
    mirrored := left->Flip(1);

    # the extension picks the format
    mirrored->Save("shape.jpg");
    "wrote {$(mirrored->Columns())}x{$(mirrored->Rows())} shape.jpg"->PrintLine();
  }
}
```

```text
$ obc -src photo.obs -lib opencv,cipher,json
$ obr photo.obe
read 200x120
wrote 50x60 shape.jpg
```

`Load` returns `Nil` or an empty image when the file cannot be read, so test for both before going on.

## Write and read video

`VideoWriter` makes a video from images and `VideoCapture` reads one back:

```ruby
use API.OpenCV;

class Video {
  function : Main(args : String[]) ~ Nil {
    # Motion JPEG in an AVI file, 10 frames a second
    codec := VideoWriter->FourCC('M', 'J', 'P', 'G');
    writer := VideoWriter->New("moving.avi", codec, 10.0, 160, 120);
    if(<>writer->IsOpen()) {
      "could not create the video"->ErrorLine();
      return;
    };

    # every frame is the same black picture with the circle further right
    blank := Image->Load(Canvas(160, 120));
    white := Scalar->New(255.0, 255.0, 255.0);
    for(i := 0; i < 20; i += 1;) {
      writer->Write(blank->DrawCircle(Point->New(20 + i * 6, 60), 15, white, -1));
    };
    writer->Release();

    # read it back; Read returns Nil after the last frame. For a camera,
    # give VideoCapture its number (0 is the first) in place of a file name
    capture := VideoCapture->New("moving.avi");
    if(<>capture->IsOpen()) {
      "could not open the video"->ErrorLine();
      return;
    };
    frames := 0;
    frame := capture->Read();
    while(frame <> Nil) {
      if(frame->IsEmpty()) {
        break;
      };
      frames += 1;
      frame := capture->Read();
    };
    capture->Release();
    "read back {$frames} frames"->PrintLine();
  }

  function : Canvas(width : Int, height : Int) ~ Byte[] {
    header := "P6\n{$width} {$height}\n255\n"->ToByteArray();
    bytes := Byte->New[header->Size() + width * height * 3];
    each(i : header) {
      bytes[i] := header[i];
    };
    return bytes;
  }
}
```

```text
$ obc -src video.obs -lib opencv,cipher,json
$ obr video.obe
read back 20 frames
```

To show pictures on screen instead of saving them, call `image->Show("title")`.

## Main classes

| Class | What you do with it |
|---|---|
| `Image` | `Load` and `Save`; `Resize`, `Crop`, `Flip`, `CvtColor`, `GaussianBlur`, `Threshold`, `Canny`, `FindContours`; `DrawRectangle`, `DrawCircle`, `DrawText`; `Show`. For a model's input: `LoadColor` (three 8-bit channels whatever the file holds), `Resample` (Pillow's filters), `Pad`, `ToTensor`, `AlignPoints`, `SampleRegion`. For its output: `PaintClasses` |
| `ClassMap` | from a segmentation model's scores to a class for each pixel (`ArgMax`), and each class's outlines (`Outlines`) |
| `VideoCapture` | `Read` frames from a file or a camera; `IsOpen`, `Release` |
| `VideoWriter` | `Write` frames to a video file; `FourCC` picks the codec |
| `Point`, `Rect`, `Size`, `Scalar` | positions, areas and colours passed to the calls above |

## More

- [AI guide: computer vision](../AI.md#computer-vision-opencv)
- Run a model on the pictures: [ONNX](onnx.md), [face recognition](face_recognition.md)
- Longer programs: [`programs/frameworks/opencv_onnx/`](../../programs/frameworks/opencv_onnx/)
- [API reference: `Image`](https://www.objeck.org/api/latest/api.opencv-image.html)
- Source: [`opencv.obs`](../../core/compiler/lib_src/opencv.obs)
