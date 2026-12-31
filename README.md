<!--
SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
SPDX-License-Identifier: GPL-3.0-or-later
-->

# JetFighter

Port for Linux, Windows, the R36S handheld and web browsers of Velocity's *JetFighter: The Adventure* (1992) and *JetFighter
II: Advanced Tactical Fighter*, and of Mission Studios' *JetFighter III*
(1996) and *JetFighter: Full Burn* (1998). `jetfighter123` runs the original
program files on an emulated CPU (`src/cpu.c`, an interpreter, and `src/jit.c`, a
translator for 64-bit ARM; both come from Papyrus Legends). DOS, the BIOS and the PC hardware are host code and SDL3.
The programs of the last two run in 32-bit protected mode, so the port is a DPMI
host as well.

A flight is drawn again with OpenGL, at the window's resolution or on a
headset, with the original's instruments on top. `F12` opens a
[menu](#menu-and-savestates) to go back to the original graphics, to switch a headset
on, and for savestates. The
[model viewer](#model-viewer) shows the models and the terrain on their own.

The Nix flake also unpacks a local copy of JetFighter II and can run it in
DOSBox-X for comparison. The game files are not part of this repository
and are never copied into the Nix store.

JetFighter II comes as two distributions. The 1996 hard-disk package
**v 1.05wp** reaches the cockpit. The 1991 floppy set reaches the menus, and
Instant Flight on those disks returns to the main menu. JetFighter I and
JetFighter III run from their own directories. The OpenGL view rebuilds the
flights of v1.05wp, of JetFighter I and of JetFighter III. The notes are in
[docs/findings.md](docs/findings.md), [docs/jetfighter1.md](docs/jetfighter1.md)
and [docs/jetfighter3.md](docs/jetfighter3.md).

*JetFighter IV: Fortress America* (2000) is a Windows game and outside of the port, but
[runs in Wine](#jetfighter-iv).

## Run the port

The port takes an unpacked game directory. `JF2.EXE` starts JetFighter II,
`JF.EXE` without a `JF2.EXE` starts JetFighter I, and `JF3.EXE` starts
JetFighter III. Without a directory it looks for games in the current one, then next
to the program, and asks which one to play if there are several. Without any it asks for a directory in
a window and remembers it; `$JETFIGHTER123_DATA` can name one as well. Unpack v1.05wp once,
then start:

```sh
nix run .#jf2-dosbox -- --install-only
nix run . -- local/jf2-105
```

| Option | Effect |
| --- | --- |
| `--instant` | Go straight into Instant Flight |
| `--mission MISSION` | Go straight into a combat mission, by number or name (v1.05wp) |
| `--free-flight PLACE` | Take off in Free Flight from an airport or the carrier: `"los angeles"`, `vandenberg`, `"san francisco"`, `oakland`, `moffett`, `constellation` (v1.05wp) |
| `--approach PLACE` | The same, but in the air and about to land there |
| `--aircraft NAME` | With the last three: `f-14`, `f-16`, `f-18`, `f-22` or `f-23` (default) |
| `--weapons LOAD` | With `--mission`: the weapons load, such as `dogfight`, `"ground attack"` or `empty`; default is the aircraft's first |
| `--list-missions` | Print all missions, aircraft and weapons loads |
| `--flight-time HH:MM` | Time of day at which flights begin (v1.05wp); Instant Flight takes 06:08 or 23:30 by itself |
| `--fullscreen` | Start fullscreen; Alt+Enter toggles it |
| `--geometry WxH` | Size of the window at the start, such as `1920x1080` |
| `--square-pixels` | 16:10 picture instead of the original 4:3 |
| `--cycles N` | Emulated speed in instructions per millisecond, default 12000; with a window, less for as long as the computer is too slow for it |
| `--state-dir DIR`, `--config-dir DIR` | Where the game's writes and the settings go; `--show-paths` prints both |
| `--joystick NAME` | Use the joystick whose name contains NAME, or `none` |
| `--mute` | No sound |

For example, a night landing:

```sh
nix run . -- --approach oakland --flight-time 23:00 local/jf2-105
```

These options skip title, menus and briefing. Leaving the flight leads to the
main menu as usual. The original menu does not offer the F-16 for missions that
start on the carrier; `--mission` does not check that.

The game directory is only read. Files the game writes, such as `ROSTER.DAT`
or JetFighter III's pilots, go to `$XDG_STATE_HOME/jetfighter123` (by default
`~/.local/state/jetfighter123`) and take precedence over the originals.

### Menu and savestates

`F12`, or Start on a gamepad, stops the game and opens the menu of the port. Around it,
boxes show the controls and how the game is played.

- **Load state, Save state**: ten slots for each game, with a picture. A savestate holds
  the whole emulated computer, so it works anywhere, also in the middle of a
  flight. `--load-state FILE` starts with one. The files are in `savestates` in the
  state directory. What a game itself has written, such as the pilots, is not part of a
  savestate and stays as it is.
- **Graphics**: the 3D view, `OpenGL` or `original`, the
  [3D cockpit](docs/cockpit.md#the-3d-cockpit) of the first two games, `on`, the default, `off` or
  `headset only`, how much [g-forces and shaking](docs/cockpit.md#g-forces-and-shaking) move the
  pilot's head in it, its field of view in the window (60 to 120 degrees), and the VR headset, `off`, `on` or `auto`; see [docs/vr.md](docs/vr.md).
  `Alt`+`G` switches the view directly.
- **Controls**: which buttons of the gamepad and which keys do what in a flight; see
  [docs/keys.md](docs/keys.md#other-keys-and-buttons).
- **Full screen**, as `Alt`+`Enter`.

The choices of the view, the cockpit and the controls are kept in `$XDG_CONFIG_HOME/jetfighter123/settings.conf`;
`--native`, `--original`, `--cockpit`, `--g-forces` and `--fov` override it for one run. The headset is off at each start,
unless `--vr` is given. JetFighter III has a view of its own on `F12`; it gets that key
with `Ctrl`+`F12`. The menu is not there while an option such as `--free-flight` is still
pressing the keys to a flight.

### JetFighter I

A directory that has `JF.EXE` and no `JF2.EXE` starts JetFighter I.
`--program` overrides that.

```sh
nix run . -- ../jetfighter
```

The startup screens are `ELOGO6.PCC`, `EVEL2.PCC` and `SBOR.PCX`. When
all three are missing and `--args` was not given, the port passes `B`,
which is the game's own way past those screens.

The new graphics, `--stereo` and `--vr` work as for JetFighter II, and so do
`--free-flight`, `--approach` and `--flight-time`; `--aircraft` takes the F-14
(default), F-16 and F/A-18. There is no Instant Flight, and the missions follow the
pilot's progress, so `--instant`, `--mission` and `--weapons` do not apply.
[docs/jetfighter1.md](docs/jetfighter1.md) describes the differences inside.

All keys are listed in [docs/keys.md](docs/keys.md). In short: the numeric
keypad steers, `1` to `0` set the throttle, `Esc` opens the in-flight menu.

### JetFighter III

The third game (1996) runs from its CD. Unpack an image of that once, then
start:

```sh
nix run .#unpack-jetfighter3 -- JETFIGHTER3.img local/jf3-cd
nix run . -- local/jf3-cd
```

There is nothing to install: the directory is both the CD and the original of
what the installer copies to `C:\JF3`. Pilots and settings go to the state
directory. The port writes a `JF3.CFG` for a Sound Blaster 16 and a calibrated
joystick. The game's own editor changes everything in it:

```sh
nix run . -- --program 'DRIVERS\JF3CFG.EXE' local/jf3-cd
```

`--cd DIR` takes the movies and the terrain from another directory than the
programs. The default for `--cycles` is 100000. Flights begin in 320x200.
Shift+F9 to Shift+F12 change that in the cockpit, through 640x350 and 640x400
up to 640x480, which asks for more cycles than most computers can emulate.
The port then lowers the speed, so the sound stays whole and only the number
of pictures suffers. With the new graphics, filling the game's polygons returns
at once, and a thread of its own draws the way from one picture to the next
at the rate of the display. The options that lead straight into a flight
are for the first two games; the new graphics, `--stereo` and `--vr` work. How the
game works is in [docs/jetfighter3.md](docs/jetfighter3.md).

### JetFighter: Full Burn

The sequel of JetFighter III (1998) is on four CDs. Unpack all of them at once
(2.1 GB), then start:

```sh
nix run .#unpack-jetfighter3 -- jffb1.bin jffb2.bin jffb3.bin jffb4.bin local/jffb
nix run . -- local/jffb
```

A warning about an "Unexpected end of archive" is harmless if only the empty end of an
image is missing. The port changes the CDs by itself. The first CD is enough for the
American training missions and the first third of that campaign.

What is said about JetFighter III above and below is true for Full Burn as well. Its
state directory is `full-burn` in that of the others, unless `--state-dir` names one.

### JetFighter IV

The fourth game (2000) is a Windows program for DirectX 7, which the port cannot run.
Wine does. Unpack the images of its two CDs once, then start (x86-64 only):

```sh
nix run .#unpack-jetfighter4 -- JF4_Disc1.img Jf4_Disc2.img local/jf4
nix run .#jf4-wine -- --resolution 1600x1200 local/jf4
```

The images need their `.cue` beside them. The second CD, with the high-resolution terrain,
may be left out. No installer and no CD are needed; the Wine prefix, pilots and settings
are in the same directory.

The game runs in [gamescope](https://github.com/ValveSoftware/gamescope), which scales the
picture to the window: resize it as you like, or press `Super`+`F` for full screen
(`--fullscreen` starts that way). Options for gamescope go after `--`, such as
`-- --filter fsr`. `--no-gamescope` gives a plain window of Wine. To leave a flight, use **End Mission** in the `Esc` menu;
**Exit JETFIGHTER IV** ends the whole game.
[docs/jetfighter4.md](docs/jetfighter4.md) has the details.

### Gamepad and joystick

A gamepad works without any setup, also when plugged in later. The left
stick flies, the right stick is throttle and rudder, A fires, X and Y
choose weapon and target, Start opens the menu of the port, Back
that of the game, and holding RB gives the buttons a second function. In the main menu the left stick moves the mouse
pointer and A clicks. The full table is in
[docs/keys.md](docs/keys.md#gamepad).

It works in all games. JetFighter III gets an analog rudder from it, and with
RB held the right stick looks around smoothly; its table is
[here](docs/keys.md#jetfighter-iii).

Of any other joystick the port uses the first two axes and buttons.
Gamepads are preferred, because some keyboards also register as joysticks;
`--joystick NAME` overrides that.

The game's joystick setting is on for a pilot who never saved a different
one. It can be switched in flight with `Esc`, `Enter`, JOYSTICK SETTINGS
and is saved when leaving through EXIT TO DOS. No calibration is needed;
the emulated stick matches the game's built-in range.

JetFighter I comes with the joystick switched off. As long as the state directory
has no `JFCON.DAT` other than the original, the port writes one there with its
joystick calibrated and on. Delete it to get that back after a change in the game.

### Sound

JetFighter I and II use the PC speaker and AdLib, both emulated. JetFighter II
comes set to the PC speaker. The port selects AdLib by writing a changed copy
of `ROSTER.DAT` to the state directory, as long as the one there is missing or
still the original. To use the PC speaker, choose it in Setup / Options,
1-USER PREFERENCES, key `2`, or in flight with `Esc`, `O`, and leave through
EXIT TO DOS.

JetFighter III uses a Sound Blaster 16 for sampled sound and an OPL3 for its
music. The port emulates both, and the `JF3.CFG` it writes selects them.

For scripted runs without a display, `--headless --run-ms MS` takes timed
`--key`, `--pad`, `--stick`, `--screenshot`, `--wav`, `--dump` and `--trace`
options; see `--help`. Build from source inside `nix develop`:
`jetfighter123-build` builds, `jetfighter123-run` builds and starts it and `jetfighter123-run-gdb` does so in
the debugger; the files go to `/tmp/jetfighter123-build` or `$JETFIGHTER123_BUILD_DIR`.
`ctest --test-dir "$JETFIGHTER123_BUILD_DIR"` runs the tests.

`src/flight_setup.cpp` starts flights without the menu,
`src/machine.cpp` is the CPU's memory, ports and interrupts, `src/bios.cpp` and
`src/dos.cpp` the services, `src/dpmi.cpp` the protected mode of
JetFighter III, `src/prefetch.cpp` the 1991 decryptor, `src/vga.cpp` the
display, `src/soundblaster.cpp` the sampled sound of JetFighter III,
`src/gamepad.cpp` the gamepad layout, `src/sdl_host.cpp` the window, sound
and input, `src/menu.cpp` the menu,
`src/controls.cpp` the meaning of buttons and keys, `src/savestate.cpp` the savestates,
`src/vr_headset.cpp` the headset.

## Windows, R36S and web browsers

These builds are made on x86-64 Linux:

| Package | Result |
| --- | --- |
| `.#jetfighter123-win64-zip` | ZIP file for 64-bit Windows 10 and later, with `--vr` |
| `.#jetfighter123-r36s-portmaster-zip` | [PortMaster](mk/r36s/README.md) ZIP file for the R36S and other ArkOS handhelds |
| `.#jetfighter123-wasm` | A web page with the program as WebAssembly, for any web server |

```sh
nix build .#jetfighter123-win64-zip                    # result/ has the file
nix run .#jetfighter123-win64 -- local/jf2-105         # under Wine, keeps nothing
nix run .#jetfighter123-wasm                           # serves the page and opens it
```

On Windows and the R36S, copy the folders of the games next to the program. The
Windows version keeps what the games write in `%APPDATA%\jetfighter123\state`. The web
page takes a folder or a ZIP file and keeps it, and what the game writes, in the
browser. A game is in memory while it runs, 500 MB for JetFighter III and 2 GB for all
CDs of Full Burn, of which the first is enough for a start.

<https://jetfighter123.github.io> has all three; [Website](#website) tells how they get there.

The R36S and web versions draw with OpenGL ES 3.0. The page has a button that starts
with the original picture.

`src/jit.c` runs the games with exactly the cycles, sound and pictures of the
interpreter. `nix develop .#arm -c tests/jit.sh` compares the two with random
instructions in QEMU. `JETFIGHTER_NO_JIT=1` in the environment turns the translator off.
`src/platform.cpp` has what differs between the systems, `src/chooser.cpp` the list of
games, and `nix/` and `mk/` make the packages.

## Website

`website/` has the page and the scripts that put the site together, and
`nix/site.nix` the packages:

```sh
nix run .#site-serve                       # the site with builds from this tree, at 127.0.0.1:8765
nix build .#release-win64                  # what CI uploads; also release-r36s, release-wasm
```

On each push to master, `.github/workflows/artifacts.yml` builds and tests the Linux
program, builds the three downloads and puts them on the rolling release `continuous`.
Then it starts the workflow of
[jetfighter123.github.io](https://github.com/jetfighter123/jetfighter123.github.io), which
fetches them from there and deploys the site. A build that fails leaves the previous
download in place. `.github/workflows/website.yml` does the last step alone when only
`website/` has changed.

This repository needs the secret `SITE_DISPATCH_TOKEN`, a fine-grained token for
jetfighter123.github.io with "Actions: read and write", to start that. Without it the
site follows on its nightly run.

## Native 3D view

`jetfighter123 local/jf2-105` draws the world of a flight with OpenGL
3.3 at the window's resolution; the original's instruments stay on top. The view
fills the window, whatever its shape, and follows when it is resized: a wide
window shows more to the sides, a high one more sky. The instruments keep their
4:3 shape in the middle. So do menus and the map, which stay pictures.
Unlike in the original, water fades into the haze like the land does. In
v1.05wp a night flight is dark, with lit windows, and aircraft and buildings
cast shadows. `--gles` uses OpenGL ES 3.0, or 2.0 for JetFighter I and II where there
is nothing newer. `--stereo` draws both eyes side by side. The
rebuilt worlds are those of v1.05wp in VGA and of JetFighter I. Other builds
of those two show their own picture in that window.

It works for JetFighter III, too, in all of its video modes: terrain, airports,
shadows, models, cockpit, clouds, stars and explosions are drawn with textures
from the CD, and the displays of the cockpit come from the running game.

JetFighter I and II have only a picture of their instrument panel. In its place the port
can put a model of the whole cockpit, whose instruments are those of the running game. It is
there in the window and on a headset, unless the menu or `--cockpit` says otherwise. See
[docs/cockpit.md](docs/cockpit.md#the-3d-cockpit).

`--vr` shows the same on a headset through OpenXR (SteamVR, Monado, WiVRn), with
the cockpit around the seat and the head free to look around. `Ctrl`+`R`
recenters. See [docs/vr.md](docs/vr.md).

## Model viewer

`jetfighter-viewer` shows the 3D models and map tiles of v1.05wp with the
OpenGL code the native view uses in a flight.

```sh
nix run .#jetfighter-viewer -- local/jf2-105
nix run .#jetfighter-viewer -- --tile ORAA local/jf2-105
nix run .#jetfighter-viewer -- --list local/jf2-105
```

Left and Right change the model, `T` the map tile, Up and Down the level of
detail. Drag with the left mouse button to turn, with the right one to move,
and use the wheel to zoom. `W` is wireframe, `D` a depth buffer instead of the
original drawing order, `S` side-by-side stereo, `N` night, `G` the landing
gear. `--gles` uses OpenGL ES instead of OpenGL 3.3. `--obj FILE` and
`--screenshot FILE` write files; see `--help`.

With the CD of JetFighter III in place of the game it shows that game's textured
models and terrain:

```sh
nix run .#jetfighter-viewer -- local/jf3-cd
nix run .#jetfighter-viewer -- --tile 578,111 local/jf3-cd
```

`--tile 23,310 local/jffb` is a coast of Norway in Full Burn.
`T` changes between model and terrain, the arrow keys go to the next tile, `G` moves all
parts that can move, `F` shows the pixels of the textures. The files are described
in [docs/jetfighter3_formats.md](docs/jetfighter3_formats.md).

The formats of the earlier games are described in
[docs/model_format.md](docs/model_format.md), the drawing of HUD and panel in [docs/cockpit.md](docs/cockpit.md).
`src/world_state.cpp` reads the world of a running flight,
`src/model_data.cpp` reads the files, `src/model_draw.cpp` turns a model into
polygons and lines, `src/gl_view.cpp` draws them. `src/cockpit.cpp` is the model of the
cockpit, `src/pilot_motion.hpp` moves the pilot's head in it. `src/third_scene.cpp` reads
a flight of JetFighter III, `src/textured_view.cpp` draws it, and
`src/third_motion.cpp` moves between its pictures. With
`cmake -DJF2_GAME_DIR=$PWD/local/jf2-105`, `ctest` also compares every model
with what the original code draws.
It also makes eight flights, two of them in the dark, and checks that the native view holds
everything the original drew.
`-DJF1_GAME_DIR=DIR` does the same with seven flights of JetFighter I, and
`-DJF3_GAME_DIR=DIR` decodes all of JetFighter III's CD and flies once, and
`-DFB_GAME_DIR=DIR` does that for Full Burn, once for each side.

## Run in DOSBox-X

From this directory, with the v1.05wp tree at
`../JetFighter-II-Advanced-Tactical-Fighter_DOS_EN/jetfighter-ii/`
(`_f2.shr` plus `install.cfg`):

```sh
nix run .#jf2-dosbox
```

The first launch extracts `_f2.shr` into `local/jf2-105/` and starts
`JF2.EXE`. The startup video menu is answered with VGA. From the main
menu, **8** is Instant Flight. `--instant` types that key about 16
seconds after launch, which matches the default speed of 12000 cycles.

```sh
nix run .#jf2-dosbox -- --instant
nix run .#jf2-dosbox -- --video ask
nix run .#jf2-dosbox -- --cycles 8000
nix run .#jf2-dosbox -- --shr /path/to/jetfighter-ii
```

`nix develop` provides the same `jf2-dosbox` command plus `jf1-dosbox`,
`jf3-dosbox`, DOSBox-X, 7zz, mtools, the SHR extractor, `unpack-jetfighter3`
and Python.

```sh
nix run .#jf1-dosbox -- ../jetfighter
nix run .#jf3-dosbox -- local/jf3.iso
```

`jf1-dosbox` defaults to `../jetfighter` and enables `386_prefetch` for
`EDATA.EXE`; when the intro screens are absent it passes `B` to `JF.EXE`.
`jf3-dosbox` defaults to the first found of `local/jf3.iso`,
`../JETFIGHTER3/JETFIGHTER3.cue` and `local/jf3-cd`, installs into
`local/jf3-dosbox` (mounted as `C:\`) on first run if `C:\JF3\JF3.CFG` is
missing, and runs `C:\JF3\JF3.EXE` afterwards.

`local/` holds the unpacked game, `ROSTER.DAT` and anything the game
writes. It is gitignored. `--install-only` unpacks without starting
DOSBox-X. v1.05wp goes to `local/jf2-105`. The floppy unpack goes to
`local/jf2`. The two directories are not mixed.

## Floppy disks

```sh
nix run .#jf2-dosbox -- --source floppy
```

Default disk directory: `../002753_jet_fighter_2/` (`disk1.img` and
`disk2.img`), mounted read-only. Both images are 720K FAT12.

| Image | Files |
| --- | --- |
| `disk1.img` | `INSTALL.EXE`, `INSTALL.DAT`, `PROGRAM.EXE`, `MISSION.EXE` |
| `disk2.img` | `CGADATA.EXE`, `EGADATA.EXE`, `VGADATA.EXE` |

`PROGRAM.EXE`, `MISSION.EXE` and the three `*DATA.EXE` files are PKZIP
self-extractors. `JF2.EXE` is a small launcher that runs `JF2A.EXE`. The
floppy `INSTALL.EXE` is a packed stub, separate from those archives. The
launcher unpacks the archives with 7zz instead of driving that stub.

This build's flight programs are wrapped in a 386 prefetch decryptor.
The launcher sets `cputype=386_prefetch` for it. After the decryptor the
simulator still exits back to the main menu. Use the v1.05wp package to
fly.
