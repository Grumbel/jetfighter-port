#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Installs JetFighter IV from images of its CDs, without its installer.
# DIR/game is what the installer leaves on the hard disk, DIR/cd what the game
# looks for on the first CD.

set -euo pipefail

if [ $# -lt 2 ]; then
  echo "Usage: unpack-jetfighter4 IMAGE... DIR" >&2
  echo "IMAGE is an .iso, or a raw .img or .bin with its .cue beside it." >&2
  echo "The first CD is required, the second has the high-resolution terrain." >&2
  exit 2
fi
images=("${@:1:$#-1}")
target=${!#}
for image in "${images[@]}"; do
  if [ ! -f "$image" ]; then
    echo "unpack-jetfighter4: no such image: $image" >&2
    exit 1
  fi
done
if [ -e "$target" ]; then
  echo "unpack-jetfighter4: $target exists already" >&2
  exit 1
fi
mkdir -p "$(dirname "$target")"
work=$(mktemp -d "$(dirname "$target")/unpack.XXXXXX")
trap 'rm -rf "$work"' EXIT

for image in "${images[@]}"; do
  case ${image,,} in
  *.iso) iso=$image ;;
  *)
    bchunk "$image" "${image%.*}.cue" "$work/track" >/dev/null
    iso=$work/track01.iso
    ;;
  esac
  mkdir "$work/image"
  7zz x -y -bso0 -bsp0 "-o$work/image" "$iso"
  rm -f "$work"/track*
  if [ ! -f "$work/image/data1.cab" ] || [ ! -f "$work/image/DATA.TAG" ]; then
    echo "unpack-jetfighter4: $image is not a CD of JetFighter IV" >&2
    exit 1
  fi
  case $(tr -d '\r' <"$work/image/DATA.TAG" | sed -n 's/^Application=//p') in
  'JetFighter IV') name=cd1 ;;
  'JetFighter IV High Resolution Scenery') name=cd2 ;;
  *)
    echo "unpack-jetfighter4: $image is not a CD of JetFighter IV" >&2
    exit 1
    ;;
  esac
  if [ -e "$work/$name" ]; then
    echo "unpack-jetfighter4: $image is the same CD as another image" >&2
    exit 1
  fi
  mv "$work/image" "$work/$name"
  if ! unshield -d "$work/$name-files" x "$work/$name/data1.cab" >"$work/log"; then
    tail -n 5 "$work/log" >&2
    echo "unpack-jetfighter4: cannot unpack $image" >&2
    exit 1
  fi
done

if [ ! -d "$work/cd1" ]; then
  echo "unpack-jetfighter4: the first CD has the programs and is missing" >&2
  exit 1
fi

mkdir "$work/new" "$work/new/cd"
mv "$work/cd1-files/Compressed_Files" "$work/new/game"
# The simulator lies uncompressed on the CD. The game runs the copy on the hard
# disk and looks for the other one to tell whether the CD is there.
cp "$work/cd1/JF4SIM.EXE" "$work/new/game/jf4sim.exe"
# Its window has a title bar, which Wine leaves on top of the picture in full
# screen. Make it a plain one: WS_OVERLAPPEDWINDOW to WS_POPUP in the operand of
# "push 0xcf0000" at 0x401229.
if [ "$(od -An -tx1 -j 1577 -N 5 "$work/new/game/jf4sim.exe" | tr -d ' ')" = 680000cf00 ]; then
  printf '\0\0\0\200' |
    dd of="$work/new/game/jf4sim.exe" bs=1 seek=1578 conv=notrunc status=none
else
  echo "unpack-jetfighter4: warning: another version of JF4SIM.EXE, its title bar stays" >&2
fi
mv "$work/cd1/JF4SIM.EXE" "$work/cd1/readme.htm" "$work/cd1"/*.pdf "$work/new/cd/"
# One group of files for each square degree, all with the same tree inside.
if [ -d "$work/cd2-files" ]; then
  for group in "$work/cd2-files"/*/; do
    cp -r --reflink=auto "$group/." "$work/new/game/"
    rm -rf "$group"
  done
fi
chmod -R u+rwX "$work/new"
mv "$work/new" "$target"
echo "Unpacked to $target"
