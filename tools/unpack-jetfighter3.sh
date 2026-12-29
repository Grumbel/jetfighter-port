#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Unpacks an image of the JetFighter III CD, or those of the four CDs of
# JetFighter: Full Burn, from which the port runs them.

set -euo pipefail

if [ $# -lt 2 ]; then
  echo "Usage: unpack-jetfighter3 IMAGE... DIR" >&2
  echo "IMAGE is an .iso, or a raw .img or .bin with its .cue beside it." >&2
  echo "Give all four images of Full Burn at once, in any order." >&2
  exit 2
fi
images=("${@:1:$#-1}")
target=${!#}
for image in "${images[@]}"; do
  if [ ! -f "$image" ]; then
    echo "unpack-jetfighter3: no such image: $image" >&2
    exit 1
  fi
done
if [ -e "$target" ]; then
  echo "unpack-jetfighter3: $target exists already" >&2
  exit 1
fi
mkdir -p "$(dirname "$target")"
work=$(mktemp -d "$(dirname "$target")/unpack.XXXXXX")
trap 'rm -rf "$work"' EXIT
mkdir "$work/cds"

for image in "${images[@]}"; do
  case ${image,,} in
  *.iso) iso=$image ;;
  *)
    bchunk "$image" "${image%.*}.cue" "$work/track" >/dev/null
    iso=$work/track01.iso
    ;;
  esac
  # The name of the volume tells which CD it is.
  label=$(dd if="$iso" bs=1 skip=32808 count=32 status=none | tr -d ' \0')
  case $label in
  FULLBURN[1-4])
    cd=$work/cds/CD${label#FULLBURN}
    # Some images lack their last, empty sectors, which 7zz takes for an error.
    status=0
    7zz x -y -bso0 -bsp0 "-o$cd" "$iso" || status=$?
    if [ "$status" -gt 2 ] || [ ! -d "$cd/X" ]; then
      echo "unpack-jetfighter3: cannot unpack $image" >&2
      exit 1
    elif [ "$status" -ne 0 ]; then
      echo "unpack-jetfighter3: warning: see above, $image may be incomplete" >&2
    fi
    ;;
  *)
    if [ ${#images[@]} -ne 1 ]; then
      echo "unpack-jetfighter3: $image is not a CD of Full Burn" >&2
      exit 1
    fi
    7zz x -y -bso0 -bsp0 "-o$work/cd" "$iso"
    if [ -z "$(find "$work/cd" -maxdepth 1 -iname JF3X.EXE)" ]; then
      echo "unpack-jetfighter3: this is not the CD of JetFighter III" >&2
      exit 1
    fi
    ;;
  esac
  rm -f "$work"/track*
done

if [ -d "$work/cd" ]; then
  mv "$work/cd" "$target"
else
  if [ ! -d "$work/cds/CD1" ]; then
    echo "unpack-jetfighter3: the first CD of Full Burn has the programs and is missing" >&2
    exit 1
  fi
  # Every CD has the same terrain. Keep it once.
  for cd in "$work"/cds/CD[2-4]; do
    [ -d "$cd" ] || continue
    (cd "$cd" && find . -type f -print0) | while IFS= read -r -d '' file; do
      if cmp -s "$work/cds/CD1/$file" "$cd/$file"; then
        ln -f "$work/cds/CD1/$file" "$cd/$file"
      fi
    done
  done
  mv "$work/cds" "$target"
fi
echo "Unpacked to $target"
