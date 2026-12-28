# Objeck and native code: where each library's work happens

Most of the standard library is Objeck. Where a library needs a third-party engine or the operating system, the work crosses into C++. This page shows, for each of those libraries, what is done on each side, the files on the way, and who owns the data. For the classes themselves see [Class maps](CLASS_MAP.md); to write a native library of your own see [native_interface.md](native_interface.md).

One word to watch: a method marked `native` in Objeck source (`method : native : ...`) is **Objeck** that is compiled to machine code on its first call. It is not C++.

## Two ways into native code

```mermaid
flowchart TB
    OBS["An Objeck class<br/>in a .obl library"]
    OBS -->|"DllProxy->CallFunction"| LOAD["obr loads<br/>lib/native/libobjk_*"]
    OBS -->|"a TRAP instruction"| TRAP["code already<br/>inside obr"]
    LOAD --> TP1["ONNX Runtime, OpenCV,<br/>SDL2, mbedTLS, ODBC,<br/>LAME, Eigen"]
    TRAP --> TP2["the operating system,<br/>mbedTLS, nghttp2,<br/>HTTP/3 engine, zlib"]
    click OBS href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/README.md" "Library sources"
    click LOAD href "https://github.com/objeck/objeck-lang/blob/master/docs/native_interface.md" "The native interface"
    click TRAP href "https://github.com/objeck/objeck-lang/blob/master/core/vm/common.cpp" "Trap handlers"
```

| | Native module | Built into the VM |
|---|---|---|
| Used by | ONNX, OpenCV, crypto, ODBC, SDL, audio, machine learning, diagnostics | files, sockets, TLS, HTTP/2, HTTP/3, compression, threads, time |
| Objeck side | [`DllProxy`](../core/compiler/lib_src/lang.obs): `New("libobjk_x")`, then `CallFunction(name, args)` | a method of [`lang.obs`](../core/compiler/lib_src/lang.obs) that the compiler turns into a `TRAP` |
| VM side | [`interpreter.cpp`](../core/vm/interpreter.cpp) loads the file and looks the function up **by name** | [`common.cpp`](../core/vm/common.cpp), numbered by [`trap_table.h`](../core/shared/trap_table.h) |
| Native side | `void name(VMContext&)` exported by the module ([`lib_api.h`](../core/vm/lib_api.h)) | a C++ handler |
| Loaded | at the program's first call, so a program that never calls pays nothing | always |

The name is the only link between an Objeck method and a module function: nothing checks the argument list, so both sides must change together.

## The modules

Each module is built from one folder of `core/lib` and ships as `lib/native/libobjk_<name>` (`.dll`, `.so` or `.dylib`).

| Objeck source | Native source | Module | Third-party code |
|---|---|---|---|
| [`onnx.obs`](../core/compiler/lib_src/onnx.obs) | [`core/lib/onnx`](../core/lib/onnx) | `libobjk_onnx` | ONNX Runtime, OpenCV |
| [`opencv.obs`](../core/compiler/lib_src/opencv.obs) | [`core/lib/opencv`](../core/lib/opencv) | `libobjk_opencv` | OpenCV |
| [`cipher.obs`](../core/compiler/lib_src/cipher.obs) | [`core/lib/crypto`](../core/lib/crypto) | `libobjk_crypto` | mbedTLS |
| [`odbc.obs`](../core/compiler/lib_src/odbc.obs) | [`core/lib/odbc`](../core/lib/odbc) | `libobjk_odbc` | the ODBC driver manager |
| [`sdl2.obs`](../core/compiler/lib_src/sdl2.obs), [`sdl_gl.obs`](../core/compiler/lib_src/sdl_gl.obs) | [`core/lib/sdl`](../core/lib/sdl) | `libobjk_sdl` | SDL2 with image, mixer and ttf; OpenGL |
| [`lame.obs`](../core/compiler/lib_src/lame.obs) | [`core/lib/lame`](../core/lib/lame) | `libobjk_lame` | LAME |
| [`ml_core.obs`](../core/compiler/lib_src/ml_core.obs), [`ml_sparse.obs`](../core/compiler/lib_src/ml_sparse.obs), [`ml_cnn.obs`](../core/compiler/lib_src/ml_cnn.obs), [`nlp.obs`](../core/compiler/lib_src/nlp.obs) | [`core/lib/matrix`](../core/lib/matrix) | `libobjk_ml` | Eigen, plus its own SIMD kernels |
| [`diags.obs`](../core/compiler/lib_src/diags.obs) | [`core/lib/diags`](../core/lib/diags) | `libobjk_diags` | the compiler's own front end |

Everything else in [`lib_src`](../core/compiler/lib_src/README.md), including JSON, XML, regular expressions, CSV, Query, the tokenizers, the AI provider API, agents and the web server, has no module of its own: it is Objeck, reaching native code only through the VM or through one of the libraries above.

## Who owns the data

| What crosses | What happens |
|---|---|
| `Int`, `Float` | read from the argument array; a result is written back into it |
| `String` | read as wide characters; converted to UTF-8 where the third-party API wants bytes |
| Arrays | stay on the Objeck heap and do not move; a module reads them in place or copies them, as the sections below say |
| Returned objects and arrays | created by the module **on the Objeck heap**, in the old generation, and collected like any other |
| Native resources (a model session, a database connection, a window) | stay in native memory; the Objeck object holds an `Int` handle, and `Close` releases it |
| A long call | the module parks the thread first, so other threads can collect garbage meanwhile, and does not touch Objeck memory until it is back |

## Library by library

### ONNX Runtime

Tensors you pass in are copied into native blocks, and the outputs are copied back into new Objeck arrays.

```mermaid
flowchart TB
    A["API.Onnx.Session->Run<br/>Objeck: Tensor of Float[] or Int[]"]
    B["onnx_run<br/>copies inputs to native blocks"]
    C["ONNX Runtime<br/>CPU, DirectML, QNN or CoreML"]
    D["new Objeck arrays<br/>one Tensor per output"]
    A --> B --> C --> D
    click A href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/onnx.obs" "onnx.obs"
    click B href "https://github.com/objeck/objeck-lang/blob/master/core/lib/onnx/eq/common.h" "common.h"
    click C href "https://github.com/objeck/objeck-lang/blob/master/core/lib/onnx/README.md" "ONNX module"
```

An image takes a shorter path: the module gets the file's bytes (JPEG, PNG), decodes and prepares them with OpenCV and runs the model, without ever building the pixel tensor in Objeck.

```mermaid
flowchart TB
    A["Session->RunImage<br/>Objeck: Byte[] of an image file"]
    B["onnx_image_run<br/>OpenCV decodes, resizes,<br/>normalizes"]
    C["ONNX Runtime"]
    D["output tensors<br/>read by Objeck decoders"]
    A --> B --> C --> D
    click A href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/onnx.obs" "onnx.obs"
    click B href "https://github.com/objeck/objeck-lang/blob/master/core/lib/onnx/eq/vision_run.h" "vision_run.h"
    click D href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_vision.obs" "local_models_vision.obs"
```

| Side | Files |
|---|---|
| Objeck | [`onnx.obs`](../core/compiler/lib_src/onnx.obs), [`local_models_vision.obs`](../core/compiler/lib_src/local_models_vision.obs) |
| Native | [`common.h`](../core/lib/onnx/eq/common.h), [`vision_run.h`](../core/lib/onnx/eq/vision_run.h), [`onnx.cpp`](../core/lib/onnx/eq/onnx.cpp) |
| Module | `libobjk_onnx`, described in [core/lib/onnx](../core/lib/onnx/README.md) |

Which execution providers exist depends on the build: the CPU everywhere, plus DirectML on Windows x64, QNN on Windows ARM64 and CoreML on macOS. The Linux release has the CPU only. See [third_party_dependencies.md](third_party_dependencies.md).

### Text generation

The words are handled in Objeck and the numbers in native code: Objeck renders the chat template and turns text into token ids; the module runs the model one token at a time and keeps the key-value cache and the sampler.

```mermaid
flowchart TB
    A["TextGenerator, in Objeck:<br/>ChatTemplate renders the chat,<br/>TextTokenizer makes token ids"]
    B["TokenGenerator->Start, ->Next"]
    C["libobjk_onnx<br/>KV cache and sampling<br/>stay native"]
    D["one token id back;<br/>Objeck decodes it to text"]
    A --> B --> C --> D
    D -->|"until done"| B
    click A href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/local_models_text.obs" "local_models_text.obs"
    click B href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/onnx.obs" "onnx.obs"
    click C href "https://github.com/objeck/objeck-lang/blob/master/core/lib/onnx/eq/token_generator.h" "token_generator.h"
```

| Side | Files |
|---|---|
| Objeck | [`local_models_text.obs`](../core/compiler/lib_src/local_models_text.obs), [`local_models_template.obs`](../core/compiler/lib_src/local_models_template.obs), [`local_models_tokenizer.obs`](../core/compiler/lib_src/local_models_tokenizer.obs) |
| Native | [`token_generator.h`](../core/lib/onnx/eq/token_generator.h), [`kv_buffer.h`](../core/lib/onnx/eq/kv_buffer.h) |

### OpenCV

An `API.OpenCV.Image` is an ordinary Objeck object: width, height, type and a `Byte[]` of pixels. Each operation copies the pixels into an OpenCV matrix and copies the result into a new `Image`, so there is nothing to close. Video capture and writers are native resources behind handles.

```mermaid
flowchart TB
    A["Image->Load<br/>Objeck: file bytes or a path"]
    B["libobjk_opencv<br/>OpenCV decodes"]
    C["new Image object<br/>pixels copied into Byte[]"]
    D["an operation on it:<br/>pixels copied to cv::Mat,<br/>result copied back"]
    A --> B --> C --> D
    click A href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/opencv.obs" "opencv.obs"
    click B href "https://github.com/objeck/objeck-lang/blob/master/core/lib/opencv/opencv.cpp" "opencv.cpp"
    click C href "https://github.com/objeck/objeck-lang/blob/master/core/lib/opencv/opencv.h" "opencv.h"
```

[`opencv.obs`](../core/compiler/lib_src/opencv.obs), [`opencv.cpp`](../core/lib/opencv/opencv.cpp), [`opencv.h`](../core/lib/opencv/opencv.h); [OpenCV page](libraries/opencv.md).

### Cryptography

`Byte[]` in, new `Byte[]` out. The module reads the input where it is. `SHA256File` reads the file in native code, a piece at a time.

```mermaid
flowchart TB
    A["Cipher.Hash, Encrypt, Decrypt<br/>Objeck: Byte[]"]
    B["libobjk_crypto"]
    C["mbedTLS"]
    D["new Byte[] result"]
    A --> B --> C --> D
    click A href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/cipher.obs" "cipher.obs"
    click B href "https://github.com/objeck/objeck-lang/blob/master/core/lib/crypto/crypto.cpp" "crypto.cpp"
```

[`cipher.obs`](../core/compiler/lib_src/cipher.obs), [`crypto.cpp`](../core/lib/crypto/crypto.cpp); [cipher page](libraries/cipher.md).

### Databases (ODBC)

Connections, statements and result sets are handles. Strings are converted to bytes for the driver and back.

```mermaid
flowchart TB
    A["Database.ODBC.Connection<br/>Statement, ResultSet"]
    B["libobjk_odbc"]
    C["ODBC driver manager"]
    D["the database's driver"]
    A --> B --> C --> D
    click A href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/odbc.obs" "odbc.obs"
    click B href "https://github.com/objeck/objeck-lang/blob/master/core/lib/odbc/odbc.cpp" "odbc.cpp"
```

[`odbc.obs`](../core/compiler/lib_src/odbc.obs), [`odbc.cpp`](../core/lib/odbc/odbc.cpp); [ODBC page](libraries/odbc.md).

### Graphics, input and sound (SDL2 and OpenGL)

Windows, textures, fonts and sounds live in SDL or on the GPU; Objeck objects hold handles to them. The game framework on top (sprites, scenes, cameras) is Objeck.

```mermaid
flowchart TB
    A["sdl_game, plot_sdl<br/>all Objeck"]
    B["sdl2 and sdl_gl classes<br/>hold Int handles"]
    C["libobjk_sdl"]
    D["SDL2, image, mixer, ttf<br/>OpenGL"]
    A --> B --> C --> D
    click A href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/sdl_game.obs" "sdl_game.obs"
    click B href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/sdl2.obs" "sdl2.obs"
    click C href "https://github.com/objeck/objeck-lang/blob/master/core/lib/sdl/sdl.cpp" "sdl.cpp"
    click D href "https://github.com/objeck/objeck-lang/blob/master/core/lib/sdl/sdl_handles.h" "sdl_handles.h"
```

[`sdl2.obs`](../core/compiler/lib_src/sdl2.obs), [`sdl_gl.obs`](../core/compiler/lib_src/sdl_gl.obs), [`sdl.cpp`](../core/lib/sdl/sdl.cpp); [SDL2 page](libraries/sdl.md), [OpenGL](opengl.md).

### MP3 encoding

```mermaid
flowchart TB
    A["Lame->PcmToMp3<br/>Objeck: PCM Byte[]"]
    B["libobjk_lame"]
    C["LAME"]
    D["new Byte[] of MP3"]
    A --> B --> C --> D
    click A href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/lame.obs" "lame.obs"
    click B href "https://github.com/objeck/objeck-lang/blob/master/core/lib/lame/lame.cpp" "lame.cpp"
```

[`lame.obs`](../core/compiler/lib_src/lame.obs), [`lame.cpp`](../core/lib/lame/lame.cpp); [LAME page](libraries/lame.md).

### Matrices and machine learning

Dense matrices are Objeck arrays: a call copies them into Eigen matrices and returns a new array. A sparse matrix is the other way round: it stays in native memory and the `SparseMatrix` object holds a handle. The models themselves are written in Objeck; the matrix arithmetic, the sparse operations, the convolution kernels and TF-IDF counting come from this module.

```mermaid
flowchart TB
    A["System.ML and System.NLP<br/>models and training in Objeck"]
    B["dense: Float[,] copied in,<br/>new Float[,] out"]
    C["sparse: Objeck holds<br/>a handle"]
    D["libobjk_ml<br/>Eigen and SIMD kernels"]
    A --> B --> D
    A --> C --> D
    click A href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ml_core.obs" "ml_core.obs"
    click C href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/ml_sparse.obs" "ml_sparse.obs"
    click D href "https://github.com/objeck/objeck-lang/blob/master/core/lib/matrix/matrix.cpp" "matrix.cpp"
```

[`ml_core.obs`](../core/compiler/lib_src/ml_core.obs), [`ml_sparse.obs`](../core/compiler/lib_src/ml_sparse.obs), [`ml_cnn.obs`](../core/compiler/lib_src/ml_cnn.obs), [`matrix.cpp`](../core/lib/matrix/matrix.cpp), [`sparse.h`](../core/lib/matrix/sparse.h); [System.ML page](libraries/ml.md).

### Compiler diagnostics

Used by the [language server](../tools/lsp/README.md): the module is the compiler's scanner, parser and analyzer, and it returns the result as Objeck objects.

```mermaid
flowchart TB
    A["Language server<br/>Objeck"]
    B["System.Diagnostics<br/>diags.obs"]
    C["libobjk_diags<br/>compiler front end"]
    A --> B --> C
    click A href "https://github.com/objeck/objeck-lang/blob/master/tools/lsp/README.md" "Language server"
    click B href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/diags.obs" "diags.obs"
    click C href "https://github.com/objeck/objeck-lang/blob/master/core/lib/diags/diags.cpp" "diags.cpp"
```

[`diags.obs`](../core/compiler/lib_src/diags.obs), [`diags.cpp`](../core/lib/diags/diags.cpp).

## Networking, TLS and compression: built into the VM

There is **no networking module**. Sockets, TLS, HTTP/2, HTTP/3 and compression are traps handled inside `obr`.

### HTTP/1.1, HTTPS, TCP

The protocol (request lines, headers, redirects, chunked bodies, the whole web server) is Objeck. Native code moves the bytes and does the TLS.

```mermaid
flowchart TB
    A["Web.HTTP clients and servers<br/>Objeck builds and parses HTTP"]
    B["TCPSocket,<br/>TCPSecureSocket"]
    C["obr: sockets<br/>and mbedTLS"]
    A --> B -->|"TRAP"| C
    click A href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/net.obs" "net.obs"
    click B href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/lang.obs" "lang.obs"
    click C href "https://github.com/objeck/objeck-lang/blob/master/core/vm/common.cpp" "common.cpp"
```

[`net.obs`](../core/compiler/lib_src/net.obs), [`net_secure.obs`](../core/compiler/lib_src/net_secure.obs), [`net_server.obs`](../core/compiler/lib_src/net_server.obs); socket code in [`posix.h`](../core/vm/arch/posix/posix.h) and [`win32.h`](../core/vm/arch/win32/win32.h).

### HTTP/2 and HTTP/3

Here the protocol itself is native: the Objeck client hands over method, path, headers and body, and gets the response back.

```mermaid
flowchart TB
    A["Http2Client, Http3Client<br/>Objeck"]
    B["Http2Session,<br/>Http3Session"]
    C["HTTP/2: nghttp2<br/>and mbedTLS"]
    D["HTTP/3: ngtcp2, nghttp3,<br/>AWS-LC; WinHTTP on Windows"]
    A --> B
    B -->|"TRAP"| C
    B -->|"TRAP"| D
    click A href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/net_h2.obs" "net_h2.obs"
    click B href "https://github.com/objeck/objeck-lang/blob/master/core/compiler/lib_src/lang.obs" "lang.obs"
    click C href "https://github.com/objeck/objeck-lang/blob/master/core/vm/common.cpp" "common.cpp"
    click D href "https://github.com/objeck/objeck-lang/blob/master/core/vm/win_http3.h" "win_http3.h"
```

[`net_h2.obs`](../core/compiler/lib_src/net_h2.obs), [`net_quic.obs`](../core/compiler/lib_src/net_quic.obs), [`common.cpp`](../core/vm/common.cpp), [`win_http3.h`](../core/vm/win_http3.h). `Runtime->GetProperty("runtime.feature.http3")` says whether this build has an HTTP/3 engine.

### Compression

`Byte->CompressZlib`, `CompressGzip`, `CompressDeflate` and their partners are traps into zlib: [`lang.obs`](../core/compiler/lib_src/lang.obs), [`common.cpp`](../core/vm/common.cpp), [`sys.h`](../core/shared/sys.h).
