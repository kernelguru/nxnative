#!/bin/sh
# LLVM's libc++ (libc++abi and libunwind linked in) as one Mach-O arm64 library, in place of macOS's own libc++ for machorun: built from LLVM's sources
# on a Mac (the image's CI, linux-image.yml). Usage: build_libcxx.sh <output folder>
set -e
TAG=llvmorg-21.1.8
OUT=${1:?output folder}
W=${TMPDIR:-/tmp}/nxn-libcxx
rm -rf "$W"; git clone -q --depth 1 --filter=blob:none --sparse -b "$TAG" https://github.com/llvm/llvm-project "$W/src"
( cd "$W/src" && git sparse-checkout set runtimes libcxx libcxxabi libunwind libc cmake llvm/cmake llvm/utils/llvm-lit third-party > /dev/null )
cmake -S "$W/src/runtimes" -B "$W/build" -DCMAKE_BUILD_TYPE=Release -DLLVM_ENABLE_RUNTIMES="libcxx;libcxxabi;libunwind" \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0 \
  -DLIBCXX_ENABLE_STATIC=OFF -DLIBCXX_INCLUDE_TESTS=OFF -DLIBCXX_INCLUDE_BENCHMARKS=OFF \
  -DLIBCXXABI_ENABLE_STATIC=ON -DLIBCXXABI_ENABLE_SHARED=OFF -DLIBCXXABI_USE_LLVM_UNWINDER=ON -DLIBCXXABI_INCLUDE_TESTS=OFF \
  -DLIBUNWIND_ENABLE_STATIC=ON -DLIBUNWIND_ENABLE_SHARED=OFF -DLIBUNWIND_INCLUDE_TESTS=OFF \
  -DLIBCXX_STATICALLY_LINK_ABI_IN_SHARED_LIBRARY=ON -DLIBCXXABI_STATICALLY_LINK_UNWINDER_IN_SHARED_LIBRARY=ON \
  -DLIBCXXABI_STATICALLY_LINK_UNWINDER_IN_STATIC_LIBRARY=ON > "$W/cmake.log" || { tail -40 "$W/cmake.log"; exit 1; }
cmake --build "$W/build" --target cxx -j "$(sysctl -n hw.ncpu)" > "$W/build.log" 2>&1 || { tail -60 "$W/build.log"; exit 1; }
mkdir -p "$OUT"; cp "$W/build/lib/libc++.1.dylib" "$OUT/"
echo "$TAG" > "$OUT/libc++.version"
file "$OUT/libc++.1.dylib"
