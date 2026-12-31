# Disk systems for the CoCo: a reference

PIZERO-368, 2026-12-29. What other people did to Disk BASIC (DECB), and to
storage around it: which commands each one added, how it names drives and files,
and what the CoCo Zero could borrow. It describes other systems. For our own see
[`decb-file-routines.md`](decb-file-routines.md) (where to step in for Disk
BASIC) and [`basic-commands.md`](basic-commands.md) (commands of our own).

**How far to trust each entry:**

| Mark | Meaning |
| --- | --- |
| **[ROM]** | Command words read out of the ROM image itself |
| **[M]** | From the product's own manual or specification |
| **[O]** | From a scanned manual through OCR: the words are right, small details of syntax may not be |
| **[2]** | Second-hand: a wiki, forum or archive listing |

None of these systems was run for this document. The ROM words come from 63
distinct images in the Color Computer Archive, and SDC-DOS from its October 2025
setup disk.

## The short version

1. **The systems people still use added no BASIC words.** HDB-DOS and SDC-DOS have
   exactly Disk BASIC 1.1's word list **[ROM]**. Everything new hangs on an
   existing word: `DRIVE 0,"GAMES/X.DSK"`, `DIR = "GAMES"`, `COPY "A.BAS" TO 2`.
   The 1980s ROMs added words freely, and each picked its own tokens, so programs
   saved by one do not list properly in another (ADOS-3's manual says so about
   ADOS itself **[O]**).
2. **None of those covered here shows modern files as files.** Hard disks,
   DriveWire, the CoCo SDC and FujiNet all serve disk *images* to BASIC. The
   SDC can list and change folders, but `LOAD` still reads inside an image. A
   folder used as a drive, which we have, is the unusual part of the CoCo Zero.
3. **Everyone fixed the same things**, listed under
   [What they all fixed](#what-they-all-fixed). That is the best evidence of what
   annoyed people about Disk BASIC.

## At a glance

| System | Year | Runs on | Storage | New words? |
| --- | --- | --- | --- | --- |
| Disk BASIC 1.0 / 1.1 | 1981 / 82 | CoCo 1, 2, 3 | Floppy, 35 tracks | The baseline |
| JDOS | early 80s | CoCo 1, 2 | Floppy, 40 tracks, two sides | Yes |
| Spectrum DOS | 1984 | CoCo 1, 2 | Floppy | Yes, 24 |
| ADOS, ADOS-3, Extended ADOS-3 | 1986 to 92 | ADOS: 1, 2. The others: 3 | Floppy to 80 tracks, RAM disk | Yes |
| MyDOS | 1987 | CoCo 3 | Floppy | Yes |
| PBDOS | 1988 | CoCo 2, 3 | Floppy to 80 tracks | Yes, plus its own prompt |
| C-DOS | 1989 | CoCo 1, 2, 3 | Floppy, RAM disk | Yes |
| MJK-DOS | 1989 | CoCo 1, 2, 3 | Floppy to 80 tracks, RAM disk | Yes, about 40 |
| RGB-DOS, then HDB-DOS | 1986, 2002 | CoCo 1, 2, 3 | Hard disk as 256 floppies | **No** |
| DriveWire | 2000s | Any, needs a DOS or OS-9 | Images on a PC, by serial | It is a protocol |
| CoCoNet, Drive Pak | about 2011 | Any with Extended BASIC | Images on a PC, SD or USB | `SAVER` at least |
| SDC-DOS (CoCo SDC) | 2010s to now | CoCo 1, 2, 3 | Images on an SD card | **No** |
| FujiNet | now | CoCo 1, 2, 3 | Images on SD or a network | No, it runs HDB-DOS |
| DragonDOS family | 80s to now | Dragon | Floppy, SDC, DriveWire | Its own list |

## The baseline: Tandy Disk BASIC

**1.0 [ROM]** has 19 commands: `DIR DRIVE FIELD FILES KILL LOAD LSET MERGE RENAME
RSET SAVE WRITE VERIFY UNLOAD DSKINI BACKUP COPY DSKI$ DSKO$`, and the functions
`CVN FREE LOC LOF MKN$`. `LOADM`, `SAVEM`, `OPEN`, `CLOSE`, `PRINT#`, `INPUT#` and
`EOF` are older BASIC words that Disk BASIC extends.

**1.1** adds one, `DOS`, which boots a disk from track 34 (OS-9). **2.0 and 2.1**
are what 1.0 and 1.1 call themselves on a CoCo 3: the extra words there belong to
Super Extended BASIC, not to the disk.

Limits: 4 drives, 35 tracks of 18 sectors, 68 granules of 2,304 bytes (156K), 72
directory entries, 8.3 names, no folders, no dates. `COPY`, `BACKUP` and `DSKINI`
wipe the program in memory.

## Replacement ROMs for floppies

### ADOS, ADOS-3 and Extended ADOS-3 (Art Flexser, SpectroSystems)

The most respected of the replacements, sold on compatibility.

| Version | Words added **[ROM]** |
| --- | --- |
| ADOS 1.02 (1986) | `AUTO RAM ROM CAT SCAN DISABLE MON PRT ERROR` |
| ADOS-3 (1987/88) | `AUTO CAT SCAN DISABLE MON PRT SLOW FAST` |
| Extended ADOS-3 (1989 to 92) | also `CONFIG MENU DATE$ DATE SKIP LCOPY LMOVE POUT COLS CSUM COLD PEEP` |

- `CAT` is a short directory; `SCAN` shows a file's contents; `DIRP`, `CATP`,
  `SCANP` print. `RUNM` loads and runs machine code. `DISABLE` goes back to plain
  Disk BASIC. **[M]**
- `COPY"FILE" TO 1` takes a drive alone, and asks before overwriting. **[M]**
- `/` on a line by itself brings back the last command to edit. **[M]**
- **Wildcards [O]:** `COPY"*.BIN" TO 1`, `KILL"*.BAS"`, with `*` and `?`. Options
  follow a comma: `O` print each name, `A` ask for each, `K` kill the source after
  copying, `R` replace without asking.
- **`MENU` [O]:** a directory to point at with the arrow keys, with one key each to
  run, load, kill, copy or view the file.
- **`CONFIG 0 1 B0 R0` [O]:** says which real drive (front, `B` back, `R` RAM disk)
  each of the four numbers means. `CONFIG` alone shows the current setting.
  `CONFIG A` to `D` recall saved ones.
- **Dates [O]:** a 16-character date (or any note) is kept in the directory entry
  and shown by `DIR`. `DATE"X.BIN"` stamps a file.
- `BACKUP` skips empty tracks, and `BACKUP 0 TO 1,F` formats first. **[O]**
- On cold start it can do a `DOS`, or run `SYS.BAS`. **[O]**

### JDOS (J&M Systems) **[O]**

Came with J&M's disk controller. Adds `AUTO DOS ERL ERR ERROR FLEX RAM RATE RUNM`.
`FLEX` boots the FLEX operating system as `DOS` boots OS-9. `DSKINI 0,2,40` gives
sides and tracks, `RATE` sets the head speed. `DIR` ends with the disk's sides and
tracks. `COPY` and `SAVE` ask before replacing a file. At the prompt, a file name
with a prefix character runs a machine-code program directly (the scan does not
show which character).

### Spectrum DOS 1.0 (Bob Colin, Spectrum Projects, 1984) **[M]**

`DOS ERROR FLEX RUNM PPEEK PPOKE AUTO INVERT NORMAL WAIT LMOVE RATE TRACKS HELP
HDIR HIRES OLD FKEY LCOPY BREAK MEMO FLIP EXIT ECHO`. Has a two-column `DIR`,
function keys, 51 and 64 column text, and looks on **every drive** for a file that
is not on the one named.

### C-DOS (Disto / CRC, 1989)

CoCo 1 and 2, "C-DOS+ 4.0": `COLD DOS DTT TTD FAST SLOW MRUN POUT RAM UNDO CLOCK
RDISK D80`. CoCo 3: `POUT CLOCK DOS MRUN RDISK COCO`. **[ROM, O]** (`D80` and
`RDISK` are in the manual, and differ between versions.)

- `DTT` and `TTD` copy disk to tape and back, all files or chosen ones.
- `MRUN` is `RUNM` by another name. `UNDO` removes C-DOS and leaves plain BASIC.
- `RDISK 12Y`: RAM disk as drive 1, in slot 2, format it. `POUT ON` uses the
  parallel printer port. `CLOCK A$` reads the clock.
- `DOS 1` to `DOS 3` switch to another ROM on the controller.
- Shift-@ starts a full-screen editor.

### MJK-DOS (CoCo Connection, 1989) **[O]**

The most ambitious one, and the closest to what we are planning for `DIR`.

- **`DIR` is sorted, stops every 15 files, and ends with the number of files and
  the used and free space.** `DIR "NAME*.BAS"` filters, `DIR@` keeps disk order,
  `DIRP` prints. `CAT` is the same in two columns (four at 80).
- `COPY "*.BAS" TO 1` and `KILL` ask for each file; `COPY@` and `KILL@` do not ask.
- `TYPE "FILE.TXT"` shows a text file. `HELP` lists the new commands.
- Double-sided 80-track disks as four drives of 360K; drives 4 and 5 are the same
  hardware read as ordinary 35-track disks.
- Error messages in words, dates on files, `CHAIN 100,"PROG"` (run another program
  and keep the variables), `ON ERR GOTO`, `ON BRK GOTO`, program search and
  replace (`FIND REPL SPLIT JOIN`), `OLD`, `SWAP`, `RUNM`, `RAMD`, `SLOT`, `UNDO`.
- A command line of up to 128 characters can run at power-on.

### MyDOS (Hawksoft, 1987) **[O]**

`XRUN` (run machine code), `LCASE`, `MDIR` (a two-column directory where you point
at a program with the mouse to run it), `MOUSE` (an on-screen keyboard), `VOICE`,
`SAY`.

### PBDOS (Peter, now Perette, Barella, 1988) **[M]**

Two layers: an extended BASIC, and a separate "PB Dos Ready" prompt with its own
commands and no quotation marks, much like a PC's. That prompt has `COPY DIR KILL
RENAME ATTRIB LIST PURGE FREE FORMAT DISKCOPY DSKCHECK NAME CONFIG SETDRV HELP
ADDRS` and more. `PURGE` asks file by file. `FREE` draws a map of the disk.
`SETDRV` says which real drive a number means.

### Also in the archive **[ROM]**

Prologica CP400 Disk BASIC (Brazil) and a `fd502ds` image have Disk BASIC 1.1's
words exactly. An image labelled 1.2 was seen but not studied.

## Hard disks

### RGB-DOS and HDB-DOS

RGB-DOS was written by Roger Krupski in 1986 and sold with Ken-Ton's SCSI card.
Cloud-9 licensed it in 2002 as HDB-DOS **[M]**, and it is now open source in the
ToolShed project **[2]**. One program, built for many kinds of storage: SCSI (TC^3,
Ken-Ton, Disto), IDE, DriveWire, the Becker port, CoCo SDC.

**Storage:** the disk is cut into up to **256 virtual floppies**, `DRIVE 0` to
`DRIVE 255`, each a plain 35-track disk of 630 sectors. On 512-byte hardware only
half of each sector is used. OS-9 can share the disk, after an offset. **[M]**

| Command **[M]** | Does |
| --- | --- |
| `DRIVE n` | Default drive, 0 to 255 |
| `DRIVE #n` | Which physical hard disk (or, under DriveWire, which server drive) |
| `DRIVE OFF`, `DRIVE OFF n` | Drives 0 to 3 (or 0 to n) become the real floppies |
| `DRIVE ON` | They go back to the hard disk |
| `DRIVE STOP`, `DRIVE RESTORE` | Park or recalibrate the hard disk |
| `COPY"F.BAS:51" TO 92` | Same name, other drive; asks before overwriting, but not in a program |
| `DIR n` | Adds the disk's name, drive number and free granules |
| `DIR 0 TO 9` | Several directories in a row (RGB-DOS manual) |
| `RENAME DRIVE 51,"GAMES"` | Names a disk (kept on track 17, sector 17) |
| `RUNM"GAME"` | Load and run machine code, with an optional offset |
| `DOS n` | Boots OS-9 from drive n, or else runs its `AUTOEXEC.BAS` |
| `DSKINI`, `BACKUP` | No longer wipe the program; `DSKINI` of a hard disk asks first |

- **`AUTOEXEC.BAS` on drive 0 runs at power-on**; hold Shift to skip it.
- **FlexiKey** (Colin Stearman): right arrow brings back the last line a letter at
  a time, Shift-right all of it, and it can be edited.
- There is a public way in for programs: `$D930` (disk I/O), `$D938` (OS-9 offset),
  and settings at `$0149` to `$0151`.

**OS-9 hard disk systems** (Burke & Burke's CoCo XT, Randsoft's SCSI System,
Glenside IDE) are drivers for OS-9. The Randsoft and Burke & Burke manuals were
skimmed only for BASIC commands; the Randsoft one has none.

## DriveWire

DriveWire is **a protocol, not a DOS**: the CoCo asks a PC for sectors over a
serial line. HDB-DOS, SDC-DOS or NitrOS-9 does the asking. **[M]**

**Speeds:** 57,600 baud on a CoCo 2, 115,200 or more on a CoCo 3. SDC-DOS adds
38,400 for a CoCo 1. Emulators and FPGA machines use the **Becker port** instead, a
byte-wide port with status at `$FF41` and data at `$FF42` **[2]**. A reply later than
250 ms counts as a failure.

| Request | Code | Notes |
| --- | --- | --- |
| Read sector | `$52` | Drive, then 3-byte sector number; 256 bytes and a checksum back |
| Read, extended | `$D2` | Data first, and the CoCo sends the checksum |
| Write sector | `$57` | |
| Retry forms | `$72 $F2 $77` | |
| Time | `$23` | Year, month, day, hour, minute, second |
| Print, flush | `$50 $46` | Printing on the PC |
| Virtual serial | `$43 $63 $C3 $64 $80` and more | Network links and MIDI |
| **Mount by name** | `$01` | Send a name, get a drive number back, 0 if it failed |
| Create by name | `$02` | The same, for a new one |
| Reset | `$FF $FE $F8` | |

- A drive number is one byte, so 0 to 255.
- With HDB-DOS there are two ways to number disks. Normally each server drive is a
  256-floppy hard disk, chosen with `DRIVE #n`. In "HDBDOSMode" each server drive
  is one floppy, so `DRIVE 7` is server drive 7.
- The server's own commands (`dw disk insert 0 path`, `eject`, `show`, `create`)
  run from OS-9 or on the PC. There is no BASIC command for them in HDB-DOS or
  SDC-DOS that I found: the SDC guide says outright that BASIC cannot change which
  image the server has loaded.

**CoCoNet** (Roger Taylor, about 2011) **[M]** is a separate system with its own ROM
and PC server, also used in the MicroSD and USB Drive Paks. `DRIVE` alone lists
what is in each drive; `DRIVE 0,ON` chooses the real floppy. `DOS` runs the first
of several start-up programs it finds. `SAVER 0,"web address","FILE.DAT"` fetches a
file from the PC or the web onto a disk.

**FujiNet** **[M]** speaks DriveWire and uses HDB-DOS unchanged. Disks are chosen in
its own CONFIG program: pick a host, browse it, put images in slots 0 to 3 as
read-only or read-write, then restart. It is very close to our F12 screen.

## CoCo SDC and SDC-DOS

Darren Atkinson's SD-card cartridge, and the nearest relative of the CoCo Zero's
storage. It has two halves:

- **Hardware that acts as a floppy controller** for drives 0 and 1, so games that
  drive the disk directly still work.
- **SDC-DOS**, a patched Disk BASIC 1.1 (version 1.75 is on the October 2025 disk).

| Command **[M]** | Does |
| --- | --- |
| `DRIVE` | Lists all four drives: on or off, image name, disk number |
| `DRIVE 0,"GAMES/ZAX.DSK"` | Mounts an image |
| `DRIVE 0,"GAMES/ZA*"` | Mounts the first match; the extension can be left off |
| `DRIVE 0,"HD.DSK",125` | Floppy 125 inside a hard-disk image |
| `DRIVE 0,"NEW.DSK",NEW` | Creates and mounts. `NEW+`, `NEW++` make one and two sided SDF |
| `DRIVE 0,UNLOAD` | Ejects |
| `DRIVE 2,#0` | DriveWire server disk 0 (0 to 63) |
| `DRIVE 1,OFF` / `ON` | Real floppy / back to the image, which stays mounted |
| `DIR` | Files on the disk in the drive |
| `DIR "GAMES/"`, `DIR "*.DSK"` | Files and folders on the **card**: name, extension, lock, size in K |
| `DIR -` | The card's top folder |
| `DIR = "GAMES"`, `DIR = ".."` | Changes the current folder on the card |
| `EXP` | Starts the SDC Explorer from `SDCEXP.DSK` |
| `DEF DW = n`, `DEF STEP = r` | DriveWire speed, floppy step rate |
| `RUN @2`, `KILL MEM @3`, `WRITE MEM`, `COPY MEM` | Run and program the 8 flash banks |

- **`STARTUP.CFG`** in the card's top folder: `0=NAME.DSK`, `1=NAME.DSK`,
  `D=/FOLDER`. This is our `drives.txt`.
- `AUTOEXEC.BAS` on a mounted disk runs at power-on; Shift skips it.
- **Disk sets:** images in one folder ending 1 to 9 are one set, and a button
  steps to the next when a game asks for disk 2.
- An image already in one drive cannot go in another: `?AO ERROR`. A locked image
  gives `?WP ERROR`.
- Names on the card are 8.3 only. There is no command in SDC-DOS to make a folder
  or delete a file **on the card**, though the hardware can do both.
- Files it creates are dated with the firmware's build date, as it has no clock.

**What programs see [M]:** writing `$43` to `$FF40` turns on command mode, then a
command goes to `$FF48` with parameters and data at `$FF49` to `$FF4B`, and often a
256-byte block of text: `M:path` mount, `N:path` create, `L:path` list a folder,
`D:path` change folder, and others to make a folder, delete, and rename. Sectors
can also be read by number, or streamed in 512-byte blocks for video and sound.

**Image formats:** `.DSK` (plain sectors), JVC and VDK (a header first), and SDF
(whole tracks, for copy-protected disks).

### SDC-2 and SDC-DOS 2

Atkinson's successor to the CoCo SDC. All of this is **[M]**, from the first SDC-2
User Guide (November 2026); the ROM was not available when this was written
(2026-12-30), so nothing here is checked against it.

`DRIVE`, `DIR` and `EXP` work as in the table above. What is new:

| Command | Does |
| --- | --- |
| `RUNP "/CARTS/DAGGORATH.CCC"` | Runs a cartridge image from the card, up to 32K. `,OFF` stops it starting again on reset |
| `RUN @1`, `RUN @0` | Restart with plain Disk BASIC 1.1, or with SDC-DOS |
| `GET$(0)`, `(1)`, `(2)` | The time (24 or 12 hour) or the date, as `20yy-mm-dd` |
| `SET$` with 0, 1 or 2 | Sets them. `FIX+`, `FIX-` and `FIX OFF` correct a clock that drifts |
| `DEF PALETTE = RGB` or `CMP` | The CoCo 3's palette at power-on |

- **A battery-backed clock** (DS1302, CR2032 cell).
- **Names to 39 characters**, not 8.3.
- **No flash banks.** Cartridges and other ROMs come from the card, also at
  power-on by lines in `STARTUP.CFG`: `EB` Extended BASIC, `PK` a cartridge or
  another DOS, `DD` DragonDOS.
- `DRIVE 0,"CH*"` with no extension tries the name alone, then any extension.
- Still a set of drives: the guide shows no BASIC command to make a folder, or to
  delete or copy a file on the card, and none to load a BASIC program from outside
  a `.DSK`.

## The Dragon side

DragonDOS, SuperDOS and DOSPlus share one word list **[ROM]**: `AUTO BACKUP BEEP
BOOT CHAIN COPY CREATE DIR DRIVE DSKINIT FREAD FWRITE ERROR KILL LOAD MERGE PROTECT
WAIT RENAME SAVE SREAD SWRITE VERIFY FROM FLREAD SWAP`. Its disks are not
compatible with the CoCo's. `RUN "X"` works for BASIC and machine code alike, and
files can be read at any position (both from general knowledge, not checked). Cumana DOS is compatible with it, DeltaDOS is
not **[2]**.

**DOSPlus 5.0's SDC and DriveWire commands [M]** are the other way to do what
SDC-DOS does, as separate words:

| DOSPlus | SDC-DOS |
| --- | --- |
| `SDRIVE 1,"FILE"` and `SDRIVE 1,UNLOAD` | `DRIVE 0,"FILE"` and `DRIVE 0,UNLOAD` |
| `SDIR`, `SDIR"PATH/"` | `DIR"PATH/"` |
| `SCHD"PATH"`, `SCHD..`, `SCHD/` | `DIR="PATH"` |
| `SDIR?` (show the full path) | none |
| `SMKDIR"NAME"`, `SKILL"NAME"`, `SREN"A""B"` | none |
| `MOUNT 1,"FILE"` (asks the DriveWire server) | none |

## OS-9 and NitrOS-9

A different operating system: real folders, 29-character names, dates and owners.
It does not use Disk BASIC once booted. `chd`, `makdir`, `deldir`, `dir`, `copy`,
`del` and `rename` are its commands (from general knowledge, not checked here).

## The same job in each system

| Job | Disk BASIC | ADOS-3 family | MJK-DOS | HDB-DOS | SDC-DOS |
| --- | --- | --- | --- | --- | --- |
| Run machine code | `LOADM"X":EXEC` | `RUNM"X"` | `RUNM"X"` | `RUNM"X"` | not in the guide |
| Copy, same name | type it twice | `COPY"X" TO 1` | `COPY"X" TO 1` | `COPY"X" TO 1` | not in the guide |
| Wildcards on files | no | `COPY`, `KILL` (Ext.) | `DIR COPY KILL` | no | on the card only |
| Replace a file | `?AE ERROR` | asks | asks | asks | not in the guide |
| Short directory | no | `CAT` | `CAT` | no | no |
| Sorted directory | no | no | yes | no | no |
| Mount an image | n/a | n/a | n/a | on the server | `DRIVE 0,"X"` |
| Change folder | n/a | n/a | n/a | n/a | `DIR="X"` |
| Show drives | no | `CONFIG` | no | no | `DRIVE` |
| Run at power-on | no | `SYS.BAS` | a command line | `AUTOEXEC.BAS` | `AUTOEXEC.BAS` |
| Repeat last line | no | `/` | Shift-up | FlexiKey | not in the guide |

## What they all fixed

Roughly in order of how many did it:

1. **Load and run machine code in one command.** At least eight systems. `RUNM` is
   the usual name; `MRUN` and `XRUN` are the others.
2. **`COPY` to a drive without repeating the name**, and a question instead of
   `?AE ERROR`.
3. **A `DIR` you can read**: a short form, free space, stopping at each screenful,
   sorting, printing.
4. **`DSKINI` and `BACKUP` that leave the program alone.**
5. **Getting the last line back** to fix a typing mistake.
6. **Something that runs by itself at power-on.**
7. **A way back to plain Disk BASIC** (`DISABLE`, `UNDO`, `ROM`).

## What this suggests for the CoCo Zero

Suggestions, not decisions.

- **`DIR` (PIZERO-359).** MJK-DOS had sorting, a stop at each screenful and totals
  in 1989, and Extended ADOS-3 had dates. Worth adding: `DIR "*.BIN"`.
- **Filling a drive (PIZERO-367)** uses the SDC's spelling, not a new word:
  `DRIVE 1,"BACH.DSK"`, `DRIVE 1,UNLOAD`, and `DRIVE` alone to list all four.
- **`CD` (PIZERO-365).** The same goes for `DIR = "GAMES"`, SDC-DOS's way.
- **`MKDIR`, `RMDIR` (PIZERO-366).** Only DOSPlus has these, so no CoCo habit to
  match.
- **`RUNM` and `RUNP`: not adopted.** `RUN"X"` runs anything, and `RUN"X.BIN"` or
  `RUN"X.CCC"` picks one, so there are no variants of `RUN` to learn.
- **`COPY` and `KILL` (PIZERO-358, 356).** ADOS's letters after a comma (`,A` ask,
  `,R` replace) are the tidiest wildcard options.
- **Accepting SDC-DOS's forms means programs written for it have a chance of
  running here.** Its hardware interface is a separate, larger job: software that
  needs it, such as NitrOS-9 images made for the SDC, does not run on ours.
- **DriveWire (PIZERO-76)** needs only the read, write and time requests to be
  useful. Its mount-by-name request is what a `DRIVE 1,"NAME"` for a server would use.

## Not covered

- Read only in part: the JDOS manual, the hard disk manuals, Stearman's articles.
- Not read: Glenside IDE, FLEX, SDOS, SOS, Colorkit.
- The "not in the guide" cells above: SDC-DOS may do these, but its guide does not
  say and the ROM was not run.

## Sources

- Color Computer Archive, <https://colorcomputerarchive.com/repo/>: ROM images, and
  the manuals for ADOS, ADOS-3, Extended ADOS-3, JDOS 1.11, C-DOS, Spectrum DOS,
  MJK-DOS, MyDOS, PBDOS, RGB-DOS, HDB-DOS, DOSPlus Extender, MicroSD Drive Pak.
- CoCo SDC User Guide v4, and the SDC setup disk and change list of October 6, 2025.
- DriveWire specification, <https://github.com/DrPitre/DriveWire>, and Using
  DriveWire, <https://sourceforge.net/p/drivewireserver/wiki/Using_DriveWire/>.
- FujiNet for the CoCo, <https://fujinetwifi.github.io/fujinet-docs/>.
- SDC-2 User Guide, November 2026, linked from <https://cocosdc.blogspot.com/>.
- CoCopedia, <https://www.cocopedia.com/wiki/>: ADOS, HDBDOS, RGBDOS, CoCoSDC.
