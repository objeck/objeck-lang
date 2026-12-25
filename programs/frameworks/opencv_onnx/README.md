# Vision and ONNX demos

Programs that run vision and language models on your own machine with OpenCV and ONNX Runtime: classifying and segmenting pictures, finding objects, poses and faces, and Phi-3. Read [docs/libraries/onnx.md](../../../docs/libraries/onnx.md) and [docs/libraries/opencv.md](../../../docs/libraries/opencv.md) first.

**No models are included.** [docs/MODELS.md](../../../docs/MODELS.md) says where to get them. Most programs take a folder argument and look for `models/<name>.onnx` and its labels inside it.

## Run one

```text
obc -src demo_resnet.obs -lib onnx,models,opencv,cipher,json
obr demo_resnet.obe data/media/dog.jpg data
```

Every `.obs` file here compiles with that `-lib` line. That second command needs `data/models/resnet34.onnx` and `data/models/resnet_labels.txt`; the programs were compiled, not run, when this page was written.

| File | What it is for | Arguments |
|---|---|---|
| [`demo_resnet.obs`](demo_resnet.obs) | say what a picture shows | `<image> <data folder>` |
| [`demo_yolo.obs`](demo_yolo.obs) | find objects with a fine-tuned YOLO model (`yolov11-ft.onnx`) | `<image> <data folder>` |
| [`demo_openpose.obs`](demo_openpose.obs) | find body poses | `<image> <data folder>` |
| [`demo0.obs`](demo0.obs), [`demo_one.obs`](demo_one.obs), [`demo_zero.obs`](demo_zero.obs) | variations that run the models over the frames of a video | `<video> <data folder>` |
| [`prgm2.obs`](prgm2.obs) | another run of the models over a video | `<video> <data folder>` |
| [`prgm0.obs`](prgm0.obs) | load and show pictures with OpenCV only, no model | `<folder holding images/dogs.jpg>` (Windows path separators) |
| [`prgm1.obs`](prgm1.obs) | classify a picture and write the result to `data.json` | `<data folder>` |
| [`face_example.obs`](face_example.obs) | find faces and compare two people | none; files under `data/faces` and `data/models` |
| [`demo_face.obs`](demo_face.obs) | the same pipeline as a set of checks | none; see the download commands at its top |
| [`demo_phi3_explain.obs`](demo_phi3_explain.obs), [`demo_phi3_haiku.obs`](demo_phi3_haiku.obs), [`demo_phi3_list.obs`](demo_phi3_list.obs), [`demo_phi3_math.obs`](demo_phi3_math.obs) | ask Phi-3 one kind of question each | `<model folder>` |
| [`demo_phi3v_colors.obs`](demo_phi3v_colors.obs), [`demo_phi3v_count.obs`](demo_phi3v_count.obs), [`demo_phi3v_describe.obs`](demo_phi3v_describe.obs), [`demo_phi3v_detail.obs`](demo_phi3v_detail.obs) | ask Phi-3 Vision about a picture | `<model folder> <image>` |
| [`ab_resnet.obs`](ab_resnet.obs), [`ab_phi3.obs`](ab_phi3.obs) | check the generic `API.Onnx.Session` against the model-specific classes ([notes](AB_GENERIC_RUN.md)) | see each file's header |
| [`test_all.obs`](test_all.obs) | run the four image models over a folder of test data | `<test data folder>` |
| [`test_face_detect.obs`](test_face_detect.obs) | check that face detection returns faces | `<det model> <image> [minimum faces]` |

## Other files

| File | What it is for |
|---|---|
| `data/` | label lists and sample pictures |
| `tests/` | labels, a video and images used by the test programs |
| `data.json` | a saved `prgm1` result |
| `build_onnx.cmd`, `build_opencv.cmd` | the maintainer's native-library build. **Do not run them on an installed or release tree: they delete every `.dll` in that tree's `bin` folder** and in the VM build folder before copying new ones |
