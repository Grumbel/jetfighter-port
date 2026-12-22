<!--
SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
SPDX-License-Identifier: GPL-3.0-or-later
-->

# JetFighter II

Linux port of Velocity's *JetFighter II: Advanced Tactical Fighter*, in
its first stage: `jetfighter-port` runs the original program files on an
emulated CPU (Unicorn), with DOS, the BIOS and the PC hardware replaced
by host code and SDL3. No part of the game itself is native code yet.

The Nix flake also unpacks a local copy of the game and can run it in
DOSBox-X for comparison. The game files are not part of this repository
and are never copied into the Nix store.

Two distributions are supported. The 1996 hard-disk package **v 1.05wp**
is the one that reaches the cockpit. The 1991 floppy set reaches the
menus, and Instant Flight on those disks returns to the main menu. The
notes on both builds are in [docs/findings.md](docs/findings.md).

## Run the port

The port takes an unpacked v1.05wp directory. Unpack it once, then start:

```sh
nix run . -- --install-only
nix run .#port -- local/jf2-105
```

| Option | Effect |
| --- | --- |
| `--instant` | Select Instant Flight from the main menu |
| `--fullscreen` | Start fullscreen; Alt+Enter toggles it |
| `--square-pixels` | 16:10 picture instead of the original 4:3 |
| `--cycles N` | Emulated speed in instructions per millisecond, default 12000 |
| `--state-dir DIR` | Where the game's writes go |
| `--joystick NAME` | Use the joystick whose name contains NAME, or `none` |
| `--mute` | No sound |

The game directory is only read. Files the game writes, such as
`ROSTER.DAT`, go to `$XDG_STATE_HOME/jetfighter-port` (by default
`~/.local/state/jetfighter-port`) and take precedence over the originals.

All keys are listed in [docs/keys.md](docs/keys.md). In short: the numeric
keypad steers, `1` to `0` set the throttle, `Esc` opens the in-flight menu.

### Joystick

The port uses the left stick and the first two buttons (A and B) of a
gamepad, or the first two axes and buttons of another joystick. Gamepads
are preferred, because some keyboards also register as joysticks. Button
1 fires, button 2 selects the weapon.

The game's own pilot has the joystick switched off. To turn it on for good:

1. In flight, press `Esc`, `Enter`, choose JOYSTICK SETTINGS, then
   JOYSTICK ON, and press `Esc` until the menu is gone.
2. Press `Esc`, `J`, choose SAVE All Changes and press `Enter` (the screen
   does not react), then choose RESUME PLAY.
3. Leave through EXIT TO DOS in the `Esc` menu. Closing the window loses
   the setting.

The setting belongs to the pilot. No calibration is needed; the emulated
stick matches the game's built-in range.

### Sound

PC speaker and AdLib are emulated, Sound Blaster is not. The menu music is
always AdLib. In flight the game starts with the PC speaker; for AdLib
choose it in Setup / Options, 1-USER PREFERENCES, key `2`, or in flight
with `Esc`, `O`. This is also saved when leaving through EXIT TO DOS.

For scripted runs without a display, `--headless --run-ms MS` takes timed
`--key`, `--stick`, `--screenshot`, `--wav`, `--dump` and `--trace` options; see
`--help`. Build from source inside `nix develop`:

```sh
cmake -S . -B build && cmake --build build
ctest --test-dir build
```

`src/machine.cpp` is the CPU, ports and interrupts, `src/bios.cpp` and
`src/dos.cpp` the services, `src/vga.cpp` the display, `src/sdl_host.cpp`
the window, sound and input.

## Run in DOSBox-X

From this directory, with the v1.05wp tree at
`../JetFighter-II-Advanced-Tactical-Fighter_DOS_EN/jetfighter-ii/`
(`_f2.shr` plus `install.cfg`):

```sh
nix run
```

The first launch extracts `_f2.shr` into `local/jf2-105/` and starts
`JF2.EXE`. The startup video menu is answered with VGA. From the main
menu, **8** is Instant Flight. `--instant` types that key about 16
seconds after launch, which matches the default speed of 12000 cycles.

```sh
nix run . -- --instant
nix run . -- --video ask
nix run . -- --cycles 8000
nix run . -- --shr /path/to/jetfighter-ii
```

`nix develop` provides the same `jetfighter` command plus DOSBox-X, 7zz,
mtools, the SHR extractor and Python.

`local/` holds the unpacked game, `ROSTER.DAT` and anything the game
writes. It is gitignored. `--install-only` unpacks without starting
DOSBox-X. v1.05wp goes to `local/jf2-105`. The floppy unpack goes to
`local/jf2`. The two directories are not mixed.

## Floppy disks

```sh
nix run . -- --source floppy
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
