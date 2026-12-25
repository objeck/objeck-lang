# A native library, start to finish

A C++ library and the Objeck program that uses it, small enough to copy. The rules
behind each line are in [Writing native libraries for Objeck](../../../docs/native_interface.md);
start with its [checklist](../../../docs/native_interface.md#rules-you-must-not-break).

| File | What it is |
|---|---|
| [`example_lib.cpp`](example_lib.cpp) | the library, `libobjk_example` |
| [`example.obs`](example.obs) | the Objeck side: loads the library, wraps each export, checks the results |

What to look for:

| To see how to | Read |
|---|---|
| export what every library needs | `load_lib`, `unload_lib`, `OBJK_DECLARE_LIB_ABI` |
| read a float array and a float, and create an array | `example_scale` |
| read a string and an int, return a string, report an error | `example_repeat`, `example_last_error` |
| keep a native resource behind a handle | `example_tally_open`, `example_tally_add`, `example_tally_close` |

## What you need

- A source checkout of this repository. A release does not ship the headers: the
  library includes `core/vm/lib_api.h` and `core/shared/version.h`.
- `obc` and `obr` 2026.12.1 or later, from the same version as those headers. The
  library declares what it was built against, and a VM of another version refuses
  it. To drop that check, delete the `OBJK_DECLARE_LIB_ABI` line.

## Build and run

Run these in this folder. The library goes to `build/native/`, because
`obr --lib-path=build` loads `build/native/libobjk_<name>`.

### Windows, x64 and ARM64

The VM's headers include zlib, which is in the tree, and mbedTLS, which comes from
vcpkg as it does for building Objeck: `vcpkg install mbedtls:x64-windows`, or
`mbedtls:arm64-windows`. Name the folder it installed to; Visual Studio's prompt
sets `VCPKG_ROOT` to its own copy, which usually has nothing in it.

In the "x64 Native Tools Command Prompt for VS", or the ARM64 one (then
`arm64-windows` in the first line):

```bat
set MBEDTLS=C:\vcpkg\installed\x64-windows\include
mkdir build\native
cl /nologo /LD /EHsc /O2 /std:c++17 /DWIN32 /DNDEBUG /D_CONSOLE /I ..\..\..\core\lib\zlib\win /I %MBEDTLS% /Fo:build\ example_lib.cpp /Fe:build\native\libobjk_example.dll
obc -src example.obs -dest build\example.obe
obr --lib-path=build build\example.obe
```

The library has to match the VM: an x64 `obr` loads an x64 DLL, an ARM64 `obr` an
ARM64 one.

### Linux

The VM's headers include mbedTLS and zlib, so their development packages are
needed (Ubuntu and Debian names):

```sh
sudo apt-get install g++ libmbedtls-dev zlib1g-dev
mkdir -p build/native
g++ -std=c++23 -O2 -fPIC -shared -o build/native/libobjk_example.so example_lib.cpp
obc -src example.obs -dest build/example.obe
obr --lib-path=build build/example.obe
```

### macOS

With mbedTLS 3.6 from Homebrew:

```sh
brew install mbedtls@3
mkdir -p build/native
clang++ -std=c++23 -O2 -fPIC -shared -undefined dynamic_lookup -I"$(brew --prefix mbedtls@3)/include" -o build/native/libobjk_example.dylib example_lib.cpp
obc -src example.obs -dest build/example.obe
obr --lib-path=build build/example.obe
```

Each run prints `PASS: native example` and exits 0.

## How it is tested

`run_vm_flag_tests.py` section 48 builds both files and runs them in CI:

```sh
python programs/regression/run_vm_flag_tests.py <bin_dir> --only native_example
```
