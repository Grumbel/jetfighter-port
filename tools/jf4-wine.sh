#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

# Launch JetFighter IV: Fortress America (2000) in Wine.
# Game files and the Wine prefix stay outside the Nix store.

set -euo pipefail

name=jf4-wine

usage() {
  cat <<EOF
Run JetFighter IV: Fortress America in Wine.

Usage: ${name} [DIR] [OPTIONS] [-- GAMESCOPE-OPTIONS]

  DIR                Directory made by unpack-jetfighter4.
                     Default: \$JF4_DIR, or local/jf4.
  --resolution WxH   Resolution of the flights and first size of the window: 640x480,
                     800x600, 920x720, 1024x768, 1152x864, 1280x960, 1280x1024,
                     1600x1024 or 1600x1200. Default: the one of the last run,
                     or 1280x960.
  --fullscreen       Start in full screen. Super+F switches in the window.
  --no-gamescope     A plain window of Wine, which cannot be resized.
  --video-setup      Run the game's VideoSetup.exe instead.
  -h, --help         Show this help and exit.

gamescope scales the picture to the window. What follows "--" is passed to it,
for example "-- --filter fsr" or "-- --scaler integer".

The Wine prefix is DIR/prefix. Pilots and settings are in DIR/game.
EOF
}

die() {
  printf '%s: %s\n' "$name" "$1" >&2
  exit "${2:-1}"
}

# In the order of simVidRes in jf4.ini.
resolutions=(640x480 800x600 920x720 1024x768 1152x864 1280x960 1280x1024 1600x1024 1600x1200)

dir=${JF4_DIR:-local/jf4}
resolution=
program=jf4.exe
gamescope=1
gamescope_options=()
positional=0

while [[ $# -gt 0 ]]; do
  case "$1" in
    -h|--help)
      usage
      exit 0
      ;;
    --resolution)
      [[ $# -ge 2 ]] || die "missing value for --resolution" 2
      resolution=$2
      shift 2
      ;;
    --fullscreen)
      gamescope_options+=(--fullscreen)
      shift
      ;;
    --no-gamescope)
      gamescope=0
      shift
      ;;
    --)
      shift
      gamescope_options+=("$@")
      break
      ;;
    --video-setup)
      program=VideoSetup.exe
      shift
      ;;
    -*)
      die "unknown option '$1'. Try '${name} --help'." 2
      ;;
    *)
      [[ "$positional" -eq 0 ]] || die "unexpected argument '$1'. Try '${name} --help'." 2
      dir=$1
      positional=1
      shift
      ;;
  esac
done

[[ "$gamescope" -eq 1 || ${#gamescope_options[@]} -eq 0 ]] || \
  die "--no-gamescope excludes --fullscreen and options for gamescope" 2
[[ -f "$dir/game/jf4.exe" && -f "$dir/game/jf4sim.exe" && -f "$dir/cd/JF4SIM.EXE" ]] || \
  die "no JetFighter IV in $dir. Unpack its CDs with unpack-jetfighter4 first."
dir=$(realpath -- "$dir")
ini=$dir/game/jf4.ini

if [[ -z "$resolution" ]]; then
  index=5
  if [[ -f "$ini" ]]; then
    index=$(tr -d '\r' <"$ini" | sed -n 's/^simVidRes=\([0-8]\)$/\1/p')
  fi
  resolution=${resolutions[${index:-5}]}
fi
index=-1
for i in "${!resolutions[@]}"; do
  if [[ "${resolutions[$i]}" == "$resolution" ]]; then
    index=$i
  fi
done
[[ "$index" -ge 0 ]] || die "no such resolution: $resolution. Try '${name} --help'." 2

# The game completes a file that has only some of the settings. winMode=1 is "Full
# Screen Main Menu", so that the menus of 800x600 fill the window as well.
if [[ ! -f "$ini" ]]; then
  hires=0
  # Only the second CD has this square degree in GEOTEX1.
  if [[ -d "$dir/game/Scenery/W135/N30/W125N35/W124N37/GEOTEX1" ]]; then
    hires=1
  fi
  printf '[Frontend]\nwinMode=1\nhiResTerTex=%s\n[Sim Display]\nsimVidRes=%s\n' "$hires" "$index" >"$ini"
else
  sed -i "s/^simVidRes=[0-9]*/simVidRes=$index/" "$ini"
fi

export WINEPREFIX=$dir/prefix
export WINEDEBUG=${WINEDEBUG:--all}
# The game needs neither .NET nor HTML, and wants no entries in the desktop's menus.
export WINEDLLOVERRIDES="mscoree,mshtml=;winemenubuilder.exe=d${WINEDLLOVERRIDES:+;$WINEDLLOVERRIDES}"

if [[ ! -f "$WINEPREFIX/jf4-ready" ]]; then
  printf '%s: preparing %s\n' "$name" "$WINEPREFIX" >&2
  mkdir -p "$WINEPREFIX"
  wineboot -i
  # Wine gives D: to the computer's own drive.
  ln -sfn ../../cd "$WINEPREFIX/dosdevices/x:"
  wine reg add 'HKLM\Software\Wine\Drives' /v x: /d cdrom /f >/dev/null
  touch "$WINEPREFIX/jf4-ready"
fi

# A desktop of its own keeps the game from changing the mode of the monitor.
# It looks for programs only in the directories of Windows, so name it in full.
command=(wine explorer "/desktop=jf4,$resolution" "Z:${dir//\//\\}\\game\\$program")
if [[ "$gamescope" -eq 1 ]]; then
  # Below gamescope's reaper a winedevice.exe of Wine 11 outlives its wineserver, and
  # gamescope would wait for it forever. The parent of this shell is that reaper.
  # shellcheck disable=SC2016
  command=(bash -c '"$@"; wineserver -w; pkill -KILL -P "$PPID" -x winedevice.exe' "$name"
    "${command[@]}")
  width=${resolution%x*}
  height=${resolution#*x}
  command=(gamescope --nested-width "$width" --nested-height "$height"
    --output-width "$width" --output-height "$height"
    "${gamescope_options[@]}" -- "${command[@]}")
fi
cd "$dir/game"
exec "${command[@]}"
