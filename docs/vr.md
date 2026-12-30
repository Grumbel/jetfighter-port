<!--
SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
SPDX-License-Identifier: GPL-3.0-or-later
-->

# Headsets

`jetfighter123 --vr local/jf2-105` is the native view on a headset, through
OpenXR. The world surrounds the pilot, each eye sees it from its own place, and
the head can turn and move. The game itself does not notice.

It needs the OpenXR loader at build time (CMake prints `OpenXR (--vr): ON`; the
Nix package and shell have it) and a running runtime that supports OpenGL, such as
SteamVR, Monado or WiVRn. Keyboard, joystick and gamepad work as before, and the
window needs the focus. It shows the middle of the left eye's picture.
**Ctrl+R** makes the place and direction of the head those of the seat.

## On, off, automatic

VR HEADSET on the menu's GRAPHICS page (`F12`) switches while the game runs:

| Setting | Effect |
| --- | --- |
| off | the window only |
| on | the headset, as with `--vr` |
| auto | the headset while it is worn, the window otherwise |

The choice is for this run and is not kept. If the runtime is missing, ends or crashes,
the game goes on in the window and the menu tells why. With the
original graphics, the whole picture is on a screen ahead, and so is the menu. The boxes
with the controls and the help stand to its left and right and below it, turned to the
player.

For "auto", the runtime tells whether the headset is worn (`XR_EXT_user_presence`). With
SteamVR the port asks OpenVR, in a process of its own (`src/headset_wear.cpp`), if it was
built with it.

## What is where

| Part | Place |
| --- | --- |
| World | around the scene's camera; one unit is 0.46 m, measured on the aircraft models |
| Sun and moon | circles in the sky that face the eye; without a headset they are circles in the picture instead |
| Own aircraft | wings and tail as the game has them for its side views; what is ahead of the seat is left out, as are the canopy and the pilot's helmet |
| Head-up display | infinitely far away, like a real one, so it stays on its targets |
| Cockpit | a [model](cockpit.md#the-3d-cockpit) around the seat; the instruments, about 0.7 m ahead, cover the same part of the view as in the original |
| Status bar of the outside views | 0.7 m ahead |
| Menus, map, briefings | on a screen 2 m ahead |

G-FORCES ON THE HEADSET is off at first, as it can make sick. It moves the cockpit around the
player, at half the strength of that in the window, but never turns the view. See
[cockpit.md](cockpit.md#g-forces-and-shaking).

With 3D COCKPIT "off" (`--cockpit never`), the panel is the game's picture 0.7 m ahead, with
the frame of the glass, and its outer columns go on to the sides and back as a tub.

Display and panel are one picture in the game. The outline by which the game
clips the world, see [cockpit.md](cockpit.md), tells them apart. The frame of the
glass is known by the code that draws it.

The game's zoom has no effect on the world in the headset. The view keys work; the
head then looks around from the direction they choose. The head can move half a
metre from the seat.

## JetFighter III

Its cockpit is a model in the world, so it stands around the seat in its real size (one unit is
0.343 m) and the screens in it are live. There is no panel and no tub. Three things differ
from the window:

* The hull has a dark lining. The original leaves the aircraft's skin out from the seat, and
  one could see the ground through the floor.
* The parts of the pilot that are within 20 cm of the eyes are left out, as is the
  original's leaning of the head.
* The head-up display and status texts are drawn natively with OpenGL on a quad infinitely
  far away; any remaining software overlay pixels omit the black border.

Try it with `--vr-head 0,-35,0 --native-shot 23000:FILE` in a free flight.

## Pace

The headset has a thread of its own, which draws the newest frame of the machine
as often as the headset wants, each time for where the head will be. Emulation
needs most of another thread, so neither can wait for the other. At the end the
log tells how many pictures there were per second. So
the view follows the head smoothly, while the world moves only as often as the
game computes a new picture. `--cycles` makes that more often if the computer is
fast enough. In JetFighter III the world moves smoothly as well, see
[there](jetfighter3.md#pace).

## Code

`src/vr_headset.cpp` is the OpenXR session and the eyes' framebuffers,
`src/vr_math.hpp` the geometry, `GlPresenter::Impl::draw_headset` puts the parts
above in place. The session follows that of the F/A-18 Interceptor port.

SteamVR only takes GLX contexts, so `--vr` prefers X11 (XWayland);
`SDL_VIDEODRIVER` overrides that. SteamVR also looks for libuuid, libGL, libEGL and
the Vulkan loader by name, which fails on NixOS. The port loads them first, from
the search path the Nix package gives it.

## Without a headset

`--vr-head YAW,PITCH,ROLL[,MM[,FOV]]` holds the head still and shows both eyes
side by side. It works with `--native-shot`:

```sh
SDL_VIDEODRIVER=offscreen build/jetfighter123 --headless --run-ms 8100 \
  --approach oakland --vr-head 130,-15,0 --native-shot 8000:wing.png local/jf2-105
```

For the session itself, Monado has a simulated headset:

```sh
sleep 1000 | XRT_COMPOSITOR_NULL=1 monado-service &
XR_RUNTIME_JSON=.../share/openxr/1/openxr_monado.json build/jetfighter123 --vr local/jf2-105
```

## Open

- Not yet judged on a real headset: sizes, distances and comfort.
- The game enlarges smoke and tracers in ways that lose their distance, so they
  may have the wrong depth.
- Controllers of the headset, Windows and OpenGL ES.
