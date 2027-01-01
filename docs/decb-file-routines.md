# Disk BASIC's file routines, and where to step in for them

PIZERO-348, 2026-12-29. This is the map PIZERO-349 builds on: how Disk BASIC
1.1's file commands reach the disk, and the smallest set of addresses where the
emulator could do the work itself when a drive holds a folder. No ROM is
changed. **Built and run on the board** (`src/decb_steps.h`, PIZERO-350 to 354 and
364): the name parser, open for input and output, refill, flush, close and LOF.
**Not needed after all:** the DIR, KILL, RENAME and COPY rows below. Those are
taken as whole commands instead ([`basic-commands.md`](basic-commands.md)).
**Added:** mode `A`, to add to the end (PIZERO-354). The ROM passes any letter on to
`$C48D` and only refuses it after the address where we step in.
**Not built:** direct files (PIZERO-355) and FREE (PIZERO-360). The whole picture
is in [`virtual-disks.md`](virtual-disks.md).

**How it was made.** `test_decb_routes` in `test/test_coco3_boot` runs the
commands on the host CoCo 3, with the real `coco3.rom` and `disk11.rom` and a
writable disk in memory, and records every Disk BASIC routine entered and every
sector read or written. To get the record:

    DECB_MAP=/tmp/decb.map COCO_ROM_DIR=~/.xroar/roms pio test -e native -f test_coco3_boot

What each routine does was then read from a disassembly of `disk11.rom`. Run:
SAVE (tokenized, ASCII, over an existing file), LOAD, RUN, MERGE, SAVEM, LOADM,
DIR, FREE, OPEN "O", "I" and "D", PRINT#, INPUT#, LINE INPUT#, EOF, LOF, PUT,
GET, CLOSE, COPY, RENAME, KILL. Not run: WRITE#, UNLOAD, VERIFY, BACKUP,
DSKINI, DSKI$, DSKO$, any error path, and anything on a CoCo 2.

## What the map shows

- **BASIC never touches the disk a byte at a time.** Get byte (`$C5C4`) and put
  byte (`$CC24`) work on a 256-byte buffer in the file's control block, in ROM.
  The disk is only reached when the buffer runs out or fills. So a trap is
  needed once per 256 bytes, not once per byte.
- **All the sequential commands share one path**: open `$C48D`, refill `$C627`,
  flush `$CC6C`, close `$CB01`.
- **The disk's limits are in the routines the traps replace** (granule search,
  FAT, 72-entry directory). Nothing in the sequential path above them counts
  granules, so the 156K limit goes away there.
- **The CoCo 3 changes 14 bytes of Disk BASIC** in its RAM copy: `$C0D9-$C0DB`
  and `$C8B4-$C8BE`. None is in a routine below, so one address list serves
  both machines.

## The addresses

"Skip to" is where the CPU resumes once the emulator has done the work.
If the drive is not a folder, the emulator does nothing and the ROM carries on.

| Address | What it is | Takes | Must leave |
| --- | --- | --- | --- |
| `$C48D` | Open, for every command | A = mode `I`, `O`, `R` or `D`; B = file number; name at `$094C` (8+3), type and ASCII flag at `$0957-8`, record length at `$097C`, drive at `$EB` | the control block filled in, `$F1` = its address, type and ASCII flag at `$0957-8` for input; RTS |
| `$C627` | Refill an input buffer | X = control block | the next 256 bytes at 25,X; 24,X = how many (0 means 256); at the end, 24,X = 0 and 23,X = `$FF`; X kept; RTS |
| `$CC6C` | Flush a full output buffer | X = control block, A = the 256th byte, not stored yet | the 256 bytes written, 24,X = 0 (it is already); skip to `$CC6A` |
| `$CB14` | Close, sequential files | A = type, also on the stack; X = control block; `$EB` set | the last 24,X bytes written, the file finished; pull A, RTS |
| `$CBC3` | Close, direct files, after the ROM has taken back the record's memory | type on the stack, `$F1` = control block | the file finished; pull A, RTS |
| `$C2EA` | Read or write one record (GET, PUT, COPY) | `$F1` = control block, record number at 7,X, length at 9,X, address at 11,X; `$D8` = 0 to read | the record moved, 7,X one higher; RTS |
| `$CE39` | LOF, once it has the control block | X = control block | D = length in sectors; skip to `$CE55` |
| `$CCA9` | DIR | drive at `$EB` | the listing printed; RTS |
| `$C6F5` | KILL, name parsed | name at `$094C`, drive at `$EB` | the file gone; RTS |
| `$D02F`, `$D037`, `$D03F` | RENAME: new name must be free; old name must exist; do it | name at `$094C` | skip to `$D031`; skip to `$D03D`; RTS |
| `$D3F0`, `$D43F` | COPY: look up the source; check there is room | name at `$094C` | the source's type and size, as pushed by `$D41C`; skip to `$D45F` |
| `$CE9C` | FREE | drive number, not yet evaluated | optional: what should a folder say? |

**Where to step in (PIZERO-349).** The core sees only jumps, calls and returns,
and the ROM runs on into five of these without one. Use the return from the
next call it makes, which every path reaches: `test_decb_routes` checks that
each arrival is caught.

| Routine | Step in at | Already done by then |
|---|---|---|
| Open `$C48D` | `$C492` | A pushed; `$C749` called |
| Flush `$CC6C` | `$CBDF`, called from it | Y and U pushed; the 256th byte stored; 4,X raised by one. Not the return at `$CC7B`: by then `$CBDF` has written a sector to the floppy. Drop 6 bytes of stack and go to `$CC6A` |
| Close `$CB14` | `$CB04`, near the start of close, for every type | `$C744` called |
| Close, direct `$CBC3` | `$CBC6` | `$C755` called |
| Record `$C2EA` | `$C2F1` | record number 0 already refused; `$C685` called |

`$C938` is run into from `$C935`, so step in at both. RENAME's `$D02F` is run into
as well, and has no replacement worked out yet. `$C627` is always called.

Errors: load B with the error number and jump to `$AC46`, as the ROM does. Seen
here: `$34` file not found, `$38` disk full, `$42` file exists, `$2E` past the
end, `$36` bad record.

The control block (address from `$C749`, file number in B):

| Offset | Meaning |
| --- | --- |
| 0 | type: `$10` input, `$20` output, `$40` direct, 0 closed |
| 1 | drive |
| 2, 3, 4 | first granule, current granule, sector in it |
| 5 | next character in the buffer |
| 6 | print column |
| 7-8, 9-10, 11-12 | record number, record length, record address |
| 13-14, 15 | sector in the buffer, buffer needs writing (direct) |
| 16, 17 | a character read ahead, and the character |
| 18 | directory entry number |
| 19-20 | bytes used in the last sector |
| 23 | end of file (input) |
| 24 | bytes left (input) or stored (output) |
| 25-280 | the buffer |

## The name parser

Step in at `$C952`, the return from the call that works out the typed string:
X is its first character, B its length, and the default extension is already at
`$0954`. One byte is on the stack above the return address. Put a stand-in name
at `$094C` and the drive at `$EB`, and return.

- **KILL, RENAME and COPY enter with a blank default extension**; LOAD, SAVE,
  LOADM, SAVEM, MERGE and OPEN supply one. That is how to tell them apart here.
  It matters on a real disk: RENAME writes the name at `$094C` into the
  directory, so a stand-in must never reach it.
- **Any error closes the open files before the message shows.**
- LOAD never checks the type of an ASCII file: a text file is read as a program,
  and usually ends in `?SN ERROR`. That is the ROM's own behavior.

## Things to get right

- **Open must do the ROM's own checks too**: the same file already open
  (`$C807`), a direct record too long for the memory left (`$C4F2`).
- **The open count.** Open adds one to `$0800 + 74 * drive`, close takes one
  away. If the open trap skips the first, the close trap must skip the second.
- **A folder's sectors are read-only** (PIZERO-290), and stay so for programs that
  read or write the disk themselves.
- **COPY** counts sectors in 16 bits and sets the last sector's length after its
  last write, so a copied file gets its exact length at close. Its end, after
  `$D4C4`, was traced but not read closely.
- **DIR** is the only one that must print; its ROM loop runs over directory
  sectors, so it is the least direct to replace. It can wait.

## The order Disk BASIC writes sectors in

This is most of PIZERO-291, from the host rather than the board. Track 17
holds the directory: sector 2 is the FAT, 3 to 11 the entries.

| Command | Writes, in order |
| --- | --- |
| SAVE, a new file | the entry (name, type, first granule); the data, except the last sector; the FAT; the last data sector; the entry again, with the last sector's length |
| SAVE over a file | first the old entry with its first byte 0, then the FAT with its granules freed; then as above |
| KILL | the entry with its first byte 0, then the FAT |
| RENAME | the entry only |
| PUT to a new record, then CLOSE | the entry; the FAT; the data; the entry |

The FAT is also written part way through a long file, once enough granules
have changed; the files traced were too short to show it. A power cut between
the first and last write leaves an entry whose length is wrong.

## New commands

See `docs/basic-commands.md`: commands are taken at BASIC's statement
dispatcher, not through these routines or BASIC's command tables.
