# Developing Objeck

This page is for changing Objeck itself: the compiler, the virtual machine, the debugger or the
libraries. To write programs in Objeck, start with [Start here](GETTING_STARTED.md) instead.

## What you are building

| Part | Program | Sources |
|---|---|---|
| Compiler | `obc` | [`core/compiler/`](../core/compiler/README.md) |
| Virtual machine and JIT | `obr` | [`core/vm/`](../core/vm/README.md) |
| Debugger | `obd` | [`core/debugger/`](../core/debugger/README.md) |
| REPL | `obi` | [`core/repl/`](../core/repl/README.md) |
| Libraries, written in Objeck | `core/lib/*.obl` | `core/compiler/lib_src/*.obs` |
| Native modules (SDL, ONNX, OpenCV, crypto and others) | `libobjk_*` | [`core/lib/`](../core/lib/README.md) |

## Get the source

```sh
git clone https://github.com/objeck/objeck-lang.git
cd objeck-lang
```

## Build

Each platform's deploy script builds everything into one folder that you can run from. CI runs the
same scripts, so [`ci-build.yml`](../.github/workflows/ci-build.yml) is the reference when this page
and the build disagree.

### Linux (x64 and ARM64)

Install the packages (Ubuntu 24.04 names):

```sh
sudo apt-get install build-essential libopencv-dev libmbedtls-dev unixodbc-dev libsqliteodbc \
  libsdl2-dev libsdl2-image-dev libsdl2-ttf-dev libsdl2-mixer-dev libreadline-dev \
  libeigen3-dev libmp3lame-dev
```

Build. The first script makes the bootstrap compiler, the compiler and every library; the second
builds the rest into `core/release/deploy`, replacing what was there.

```sh
cd core/compiler
./update_version.sh            # ARM64: ./update_version.sh arm64
cd ../release
./deploy_posix.sh x64          # ARM64: ./deploy_posix.sh arm64
```

### macOS (ARM64)

The Homebrew packages are listed in
[`setup-objeck-deps`](../.github/actions/setup-objeck-deps/action.yml). Then:

```sh
cd core/release
./deploy_macos_arm64.sh
```

### Windows (x64 and ARM64)

You need:

- Visual Studio 2022 or later, the full IDE with **Desktop development with C++**. The script drives
  `devenv`, so the Build Tools alone are not enough.
- [Git for Windows](https://git-scm.com/download/win) and [7-Zip](https://www.7-zip.org/).
- [vcpkg](https://github.com/microsoft/vcpkg) with `mbedtls` and `nghttp2` installed for your
  platform (`vcpkg install mbedtls:x64-windows nghttp2:x64-windows`). Set `VCPKG_ROOT` if vcpkg is
  not in `C:\vcpkg` or your profile folder.
- On x64, the OpenCV 4.12.0 runtime, which is not stored in the repository. From the
  [OpenCV Windows package](https://github.com/opencv/opencv/releases/tag/4.12.0), copy
  `opencv_world4120.dll` and `opencv_videoio_ffmpeg4120_64.dll` into `core\lib\opencv\win\x64\bin`,
  and its license files into `bin\licenses`. The step *Download OpenCV runtime DLLs* in
  [`setup-objeck-deps`](../.github/actions/setup-objeck-deps/action.yml) does exactly this.

Then, from the **x64 Native Tools Command Prompt for VS**:

```bat
cd core\release
deploy_windows.cmd x64
```

The result is `core\release\deploy-x64` (`deploy-arm64` for `arm64`). The script **deletes that
folder first**.

## Run what you built

Put the `bin` folder on your path and point `OBJECK_LIB_PATH` at `lib`.

```sh
export PATH="$PWD/core/release/deploy/bin:$PATH"
export OBJECK_LIB_PATH="$PWD/core/release/deploy/lib"
obc -src hello.obs -dest hello.obe && obr hello.obe
```

```bat
set PATH=%CD%\core\release\deploy-x64\bin;%PATH%
set OBJECK_LIB_PATH=%CD%\core\release\deploy-x64\lib
obc -src hello.obs -dest hello.obe && obr hello.obe
```

## Test

The regression suite compiles and runs every program in `programs/regression` with the deploy folder
you built.

```sh
cd programs/regression
./run_regression.sh x64                                  # or arm64
REGRESSION_ONLY="name1 name2" ./run_regression.sh x64    # only these tests
```

```bat
cd programs\regression
run_regression.cmd x64
```

Before you push, run the static checks, which need no build and take seconds:

```sh
python tools/cicd/local_ci.py
```

[`tools/cicd/local_linux.sh`](../tools/cicd/local_linux.sh) repeats the Linux CI leg on your own
machine (on Windows, inside WSL2). [TESTING.md](TESTING.md) explains the rest of the test layers,
and [the regression README](../programs/regression/README.md) how to add a test.

## Changing a library

The compiled libraries in `core/lib` are committed, and CI rebuilds them from source and fails on
any byte that differs. After editing a file in `core/compiler/lib_src`, rebuild all of them and commit
the `.obl` files that changed:

- Linux: `cd core/compiler && ./update_version.sh`
- Windows, from a Visual Studio prompt: `core\compiler\build_libs_windows.cmd x64`

## Where to read next

- [Architecture map](ARCHITECTURE_MAP.md): the parts, their inputs and outputs, and the rules that
  must hold.
- [Adding an intrinsic or a VM trap](ADDING_AN_INTRINSIC.md): every file to touch.
- [Writing native libraries](native_interface.md): calling C++ from Objeck.
- [Contributing](../CONTRIBUTING.md): pull requests and what is expected of them.
