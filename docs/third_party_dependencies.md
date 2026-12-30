# Third-party dependencies: where each platform gets them, and how to check versions

Objeck pins little itself. The HTTP/2 and HTTP/3 stack (nghttp2, ngtcp2, nghttp3,
AWS-LC) is built from pinned sources by `tools/deps/build_quic_deps.sh` and linked
statically on Linux and macOS. The TLS, audio, vision and inference libraries come
from each platform's package channel at build time, so
security fixes arrive with that channel — and a channel that is behind is behind
for every release built on it. This page records the provenance so an audit is a
lookup, not an archaeology dig. The few versions the tree pins are in
`tools/deps/build_quic_deps.sh` (AWS-LC), `tools/deps/build_macos_deps.sh` (the
macOS static builds) and the `$opencvVersion` of the Windows OpenCV download in
the three build workflows.

| Library | Windows x64 / ARM64 | Linux x64 / ARM64 | macOS ARM64 | Used by |
|---|---|---|---|---|
| mbedTLS | vcpkg `mbedtls:<arch>-windows` (`ci-build.yml`, "Install Windows dependencies") | release: 3.6.4, static, `tools/deps/build_linux_portable_deps.sh` (the same in-tree `mbedtls_config.h` as macOS); a build from source: apt `libmbedtls-dev` | 3.6.4, static, `tools/deps/build_macos_deps.sh` (in-tree `mbedtls_config.h`) | TLS sockets, HTTPS, `libobjk_crypto` hashes/ciphers |
| nghttp2 | vcpkg `nghttp2` | v1.70.0, static, `tools/deps/build_quic_deps.sh` | v1.70.0, static, same script | HTTP/2 (`net_h2`) |
| ngtcp2 / nghttp3 / AWS-LC | not used: HTTP/3 goes through WinHTTP (Windows 11 and later) | ngtcp2 v1.25.0, nghttp3 v1.18.0, AWS-LC v5.8.0, static, `tools/deps/build_quic_deps.sh` | same versions, static, same script | HTTP/3 (`net_quic`) |
| SDL2, SDL2_image, SDL2_mixer, SDL2_ttf | DLLs vendored in `core/lib/sdl/lib/<arch>` and copied to `bin\` by `deploy_windows.cmd`; their version resources say SDL2 2.31.0, SDL2_image 2.9.0, SDL2_mixer 2.8.0, SDL2_ttf 2.25.0 | apt `libsdl2-*-dev` | brew `sdl2*` | `sdl2`, `sdl_game`, `sdl_gl` |
| OpenCV | x64: `opencv_world4120.dll` from the OpenCV 4.12.0 Windows release, pinned as `$opencvVersion` in the workflows that download it (`ci-build.yml`, `release-build.yml`, `release-publish.yml`); ARM64: the modular `opencv_*4.dll` from vcpkg `opencv4:arm64-windows` (4.12.0 committed in `core/lib/opencv/win/arm64`, reinstalled by `release-build.yml`), with its codec DLLs from vcpkg | apt `libopencv-dev` | 4.12.0, static, `tools/deps/build_macos_deps.sh` | `libobjk_opencv`, `libobjk_onnx` preprocessing |
| ONNX Runtime | x64: NuGet `Microsoft.ML.OnnxRuntime.DirectML` 1.22.1 (`core/lib/onnx/vs/packages.config`); ARM64: a QNN build vendored in `core/lib/onnx/eq/qnn/win/onnx/arm64/bin` | 1.22.1, Microsoft's CPU-only build (NuGet `Microsoft.ML.OnnxRuntime`) vendored in `core/lib/onnx/eq/cuda/lib/x64/lib` (x64) and `core/lib/onnx/eq/cuda/lib/arm64/lib` (ARM64) | 1.30.0 Microsoft prebuilt, shipped as `lib/native/libonnxruntime.1.dylib` (`tools/deps/build_macos_deps.sh`) | `libobjk_onnx` |
| LAME | `libmp3lame.dll` shipped in `bin\` | apt `libmp3lame-dev` | 3.100, shared (LGPL), shipped as `lib/native/libmp3lame.0.dylib` (`tools/deps/build_macos_deps.sh`) | `libobjk_lame` |
| dr_flac, dr_mp3 | vendored (`core/lib/onnx/eq/third_party`) | vendored | vendored | `libobjk_onnx` (FLAC and MP3 input, [below](#audio-decoders)) |
| ODBC | Windows SDK | apt `unixodbc-dev` | libiodbc 3.52.12, static, `tools/deps/build_macos_deps.sh` | `libobjk_odbc` |
| zlib | vendored (`core/lib/zlib`, see `windows_vcpkg_msbuild` for why the vcpkg one must not shadow it) | vendored | vendored | compression traps |
| VC runtime | `vcruntime140*.dll`, `msvcp140*.dll`, `concrt140.dll` copied from the toolset (`deploy_windows.cmd`) | — | — | every Windows binary |

## Audio decoders

- **FLAC.** `dr_flac.h` 0.13.5 from [mackron/dr_libs](https://github.com/mackron/dr_libs), commit `dfbebc36e7a17a0f9511798c1bd77d96f0e74413`, unchanged (SHA-256 `bd569c910a7c465e481fd50af84e2871e81e2154e30ac510d98f953cc0d5a546`). Public domain (the Unlicense) or MIT No Attribution, at the user's choice; both texts are at the end of the file. It is built without its file and Ogg code. It parses untrusted input, so an update is a security update: replace the file, and record the new commit and hash here.
- **MP3.** `dr_mp3.h` 0.7.5 (marked unreleased) from the same repository and commit, unchanged (SHA-256 `bd539c0cafee96a73b6075607aa3caae375ca1eda7eeb8479b87b33b16212570`), under the same choice of licences. It is built without its file code and without Layer I and II. It parses untrusted input too: update it as dr_flac is updated. LAME is not used to read MP3 (its decoder is missing from the `libmp3lame.dll` shipped for Windows); `libobjk_lame` still encodes with LAME.

## mbedTLS and threads

mbedTLS protects the state its connections share (the PSA key store that TLS 1.3 uses, a
server's private key and random generator) only when it is built with
`MBEDTLS_THREADING_C`. The Debian and Ubuntu packages and the macOS build
(`core/lib/openssl/macos/mbedtls_config.h`) are; vcpkg's default `mbedtls` port, which the
Windows builds link, is not (its `pthreads` feature turns it on, at the price of shipping
pthreads4w). Objeck runs TLS connections on many threads, so the VM checks the macro it
was compiled against: without it, every call into mbedTLS is made holding one
process-wide lock (`TlsLibraryLock` in `core/vm/common.h`), let go while a call waits on
the network. That is correct with either kind of library, and on Windows it means the
cryptography of concurrent TLS connections runs one at a time. Linking a Windows mbedTLS
built with threading (`MBEDTLS_THREADING_ALT` over SRW locks needs no extra DLL) would
lift that with no change to the VM beyond registering the lock functions;
`programs/regression/tls_concurrent_connections.obs` is the test either way.

## Checking what a build actually used

- **Windows**: in the CI log's "Install Windows dependencies" step, `vcpkg install` names each port with its version (`mbedtls:x64-windows@<version>`). OpenCV x64's version is `$opencvVersion` in the workflows (and the `4120` in its DLL name); ONNX Runtime x64's is the NuGet version in `core/lib/onnx/vs/packages.config`. The vendored DLLs, SDL2 and the ARM64 QNN ONNX Runtime (1.23.0), carry theirs in their file-version resources (`(Get-Item SDL2.dll).VersionInfo`).
- **Linux**: the release links mbedTLS and OpenCV statically, pinned by version and sha256 in `tools/deps/build_linux_portable_deps.sh` and recorded in its prefix's `.portable-deps-stamp` ([PORTABLE_LINUX.md](design/PORTABLE_LINUX.md)); SDL2, GTK, GStreamer, unixODBC and LAME are whatever the user's system has. A build from source (CI, `deploy_posix.sh` run directly) links the machine's own packages: `dpkg -l libmbedtls-dev libsdl2-dev libopencv-dev libmp3lame-dev` (`ubuntu-24.04` on the CI runners — the image, not the tree, decides the version). The HTTP/2 and HTTP/3 versions are pinned in `tools/deps/build_quic_deps.sh` and recorded in its prefix's `.quic-deps-stamp`.
- **macOS**: every third-party library is pinned in `tools/deps/build_macos_deps.sh` (version and sha256) and recorded in its prefix's `macos-bundle/.macos-deps-stamp`; HTTP/2 and HTTP/3 as on Linux (`.quic-deps-stamp`). The licenses ship under each library's `licenses/`.
- **Shipped tree**: `ldd lib/native/libobjk_crypto.so` / `otool -L` / `dumpbin /dependents` names the exact runtime libraries a native module links, which is also what `verify_native_libs.sh|.ps1` checks resolve.

## What "audit" means here

1. For the two libraries with a security surface exposed to the network — mbedTLS and nghttp2 (plus ngtcp2/AWS-LC on POSIX) — compare the version the runner image installs, or the version pinned in the table above, against upstream's supported branches (mbedTLS 3.6 LTS at the time of writing; 4.x is not API-compatible and is a migration, not a bump).
2. For the Windows pins, OpenCV x64 (`$opencvVersion` and the cache keys in the three workflows, and the `4120` in the DLL and import-library names) and ONNX Runtime x64 (the NuGet version in `core/lib/onnx/vs/packages.config`, repeated in `vs/vs.vcxproj` and `deploy_windows.cmd`), compare the pinned version against the latest patch release and bump it everywhere it is named. The vendored SDL2 DLLs and ARM64 QNN runtime are bumped by replacing the files; ARM64 OpenCV follows vcpkg.
3. Anything vendored (zlib) is our responsibility to update by hand.

A scheduled job that prints these versions into the CI summary would turn step 1 into a glance; it is not built yet.
