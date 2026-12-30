#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# assemble.sh SRC OUT
#
# Build the site in OUT from the page sources next to this script
# (index.html, 404.html) and the builds in SRC (see fetch-builds.sh):
#   versions/{win64,r36s,wasm}.json, each naming its download in "file",
#   those files, and wasm/ (the browser edition).
# Used by `nix run .#site-from-release` and by `nix build .#site`.
set -euo pipefail

src=$1 out=$2
site=$(dirname "$(readlink -f "$0")")
targets=(win64 r36s wasm)

file() { jq -r '.file // empty' "$src/versions/$1.json"; }
for t in "${targets[@]}"; do
  test -s "$src/versions/$t.json" || { echo "assemble: missing $src/versions/$t.json" >&2; exit 1; }
  test -n "$(file "$t")" || { echo "assemble: $t.json names no file" >&2; exit 1; }
done
for f in "$(file win64)" "$(file r36s)" wasm/{index.html,jetfighter123.js,jetfighter123.wasm}; do
  test -s "$src/$f" || { echo "assemble: missing $src/$f" >&2; exit 1; }
done

mkdir -p "$out/downloads/r36s" "$out/downloads/versions" "$out/wasm"
cp "$site/404.html" "$out/404.html"
# Versioned name (from win64.json), so downloads of different builds never
# collide. The page links it through @file-win64@.
cp "$src/$(file win64)" "$out/downloads/$(file win64)"
# PortMaster expects the zip under the name its port.json gives.
cp "$src/$(file r36s)" "$out/downloads/r36s/jetfighter123.zip"
# The Emscripten page loads its .js and .wasm next to itself.
cp -r "$src/wasm/." "$out/wasm/"

ver() { jq -r '.version // "unknown"' "$src/versions/$1.json"; }
for t in "${targets[@]}"; do
  cp "$src/versions/$t.json" "$out/downloads/versions/$t.json"
done

# Headline version: the newest build (highest revCount) of any target.
newest=$(jq -rs 'max_by(.revCount // 0) | .version // "unknown"' "$src"/versions/*.json)
same=$(jq -rs 'map(.version) | unique | length' "$src"/versions/*.json)
if [[ "$newest" == *-dev* ]]; then
  kind="development build"
else
  kind="release"
fi
if [ "$same" = 1 ]; then
  note="$kind, all files below from the same commit."
else
  note="$kind; each file shows the commit it came from (failed builds keep their previous version)."
fi

sed -e "s|@version@|$newest|g" \
    -e "s|@version-note@|$note|g" \
    -e "s|@version-win64@|$(ver win64)|g" \
    -e "s|@version-r36s@|$(ver r36s)|g" \
    -e "s|@version-wasm@|$(ver wasm)|g" \
    -e "s|@file-win64@|$(file win64)|g" \
    "$site/index.html" > "$out/index.html"
if grep -q -E '@(version|file)' "$out/index.html"; then
  echo "assemble: unreplaced placeholder in index.html" >&2
  exit 1
fi
chmod -R u+w "$out"
