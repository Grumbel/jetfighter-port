#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# fetch-builds.sh DIR
#
# Fill DIR with the newest build of every target, in the layout that
# assemble.sh reads: versions/<target>.json, which names the target's
# download in "file", that file in DIR, and wasm/ (the unpacked browser
# edition).
#
# Builds come from the rolling `continuous` release of
# jetfighter123/jetfighter123 (publish-build.sh), where each target is
# replaced only when its own build succeeds. A target that the release lacks,
# or that fails to download, is copied from the live site instead, so one
# missing build never takes the other downloads offline. A target that
# neither place has fails this script: deploying would drop a download that
# the previous site still served.
#
# from_release and from_site are used as the condition of an if, which
# disables set -e in them, so every step is part of one && chain.
set -euo pipefail

dir=$1
release=${JETFIGHTER_RELEASE:-https://github.com/jetfighter123/jetfighter123/releases/download/continuous}
site=${JETFIGHTER_SITE:-https://jetfighter123.github.io}
work=$(mktemp -d)
trap 'chmod -R u+w "$work"; rm -rf "$work"' EXIT
mkdir -p "$dir/versions"

get() { curl -fsSL --retry 3 --retry-delay 2 -o "$2" "$1"; }

# The name of the download, which must not be a path.
name() {
  local file
  file=$(jq -r '.file // empty' "$1") && [[ "$file" =~ ^[A-Za-z0-9._-]+$ ]] && printf '%s\n' "$file"
}

from_release() {
  local target=$1 tmp=$work/release-$1 file
  mkdir "$tmp" \
    && get "$release/$target.json" "$tmp/$target.json" \
    && file=$(name "$tmp/$target.json") \
    && get "$release/$file" "$tmp/$file" || return 1
  if [ "$target" = wasm ]; then
    mkdir "$tmp/wasm" \
      && tar -C "$tmp/wasm" -xzf "$tmp/$file" \
      && test -s "$tmp/wasm/index.html" \
      && mv "$tmp/wasm" "$dir/wasm" || return 1
  else
    mv "$tmp/$file" "$dir/$file" || return 1
  fi
  mv "$tmp/$target.json" "$dir/versions/$target.json"
}

# The live site has downloads/<file>, or downloads/r36s/<file>, or wasm/.
from_site() {
  local target=$1 tmp=$work/site-$1 file path
  mkdir "$tmp" \
    && get "$site/downloads/versions/$target.json" "$tmp/$target.json" \
    && file=$(name "$tmp/$target.json") || return 1
  if [ "$target" = wasm ]; then
    mkdir "$tmp/wasm" || return 1
    for path in index.html jetfighter123.js jetfighter123.wasm; do
      get "$site/wasm/$path" "$tmp/wasm/$path" || return 1
    done
    mv "$tmp/wasm" "$dir/wasm" || return 1
  else
    path=downloads/$file
    [ "$target" != r36s ] || path=downloads/r36s/$file
    get "$site/$path" "$tmp/$file" && mv "$tmp/$file" "$dir/$file" || return 1
  fi
  mv "$tmp/$target.json" "$dir/versions/$target.json"
}

failed=0
for target in win64 r36s wasm; do
  if from_release "$target"; then
    echo "$target: release, $(jq -r .version "$dir/versions/$target.json")"
  elif from_site "$target"; then
    echo "::warning::$target: not on the release, kept the live site's copy ($(jq -r .version "$dir/versions/$target.json"))"
  else
    echo "::error::$target: neither the release nor the live site has it"
    failed=1
  fi
done
exit $failed
