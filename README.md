<!--
SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
SPDX-License-Identifier: GPL-3.0-or-later
-->

# JetFighter II

Reverse engineering workspace for Velocity's *JetFighter II: Advanced
Tactical Fighter* (1991). The first piece is a Nix flake that unpacks the
original floppy images and runs the game in DOSBox-X.

The disk images are not part of this repository. Keep them in
`../002753_jet_fighter_2/` (`disk1.img` and `disk2.img`). They are mounted
read-only and are never copied into the Nix store.

## Run

From this directory:

```sh
nix run
```

That unpacks the disks into `local/jf2/` on the first launch, then starts
`JF2.EXE`. The game asks for a video mode on every start. The launcher
answers VGA. Use `--video ask` to pick it yourself, or `--video ega` /
`--video cga` for the other packs.

```sh
nix run . -- --video ask
nix run . -- --cycles 20000
nix run . -- /path/to/002753_jet_fighter_2
```

`nix develop` provides the same `jetfighter` command plus DOSBox-X, 7zz,
mtools and Python.

`local/` holds the unpacked game, `ROSTER.DAT` and anything the game writes.
It is gitignored. `--install-only` unpacks without starting DOSBox-X.

## Disks

Both images are 720K FAT12.

| Image | Files |
| --- | --- |
| `disk1.img` | `INSTALL.EXE`, `INSTALL.DAT`, `PROGRAM.EXE`, `MISSION.EXE` |
| `disk2.img` | `CGADATA.EXE`, `EGADATA.EXE`, `VGADATA.EXE` |

`PROGRAM.EXE`, `MISSION.EXE` and the three `*DATA.EXE` files are PKZIP
self-extractors. `JF2.EXE` is a small launcher that runs `JF2A.EXE`. The
floppy `INSTALL.EXE` is a packed stub, separate from those archives. The
launcher unpacks the archives with 7zz instead of driving that stub.
The title screen in VGA was checked under DOSBox-X after choosing mode 1.
