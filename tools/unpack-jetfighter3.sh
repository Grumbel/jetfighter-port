#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Unpacks an image of the JetFighter III CD, from which the port runs it.

set -euo pipefail

if [ $# -ne 2 ]; then
  echo "Usage: unpack-jetfighter3 IMAGE DIR" >&2
  echo "IMAGE is an .iso, or a raw .img or .bin with its .cue beside it." >&2
  exit 2
fi
image=$1
target=$2
if [ ! -f "$image" ]; then
  echo "unpack-jetfighter3: no such image: $image" >&2
  exit 1
fi
if [ -e "$target" ]; then
  echo "unpack-jetfighter3: $target exists already" >&2
  exit 1
fi
mkdir -p "$(dirname "$target")"
work=$(mktemp -d "$(dirname "$target")/unpack.XXXXXX")
trap 'rm -rf "$work"' EXIT

case ${image,,} in
*.iso) iso=$image ;;
*)
  bchunk "$image" "${image%.*}.cue" "$work/track" >/dev/null
  iso=$work/track01.iso
  ;;
esac
7zz x -y -bso0 -bsp0 "-o$work/cd" "$iso"
if [ -z "$(find "$work/cd" -maxdepth 1 -iname JF3X.EXE)" ]; then
  echo "unpack-jetfighter3: this is not the CD of JetFighter III" >&2
  exit 1
fi
mv "$work/cd" "$target"
echo "Unpacked to $target"
