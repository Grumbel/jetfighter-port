#!/bin/bash
# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# JetFighter123, PortMaster launcher for the R36S / ArkOS.

XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}
if [ -d "/opt/system/Tools/PortMaster/" ]; then
  controlfolder="/opt/system/Tools/PortMaster"
elif [ -d "/opt/tools/PortMaster/" ]; then
  controlfolder="/opt/tools/PortMaster"
elif [ -d "$XDG_DATA_HOME/PortMaster/" ]; then
  controlfolder="$XDG_DATA_HOME/PortMaster"
else
  controlfolder="/roms/ports/PortMaster"
fi
source "$controlfolder/control.txt"
[ -f "${controlfolder}/mod_${CFW_NAME}.txt" ] && source "${controlfolder}/mod_${CFW_NAME}.txt"
get_controls

GAMEDIR="/$directory/ports/jetfighter123"
cd "$GAMEDIR" || exit 1
> "$GAMEDIR/log.txt" && exec > >(tee "$GAMEDIR/log.txt") 2>&1

# The program looks for games below this folder. With several it asks which
# one to play, and without any it shows where to put one.
mkdir -p "$GAMEDIR/conf"
export XDG_STATE_HOME="$GAMEDIR/conf"
export XDG_CONFIG_HOME="$GAMEDIR/conf"
export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
export SDL_VIDEODRIVER="${SDL_VIDEODRIVER:-kmsdrm}"
export SDL_AUDIODRIVER="${SDL_AUDIODRIVER:-alsa}"
# On ArkOS libEGL.so.1 is not always the Mali driver, which has EGL and GLES.
# There can be two of them. The one in /usr/lib can be too old for the kernel,
# and the system uses the one in /usr/local/lib.
for mali in /usr/local/lib/aarch64-linux-gnu/libmali.so /usr/lib/aarch64-linux-gnu/libMali.so; do
  if [ -z "${SDL_EGL_LIBRARY:-}" ] && [ -e "$mali" ]; then
    export SDL_EGL_LIBRARY="$mali"
    export SDL_VIDEO_EGL_DRIVER="${SDL_VIDEO_EGL_DRIVER:-$mali}"
    export SDL_VIDEO_GL_DRIVER="${SDL_VIDEO_GL_DRIVER:-$mali}"
  fi
done

# Select+Start quits. SDL3 is the one in libs/, which ArkOS does not have.
$GPTOKEYB "jetfighter123" &
pm_platform_helper "$GAMEDIR/jetfighter123"
export LD_LIBRARY_PATH="$GAMEDIR/libs${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
./jetfighter123 --fullscreen
pm_finish
