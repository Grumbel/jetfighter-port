<!--
SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
SPDX-License-Identifier: GPL-3.0-or-later
-->

# JetFighter II: findings

What was in the way of the cockpit, and which build gets there.

The game is Velocity's *JetFighter II: Advanced Tactical Fighter*. Two
local distributions were examined. Menus work on both. Instant Flight
stays in the cockpit on the 1996 v1.05wp hard-disk package. On the 1991
floppy build the simulator loads, switches to the 320x200 flight mode,
and then deliberately returns to the main menu.

The 3D models, map tiles and palette have their own page,
[model_format.md](model_format.md).

## Packages

### 1991 floppy set

`../002753_jet_fighter_2/`. Two 720K FAT12 images, label `JETFIGHTER2`.

| Image | Bytes | SHA256 |
| --- | ---: | --- |
| `disk1.img` | 737280 | `bc089a934ce418724639722df750280f33b23a5fcaeacc443648bf01e76ce359` |
| `disk2.img` | 737280 | `d8e7d36b72a764073e08383fdb42527397f818c3c999f80731da37501c6925d5` |

Disk 1 holds `INSTALL.EXE`, `INSTALL.DAT`, `PROGRAM.EXE`, `MISSION.EXE`.
Disk 2 holds `CGADATA.EXE`, `EGADATA.EXE`, `VGADATA.EXE`. `PROGRAM`,
`MISSION` and the three `*DATA` files are PKZIP 1.1 self-extractors
(implode) with a 12784-byte stub. 7zz unpacks them. The floppy
`INSTALL.EXE` is a different packed stub and is not how the launcher
installs the game.

`NOTES.TXT` on this install is the short 1991 readme (2887 bytes). It
says a DOS 5 "Packed File Corrupt" message is fixed with `LOADFIX JF2`,
that the game wants about 490K conventional memory, and that some 386
memory managers break it. The menus already run, so LOADFIX is not the
flight problem.

### 1996 hard-disk installer, "v 1.05wp"

`../JetFighter-II-Advanced-Tactical-Fighter_DOS_EN/jetfighter-ii/`.

| File | Bytes | Role |
| --- | ---: | --- |
| `_f2.shr` | 961682 | Game archive. SHA256 `b1a8cd23f2d07c7589fce2921d97282c518a27918ead06bae262164dcdb7fa60` |
| `install.exe` | 57238 | Installer UI. MZ, strings say PKWARE Data Compression Library 1.03 |
| `install.cfg` | 1171 | Installer script |
| `notes.txt` | 29517 | Manual plus FAQ |

`install.cfg` titles itself `Jet Fighter II installer v 1.05wp`, names
`_f2.shr` as the payload, and defaults to `c:\jf2`. It asks for an
80286 at 12 MHz or faster, 512K conventional memory, and 3MB of disk.
File dates on the extracted tree are 24 Dec 1996.

The FAQ in `notes.txt` repeats the LOADFIX / "Packed File Corrupt"
explanation (DOS 5 leaves the packed EXE too low in memory), plus
"Out of environment space" (`SHELL=C:\COMMAND.COM /P /E:1024` style
growth of the environment) and several joystick answers. None of those
is what sends Instant Flight back to the menu on the floppy build.

## How a flight is started

`JF2.EXE` is a real MZ executable built with Microsoft C 5.1, 4973 bytes,
and it is byte-identical in both packages. It is a parent process. It
runs a child and maps the child's exit code:

| Child exit | Next step |
| --- | --- |
| `0x8F` | Leave to DOS |
| `0x90` | Relaunch `JF2A.EXE` (return to the menu). The floppy parent passes four `"!"` arguments on that relaunch |
| `0x91` | `CDATA.EXE` (CGA), argument `"4"` |
| `0x92` | `EDATA.EXE` (EGA), argument `"5"` |
| `0x93` | `VDATA.EXE` (VGA), argument `"8"` |

The strings live in `JF2.EXE`'s DGROUP (`JF2A.EXE`, `CDATA.EXE`,
`EDATA.EXE`, `VDATA.EXE`). The spawn is a cdecl call around the INT 21h
`AH=4Bh` exec, then `AH=4Dh` to read the code.

`JF2A.EXE` is the menu, an EXEPACK image that is already unpacked on
disk. Its main menu is:

1. THE ADVENTURE
2. COMBAT MISSIONS
3. FREE FLIGHT
8. INSTANT FLIGHT

Startup also asks for a video card. Key 1 is VGA, 2 is EGA, 3 is CGA.
Choosing VGA and then Instant Flight makes `JF2A` exit with `AH=4Ch`
`AL=0x93`. The parent then execs `VDATA.EXE`. That was checked with
marker programs in place of the three flight executables, and again on
v1.05wp with an INT 21h trace: the menu key 8 is the only one of those
three execs. A live marker is the authority for which file runs. Static
guesses about the other packs were wrong until that trace.

`JF2S.EXE` (2553 bytes, dated 10 Mar 1991 in the floppy tree) is shipped
data, a table of increasing word offsets, and it is byte-identical in
both packages. `JF2Z.EXE` is pilot state, not an executable: 344 bytes,
header `03 02 00 00`, the name `DUSTY` in the floppy roster copy, mostly
zeros. `JF2A` writes it before the flight exec on the floppy path. The
v1.05wp archive does not contain `JF2Z.EXE`, and the cockpit run did not
leave one behind. It is not required for Instant Flight on that build.

## The 1991 flight programs are a prefetch stub

`VDATA.EXE`, `EDATA.EXE` and `CDATA.EXE` on the floppies are each 9703
bytes and are not MZ. They share the prefix `EB 33 90` (a short jump,
then a NOP) and are loaded as COM files at `PSP:0100` despite the
`.EXE` name. The three files are not byte-identical; each carries its
own ciphertext. SHA256 of the copies unpacked into `local/jf2`:

| File | SHA256 |
| --- | --- |
| `VDATA.EXE` | `0b78906902ab377cbcb4046d04f7af71560a4ce15922e8e2af94d539fab5204a` |
| `EDATA.EXE` | `9818f94f6842c20d45d4f0973a801ac3eaa1026fb49d5131de99e59474e38c39` |
| `CDATA.EXE` | `7fbbb2792bd9e4db7c67b4881f1b8dc50202f483fd817c4b07e5a977b6fc3b49` |

This is the Velocity 386 prefetch decryptor. A 386 with a 16-byte
prefetch queue does not invalidate that queue when a store hits a byte
the queue already holds, so the stub can execute the bytes from before
the store. A 486, and DOSBox-X with `cputype=auto`, snoops the store and
flushes the queue. The stub then never finishes decrypting and the
machine sits there. `cputype=auto` on current DOSBox-X is a 486.

`cputype=386_prefetch` lets the stub run. The queue that matches it is
the one in DOSBox's `core_prefetch`: 16 bytes; a fetch whose address is
inside the queue uses the buffered byte; when the next address falls in
the last 4 bytes the queue slides to that address and the rest is filled
from memory; an address outside the queue loads 16 fresh bytes. Stores
do not invalidate it. After a control-flow opcode (`70`–`7F`, `9A`,
`C2`, `C3`, `C8`–`CF`, `E0`–`E3`, `E8`–`EB`, `FF`) and after every `0F`
opcode, the queue is dropped at the start of the next instruction, taken
or not. A queue length of 0 (read memory on every fetch, the 486 model)
diverges. For `VDATA.EXE` the XOR key is the byte at file offset `0x2C`,
value `0xCD`. The decrypted program begins at `PSP:0100` with `E9 4D 1B`,
which is `jmp 0x1C50`. The flight code is not the 10KB stub. The stub
decompresses `VDATA.DAT`.

The port does not run the guest in that CPU mode. Unicorn follows the
486 rule and would invalidate the queue, so the stub would never finish.
`src/prefetch.cpp` runs the stub once, in a private machine, and the DOS
loader (`execute` and overlay load) writes the plaintext in its place.
The file on disk is not changed. v1.05wp already starts with `E9 4D 1B`
and is left as it is. JetFighter I's `EDATA.EXE` is the same stub; see
the last section.

The committed launcher originally left `cputype` unset, so Instant
Flight on the 1991 disks could not get past this stub in DOSBox-X.
Setting the prefetch CPU type gets past it there. It does not keep the
simulator running. See the next section.

## After the stub, the 1991 simulator exits on purpose

With `cputype=386_prefetch`, machine `svga_s3`, 16MB, `core=normal`, the
1991 `VDATA.EXE` does all of the following and then terminates with
`AH=4Ch` `AL=0x90`. `JF2.EXE` treats `0x90` as "run the menu again".

INT 21h sequence, from a trace of the original floppy `VDATA.EXE`:

1. Four `AH=09` writes of a `$` banner.
2. `AH=4Ah` shrinks the PSP.
3. Open `vdata.dat`, seek to the end, `AH=48` allocate a block large
   enough for the whole file (273569 bytes: eight reads of 32768 and one
   of 11425), close, reopen, read it all, close.
4. `AH=26` new PSP, DOS version, resize the big block, save and hook
   INT 0, a few IOCTLs.
5. Open `EF1.EXE`, `EF2.EXE`, `EF3.EXE`. Seek to 512 (past a 512-byte MZ
   header) and request about 65535 bytes. The files are 927, 1335 and
   1342 bytes, so the remainder is tiny.
6. Hook INT 9, read the clock, open `ATFB3M.DAT` (9720 bytes, an IFF
   ILBM, 320x81), read it, close.
7. Switch to the 320x200 flight mode (`pixratio 1.200` in the DOSBox-X
   log).
8. Open `JF2Z.EXE`, read exactly 344 bytes, close.
9. Read the date and time, hook INT 8, open `JF2S.EXE`, read the whole
   2553 bytes, close.
10. Restore INT 9 and INT 8. `AH=4Ch` `AL=0x90`.

There is no INT 16h keyboard wait between the mode switch and the exit.
The frame loop itself makes no DOS calls. INT 8 is hooked only across
the `JF2S` read in this trace. No illegal-opcode line is logged. No
"fatal" or "file not found" string is printed. The same `0x90` exit
happens for a standalone `vdata`, for `vdata 8 8 8`, at `cycles=fixed
3000`, with `machine=vgaonly`, with EMS and XMS disabled, and with no
arguments. Those are not the cause.

### The terminate instruction is obfuscated

The process does not end on an `INT 21h` opcode. A resident hook on
`AH=4Ch` / `AL=0x90` dumped 640KB at the terminate. The exit site is a
tiny routine reached by a far call:

```
mov bx, 0x130d
mov al, 0x90
shl bx, 1          ; BX = 0x261A
shl bh, 1          ; BH = 0x4C
mov ah, bh         ; AH = 4Ch, AL = 90h
pushf
call far cs:[saved INT 21h]
popf
retf
```

Init of that segment copies the real INT 21h and INT 10h vectors into
local slots and provides the same shape of thunk for the video BIOS.
Two far calls to the exit routine exist in the image. The stack frame
in the dump lands on the return address of the second one. That caller
is the in-flight "return to main menu" shutdown: it stores a state byte,
sets text mode 3 through the INT 10h thunk, clears the DOS communication
byte at `0000:0500`, and calls the exit. The other caller restores the
DOS date and time and is not the one that ran.

The hook's header saved the caller's IP and CS correctly and saved CX
in the slot that was meant for AX. The caller's identity came from the
stack image, not from that header field.

### The quit is one slot of a four-way dispatch

Three similar routines set `ss:[0x4064]` to 1, 2 or 3 and return
`BX = 0xD891 + 3*k`. The common tail is `jmp bx`. From base IP `0xD891`
the slots are:

| k | Effect |
| --- | --- |
| 0 | Jump to a short function whose `ret` returns to the frame loop. Flight continues |
| 1 | Jump to the mode-3 shutdown above. This is the path that ran |
| 2, 3 | Jump into scan-code bytes |
| 4 | Land on a real function, but through `jmp bx`, so its `ret` pops the wrong address |

The routine that ran was variant 1 (`ss:[0x4064] == 1` in the dump).
With DS already equal to the game's data segment it computes:

```
k = byte [0x2E19] * byte [0x2E1A]
```

The constants folded in front of the multiply (`0xA1` rotated, then XOR
`0x40`) produce the factor 3 that spaces the slots. Product 0 continues.
Product 1 shuts down.

An init function, far-called while setting that data segment, stores
`[0x2E19] = 0` and `[0x2E1A] = 1`, which would continue. The dump still
has `[0x2E1A] == 1` and the other init bytes that were checked, and it
has `[0x2E19] == 1`. The only immediate store to `[0x2E19]` in the 640KB
image is that init store of 0. Nothing in the image is an `inc` of that
address or a `mov byte` of an immediate 1. The 1 arrived through a bulk
copy, a string store, or an indirect write. A word table steps by 5
across this area (`0x2E00`, `0x2E05`, … `0x2E19`); no immediate
reference to that table was pinned down.

The frame loop calls this dispatch on the path that was taken, after a
CPU-type check and a `mov esi, cr0` probe. The CPU check distinguishes
8086, 286 and 386 by `PUSH SP` and by the high nibble of the flags. Only
a result of 386 or above executes the privileged probes. At the exit,
INT 6 was still the BIOS handler, so that `CR0` read did not raise
`#UD`. Test-register and debug-register probes exist on other branches
(`TR7`, `DR7`). A 2006 DOSBox report said JetFighter II needed
unimplemented `TRx` opcodes and otherwise "returned to the main menu".
That is a real historical bug, and it is not this exit: the trace has
no illegal opcode, and the shutdown is the `k = 1` slot.

A one-instruction patch was identified and not applied. The unique
quit-slot signature in that dump is the byte string
`E9 FD 01 E9 0B 03 E9 A5 00 E9 D5 00 50`. Replacing the second jump
(`E9 0B 03`, the k=1 slot) with a jump to the k=0 slot would `ret` into
the frame loop. The linear addresses came from a run that already had
the dump hook resident, so a later TSR moves them. Any such patch would
scan for the signature. v1.05wp makes the patch unnecessary.

## Dead ends on the way there

These showed up in the logs and are not the abort:

* DOSBox-X warnings `DX=4b6ch CX=ffffh truncating to fff4h` and
  `DX=2952h` / `DX=29c2h CX=ffffh truncating to fffeh`. INT 21h `AH=3Fh`
  refuses a read that would cross a 64KB boundary past the offset in DX.
  The logged count is the requested count. `EF1.EXE` and `EF2.EXE` are
  927 and 1335 bytes. The reads still cover those files.
* INT 10h `AH=6F00` is a Video-7 presence probe.
* The menu polls DOS date, time and stdin (`AH=2Ah`, `2Ch`, `0Bh`) and
  an INT 21h trace of that loop is hundreds of thousands of lines. The
  flight decision is after that, in `VDATA`.
* `ZMBV` video capture missed the short 320x200 frame on the runs that
  exited in well under a second. The AVI stayed at the 720x400 text
  mode. A root-window grab once a second also missed that flash.
  Screenshots of the menu path, several seconds after the key, are what
  showed the mode change.
* `dosbox-x -version` prints the version and exits 1. A script with
  `set -e` cannot use it as a success test.
* DOSBox-X ignores `SIGTERM`. A timed run has to use a kill signal, or
  `-time-limit`.
* `-set "dosbox logfile=..."` is ignored. The key is `[log] logfile=`.
  Per-call INT 21h lines need both `-log-int21` and
  `-set "log dosmisc=debug"`.
* Autotype: `-w` and `-p` are only leading options. A second `-w` later
  in the same command is parsed as a key name
  (`MAPPER: Couldn't find a button named '-w'`). Two separate `autotype`
  commands both start immediately; the second one simply waits longer.
* The title animation ignores the Instant Flight key. The main menu is
  up around 14 to 18 seconds after launch at 8000 to 12000 cycles. The
  video menu is earlier (a couple of seconds).
* Standalone `vdata 8 8 8` on the v1.05wp tree still exits `0x90`, and
  it does it in under a second of wall clock after a flash of mode
  320x200. The three `"8"` strings are not what the menu passes in a way
  that changes this. The path that stays up is `JF2.EXE` → `JF2A.EXE` →
  exit `0x93` → `VDATA.EXE`.

## v1.05wp is a later flight build, without the stub

`VDATA.EXE`, `EDATA.EXE` and `CDATA.EXE` in the 1996 archive are 9447
bytes and start with `E9 4D 1B`, the same three bytes as the decrypted
1991 entry. DOS loads them as COM files. They are a later build, not a
byte-for-byte cut of the decrypted 1991 program (that image is about
9959 bytes). There is no `EB 33 90` stub, so `cputype=386_prefetch` is
not required. The default DOSBox-X CPU runs them.

`JF2.EXE` and `JF2S.EXE` match the floppies. These do not:

| File | v1.05wp | 1991 floppies |
| --- | ---: | ---: |
| `VDATA.EXE` | 9447 | 9703 |
| `VDATA.DAT` | 278608 | 273569 |
| `EDATA.EXE` | 9447 | 9703 |
| `EDATA.DAT` | 274402 | 269363 |
| `CDATA.EXE` | 9447 | 9703 |
| `CDATA.DAT` | 275800 | 270761 |
| `JF2A.EXE` | 131336 | 128729 |
| `JF2B.EXE` | 144846 | 144111 |
| `JF2C.EXE` | 88296 | 79753 |
| `MTC.EXE` | 7870 | 7864 |
| `NOTES.TXT` | 29517 | 2887 |
| `ROSTER.DAT` | 2940 | 2948 in the played floppy install |

`O27.DAT` and `OR88.EXE` are the same size in both trees and differ in
content. Most of the remaining scenery and mission files match
(`ATFB3*.DAT`, `EF*.EXE`, `CF*.EXE`, `MIS.EXE`, `MTM.EXE`, the `JF2D` /
`JF2E` / `JF2M` binaries, and several `O*.DAT` files).

Files present only in v1.05wp: `JF2.PIF` (545 bytes, a Windows program
information file), `MIS.MD0`, `MTM.MD0`, `O22.DAT`, `OAW.DAT`, `OHI.DAT`.

The archive is not a zip. 7zz does not open `_f2.shr`. The layout, walked
to EOF at `0xEAC92`:

* First member header at offset `0x38`.
* Each record is 48 bytes, then a compressed payload.
* Bytes 0..13: file name, 14 bytes, NUL padded. Names in this archive
  are uppercase DOS names.
* Bytes 14..15: `uint16` flag. Every member in this file is `0x0020`.
* Bytes 16..19: `uint32` zero.
* Bytes 20..23: `uint32` compressed size, including the DCL header.
* Bytes 24..27: `uint32` extra field. It is not a size.
* Bytes 28..47: zeros.
* Payload starts `00 06`: PKWARE Data Compression Library, binary
  literals, 4K dictionary. This is the DCL format. It is not ZIP
  implode, even though PKWARE used "implode" for both.

Mark Adler's `blast()` (zlib `contrib/blast`, version 1.3) decompresses
every member with error 0. The walker in `tools/shr/` extracts 47
members and stops on the end of the file. `blast.c` and `blast.h` keep
Adler's license. `extract_shr.c` is GPL-3.0-or-later, same as the rest
of this repo.

## The v1.05wp wrapper checks the machine it runs on

`VDATA.EXE` has no prefetch stub, but it is still an encrypted wrapper
around `VDATA.DAT`. These facts come from an instruction trace under
`jetfighter-port`. Offsets are in the COM segment.

* It hooks INT 8, INT 1Ch and INT 1, and single-steps parts of itself
  through the trap flag.
* `cs:[0407]` counts checkpoints. The decryption at `0x833` covers
  `0x14BA`-`0x19DD` and uses that counter, less `0x26`, as key material.
  The other half of the key is the byte at `0x14B3`.
* The result must have the byte sum `0xE019`. If not, the wrapper prints
  `FATAL ERROR: 2` and hangs with interrupts off at `0x0F23`.
* INT 1Ch has to arrive through the guest's vector when the BIOS timer
  handler raises it. The port first answered it in the host, so the
  hooked handler never ran, and the wrapper stopped with error 2.
* The simulator later executes `MOV EBX,TR6` (`0F 24 F3`). QEMU, and so
  Unicorn, has no test registers; the port emulates them as plain
  storage. This fits the old DOSBox report about `TRx` opcodes.

Under the port, v1.05wp did not show the video card menu: the title was
up within 0.4 seconds with no key pressed, and sending 2 or 3 instead of
1 still ended in `VDATA.EXE`. The floppy build was not run on the port.
`JF2A.EXE` contains the switches `/CGA`, `/EGA` and `/VGA`; they have not
been tried.

## From the menu to the flight in v1.05wp

`JF2A.EXE` writes `JF2Z.DAT`, sets the byte at `0000:0500` to 42h plus the hour
of the DOS clock and exits with 93h. If that byte does not fit the hour,
`VDATA.EXE` quits with 90h, which is what happens when it
is started by itself. The port does the same for `--mission` and the like, and
`JF2A.EXE` runs only after the flight.

`JF2Z.DAT` is 344 bytes:

| Offset | Content |
| --- | --- |
| 00 | 1 mission, 2 Free Flight, 3 Instant Flight |
| 01 | byte 0 of `ROSTER.DAT` |
| 08 | bytes 0 to 23 of the pilot's record, the name |
| 20 | mission, from 1 |
| 24 | aircraft: 0 F-14, 1 F-16, 2 F/A-18, 3 F-23, 4 F-22 |
| 26 | seven words, FF for weapons the aircraft cannot carry: Mk-82, Mk-84, AIM-120, AIM-9L, AIM-54, cannon rounds, AIM-166 |
| 34 | bytes 25 to 34 of the record |
| 72 | bytes 137 to 366 of the record |

The current pilot is byte 2 of `ROSTER.DAT`. Aircraft and weapons count for
missions only. Free Flight always begins with its menu and the F-23, so the port
presses the keys there. The texts in `MTM.MD0`, among them the 125 mission names,
are scrambled: rotate each byte left by one bit, then XOR with 90h.

## Joystick and sound in v1.05wp

Offsets are in `VDATA.DAT`.

* `0x2d21b` reads the stick. It writes port 201h and then counts, in a
  `LOOP` of at most 1000 passes with interrupts off, until both axis bits
  have dropped. The result depends only on the number of port reads.
* Before calibration the center is 300 and the limits are 150 and 450. The
  port ends each axis after `300 + 150 * position` reads, so the built-in
  calibration fits and `--cycles` has no influence. Timing the axis in
  microseconds, as the hardware does, needs a cost for each port read;
  without one, the count ran past 450 and half a deflection acted as full.
* `0x2d203` reads the two buttons. The input code turns button 1 into the
  scan code of Space and button 2 into that of Enter.
* An absent stick counts to 1000, which the simulator scales to full right
  and down if the joystick is on.
* `JF2A.EXE` copies the pilot's record to `JF2Z.DAT` before a flight,
  `VDATA.EXE` reads it, updates it on a regular exit, and `JF2A.EXE` moves
  it back into `ROSTER.DAT`. SAVE All Changes is not needed for that.
* `ROSTER.DAT` is a 4-byte header and 8 records of 367 bytes. In a record,
  byte 25 is the sound (0 PC speaker, 1 AdLib), bytes 337 to 362 the
  joystick calibration, word 363 says that the block was saved, and word
  365 is JOYSTICK ON. Without a saved block the joystick is off.
* The joystick flag in memory is byte `DS:42A2`. The code that sets it
  starts with `xor ax,ax`, the value for a pilot without a saved block.
  The port replaces that instruction with `mov al,1` in memory when the
  simulator opens `JF2Z.DAT`. A saved JOYSTICK OFF stays off.
* With the joystick on and centered, the simulator falls through to the
  keyboard, so the port always reports a stick.
* `DS:2C06` is 0xFF while a menu or the pause is up and 0 in flight, in the
  outside views and on the map. Bit 6 of `DS:2BE2` is clear during the
  mission briefing. The gamepad layout switches on these two.
* The AdLib detection at `0x2a968` checks the timer flags but returns 1 in
  either case. The shipped `ROSTER.DAT` selects the PC speaker.

## Cockpit check

DOSBox-X, `machine=svga_s3`, `memsize=16`, `core=normal`,
`cycles=fixed 12000`, no `cputype` override. The v1.05wp tree was
mounted as C:. No floppy images were mounted. Autotype sent `1` after 2
seconds and `8` after 14 seconds, as two commands. Sound was muted for
the headless grab (`mixer nosound`, `SDL_AUDIODRIVER=dummy`).

The title ran, the main menu appeared, and the view switched to the
mode-13h cockpit and stayed there until a 44-second time limit:

| About | FLT INFO | Outside the cockpit |
| --- | --- | --- |
| first cockpit frame | 0 FT, 140 KTS, 000 HDG, gear up, 45% thrust | Sun over the water, gear already up |
| a few seconds later | 1760 FT, 249 KTS, 121 HDG | Coastline, a red bridge, ships |
| later still | 1760 FT, 327 KTS, 121 HDG | Same heading, HUD numerals drawing, still moving |

That is the flight model, not a frozen briefing. The same tree's
standalone `vdata 8 8 8` still exits `0x90`. The menu handoff is the
difference.

The launcher was checked the same way. `jetfighter --instant` at the
default `cycles=fixed 12000`, with the script's Sound Blaster 16
settings left on and `SDL_AUDIODRIVER=dummy`, under DOSBox-X 2026.10.01
(commit f1c4414). `JF2.PIF` was left in the tree. The main menu, including
item 8 INSTANT FLIGHT, was on screen at 16 seconds. The cockpit was up
by 22 seconds (1790 FT, 181 KTS, 121 HDG, bridge in view). By 40 seconds
the readout was 1760 FT, 327 KTS, 121 HDG, and the time limit killed
DOSBox-X still in that view. The sky was dark on this run because
Instant Flight starts at night if the second of the host clock is odd, see
[model_format.md](model_format.md). The 64KB read warnings and the INT 10h
`AH=6F00` probes are in this log as well, and the flight continued past
them.

EGA and CGA on v1.05wp ship the same kind of unstubbed 9447-byte
program (`EDATA.EXE`, `CDATA.EXE`, both `E9 4D 1B`). Only VGA Instant
Flight was watched all the way into the cockpit.

## What the launcher does with this

`tools/jetfighter.sh` prefers `_f2.shr` when
`../JetFighter-II-Advanced-Tactical-Fighter_DOS_EN/jetfighter-ii/_f2.shr`
exists, and extracts it with `jf2-extract-shr` into `local/jf2-105`.
The floppy path remains `--source floppy` (or a disk directory argument)
and still unpacks with mtools and 7zz into `local/jf2`. An install
directory that already holds the other build is left untouched.

v1.05wp is started with the default CPU type. The floppy path sets
`cpu cputype=386_prefetch` so the stub can decrypt, and says on stderr
that Instant Flight on that build returns to the menu. Default speed is
`cycles=fixed 12000`, which is the speed used for the cockpit check.
`--instant` answers the video menu and then sends key 8 at 16 seconds.

Game bytes stay in the install directory. The Nix closure contains
DOSBox-X, 7zz, mtools, coreutils, and the extractor sources (`blast.c`
plus `extract_shr.c`). It does not contain `_f2.shr` or the disk images.

## JetFighter I uses the same stub, and a different simulator

*JetFighter: The Adventure* (the 1992 `JF.EXE`, version string V1.6B)
is EGA only. It has no `VDATA` or `CDATA`. `JF.EXE` loads `EDATA.EXE`
with INT 21h `AH=4Bh` `AL=03` (an overlay, not a child process) and
that overlay is the 9703-byte `EB 33 90` stub, the same container as
the 1991 JetFighter II flight programs. The port decrypts it on load.
The picture files `ELOGO6.PCC`, `EVEL2.PCC` and `SBOR.PCX` are the
startup screens; the game's own `JF B` skips them, and the port passes
`B` when all three are missing and no `--args` was given.

The unpacked simulator is a relative of the JetFighter II code, not a
relocated copy of the v1.05wp one. Identical runs are a few hundred
bytes, and the v1.05wp watches (renderer, terrain, the `7B7E` variables,
the joystick signature) are not in this image. The rebuilt OpenGL world
therefore stays on v1.05wp. `--native` still opens the same window: with
no scene to draw it shows the original EGA picture, which is the 320x200
16-color flight.

Two DOS results in a trace of this launch are the program's own memory
use, not a missing service. The overlay loader allocates a block, then
reads `EDATA.DAT` (265160 bytes) in 32KB pairs that step a segment by
64KB, which walks through an MCB the program still owns. A later
`AH=4Ah` then reports error 7, "memory control block destroyed", and
the flight continues. `AH=67h` with `BX=20` is the C runtime asking for
the handle count DOS 5 already has; the port accepts 20 through 40,
which is its handle table.

`AH=52h` (Get List of Lists) is not implemented. The call returns
"invalid function" and the flight continues.
