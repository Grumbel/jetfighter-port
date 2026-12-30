#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Static SDL3 and zlib for wasm32, built with Emscripten and without downloading a
# port at build time.
#
# Env:
#   SDL_SRC   - unpacked SDL3 source (required)
#   ZLIB_SRC  - unpacked zlib source (required)
#   PREFIX    - install prefix (default: $PWD/prefix)
#   NIX_BUILD_CORES / JOBS - parallel jobs
set -euo pipefail

export EM_CACHE="${EM_CACHE:-${TMPDIR:-/tmp}/emcache}"
mkdir -p "$EM_CACHE"

PREFIX="${PREFIX:-$PWD/prefix}"
jobs="${NIX_BUILD_CORES:-${JOBS:-$(nproc)}}"

if [ -z "${SDL_SRC:-}" ] || [ -z "${ZLIB_SRC:-}" ]; then
  echo "error: SDL_SRC and ZLIB_SRC are required" >&2
  exit 1
fi

echo "==> SDL3 static (wasm32) -> $PREFIX"
cp -a "$SDL_SRC" SDL3-src
chmod -R u+w SDL3-src
emcmake cmake -S SDL3-src -B build-sdl3 \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$PREFIX" \
  -DSDL_SHARED=OFF \
  -DSDL_STATIC=ON \
  -DSDL_PTHREADS=OFF \
  -DSDL_TEST=OFF \
  -DSDL_TESTS=OFF \
  -DSDL_EXAMPLES=OFF \
  -DSDL_STATIC_PIC=ON
cmake --build build-sdl3 --parallel "$jobs"
cmake --install build-sdl3

if [ ! -f "$PREFIX/lib/libSDL3.a" ] || [ ! -f "$PREFIX/include/SDL3/SDL.h" ]; then
  echo "error: SDL3 headers or libSDL3.a missing under $PREFIX" >&2
  exit 1
fi

echo "==> zlib static (wasm32) -> $PREFIX"
cp -a "$ZLIB_SRC" zlib-src
chmod -R u+w zlib-src
emcmake cmake -S zlib-src -B build-zlib \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$PREFIX" \
  -DBUILD_SHARED_LIBS=OFF \
  -DZLIB_BUILD_TESTING=OFF \
  -DZLIB_BUILD_EXAMPLES=OFF
cmake --build build-zlib --parallel "$jobs"
cmake --install build-zlib

if [ ! -f "$PREFIX/lib/libz.a" ] || [ ! -f "$PREFIX/include/zlib.h" ]; then
  echo "error: zlib.h or libz.a missing under $PREFIX" >&2
  exit 1
fi
echo "==> SDL3 and zlib ready under $PREFIX"
