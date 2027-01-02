# Files first: how storage works on the CoCo Zero

Rewritten 2026-12-29 with the user, replacing the "directory drives" proposal
of 2026-11-01 (PIZERO-288). **This is the design and the reasons for it.** What was
built is described in [`virtual-disks.md`](virtual-disks.md), and how to use it in
[`commands.md`](commands.md); where they differ from this, they are right.
**Still to build** (2026-12-30): record files (PIZERO-355), starting in
`/coco` (373), Tab (370), `FREE` (360), and trying the sector commands on a folder (361).

## The idea

Disk BASIC's limits are a 1981 floppy's limits. We have a card with a real
filesystem, and a second computer underneath the CoCo that can read it. So:
design for files in folders, drop what only a floppy needed, and give the old
software that still needs a floppy a way to go on working.

No ROM is changed. The emulator steps in at known places in BASIC and Disk
BASIC, does the work, and returns.

## What we need

- **Files in folders, with their own names.** Long names, any size, any number.
- **One place you are.** `CD"GAMES"` moves, and every command works there.
- **A few verbs:** `DIR CD LOAD SAVE RUN COPY KILL RENAME MKDIR RMDIR`.
- **`RUN"ZAXXON"` runs it**, whatever kind of program it is.
- **`OPEN`, `PRINT#`, `INPUT#` and the rest**, for programs that keep data.

Not needed any more: granules, 72 files, 156K, 8.3, file type numbers, and in
daily use drive numbers, `DSKINI`, `BACKUP`, `VERIFY` and `UNLOAD`. The commands
are not removed: they do what they always did on a `.DSK`.

## Where you are

**You are wherever the current drive is, normally drive 0.** This is Disk
BASIC's own rule (a name with no drive number means the default drive), so
there is nothing new to keep track of, and `LOAD"X"` and `LOAD"X:0"` agree.

- `CD"GAMES"` goes into a folder, `CD".."` up, `CD"/"` to the top of the card, and
  `CD` alone shows where you are. F12's drive 0 shows the same thing.
- **A `.DSK` is a folder you can go into.** `CD"BACH.DSK"` puts the disk in the
  current drive, `CD".."` comes out to the folder it is in. Inside, the original
  Disk BASIC does the work, so everything a disk can do still works. Outside, a
  `.DSK` is one file: `COPY` and `KILL` act on the whole image.
- **Drives 1 to 3 are shortcuts** for software that names a drive. F12 and `DRIVE n,"X"`
  fill them. `DRIVE 1` makes drive 1 the current one, as it does today.
- **`CD` is for now, F12 is for keeps.** F12's choices go into `drives.txt`. `CD`
  and `DRIVE n,"X"` last until power-off, so a program cannot change the set-up.
- **Power-on** starts where `drives.txt` says, and in `/coco` on a card without one.
- Changing place while files are open on that drive is refused.

## Names

- **Typed names ignore case**, as the card does. `LOAD"zaxxon remix"` finds
  `Zaxxon Remix.BAS`.
- **A missing extension** is supplied by the command as now (`BAS`, `BIN`, `DAT`). If
  that finds nothing, the name exactly as typed is tried.
- **`*` and `?`** work in `DIR`, and in `KILL` and `COPY`, which show how many files
  match and ask first. In `LOAD` and `RUN` the first match is used, which is the
  easy way to load a long name.
- **`/` has two meanings**, and both must work. Disk BASIC takes `GAME/BAS` to mean
  `GAME.BAS`, and years of listings are written that way. The rule: if the part
  before the `/` is a folder that exists, it is a path; if not, and one to three
  characters follow with no dot, it is an extension.
- **`1:GAME` and `GAME:1`** go on meaning drive 1. FAT does not allow `:` in a name.
- Files starting with a dot are not listed.
- **Tab** finishes a name (PIZERO-370).

## The commands

| Command | In a folder | In a `.DSK` |
| --- | --- | --- |
| `DIR`, `DIR"*.BIN"`, `DIR"GAMES"` | ours | ours, the same layout |
| `CD`, `MKDIR`, `RMDIR`, `DRIVE n,"X"` | ours | `CD` and `DRIVE n,"X"` ours; no folders inside a disk |
| `RUN"X"` | ours: finds out what X is | the same |
| `LOAD LOADM MERGE SAVE SAVEM` | the ROM's, on our file routines | the ROM's |
| `OPEN CLOSE PRINT# INPUT# GET PUT` and so on | the ROM's, on our file routines | the ROM's |
| `KILL`, `RENAME` | ours | the ROM's |
| `COPY` | ours | the ROM's between plain names; ours in or out of a folder, for wildcards and for `TO 0` |
| `DSKINI BACKUP DSKO$` | refused, nothing touched | the ROM's |

**`RUN"X"`** looks for a BASIC program first, so existing programs that chain with
`RUN` behave the same, then machine code, a disk, a cartridge. There is one `RUN` and
no variants: no `RUNM` or `RUNP`, which other systems had ([`disk-systems.md`](disk-systems.md)).

**Errors are BASIC's own:** `?NE` not found, `?AE` exists, `?WP` locked, `?AO` open.

**Nothing is lost.** A save goes to a temporary name and is renamed when it is
finished. `KILL`, and saving over a file, move the old one to a trash folder.
A drive locked in F12 cannot be written by anything.

## How it is done

Two kinds of step-in, both with the ROMs as they are:

1. **Whole commands**, at `$ADC6`, which every statement passes
   ([`basic-commands.md`](basic-commands.md)).
2. **The routines underneath**, for commands where the ROM still does most of the
   work, such as turning text into a program
   ([`decb-file-routines.md`](decb-file-routines.md)). Four of them (open, refill,
   flush, close) carry all loading, saving and sequential files. A fifth, the name
   parser at `$C938`, is where long names and paths come in, so **names are part of
   the first version**, not added to an 8.3 one later.

**Speed was the question that decided everything, and it is settled** (PIZERO-349,
2026-12-30). The CPU core checks only where a jump, call or return lands, which costs
about 0.1 ms of a 16.7 ms frame on the board. The first way runs there, with one
command (RESTART). Both ways run on the board.

**Memory** is the other limit. A CoCo 3 leaves about 25 KB of heap (2026-12-30), and each open
file needs a buffer from it, so how many can be open at once has to be measured.

## The orphans

| What | How it goes on working |
| --- | --- |
| Files inside a `.DSK` | `CD` into it |
| Programs that name a drive | Drive 0 is where you are; 1 to 3 from F12 or `DRIVE n,"X"` |
| Games with a second disk | `DRIVE 0,"DISK2.DSK"`, or F12, without a restart |
| Software that reads sectors, copy protection, `DOS` boot disks, NitrOS-9 | A `.DSK` in a drive, with the original ROM and controller, as today |
| `DSKI$` or a sector reader aimed at a folder | The made-up floppy, read-only, as built |
| Programs that ask `FREE` if there is room | An answer that means yes (PIZERO-360) |
| Anything that still objects | `basic_commands = off` in that game's own file: plain Disk BASIC |

**Not solved:** a program that writes sectors itself cannot save into a folder. It
needs a `.DSK`. We will not guess files from sector writes (that was PIZERO-292).

## The made-up floppy, as built

For software that reads sectors, a folder in a drive also looks like a 35-track
disk (PIZERO-290). It shows only 8.3 names, and only what fits in 68 granules
altogether, because Disk BASIC reads the whole FAT before it looks for a file: 17 of
49 programs in the user's `/coco/bin`. Files are taken in the card's order, and one
that does not fit is skipped. File types come from the contents. Data is read from
the card when asked for, never copied. The view is rebuilt when Disk BASIC re-reads
the FAT, which it does only with no file open on that drive. It stays read-only. BASIC's
own file commands no longer go through it.

## Order of work

1. **PIZERO-349**: the traps on the board. Done. **PIZERO-370** (Tab) and **371**
   (last line back) do not use them and can come at any time.
2. **PIZERO-365** `CD` and **PIZERO-359** `DIR`: built, with going into a `.DSK`
   (**PIZERO-372**).
3. **PIZERO-364** names, with **PIZERO-350** `LOAD` and **351** `LOADM`: built,
   with `OPEN "I"`.
4. **PIZERO-372** going into a `.DSK`, and **PIZERO-369** `RUN` anything: built.
5. **PIZERO-352** `SAVE` and **353** `SAVEM`: built, with `OPEN "O"`.
6. **PIZERO-356** `KILL`, **357** `RENAME`, **358** `COPY`, **366** `MKDIR` and `RMDIR`: built.
7. **PIZERO-354**, sequential files, built; **355**, record files.
8. **PIZERO-373** start in a folder, **367** `DRIVE n,"X"` (built), **361** and **360** the leftovers.

The card first. A USB drive (PIZERO-78) can use the same design later. OS-9 and the
Forth kernel are outside it: OS-9 uses disk images, and Forth can use the Zero port.

## How we got here

In August 2026 floppies were declared obsolete, to be replaced by a ROM of our own
with commands not like Disk BASIC's (PIZERO-73, 74). In November we chose the
opposite: Disk BASIC untouched, folders made to look like floppies
([the comparison](directory-drives.svg)). Building the read-only half showed that
the pretend floppy brings the floppy's limits with it. The answer kept from each:
the disk goes, the language stays, and no ROM is written or changed.

## What Disk BASIC gives us to work with

- **The disk.** 35 tracks of 18 sectors of 256 bytes: 161,280 bytes.
- **The directory track.** Track 17. Sector 2 is the FAT, sectors 3 to 11 the
  directory: 32-byte entries, 8 to a sector, 72 files at most. The rest of the
  disk is 68 granules of 9 sectors (2,304 bytes).
- **A directory entry.** Name (8 bytes), extension (3), file type (0 BASIC,
  1 data, 2 machine code, 3 text editor source), ASCII flag, first granule,
  bytes used in the last sector (2), 16 unused. A first byte of $00 marks a
  deleted entry, $FF an entry never used (the directory scan stops there).
- **The FAT.** One byte per granule: $FF free, $00 to $43 the next granule in
  the chain, $C0 to $C9 the last granule and how many of its sectors are used.
- **Limits.** 72 files a disk; 68 x 2,304 = 156,672 bytes a file.
- **File contents are the host file's bytes.** A tokenized `.BAS` or a
  LOADM-format `.BIN` is byte for byte what sits in the granules. No
  conversion is needed, which is what makes option 3 possible.
- **State.** DECB keeps a 74-byte copy of each drive's FAT in RAM at $0800 +
  74 x drive: 6 control bytes, then the 68 FAT bytes. Byte 0 counts the files
  open on that drive. The FAT read routine ($C79D) uses the copy while that
  count is nonzero, and otherwise re-reads track 17 sector 2 from the disk
  every time (and clears byte 1, the changed flag). The FAT is written back by
  $C71E. Verified.
- **DSKCON**, the sector routine, is reached through the vector at $C004, with
  its parameters at $EA to $F0 (operation, drive, track, sector, buffer
  pointer, status). Many programs call it directly.
- **ROM room** (why nothing of ours lives in the ROM). DECB 1.1 is 8 KB at $C000 to $DFFF with 48 unused bytes
  ($D8D0 to $D8FF). On a CoCo 1 or 2 the cartridge window runs to $FEFF, so
  the 8 KB above DECB is free in a cartridge we emulate. On a CoCo 3 there is
  no room in that window: Super Extended BASIC's code fills $E000 to $FEFF,
  and $8000 to $BFFF is full too. Verified.
- **The CoCo 3 patches DECB.** At boot it copies its ROMs to RAM and, if
  `DK` is at $C000, patches Disk BASIC in place (routine $C322 in the CoCo 3
  ROM): for DECB 1.1 it writes 11 NOPs at $C8B4 and `JMP $E297` at $C0D9; for
  1.0 (told apart by the DSKCON vector at $C004) `JMP $E29D` at $C0C6.
  Verified.
- **Keywords.** The token space is finite and Super Extended BASIC uses much
  of it. Accepting more in existing keywords (quoted paths in `LOAD`, `OPEN`,
  `DIR`, `DRIVE`) is cheaper than adding keywords.
- **Filenames and default extensions.** The parser ($C938) starts with a
  blank name and the command's default extension, from a table at $C2A6:
  `BAS` (the LOAD and SAVE family), `DAT` (OPEN), `BIN` (LOADM and SAVEM), and
  blank (KILL, and COPY). A `.` or `/` clears the extension to spaces before
  reading up to 3 characters, so a trailing dot (`"LICENSE."`) gives a blank
  extension. A name over 8 characters, an extension over 3, or nothing before
  the dot is `?FN ERROR`. So Disk BASIC itself cannot make a name that is not
  8.3, and cannot even type one starting with a dot. Verified; which command
  uses which default is read from the callers, so the LOAD/SAVE and COPY
  attributions are inferred.

## Verified in the ROMs

Checked 2026-11-01 by disassembling the ROM images in `~/github/cocotech/references`
(`disk11.rom`, Disk BASIC 1.1, MD5 `8cab28f4b7311b8df63c07bb3b59bfd5`) and the
CoCo 3 ROM (`coco3.rom`, MD5 `7233c6c429f3ce1c7392f28a933e0b6f`), with the
error tables in `bas12.rom` and `extbas11.rom`. Addresses are as mapped at run
time.

| Fact | Where | What the code does |
|---|---|---|
| FAT re-read | DECB $C79D | FAT copy at $0800 + 74 x drive. If byte 0 (open files) is nonzero, return; else clear byte 1, read track $11 sector 2 into $0600, copy 68 bytes in. |
| FAT write | DECB $C71E | Copy the 68 bytes to $0600 and write track $11 sector 2 (operation 3). Called after KILL frees a chain, and from two other paths ($C376, $C5B7). |
| Filename parser | DECB $C938 | Name field $094C to $0953 filled with spaces, extension $0954 to $0956 seeded with the default; `0:` prefix or `:0` suffix picks the drive; `.` or `/` blanks the extension; overflow or an empty name is error 31, `?FN`. |
| Default extensions | DECB $C2A6 | `BAS` $C2A6 (used at $CA33), blank $C2A9 (KILL $C6EF, COPY $D3B9 and $D3CB), `DAT` $C2AC (OPEN $C466), `BIN` $C2AF ($CFBB). |
| `?FN` is error 31 | `bas12.rom` $ABAF, `extbas11.rom`, DECB $C290 | 25 Color BASIC codes, then `UF` `NE`, then DECB's `BR DF OB WP FN FS AE FO SE`; FN is index 31, B = $3E. |
| DECB spare room | `disk11.rom` | One unused run: $D8D0 to $D8FF, 48 bytes of $00. |
| CoCo 3 room | `coco3.rom` | No unused run of 32 bytes or more in $8000 to $BFFF or $E000 to $FEFF. The internal $C000 to $DFFF is boot code, overwritten by Disk BASIC when a disk cartridge is present. |
| CoCo 3 patches DECB | CoCo 3 $C120, $C322 | If `DK` at $C000: DSKCON vector high byte $D6 (1.0) gets `JMP $E29D` at $C0C6; otherwise (1.1) 11 NOPs at $C8B4 and `JMP $E297` at $C0D9. |

These facts still hold, and the traps rest on them. They are for Disk BASIC 1.1. The
traps must check that it is there, and otherwise stay out of the way.
