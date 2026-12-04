#/bin/sh

rm -rf *.o
rm -rf *.so

# x86-64 also gets the AVX2 + FMA matrix-product kernels of the CNN layers, in their own object file; the
# rest of the library stays plain x86-64 (SSE2) and picks the kernels at run time from CPUID (cnn_kernels.h)
AVX2=""
if [ "$(uname -m)" = "x86_64" ]; then
  AVX2="-DOBJK_CNN_HAVE_AVX2 -DOBJK_CNN_HAVE_AVX512"
  g++ $(pkg-config --cflags eigen3) -O3 -std=c++23 -Wall -fPIC -mavx2 -mfma -DOBJK_CNN_HAVE_AVX2 -c cnn_kernels_avx2.cpp -Wno-unused-function -Wno-deprecated-declarations -Wno-maybe-uninitialized
  g++ $(pkg-config --cflags eigen3) -O3 -std=c++23 -Wall -fPIC -mavx512f -mavx512vl -mavx512dq -mavx512bw -mfma -DOBJK_CNN_HAVE_AVX512 -c cnn_kernels_avx512.cpp -Wno-unused-function -Wno-deprecated-declarations -Wno-maybe-uninitialized
fi
g++ $(pkg-config --cflags eigen3) -O3 -std=c++23 -Wall -fPIC $AVX2 -c *$1.cpp -Wno-unused-function -Wno-deprecated-declarations -Wno-maybe-uninitialized
g++ -O3 -shared -Wl,-soname,$1.so.1 -o $1.so *.o -lmbedtls -lmbedx509 -lmbedcrypto -ldl -pthread
