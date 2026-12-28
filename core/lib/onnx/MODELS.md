# ONNX Models for Objeck

This document lists the ONNX models used by the Objeck ONNX library (`-lib models,opencv,cipher,json,onnx`). Models are too large for the git repository and must be downloaded separately.

## Computer Vision Models

### YOLOv11 (Object Detection)
- **File**: `yolov11.onnx`
- **Source**: [Ultralytics YOLOv11](https://docs.ultralytics.com/models/yolo11/)
- **Export**: `yolo export model=yolo11n.pt format=onnx`
- **Labels**: COCO 80-class labels (`yolo_labels.txt`)

### ResNet-34 (Image Classification)
- **File**: `resnet34.onnx`
- **Source**: [ONNX Model Zoo - ResNet](https://github.com/onnx/models/tree/main/validated/vision/classification/resnet)
- **Labels**: ImageNet 1000-class labels (`resnet_labels.txt`)

### DeepLabV3 (Semantic Segmentation)
- **File**: `deeplabv3.onnx`
- **Source**: [ONNX Model Zoo - DeepLab](https://github.com/onnx/models/tree/main/validated/vision/object_detection_segmentation)
- **Labels**: PASCAL VOC/Cityscapes labels (`deeplab_labels.txt`)

### OpenPose (Human Pose Estimation)
- **File**: `openpose.onnx`
- **Source**: [CMU OpenPose](https://github.com/CMU-Perceptual-Computing-Lab/openpose)
- **Labels**: 17 COCO keypoint labels (`openpose_labels.txt`)

## Phi-3 Text (SLM Text Generation)

### Phi-3 Mini 4K Instruct - DirectML INT4
- **Files**: `model.onnx`, `model.onnx.data`
- **Source**: [microsoft/Phi-3-mini-4k-instruct-onnx](https://huggingface.co/microsoft/Phi-3-mini-4k-instruct-onnx)
- **Variant**: `directml/directml-int4-awq-block-128`
- **Size**: ~2 GB
- **Download**:
  ```bash
  pip install huggingface_hub
  huggingface-cli download microsoft/Phi-3-mini-4k-instruct-onnx \
    --include "directml/directml-int4-awq-block-128/*" \
    --local-dir phi3-mini
  ```
- **Precision**: INT4 AWQ block-128 (weights), FP16 (KV cache)

## Phi-3 Vision (Multimodal Image Understanding)

### Phi-3 Vision 128K Instruct - DirectML INT4
- **Files**:
  - `phi-3-v-128k-instruct-vision.onnx` + `.data` (270 MB, vision encoder)
  - `phi-3-v-128k-instruct-text-embedding.onnx` + `.data` (188 MB, text embedding)
  - `model.onnx` + `.data` (2.0 GB, text decoder)
  - `tokenizer.json`, `genai_config.json`, etc.
- **Source**: [microsoft/Phi-3-vision-128k-instruct-onnx-directml](https://huggingface.co/microsoft/Phi-3-vision-128k-instruct-onnx-directml)
- **Variant**: `directml-int4-rtn-block-32`
- **Total Size**: ~2.5 GB
- **Download**:
  ```bash
  pip install huggingface_hub
  huggingface-cli download microsoft/Phi-3-vision-128k-instruct-onnx-directml \
    --include "directml-int4-rtn-block-32/*" \
    --local-dir phi3v
  ```
- **Precision**: INT4 RTN block-32 (vision + decoder weights), FP16 (embedding + KV cache)
- **Used by**: `API.LocalModels.TextGenerator` with `ChatPrompt->AddImage` (`-lib "@local_models"`). Microsoft's
  `onnx-cpu` export works too, on the CPU provider only.

## SmolVLM (a small vision-language model)

- **Files**: `onnx/{vision_encoder,embed_tokens,decoder_model_merged}.onnx` (~1 GB together), with `config.json`,
  `preprocessor_config.json`, `processor_config.json`, `tokenizer.json`, `tokenizer_config.json`,
  `generation_config.json` and `chat_template.json`
- **Source**: [HuggingFaceTB/SmolVLM-256M-Instruct](https://huggingface.co/HuggingFaceTB/SmolVLM-256M-Instruct)
- **Used by**: `API.LocalModels.TextGenerator`, as above

## Face Recognition Models (InsightFace buffalo_l)

Two models from the [InsightFace buffalo_l](https://github.com/deepinsight/insightface/releases/tag/v0.7) pack.

### SCRFD 10G-KPS (Face Detection)
- **File**: `det_10g.onnx`
- **Size**: ~17 MB
- **Input**: 640×640 RGB, normalized `(px - 127.5) / 128`
- **Output**: bounding boxes + 5-point facial landmarks for each detected face

### ArcFace R50 (Face Recognition)
- **File**: `w600k_r50.onnx`
- **Size**: ~174 MB
- **Input**: 112×112 aligned face crop, normalized `px / 127.5 - 1.0`
- **Output**: 512-dimensional L2-normalized embedding; cosine similarity >0.35 indicates the same person

**Download** (both files are inside `buffalo_l.zip`):
```bash
curl -L -o buffalo_l.zip \
  https://github.com/deepinsight/insightface/releases/download/v0.7/buffalo_l.zip
unzip buffalo_l.zip det_10g.onnx w600k_r50.onnx -d data/models/
```

## Text Encoders (BERT family)

Used by `API.LocalModels.BertEmbedder` (`-lib "@local_models"`) for
sentence embeddings; the encoder is frozen and a classifier is trained on its output
(`docs/ML_BERT_DESIGN.md`). Any BERT-family export with this signature works:

| Tensor | Type | Shape |
|---|---|---|
| `input_ids` | INT64 | [batch, sequence] |
| `attention_mask` | INT64 | [batch, sequence] (optional) |
| `token_type_ids` | INT64 | [batch, sequence] (absent from DistilBERT) |
| `last_hidden_state` | FP32 | [batch, sequence, hidden] |
| `pooler_output` | FP32 | [batch, hidden] (optional; BERT has it, DistilBERT does not) |

- **Files**: `model.onnx` and the model's `vocab.txt` (WordPiece, one token per line)
- **Source**: e.g. [bert-base-uncased](https://huggingface.co/bert-base-uncased), exported with
  dynamic axes:
  ```bash
  pip install optimum[exporters]
  optimum-cli export onnx --model bert-base-uncased bert-base-uncased-onnx/
  ```
  The output directory holds `model.onnx` and `vocab.txt`. An uncased model takes the
  embedder's default tokenizer; a cased one needs `WordPieceTokenizer->New(vocab, false, false)`.
- **Size**: ~440 MB (bert-base), ~90 MB (all-MiniLM-L6-v2)
- An export with fixed axes works when its sequence length equals the embedder's `max_len`.

## Expected Directory Layout

```
data/models/
  det_10g.onnx             # SCRFD face detector
  w600k_r50.onnx           # ArcFace R50 recognizer
  yolov11.onnx
  resnet34.onnx
  deeplabv3.onnx
  openpose.onnx
  phi3/
    directml/directml-int4-awq-block-128/
      model.onnx
      model.onnx.data
  phi3v/
    directml-int4-rtn-block-32/
      phi-3-v-128k-instruct-vision.onnx
      phi-3-v-128k-instruct-vision.onnx.data
      phi-3-v-128k-instruct-text-embedding.onnx
      phi-3-v-128k-instruct-text-embedding.onnx.data
      model.onnx
      model.onnx.data
      tokenizer.json
      genai_config.json
```

## Runtime Dependencies

### Windows x64 (DirectML)
The DLLs ship in the package's `bin`; nothing to install. `deploy_windows.cmd` takes them from the NuGet packages listed in `vs/packages.config`:
- `onnxruntime.dll` (ONNX Runtime 1.22.1 with DirectML)
- `onnxruntime_providers_shared.dll`
- `DirectML.dll`: Windows 10 1903 and later include it; the 1.15.4 redistributable is copied only when the build machine has none.

### Windows ARM64 (QNN)
`deploy_windows.cmd` builds against the runtime vendored in `eq/qnn/win/onnx/arm64` and copies its DLLs into `bin`.

### Linux (CPU)
- `libonnxruntime.so.1.22.1` (ONNX Runtime, a CPU-only build) ships inside the Linux x64 and Linux ARM64 packages, beside `libobjk_onnx.so` in `lib/native`; nothing to install. `eq/build.sh cpu` links the same copy, vendored in `eq/cuda/lib/x64/lib` or `eq/cuda/lib/arm64/lib` (the aarch64 runtime was vendored in v2026.10.0, `fc454eced8`).

### Linux (CUDA)
- Not shipped. The vendored runtime is CPU-only, so the Linux package is built with `eq/build.sh cpu`.
- The provider is chosen per session (`ep=cuda`), so CUDA needs no special build of `libobjk_onnx`; it needs a CUDA-enabled ONNX Runtime, the NVIDIA driver, CUDA 12 and cuDNN 9. The shipped library is linked to the vendored 1.22.1 symbol version, so build one against your runtime, which must be 1.22 or later: `ORT_ROOT=<dir holding libonnxruntime.so> ./build.sh cpu` (or `./build.sh cuda` to also make `cuda` the default provider), then put that directory on `LD_LIBRARY_PATH`. Against the vendored CPU-only runtime, `ep=cuda` is refused and the error lists the providers the runtime does have.

### macOS (CoreML)
- `libonnxruntime.1.dylib` (ONNX Runtime 1.30.0) ships inside the macOS package, beside `libobjk_onnx.dylib`; nothing to install. Needs macOS 14 or later.
- CoreML EP accelerates on Apple Neural Engine / GPU. When no `ep` is given and CoreML cannot build the session, the library announces it and falls back to CPU; `ep=coreml` asked for CoreML by name and gets the error instead.

## Special Tokens (Phi-3 Family)

| Token | ID | Usage |
|---|---|---|
| `<\|endoftext\|>` | 32000 | EOS / padding |
| `<\|assistant\|>` | 32001 | Assistant turn start |
| `<\|system\|>` | 32006 | System prompt |
| `<\|end\|>` | 32007 | End of turn |
| `<\|user\|>` | 32010 | User turn start |
| `<\|image\|>` | 32044 | Image placeholder (Vision only) |
