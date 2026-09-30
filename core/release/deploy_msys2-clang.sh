#!/bin/sh

# A CLANG64 shell has no g++ at all -- only clang++ and c++. Every makefile here
# builds through a bare $(CXX), which make defaults to g++, so without this the
# compiler, VM, debugger and repl all die with 'g++: No such file or directory'
# (Error 127). It must be EXPORTED: core/lib/onnx/eq/build.sh runs as a child
# process and reads CXX=${CXX:-g++}, so a plain assignment would leave it on g++.
# The library build_msys2-clang.sh scripts hardcode clang++ and are unaffected.
export CXX=clang++

# setup directories
rm -rf deploy-msys2-clang
mkdir deploy-msys2-clang
mkdir deploy-msys2-clang/bin
mkdir deploy-msys2-clang/lib
mkdir deploy-msys2-clang/lib/sdl
mkdir deploy-msys2-clang/lib/sdl/fonts
mkdir deploy-msys2-clang/lib/native
mkdir deploy-msys2-clang/lib/native/misc
mkdir deploy-msys2-clang/doc

# The four core components build from make/Makefile.msys2-clang.amd64 with
# `make -f`; nothing is copied over a `Makefile` in the source directory
# (#1005). Remove the copies older builds left behind, anchored to this
# script's directory because the line deletes.
_core=$(dirname "$0")/..
rm -f "$_core"/compiler/Makefile "$_core"/vm/Makefile "$_core"/debugger/Makefile "$_core"/repl/Makefile

# build compiler
cd ../compiler
make -f make/Makefile.msys2-clang.amd64 clean; make -f make/Makefile.msys2-clang.amd64 -j3 OBJECK_LIB_PATH=///".///"
cp obc ../release/deploy-msys2-clang/bin
cp ../lib/*.obl ../release/deploy-msys2-clang/lib
cp ../lib/*.ini ../release/deploy-msys2-clang/lib
cp ../vm/misc/*.pem ../release/deploy-msys2-clang/lib

# build VM
cd ../vm
make -f make/Makefile.msys2-clang.amd64 clean; make -f make/Makefile.msys2-clang.amd64 -j3
cp obr ../release/deploy-msys2-clang/bin

# build debugger
cd ../debugger
make -f make/Makefile.msys2-clang.amd64 clean; make -f make/Makefile.msys2-clang.amd64 -j3
cp obd ../release/deploy-msys2-clang/bin

# build repl
cd ../repl
make -f make/Makefile.msys2-clang.amd64 clean; make -f make/Makefile.msys2-clang.amd64 -j3
cp obi ../release/deploy-msys2-clang/bin

# build libraries
cd ../lib/odbc
./build_msys2-clang.sh odbc
cp odbc.dll ../../release/deploy-msys2-clang/lib/native/libobjk_odbc.dll

cd ../crypto
./build_msys2-clang.sh crypto
cp crypto.dll ../../release/deploy-msys2-clang/lib/native/libobjk_crypto.dll

cd ../lame
./build_msys2-clang.sh lame
cp lame.dll ../../release/deploy-msys2-clang/lib/native/libobjk_lame.dll

cd ../matrix
./build_msys2-clang.sh matrix
cp matrix.dll ../../release/deploy-msys2-clang/lib/native/libobjk_ml.dll

cd ../opencv
./build_msys2-clang.sh opencv
cp opencv.dll ../../release/deploy-msys2-clang/lib/native/libobjk_opencv.dll

cd ../sdl
./build_msys2-clang.sh sdl
cp sdl.dll ../../release/deploy-msys2-clang/lib/native/libobjk_sdl.dll
cp lib/fonts/*.ttf ../../release/deploy-msys2-clang/lib/sdl/fonts

cd ../diags
./build_msys2-clang.sh diags
cp diags.dll ../../release/deploy-msys2-clang/lib/native/libobjk_diags.dll

# Every native library this script builds must be present (and, on Linux,
# resolvable) before the tree is packaged. Without this a failed build was
# dropped from the release with a green exit -- the obu incident, again.
sh ../../release/verify_native_libs.sh ../../release/deploy-msys2-clang/lib/native dll crypto diags lame ml odbc onnx opencv sdl

cd ../onnx/eq
# The vendored libonnxruntime here is a CPU-ONLY build -- it reports only
# CPUExecutionProvider despite living under eq/cuda/lib. Building with
# ONNX_EP_CUDA therefore made every session creation fail, and because the
# catch returned without setting the session handle it surfaced as a silently
# null session rather than an error. Link a CUDA-enabled onnxruntime before
# switching this back to cuda.
./build.sh cpu
cp libobjk_onnx.dll ../../../release/deploy-msys2-clang/lib/native/libobjk_onnx.dll

cd ../../utils/launcher
make -f make/Makefile.obb.msys2-clang.amd64 clean; make -f make/Makefile.obb.msys2-clang.amd64 -j3
cp obb.exe ../../release/deploy-msys2-clang/bin

make -f make/Makefile.obn.msys2-clang.amd64 clean; make -f make/Makefile.obn.msys2-clang.amd64 -j3
cp obn.exe ../../release/deploy-msys2-clang/lib/native/misc

cp ../../vm/misc/config.prop ../../release/deploy-msys2-clang/lib/native/misc

# build updater
# obu needs no msys2-specific makefile: it links no zlib and carries no windres
# resource, which is all the msys2 obb/obn variants add. MinGW appends .exe to
# the makefile's EXE=obu on its own, exactly as it does for obb.
cd ../updater
make -f make/Makefile.amd64 clean; make -f make/Makefile.amd64 -j3
cp obu.exe ../../release/deploy-msys2-clang/bin
# No 'set -e' here, so a failed make or cp would silently yield a tree with no
# obu -- how v2026.8.0 shipped without it. Fail loudly instead.
if [ ! -f ../../release/deploy-msys2-clang/bin/obu.exe ]; then
	echo "ERROR: obu was not built or copied - aborting deploy"
	exit 1
fi

cd ../../release

# copy docs
cd ../..
cp -R docs/syntax core/release/deploy-msys2-clang/doc/syntax
cp docs/readme.html core/release/deploy-msys2-clang
cp docs/style/readme.css core/release/deploy-msys2-clang/doc

cp LICENSE core/release/deploy-msys2-clang
unzip docs/api.zip -d core/release/deploy-msys2-clang/doc

# copy examples
mkdir core/release/deploy-msys2-clang/examples
mkdir core/release/deploy-msys2-clang/examples/media
cp programs/deploy/*.obs core/release/deploy-msys2-clang/examples
cp programs/deploy/README.md core/release/deploy-msys2-clang/examples
# This script builds libobjk_sdl against opengl32 and ships its fonts, but copied
# none of the examples that use them, nor the data two examples read. Ship the
# same set as the Windows and POSIX deploys.
mkdir -p core/release/deploy-msys2-clang/examples/opengl
cp programs/examples/gl_*.obs core/release/deploy-msys2-clang/examples/opengl
cp programs/examples/cube_gl.obs core/release/deploy-msys2-clang/examples/opengl
cp programs/examples/gl_crystal.obj core/release/deploy-msys2-clang/examples/opengl
mkdir -p core/release/deploy-msys2-clang/examples/data
cp programs/deploy/data/* core/release/deploy-msys2-clang/examples/data
cp programs/deploy/media/*.png core/release/deploy-msys2-clang/examples/media
cp programs/deploy/media/*.wav core/release/deploy-msys2-clang/examples/media
sh core/release/verify_example_assets.sh core/release/deploy-msys2-clang/examples || exit 1

cd core/release

# deploy
if [ ! -z "$2" ] && [ "$2" = "deploy" ]; then
	mkdir -p ~/Desktop
	rm -rf ~/Desktop/objeck*
	cp -rf ../release/deploy-msys2-clang ~/Desktop/objeck-lang
	cd ~/Desktop

	rm -f objeck.tar objeck.tgz
	tar cf objeck.tar objeck-lang
	gzip objeck.tar

	mv objeck.tar.gz objeck-utils-msys2-x64_0.0.0.tgz
fi
