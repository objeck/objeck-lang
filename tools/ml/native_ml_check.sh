#!/bin/bash
# Builds the native ML library (libobjk_ml: CNN layers, kernel dispatch, optional CUDA loader) from this checkout in a
# scratch directory and runs the ml_cnn* regression tests against it, with and without OBJECK_ML_NOAVX2, on Linux and macOS.
# Nothing in the checkout or in the deploy tree is modified.
#
#   tools/ml/native_ml_check.sh [--deploy DIR] [--scratch DIR] [--keep] [--quick]
#
#   --deploy DIR   a built Objeck deploy tree (bin/obc, bin/obr, lib/) of THIS checkout's version: default
#                  $OBJECK_DEPLOY, core/release/deploy, ~/objeck-lang, or the directory above the obc on PATH
#   --scratch DIR  build and test in DIR (default: a new directory under $TMPDIR or /tmp)
#   --keep         keep the scratch directory (default: removed when everything passed)
#   --quick        skip the benchmark
#
# Prints the CPU, the compiler, the kernel level the library chose, one line per test and mode, then
#   NATIVE_ML_CHECK PASS|FAIL ...   and a timing line,
# and writes the whole output to tools/ml/native_ml_check_<host>_<time>.log. Exit status 0 only for PASS.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
DEPLOY="${OBJECK_DEPLOY:-}"
SCRATCH=""
KEEP=0
QUICK=0
while [ $# -gt 0 ]; do
  case "$1" in
    --deploy) DEPLOY="$2"; shift 2 ;;
    --scratch) SCRATCH="$2"; shift 2 ;;
    --keep) KEEP=1; shift ;;
    --quick) QUICK=1; shift ;;
    *) echo "unknown argument $1"; exit 2 ;;
  esac
done
STAMP=$(date +%Y%m%d_%H%M%S)
LOG="$HERE/native_ml_check_$(hostname -s 2>/dev/null || echo host)_$STAMP.log"
exec > >(tee "$LOG") 2>&1
T0=$(date +%s)

OS=$(uname -s)
ARCH=$(uname -m)
case "$OS" in
  Darwin) CPU=$(sysctl -n machdep.cpu.brand_string 2>/dev/null); EXT=dylib ;;
  *)
    CPU=$(lscpu 2>/dev/null | grep -m1 "Model name" | sed 's/.*: *//')
    [ -z "$CPU" ] && CPU=$(grep -m1 -E "model name|Model|Hardware" /proc/cpuinfo 2>/dev/null | sed 's/.*: *//')
    EXT=so ;;
esac
echo "== native ML check: $OS $ARCH, CPU: ${CPU:-unknown}"
echo "   checkout: $ROOT ($(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null))"

# ---- the deploy tree (obc, obr and the libraries) ----
if [ -z "$DEPLOY" ]; then
  for d in "$ROOT/core/release/deploy" "$HOME/objeck-lang" "$(dirname "$(dirname "$(command -v obc 2>/dev/null)")" 2>/dev/null)"; do
    if [ -n "$d" ] && [ -x "$d/bin/obc" ] && [ -d "$d/lib" ]; then DEPLOY="$d"; break; fi
  done
fi
if [ -z "$DEPLOY" ] || [ ! -x "$DEPLOY/bin/obc" ] || [ ! -x "$DEPLOY/bin/obr" ]; then
  echo "NATIVE_ML_CHECK FAIL: no Objeck deploy tree found; pass --deploy DIR (a tree with bin/obc, bin/obr and lib/ built from this checkout)"
  exit 1
fi
echo "   deploy tree: $DEPLOY"

if [ -z "$SCRATCH" ]; then SCRATCH=$(mktemp -d "${TMPDIR:-/tmp}/objk_ml_check.XXXXXX"); else mkdir -p "$SCRATCH"; fi
echo "   scratch: $SCRATCH"
FAILS=0
fail() { echo "FAIL: $*"; FAILS=$((FAILS + 1)); }

# ---- build the native library from the checkout, in the scratch tree ----
echo "== build libobjk_ml.$EXT"
mkdir -p "$SCRATCH/src/core/lib" "$SCRATCH/src/core/vm" "$SCRATCH/src/core/shared"
cp -R "$ROOT/core/lib/matrix" "$SCRATCH/src/core/lib/matrix"
cp "$ROOT"/core/vm/*.h "$SCRATCH/src/core/vm/" 2>/dev/null
cp -R "$ROOT"/core/shared/. "$SCRATCH/src/core/shared/"
M="$SCRATCH/src/core/lib/matrix"
EIGEN="$M/lib/eigen-3.4.0"
CXX="${CXX:-}"
if [ -z "$CXX" ]; then if [ "$OS" = Darwin ]; then CXX=clang++; else CXX=g++; fi; fi
echo "   compiler: $($CXX --version 2>&1 | head -1)"
CXXF="-O3 -std=c++23 -fPIC -I$EIGEN -Wno-unused-function -Wno-deprecated-declarations"
MBED="${OBJECK_DEPS:-$HOME/objeck-deps/darwin-arm64}/macos-bundle/mbedtls/include"
[ -d "$MBED" ] && CXXF="$CXXF -I$MBED"
OBJS=""
VEC=""
if [ "$ARCH" = "x86_64" ] || [ "$ARCH" = "amd64" ]; then
  VEC="-DOBJK_CNN_HAVE_AVX2 -DOBJK_CNN_HAVE_AVX512"
  ( cd "$M" && $CXX $CXXF -mavx2 -mfma -DOBJK_CNN_HAVE_AVX2 -c cnn_kernels_avx2.cpp -o cnn_kernels_avx2.o &&
    $CXX $CXXF -mavx512f -mavx512vl -mavx512dq -mavx512bw -mfma -DOBJK_CNN_HAVE_AVX512 -c cnn_kernels_avx512.cpp -o cnn_kernels_avx512.o ) || fail "x86 kernel files did not compile"
  OBJS="cnn_kernels_avx2.o cnn_kernels_avx512.o"
fi
( cd "$M" && $CXX $CXXF $VEC -c matrix.cpp -o matrix.o ) || fail "matrix.cpp did not compile"
if [ "$OS" = Darwin ]; then
  ( cd "$M" && $CXX -dynamiclib -undefined dynamic_lookup -o "libobjk_ml.$EXT" matrix.o $OBJS ) || fail "link failed"
else
  ( cd "$M" && $CXX -shared -Wl,-soname,libobjk_ml.so.1 -o "libobjk_ml.$EXT" matrix.o $OBJS -ldl -pthread ) || fail "link failed"
fi
if [ ! -f "$M/libobjk_ml.$EXT" ]; then
  echo "NATIVE_ML_CHECK FAIL: the library did not build"; exit 1
fi

# ---- a scratch copy of the deploy libraries with the new native library and a rebuilt ml_cnn.obl ----
mkdir -p "$SCRATCH/lib"
cp -R "$DEPLOY/lib/." "$SCRATCH/lib/"
mkdir -p "$SCRATCH/lib/native"
cp "$M/libobjk_ml.$EXT" "$SCRATCH/lib/native/libobjk_ml.$EXT"
OBC="$DEPLOY/bin/obc"
OBR="$DEPLOY/bin/obr"
export OBJECK_LIB_PATH="$SCRATCH/lib"
echo "== rebuild ml_cnn.obl"
"$OBC" -src "$ROOT/core/compiler/lib_src/ml_cnn.obs" -lib gen_collect,csv,json,cipher,ml,ml_lab,opencv -tar lib -opt s3 -dest "$SCRATCH/lib/ml_cnn.obl" 2>&1 | tail -2
[ -s "$SCRATCH/lib/ml_cnn.obl" ] || fail "ml_cnn.obl did not build (is the deploy tree the same version as the checkout?)"

# ---- the tests ----
LIBS="ml_cnn,ml,ml_lab,opencv,csv,gen_collect,json,cipher"
mkdir -p "$SCRATCH/t"
TESTS="gradcheck batchnorm kernels parity parity64 edges train resident cuda cuda_fallback cuda_bn"
LEVEL=""
cd "$ROOT/programs/regression" || exit 1   # the parity tests read data/cnn_parity from here
for t in $TESTS; do
  src="ml_cnn_$t.obs"
  if ! "$OBC" -src "$src" -lib "$LIBS" -dest "$SCRATCH/t/$t.obe" > "$SCRATCH/t/$t.compile" 2>&1; then
    fail "$t: compile error: $(grep -m1 -i error "$SCRATCH/t/$t.compile")"
    continue
  fi
  for mode in default noavx2; do
    if [ "$mode" = noavx2 ]; then ENVV="OBJECK_ML_NOAVX2=1"; else ENVV="OBJECK_ML_NOAVX2=0"; fi
    S=$(date +%s)
    env $ENVV "$OBR" "$SCRATCH/t/$t.obe" > "$SCRATCH/t/$t.$mode.out" 2>&1
    rc=$?
    E=$(date +%s)
    last=$(grep -v '^$' "$SCRATCH/t/$t.$mode.out" | tail -1)
    if [ $rc -eq 0 ] && { echo "$last" | grep -q ": ok" || echo "$last" | grep -q "^SKIP"; } && ! grep -q "FAIL" "$SCRATCH/t/$t.$mode.out"; then
      echo "  pass  $t [$mode] ($((E - S)) s): $last"
    else
      echo "  FAIL  $t [$mode] rc=$rc: $last"
      grep "FAIL" "$SCRATCH/t/$t.$mode.out" | head -5
      FAILS=$((FAILS + 1))
    fi
    if [ "$t" = kernels ] && [ "$mode" = default ]; then LEVEL=$(grep -m1 "kernel level" "$SCRATCH/t/$t.$mode.out"); fi
  done
done
echo "== dispatch: ${LEVEL:-unknown}"

# ---- timing ----
if [ $QUICK -eq 0 ]; then
  echo "== training-step timing (Ch5 network, 64x64, batch 64; every level the CPU runs, interleaved)"
  if "$OBC" -src "$ROOT/tools/ml/native_ml_bench.obs" -lib "$LIBS" -dest "$SCRATCH/t/bench.obe" > "$SCRATCH/t/bench.compile" 2>&1; then
    NT=$(getconf _NPROCESSORS_ONLN 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)
    for th in 1 "$NT"; do
      "$OBR" "$SCRATCH/t/bench.obe" 64 "$th" 3 7 2>&1 | tail -4
    done
  else
    echo "  (benchmark did not compile: $(grep -m1 -i error "$SCRATCH/t/bench.compile"))"
  fi
fi

T1=$(date +%s)
if [ $FAILS -eq 0 ]; then RESULT=PASS; else RESULT=FAIL; fi
echo "NATIVE_ML_CHECK $RESULT: $OS $ARCH, ${CPU:-unknown CPU}; ${LEVEL:-no level}; failures $FAILS"
echo "TIMING total $((T1 - T0)) s; log $LOG"
if [ "$RESULT" = PASS ] && [ $KEEP -eq 0 ]; then rm -rf "$SCRATCH"; else echo "scratch kept: $SCRATCH"; fi
[ "$RESULT" = PASS ]
