#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

# Launch JetFighter II: Advanced Tactical Fighter in DOSBox-X.
#
# Two distributions live outside this repository:
#
#   * v1.05wp (1996) is a hard-disk install packed as _f2.shr. Instant
#     Flight stays in the cockpit. This is the default when the archive
#     is found next to the repo.
#   * The 1991 floppy images. Their flight programs are a 386 prefetch
#     stub. With cputype=386_prefetch the simulator starts and then
#     returns to the main menu.
#
# Neither distribution is copied into the Nix store.

set -euo pipefail

name=${JETFIGHTER_PROG:-jetfighter}

usage() {
  cat <<EOF
Run JetFighter II in DOSBox-X.

Usage: ${name} [DISKS] [OPTIONS]

  DISKS              Directory with disk1.img and disk2.img. Selects the
                     1991 floppy build.
                     Default for that build: \$JETFIGHTER_DISKS, or
                     ../002753_jet_fighter_2 next to the current directory.
  --disks DIR        Same as DISKS.
  --shr FILE         v1.05wp archive (_f2.shr), or a directory that
                     contains it. Default search:
                     ../JetFighter-II-Advanced-Tactical-Fighter_DOS_EN/jetfighter-ii/_f2.shr
  --source KIND      auto (default), v105, or floppy. auto uses the
                     v1.05wp archive when it is present.
  --install DIR      Writable game directory. Default: \$JETFIGHTER_INSTALL,
                     or ./local/jf2-105 for v1.05wp and ./local/jf2 for
                     the floppies. Created and filled on first launch.
  --video MODE       vga (default), ega, cga, or ask.
                     vga/ega/cga answers the startup menu. ask leaves it.
  --cycles SPEC      DOSBox-X speed. A number uses fixed cycles
                     (default 12000). max and auto are passed through.
  --instant          After the video menu, choose 8 (Instant Flight).
                     The key is sent 16 seconds after launch, which
                     matches the default speed.
  --install-only     Unpack and do not start DOSBox-X.
  -h, --help         Show this help and exit.

The v1.05wp build stays in the cockpit from Instant Flight. The 1991
floppy build returns to the main menu. Archives and disk images are
read from the paths above and are not copied into the Nix store.
Saves and ROSTER.DAT stay in the install directory.
EOF
}

die() {
  printf '%s: %s\n' "$name" "$1" >&2
  exit "${2:-1}"
}

source_kind=${JETFIGHTER_SOURCE:-auto}
shr=${JETFIGHTER_SHR:-}
disks=${JETFIGHTER_DISKS:-}
install=${JETFIGHTER_INSTALL:-}
video=vga
cycles=12000
install_only=0
instant=0
positional=0
disks_set=0
shr_set=0
install_set=0

if [[ -n "$shr" ]]; then
  shr_set=1
fi
if [[ -n "$install" ]]; then
  install_set=1
fi

while [[ $# -gt 0 ]]; do
  case "$1" in
    -h|--help)
      usage
      exit 0
      ;;
    --disks)
      [[ $# -ge 2 ]] || die "missing value for --disks" 2
      disks=$2
      disks_set=1
      shift 2
      ;;
    --shr)
      [[ $# -ge 2 ]] || die "missing value for --shr" 2
      shr=$2
      shr_set=1
      shift 2
      ;;
    --source)
      [[ $# -ge 2 ]] || die "missing value for --source" 2
      source_kind=$2
      shift 2
      ;;
    --install)
      [[ $# -ge 2 ]] || die "missing value for --install" 2
      install=$2
      install_set=1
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
    --instant)
      instant=1
      shift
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
        disks_set=1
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

case "$source_kind" in
  auto|v105|floppy) ;;
  *) die "unknown source '$source_kind'. Use auto, v105 or floppy." 2 ;;
esac

case "$video" in
  vga) video_key=1 ;;
  ega) video_key=2 ;;
  cga) video_key=3 ;;
  ask) video_key= ;;
  *) die "unknown video mode '$video'. Use vga, ega, cga or ask." 2 ;;
esac

if [[ "$instant" -eq 1 && -z "$video_key" ]]; then
  die "--instant needs a video mode (vga, ega or cga) so both menus can be answered." 2
fi

case "$cycles" in
  max|auto) cycle_set=$cycles ;;
  *[!0-9]*|""|0) die "cycles must be a positive number, max, or auto." 2 ;;
  *) cycle_set="fixed $cycles" ;;
esac

# Members start at 0x38. See docs/findings.md.
default_shr=../JetFighter-II-Advanced-Tactical-Fighter_DOS_EN/jetfighter-ii/_f2.shr

canon_shr() {
  local p=$1
  if [[ -d "$p" ]]; then
    p=${p%/}/_f2.shr
  fi
  if [[ ! -f "$p" ]]; then
    die "SHR archive not found: $p"
  fi
  realpath -- "$p"
}

find_default_shr() {
  if [[ -f "$default_shr" ]]; then
    realpath -- "$default_shr"
    return 0
  fi
  return 1
}

shr_path=

if [[ "$source_kind" == auto && "$disks_set" -eq 1 && "$shr_set" -eq 1 ]]; then
  die "pass either the floppy directory or --shr, or set --source." 2
fi

if [[ "$source_kind" == auto ]]; then
  if [[ "$disks_set" -eq 1 ]]; then
    source_kind=floppy
  elif [[ "$shr_set" -eq 1 ]]; then
    source_kind=v105
  elif shr_path=$(find_default_shr); then
    source_kind=v105
  else
    source_kind=floppy
  fi
fi

if [[ "$source_kind" == v105 && "$disks_set" -eq 1 ]]; then
  die "--disks selects the floppy build. Drop it, or pass --source floppy." 2
fi

if [[ "$source_kind" == v105 ]]; then
  if [[ "$shr_set" -eq 1 ]]; then
    shr_path=$(canon_shr "$shr")
  elif [[ -z "$shr_path" ]]; then
    if ! shr_path=$(find_default_shr); then
      die "no _f2.shr found. Pass --shr, or keep the v1.05wp package at ${default_shr}."
    fi
  fi
fi

if [[ "$source_kind" == floppy ]]; then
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
fi

if [[ "$install_set" -eq 0 ]]; then
  if [[ "$source_kind" == v105 ]]; then
    install=local/jf2-105
  else
    install=local/jf2
  fi
fi

[[ "$install" != *\"* && "$disks" != *\"* && "$shr_path" != *\"* ]] || \
  die "paths must not contain double quotes"

mkdir -p -- "$install"
install=$(realpath -- "$install")

# floppy: 1991 prefetch stub. v105: decrypted COM entry, later build.
install_kind() {
  local file=$1/VDATA.EXE
  local magic size
  if [[ ! -f "$file" ]]; then
    printf 'missing'
    return 0
  fi
  magic=$(dd if="$file" bs=1 count=3 status=none)
  size=$(wc -c < "$file")
  size=${size//[[:space:]]/}
  if [[ "$magic" == $'\xeb\x33\x90' && "$size" == 9703 ]]; then
    printf 'floppy'
  elif [[ "$magic" == $'\xe9\x4d\x1b' && "$size" == 9447 ]]; then
    printf 'v105'
  else
    printf 'unknown'
  fi
}

unpack_floppy() {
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

unpack_v105() {
  local empty
  if ! command -v jf2-extract-shr >/dev/null 2>&1; then
    die "jf2-extract-shr is not on PATH. Run the nix package, or put the extractor next to the script."
  fi
  empty=$(ls -A -- "$install")
  if [[ -n "$empty" ]]; then
    die "install directory is not empty and has no v1.05wp VDATA.EXE: $install"
  fi
  work=$(mktemp -d)
  jf2-extract-shr "$shr_path" "$work"
  [[ -f "$work/JF2.EXE" && -f "$work/VDATA.EXE" && -f "$work/VDATA.DAT" ]] || \
    die "SHR extract finished without JF2.EXE, VDATA.EXE and VDATA.DAT"
  cp -a -- "$work/." "$install/"
  rm -rf -- "$work"
  work=
  [[ "$(install_kind "$install")" == v105 ]] || \
    die "extracted VDATA.EXE is not the v1.05wp flight program"
}

work=

cleanup() {
  if [[ -n "${work:-}" ]]; then
    rm -rf -- "$work"
  fi
}
trap cleanup EXIT

kind=$(install_kind "$install")
case "$source_kind:$kind" in
  v105:v105)
    ;;
  v105:missing)
    printf '%s: extracting %s into %s\n' "$name" "$shr_path" "$install" >&2
    unpack_v105
    ;;
  v105:*)
    die "install directory is the wrong JetFighter build (${kind}): $install"
    ;;
  floppy:floppy)
    ;;
  floppy:missing)
    printf '%s: unpacking disk images into %s\n' "$name" "$install" >&2
    unpack_floppy
    ;;
  floppy:*)
    die "install directory is the wrong JetFighter build (${kind}): $install"
    ;;
esac

if [[ "$install_only" -eq 1 ]]; then
  printf '%s: installed in %s\n' "$name" "$install" >&2
  exit 0
fi

if [[ "$source_kind" == v105 ]]; then
  printf '%s: v1.05wp from %s\n' "$name" "$install" >&2
else
  printf '%s: 1991 floppy build from %s\n' "$name" "$install" >&2
  printf '%s: Instant Flight on this build returns to the main menu. The v1.05wp package stays in the cockpit.\n' "$name" >&2
fi

# Two autotype commands: a later -w on the same command is read as a key name.
# Both timers start immediately, before JF2.EXE. Every -set comes before -c
# so the CPU type is in place when the flight stub runs.
dosbox_cmd=(dosbox-x -defaultconf -fastlaunch
  -set "dosbox machine=svga_s3"
  -set "dosbox memsize=16"
  -set "cpu core=normal"
  -set "cpu cycles=${cycle_set}"
  -set "sblaster sbtype=sb16"
  -set "sblaster oplmode=opl2"
  -set "midi mpu401=none")
if [[ "$source_kind" == floppy ]]; then
  dosbox_cmd+=(-set "cpu cputype=386_prefetch")
fi
dosbox_cmd+=(-c "mount c \"${install}\"")
if [[ "$source_kind" == floppy ]]; then
  dosbox_cmd+=(
    -c "imgmount a \"${disks}/disk1.img\" -t floppy -ro"
    -c "imgmount b \"${disks}/disk2.img\" -t floppy -ro"
  )
fi
dosbox_cmd+=(-c "c:")
if [[ -n "$video_key" ]]; then
  if [[ "$instant" -eq 1 ]]; then
    dosbox_cmd+=(-c "autotype -w 2 -p 0.15 ${video_key}")
    dosbox_cmd+=(-c "autotype -w 16 -p 0.2 8")
  else
    dosbox_cmd+=(-c "autotype -w 2.5 -p 0.3 ${video_key}")
  fi
fi
dosbox_cmd+=(-c "jf2")

exec "${dosbox_cmd[@]}"
