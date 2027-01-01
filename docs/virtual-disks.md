# Virtual disks: how files on the card reach Disk BASIC

What is in a drive, how the emulator answers Disk BASIC, which of its commands we have
taken over and which we have not, and what follows from that. For using it, see
[`commands.md`](commands.md). For the ROM addresses and methods, see
[`basic-commands.md`](basic-commands.md) and
[`decb-file-routines.md`](decb-file-routines.md). Why it is like this:
[`directory-drives-proposal.md`](directory-drives-proposal.md).

## In short

- Tandy's ROMs run as they are. **Nothing in them is changed, and none is replaced.**
- A drive holds either a **disk image** or a **folder**.
- With a disk image, the original Disk BASIC drives an emulated floppy controller. It is a
  floppy, with a floppy's limits.
- With a folder, the emulator **steps in** at a few places in the ROM and does the disk's
  part itself, on ordinary files.
- Programs that go under Disk BASIC and read sectors from a folder see a **made-up floppy**,
  read-only.

## The three ways to the card

| | What asks | What answers | Limits |
|---|---|---|---|
| **1. A `.DSK` or `.DMK`** | Disk BASIC, or any program that uses the controller: `DOS`, NitrOS-9, copy protection | The emulated controller, reading and writing sectors of the image (`coco_boot_disk_read_sector`, `coco_boot_disk_write_sector` in `src/coco_boot.cpp`) | A floppy's: for Disk BASIC 156K, 72 files, 8.3 names |
| **2. Files in a folder** | Our commands, and Disk BASIC's own `LOAD`, `SAVE`, `OPEN` | The emulator, at the ROM addresses below | The card's |
| **3. A folder seen as a floppy** | Anything that reads sectors, and the commands not taken over | A FAT and directory made up from the folder (`src/dir_drive.h`) | Read-only; see below |

### The made-up floppy

There is no hidden disk image. When sectors of a folder are asked for, the FAT and the
directory (track 17) are made up from the list of files, and any other sector is read from
the file it belongs to. Nothing is copied.

It can only show what a floppy could hold: names of 8 and 3, 72 files, 68 granules (156K)
altogether, no folders. Files are taken in the card's order and one that does not fit is left
out. It is made again when Disk BASIC reads the FAT again, which it does only with no file
open on that drive.

It is read-only on purpose. A sector write does not say which file it is for, and guessing
wrong would damage real files (PIZERO-292, closed). A write gets the controller's "write
protected" answer, which Disk BASIC reports as `?WP ERROR`.

## Stepping in

The 6809 core calls us when a jump, call or return lands on one of a few ROM addresses. We
look at the CPU's registers and memory, do the work in C, set the registers as the ROM would
have, and let it carry on. The ROM cannot tell. There are two levels.

**1. Whole commands, at `$ADC6`.** Every BASIC statement passes there. If it starts with one of
our words, or a Disk BASIC word we have taken over, we do it. When that depends on the name,
which is only known once BASIC has worked it out, we look and can still hand the whole
statement back to the ROM: `KILL` inside a `.DSK` goes that way.

**2. The routines underneath.** `LOAD`, `SAVE` and `OPEN` stay the ROM's, which knows how to
turn text into a program. Below them it uses a few shared routines, and those we answer when
the name leads to a folder (`src/decb_steps.h`):

| Address | The ROM wants | We |
|---|---|---|
| `$C952` | the typed name made into 8 and 3 | keep the long name, and leave a stand-in |
| `$C492` | the file opened | open or create it on the card |
| `$C627` | the next 256 bytes | read them from the file |
| `$CBDF` | a full buffer written | write it to the file |
| `$CB04` | the file closed | finish it and give it its name |
| `$CE39` | its length (`LOF`) | say so |

Before acting, each place is checked for Disk BASIC 1.1's own bytes. With another ROM or
cartridge there, or a game with its own code at that address, nothing happens.

## Every Disk BASIC command

Not everything is intercepted. This is all of it:

| Command | In a folder | Inside a `.DSK` |
|---|---|---|
| `DIR` | Ours | Ours |
| `RUN"X"` | We decide what X is; the ROM loads it, through our routines | We decide; the ROM does it. A cartridge is ours |
| `KILL` `RENAME` | Ours | The ROM's |
| `COPY` | Ours | The ROM's from name to name; ours with `*`, with only a drive after `TO`, or if either side is a folder |
| `LOAD` `MERGE` `LOADM` `SAVE` `SAVEM` | The ROM's, through our routines | The ROM's; ours underneath for a path such as `"/COCO/X"` |
| `OPEN"I"` `OPEN"O"` `CLOSE` `PRINT#` `WRITE#` `INPUT#` `LINE INPUT#` `EOF` `LOF` | The ROM's, through our routines | The same |
| `OPEN"D"` `GET` `PUT` | Not taken over: `?WP ERROR` (PIZERO-355) | The ROM's |
| `FREE` | Not taken over: the room left on the made-up floppy, not on the card (PIZERO-360) | The ROM's |
| `DSKI$` | Not taken over: the made-up floppy's sector | The ROM's |
| `DSKO$` `DSKINI`, and `BACKUP` to it | Not taken over: should be refused, as any sector write is; not yet tried one by one (PIZERO-361) | The ROM's |
| `DRIVE 1,"X"`, `DRIVE 1,UNLOAD`, `DRIVE` alone | Ours | Ours |
| `DRIVE 1` `FILES` `FIELD` `LSET` `RSET` `VERIFY` `UNLOAD` `DOS` | Not taken over | The ROM's |

Ours alone: `CD`, `MKDIR`, `RMDIR`, `INFO`, `RESTART`, `EDIT` with a name, and `SAVE` without one (the ROM still does the saving). `NEW` and `CLOAD` are noticed, for `SAVE`, and left to the ROM.

## What that means

- **Old software goes on working**, because its disks are still disks. A program that names
  files through BASIC works in a folder too, usually without knowing.
- **A folder has none of the floppy's limits** for loading, saving and sequential files.
- **A program that writes sectors itself, or uses record files, needs a `.DSK`.**
- **Machine code that calls `DSKCON` or the controller** is not intercepted. On a folder it
  sees the made-up floppy, and cannot write.
- **The files are ordinary.** What BASIC saves in a folder, a Mac or PC can open, and the other
  way round. A program's file is byte for byte what a floppy would hold.
- **The new words belong to the CoCo Zero.** Listings that use them give `?SN ERROR` on a real
  CoCo, in XRoar, or here with `basic_commands = off`.
- **Off means off.** `basic_commands = off`, or the stock `coco2` and `coco3` machines, stops
  both levels. Folders in drives are then only the made-up floppy, read-only.
- **Only the normal build has it** (`pizero_stream_60`, with `CPU_TRAPS`; see
  [`BUILD.md`](BUILD.md)).

## Keeping files safe

- **A save has a temporary name until it is complete.** Then the file it replaces is moved to
  `/coco/trash`, and it gets its own name. A power cut leaves the old file, whole, though
  just possibly only in the trash.
- **`OPEN"A"` writes onto the end of the file itself**, so it is quick however long the file
  is. The card keeps the old length until the file is closed: a power cut should leave it as
  it was (not tried). If the card fills, or the machine is reset or switched, it is cut back to
  that length. After any other error BASIC closes its files, and what was added stays.
- **A power cut during a swap is finished at the next start.** SAVE, COPY, RENAME, KILL and the
  editor first write what they are about to do in `/coco/swap.txt`, and wipe it after
  (`src/swap_note.h`). Without it, a cut could leave the file's name missing, or two names for
  the same data, where deleting one loses the other. `tools/powercut/run.sh` checks this on
  the Mac by cutting the power after every write. Renaming a folder is not covered. Use a
  FAT32 card: on exFAT a cut at the wrong moment can hide the rest of a folder.
- **Nothing is written to a disk image behind Disk BASIC's back while it has files open
  there.** It keeps its own copy of the FAT in memory, and the two would disagree. `EDIT` then
  only shows, and `COPY` says `?AO ERROR`. With none open it reads the FAT again.
- **A copy or an edit into a `.DSK`** writes to free space first, then the FAT, then the
  directory, so the old version is good until the new one is.
- **A drive cannot be moved with a file open on it**, for the same reason: `CD` says `?AO ERROR`.
- **A locked folder** (**W** in **F12**) is locked for every BASIC command, with everything below
  it, from any drive and by any path: `ff_locked` in `src/coco_boot.cpp` looks at where the file
  is. Changing it gives `?WP ERROR`, and `EDIT` only shows it. Copying out of it is allowed. The
  lock is for BASIC: the F11 list still edits files there, and F12 can still make and rename
  disks.

## What it costs

At most 0.1 ms of each 16.7 ms frame, measured with one command (`basic-commands.md`). While C
code runs the CoCo stands still: up to about 0.1 s to open, save or finish copying a file,
measured on the board. Long jobs are split up so that the picture goes on.

## How it is tested

`test/test_coco3_boot` boots the real `coco3.rom` and `disk11.rom` on the Mac, types the
commands and reads the screen, with a pretend card underneath. The code that touches the real
card (`src/coco_boot.cpp`) is only tested on the board.

    COCO_ROM_DIR=~/.xroar/roms pio test -e native -f test_coco3_boot
