#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

# Launch JetFighter: The Adventure (1992) in DOSBox-X.
# Game files stay outside the Nix store.

set -euo pipefail

name=${JF1_DOSBOX_PROG:-jf1-dosbox}

usage() {
  cat <<EOF
Run JetFighter I in DOSBox-X.

Usage: ${name} [DIR] [OPTIONS]

  DIR                Game directory containing JF.EXE and EDATA.EXE.
                     Default: \$JF1_DIR, or ../jetfighter next to the
                     current directory.
  --dir DIR          Same as DIR.
  --cycles SPEC      DOSBox-X speed. A number uses fixed cycles
                     (default 12000). max and auto are passed through.
  -h, --help         Show this help and exit.

When ELOGO6.PCC, EVEL2.PCC and SBOR.PCX are all missing, the launcher
passes B to JF.EXE to skip the intro screens.
Saves and JFCON.DAT stay in the game directory.
EOF
}

die() {
  printf '%s: %s\n' "$name" "$1" >&2
  exit "${2:-1}"
}

dir=${JF1_DIR:-}
dir_set=0
cycles=12000
positional=0

if [[ -n "$dir" ]]; then
  dir_set=1
fi

while [[ $# -gt 0 ]]; do
  case "$1" in
    -h|--help)
      usage
      exit 0
      ;;
    --dir)
      [[ $# -ge 2 ]] || die "missing value for --dir" 2
      dir=$2
      dir_set=1
      shift 2
      ;;
    --cycles)
      [[ $# -ge 2 ]] || die "missing value for --cycles" 2
      cycles=$2
      shift 2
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
        dir=$1
        dir_set=1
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

case "$cycles" in
  max|auto) cycle_set=$cycles ;;
  *[!0-9]*|""|0) die "cycles must be a positive number, max, or auto." 2 ;;
  *) cycle_set="fixed $cycles" ;;
esac

if [[ "$dir_set" -eq 0 ]]; then
  dir=../jetfighter
fi

if [[ ! -d "$dir" ]]; then
  die "game directory not found: $dir"
fi

dir=$(realpath -- "$dir")
[[ "$dir" != *\"* ]] || die "paths must not contain double quotes"

has_file() {
  [[ -n "$(find "$dir" -maxdepth 1 -type f -iname "$1" -print -quit)" ]]
}

if ! has_file JF.EXE || ! has_file EDATA.EXE; then
  die "expected JF.EXE and EDATA.EXE in $dir"
fi

jf_cmd=jf
if ! has_file ELOGO6.PCC && ! has_file EVEL2.PCC && ! has_file SBOR.PCX; then
  jf_cmd="jf B"
fi

printf '%s: JetFighter I from %s\n' "$name" "$dir" >&2

# EDATA.EXE uses the 386 prefetch decryptor, so cputype=386_prefetch is required.
exec dosbox-x -defaultconf -fastlaunch \
  -set "dosbox machine=svga_s3" \
  -set "dosbox memsize=16" \
  -set "cpu core=normal" \
  -set "cpu cputype=386_prefetch" \
  -set "cpu cycles=${cycle_set}" \
  -set "sblaster sbtype=sb16" \
  -set "sblaster oplmode=opl2" \
  -set "midi mpu401=none" \
  -c "mount c \"${dir}\"" \
  -c "c:" \
  -c "$jf_cmd"
