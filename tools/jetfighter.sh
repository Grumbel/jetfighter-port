#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

# Launch JetFighter II: Advanced Tactical Fighter in DOSBox-X.
#
# The two 720K images are distribution disks, not a bootable install.
# Disk 1 holds PROGRAM.EXE and MISSION.EXE. Disk 2 holds the CGA, EGA and
# VGA packs. Each of those is a PKZIP self-extractor. This script unpacks
# them into a writable directory and leaves the disk images where they are.

set -euo pipefail

name=${JETFIGHTER_PROG:-jetfighter}

usage() {
  cat <<EOF
Run JetFighter II in DOSBox-X.

Usage: ${name} [DISKS] [OPTIONS]

  DISKS              Directory with disk1.img and disk2.img.
                     Default: \$JETFIGHTER_DISKS, or ../002753_jet_fighter_2
                     when that directory is next to the current one.
  --disks DIR        Same as DISKS.
  --install DIR      Writable game directory. Default: \$JETFIGHTER_INSTALL
                     or ./local/jf2. Created and filled on first launch.
  --video MODE       vga (default), ega, cga, or ask.
                     vga/ega/cga answers the startup menu. ask leaves it.
  --cycles SPEC      DOSBox-X speed. A number uses fixed cycles (default 8000).
                     max and auto are passed through.
  --install-only     Unpack the disks and do not start DOSBox-X.
  -h, --help         Show this help and exit.

The original images are mounted read-only and are not copied into the Nix
store. Saves and ROSTER.DAT stay in the install directory.
EOF
}

die() {
  printf '%s: %s\n' "$name" "$1" >&2
  exit "${2:-1}"
}

disks=${JETFIGHTER_DISKS:-}
install=${JETFIGHTER_INSTALL:-}
video=vga
cycles=8000
install_only=0
positional=0

while [[ $# -gt 0 ]]; do
  case "$1" in
    -h|--help)
      usage
      exit 0
      ;;
    --disks)
      [[ $# -ge 2 ]] || die "missing value for --disks" 2
      disks=$2
      shift 2
      ;;
    --install)
      [[ $# -ge 2 ]] || die "missing value for --install" 2
      install=$2
      shift 2
      ;;
    --video)
      [[ $# -ge 2 ]] || die "missing value for --video" 2
      video=$2
      shift 2
      ;;
    --cycles)
      [[ $# -ge 2 ]] || die "missing value for --cycles" 2
      cycles=$2
      shift 2
      ;;
    --install-only)
      install_only=1
      shift
      ;;
    --)
      shift
      break
      ;;
    -*)
      die "unknown option '$1'. Try '${name} --help'." 2
      ;;
    *)
      if [[ "$positional" -eq 0 ]]; then
        disks=$1
        positional=1
        shift
      else
        die "unexpected argument '$1'. Try '${name} --help'." 2
      fi
      ;;
  esac
done

if [[ $# -gt 0 ]]; then
  die "unexpected argument '$1'. Try '${name} --help'." 2
fi

if [[ -z "$disks" && -f ../002753_jet_fighter_2/disk1.img ]]; then
  disks=../002753_jet_fighter_2
fi
if [[ -z "$disks" ]]; then
  die "no disk directory. Pass it, or run from jetfighter-port so ../002753_jet_fighter_2 is found."
fi
if [[ ! -d "$disks" ]]; then
  die "disk directory not found: $disks"
fi

disks=$(realpath -- "$disks")
[[ -f "$disks/disk1.img" && -f "$disks/disk2.img" ]] || \
  die "expected disk1.img and disk2.img in $disks"

if [[ -z "$install" ]]; then
  install=local/jf2
fi
[[ "$disks" != *\"* && "$install" != *\"* ]] || \
  die "disk and install paths must not contain double quotes"
mkdir -p -- "$install"
install=$(realpath -- "$install")

case "$video" in
  vga) video_key=1 ;;
  ega) video_key=2 ;;
  cga) video_key=3 ;;
  ask) video_key= ;;
  *) die "unknown video mode '$video'. Use vga, ega, cga or ask." 2 ;;
esac

case "$cycles" in
  max|auto) cycle_set=$cycles ;;
  *[!0-9]*|""|0) die "cycles must be a positive number, max, or auto." 2 ;;
  *) cycle_set="fixed $cycles" ;;
esac

work=

cleanup() {
  if [[ -n "$work" ]]; then
    rm -rf -- "$work"
  fi
}
trap cleanup EXIT

unpack_disks() {
  local archive
  # mtools opens images read-write. Copy first so the originals stay intact.
  work=$(mktemp -d)
  cp -a -- "$disks/disk1.img" "$disks/disk2.img" "$work/"
  mcopy -i "$work/disk1.img" -n ::PROGRAM.EXE ::MISSION.EXE "$work/"
  mcopy -i "$work/disk2.img" -n ::CGADATA.EXE ::EGADATA.EXE ::VGADATA.EXE "$work/"
  for archive in PROGRAM.EXE MISSION.EXE CGADATA.EXE EGADATA.EXE VGADATA.EXE; do
    7zz x -y "-o${install}" "$work/$archive" >/dev/null
  done
  rm -rf -- "$work"
  work=
  [[ -f "$install/JF2.EXE" && -f "$install/JF2A.EXE" && -f "$install/VDATA.DAT" ]] || \
    die "unpack finished without JF2.EXE, JF2A.EXE and VDATA.DAT"
}

if [[ ! -f "$install/JF2.EXE" || ! -f "$install/JF2A.EXE" || ! -f "$install/VDATA.DAT" ]]; then
  printf '%s: unpacking disk images into %s\n' "$name" "$install" >&2
  unpack_disks
fi

if [[ "$install_only" -eq 1 ]]; then
  printf '%s: installed in %s\n' "$name" "$install" >&2
  exit 0
fi

# autotype returns immediately and types while JF2.EXE is running.
# 2.5 seconds is long enough for the video menu to start reading keys.
dosbox_cmd=(dosbox-x -defaultconf -fastlaunch
  -set "dosbox machine=svga_s3"
  -set "dosbox memsize=16"
  -set "cpu core=normal"
  -set "cpu cycles=${cycle_set}"
  -set "sblaster sbtype=sb16"
  -set "sblaster oplmode=opl2"
  -set "midi mpu401=none"
  -c "mount c \"${install}\""
  -c "imgmount a \"${disks}/disk1.img\" -t floppy -ro"
  -c "imgmount b \"${disks}/disk2.img\" -t floppy -ro"
  -c "c:")
if [[ -n "$video_key" ]]; then
  dosbox_cmd+=(-c "autotype -w 2.5 -p 0.3 ${video_key}")
fi
dosbox_cmd+=(-c "jf2")

exec "${dosbox_cmd[@]}"
