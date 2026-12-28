#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

# Launch JetFighter III (1996) in DOSBox-X.
# CD images and game files stay outside the Nix store.

set -euo pipefail

name=${JF3_DOSBOX_PROG:-jf3-dosbox}

usage() {
  cat <<EOF
Run JetFighter III in DOSBox-X.

Usage: ${name} [CD] [OPTIONS]

  CD                 CD image (.iso, .cue, or .img/.bin with a matching .cue)
                     or an unpacked CD directory.
                     Default: \$JF3_CD, or the first found of local/jf3.iso,
                     ../JETFIGHTER3/JETFIGHTER3.cue and local/jf3-cd.
  --cd PATH          Same as CD.
  --install DIR      Writable directory mounted as C:\\. Default: \$JF3_INSTALL,
                     or ./local/jf3-dosbox. If C:\\JF3\\JF3.CFG is missing,
                     the CD installer starts first.
  --cycles SPEC      DOSBox-X speed. max (default), auto, or a positive
                     number for fixed cycles.
  -h, --help         Show this help and exit.

Game files and CD images are not copied into the Nix store.
Saves and JF3.CFG stay under the install directory.
EOF
}

die() {
  printf '%s: %s\n' "$name" "$1" >&2
  exit "${2:-1}"
}

cd_path=${JF3_CD:-}
cd_set=0
install=${JF3_INSTALL:-local/jf3-dosbox}
cycles=max
positional=0

if [[ -n "$cd_path" ]]; then
  cd_set=1
fi

while [[ $# -gt 0 ]]; do
  case "$1" in
    -h|--help)
      usage
      exit 0
      ;;
    --cd)
      [[ $# -ge 2 ]] || die "missing value for --cd" 2
      cd_path=$2
      cd_set=1
      shift 2
      ;;
    --install)
      [[ $# -ge 2 ]] || die "missing value for --install" 2
      install=$2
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
        cd_path=$1
        cd_set=1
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

if [[ "$cd_set" -eq 0 ]]; then
  for candidate in local/jf3.iso ../JETFIGHTER3/JETFIGHTER3.cue local/jf3-cd; do
    if [[ -e "$candidate" ]]; then
      cd_path=$candidate
      break
    fi
  done
  if [[ -z "$cd_path" ]]; then
    die "no JetFighter III CD image or directory found. Pass --cd PATH."
  fi
fi

if [[ ! -e "$cd_path" ]]; then
  die "CD image or directory not found: $cd_path"
fi

cd_kind=image
if [[ -d "$cd_path" ]]; then
  cd_kind=dir
  if [[ -z "$(find "$cd_path" -maxdepth 1 -type f -iname 'JF3X.EXE' -print -quit)" ]]; then
    die "expected JF3X.EXE in CD directory: $cd_path"
  fi
else
  case ${cd_path,,} in
    *.iso|*.cue)
      ;;
    *.img|*.bin)
      cue_path="${cd_path%.*}.cue"
      if [[ ! -f "$cue_path" ]]; then
        die "expected matching cue sheet for raw image: $cue_path"
      fi
      cd_path=$cue_path
      ;;
    *)
      die "unsupported CD image format: $cd_path (use .iso, .cue, .img, .bin, or a directory)" 2
      ;;
  esac
fi

cd_path=$(realpath -- "$cd_path")
mkdir -p -- "$install"
install=$(realpath -- "$install")
[[ "$cd_path" != *\"* && "$install" != *\"* ]] || \
  die "paths must not contain double quotes"

dosbox_cmd=(dosbox-x -defaultconf -fastlaunch
  -set "dosbox machine=svga_s3"
  -set "dosbox memsize=64"
  -set "cpu core=auto"
  -set "cpu cycles=${cycle_set}"
  -set "sblaster sbtype=sb16"
  -set "sblaster oplmode=opl3"
  -set "midi mpu401=none"
  -c "mount c \"${install}\"")

if [[ "$cd_kind" == dir ]]; then
  dosbox_cmd+=(-c "mount d \"${cd_path}\" -t cdrom -label JETFIGHTER3")
else
  dosbox_cmd+=(-c "imgmount d \"${cd_path}\" -t cdrom")
fi

jf3_dir=$(find "$install" -maxdepth 1 -type d -iname jf3 -print -quit)
if [[ -n "$jf3_dir" && -n "$(find "$jf3_dir" -maxdepth 1 -type f -iname 'JF3.CFG' -print -quit)" ]]; then
  printf '%s: JetFighter III from %s (CD: %s)\n' "$name" "$jf3_dir" "$cd_path" >&2
  dosbox_cmd+=(-c "c:" -c "cd \\jf3" -c "jf3")
else
  printf '%s: no C:\\JF3\\JF3.CFG in %s; starting the CD installer (CD: %s)\n' "$name" "$install" "$cd_path" >&2
  dosbox_cmd+=(-c "d:" -c "install")
fi

exec "${dosbox_cmd[@]}"
