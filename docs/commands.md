# Working with files from BASIC

The CoCo Zero's own commands, and what Disk BASIC's do on the card. How it works
underneath, and what that means for old software, is in
[`virtual-disks.md`](virtual-disks.md).

    CD"/COCO/BASIC"           go to a folder on the card
    DIR                       see what is there
    RUN"ZAXXON"               run something, whatever kind of program it is
    SAVE"MY FIRST PROGRAM"    an ordinary file on the card
    EDIT"NOTES"               write some notes

They work typed or in a program, on the `cocozero` and `coco2+` machines. The stock
`coco2` and `coco3` leave BASIC as Tandy made it, so there `DRIVE` alone or `CD` is a syntax
error, also after rebooting into a disk whose own settings file asks for one of them.
`basic_commands` in [`SETTINGS.md`](../SETTINGS.md) turns them on or off, for one game too. They need
Disk BASIC 1.1 (`disk11.rom`).

## Where you are

You are always in one place: a folder, or the inside of a disk image (`.DSK`). It is
simply what is in the current drive, normally drive 0.

| | |
|---|---|
| `CD` | Say where you are |
| `CD"GAMES"` | Go into a folder |
| `CD"BACH.DSK"` | Go into a disk, the same way |
| `CD".."` | Go up, or out of the disk |
| `CD"/COCO/DSK"` | Go straight there; a leading `/` is the top of the card |

`CD` lasts until power-off. The drives picked in **F12** are the ones that come back.

## Names

- **In a folder, names can be long**, with spaces: `LOAD"ZAXXON REMIX"`. Capitals do not
  matter. Inside a `.DSK` they are the floppy's: 8 letters and an extension of 3.
- **A name can be a path**: `LOAD"GAMES/ZAXXON"`, `DIR"/COCO/BIN"`.
- **The extension can be left off** where Disk BASIC lets you: `BAS` for `LOAD`, `SAVE`
  and `RUN`, `BIN` for `LOADM` and `SAVEM`, `DAT` for `OPEN`, `TXT` for `EDIT`. `KILL`,
  `RENAME` and `COPY` need the whole name, as `DIR` shows it.
- **`*` and `?` stand for other letters.** `LOAD`, `LOADM` and `RUN` take the first match
  in a folder, and `RUN` inside a `.DSK` too. `DIR`, `KILL` and `COPY` take them all.
- **`GAME/BAS` still means `GAME.BAS`**, as in old listings, unless there is a folder
  `GAME` with a file `BAS` in it.
- **`:1` on the end means drive 1**, as always: `LOAD"GAME:1"`.

## Tab finishes a name

Type the start of a name and press **Tab**, and the rest is typed for you:
`LOADM"ZA` becomes `LOADM"ZAXXON.BIN`. Press Tab again for the next match; after
the last it starts again from the first.

- What you are offered suits the command: programs for `LOAD`, machine code for
  `LOADM`, both plus disks and cartridges for `RUN`, folders and disks for `CD`
  and `DRIVE 1,"`, text files for `EDIT`. Folders come after those. If nothing
  suits and there is no folder, `LOAD`, `LOADM`, `RUN`, `SAVE` and `EDIT` offer
  any file that matches.
- A folder is typed with its `/`. Keep typing, or, if it was the only match,
  press Tab again to go through what is in it.
- It works in a folder or a disk, and after a drive number: `LOADM"1:ZA`.
- Only at the `OK` prompt, after an open quote. In a program, a game or an
  `INPUT`, Tab does nothing.

## The commands

| Command | In a folder | Inside a `.DSK` |
|---|---|---|
| `DIR`, `DIR"*.BIN"`, `DIR"/COCO/BIN"`, `DIR 1` | Folders first, then files by name, with type and size. Stops at each screenful when typed; BREAK ends it | The same, and how much is free |
| `RUN"X"` | `X.BAS`; or else `X.BIN`, like `LOADM"X":EXEC`; or else `X.DSK`: goes into it and runs its first program; or else a cartridge, `X.CCC` or `X.ROM`, here or in `/coco/cart` | `X.BAS`, or else `X.BIN`, or else a cartridge in `/coco/cart` |
| `DRIVE 1,"X"` `DRIVE 1,UNLOAD` `DRIVE` | Fill a drive, empty it, list all four: see below | The same |
| `LOAD` `MERGE` `LOADM` | Files of any size | As on a floppy |
| `SAVE` `SAVEM` | An ordinary file. One it replaces goes to the trash | As on a floppy: the old one is gone |
| `SAVE` | Saves again to the program file last loaded or saved, and says which: see below | The same |
| `OPEN"I"` `OPEN"O"`, with `PRINT#` `INPUT#` and so on | Ordinary files of any size, up to 15 open at once (`FILES 15` first) | As on a floppy |
| `OPEN"A",#1,"LOG"` | Adds to the end of a file, or starts one. Ours: Disk BASIC has no such mode | `?FM ERROR` |
| `KILL"X.BAS"` | To the trash. `KILL"*.BAK"` says how many and asks first | Gone at once; no `*` |
| `RENAME"A.BAS" TO "B.BAS"` | Renames, and moves: `TO "GAMES"` puts it in that folder. Folders too | Renames |
| `COPY"A.BAS" TO "B.BAS"` | A second one. `TO "GAMES"` or `TO 1` keeps the name. `COPY"*" TO "GAMES"` says how many and asks first | The same |
| `MKDIR"GAMES"` `RMDIR"GAMES"` | Make a folder; remove an empty one. If it is not empty, `RMDIR` says what is in it | A disk has no folders |
| `INFO"X"` | What X is, its exact size, the date it changed, and where a machine-code program loads and starts. For a folder, how many files; for a `.DSK`, its files and room | The same, but files on a disk have no date |
| `INFO` | The machine: firmware, board ID, chip, SD card, USB devices, clock | The same |
| `EDIT"NOTES"` | The text editor: **Ctrl-S** saves, **ESC** goes back to BASIC. Up to 4K. A new name starts a new file. `EDIT 10` is still BASIC's | The same; only to look if the disk is locked or a file is open on it |
| `RESTART` | Reboot now, with the drives as they are: **Ctrl-Esc** without the question | The same |

**`COPY` goes in and out of disks.** Either side can be a folder or a `.DSK`. To get
everything off an old disk:

    CD"/COCO/DSK/OLD.DSK"
    COPY"*" TO "/COCO/BASIC"

The folder has to exist first. A name that is taken stops it with `?AE ERROR`; what it had
copied by then stays.

**In a program**, `KILL` and `COPY` with `*` do not ask, and `DIR` does not stop.

## RUN

One `RUN` starts anything. It takes the first it finds: BASIC, machine code, a disk, a
cartridge. To pick one when several share a name, give the extension: `RUN"X.BIN"`,
`RUN"X.CCC"`. Machine code takes `LOADM`'s offset: `RUN"X.BIN",&H1000`. A cartridge
restarts the CoCo, as **F10** does, so the program in memory is lost.

## SAVE by itself

    LOAD"ZAXXON"
    (change something)
    SAVE                      SAVING /COCO/BASIC/ZAXXON.BAS

- `LOAD`, `RUN"X"` and `SAVE"X"` set the name. `MERGE`, machine code and data files do not.
- It is the same file wherever you have gone since. If it is in a `.DSK`, that disk has to be
  in a drive, and the message names both: `SAVING HI.BAS IN /COCO/DSK/WORK.DSK`.
- A program that was saved as text (`,A`) is saved as text again.
- `NEW`, `CLOAD`, a restart, and a `LOAD` that stopped part way forget the name, so that a new
  program cannot replace the old one. `SAVE` then says `NO NAME YET`.
- After `RENAME` or `KILL`, `SAVE` still uses the old name, and makes that file again.
- In a program it saves without a message, and with no name gives `?FN ERROR`.

## The other drives

`CD` is the everyday way into a disk. The drives are for software that wants
something in a particular one, such as a game's second disk or a program that keeps
its data in drive 1. The spelling is the CoCo SDC's.

    DRIVE 1,"BACH"            put BACH.DSK in drive 1
    DRIVE 1,"/COCO/BASIC"     or a folder
    DRIVE 1,UNLOAD            empty it
    DRIVE                     what is in all four
    DRIVE 1                   as always: use drive 1 from now on

The name is looked for where you are, or in the folder the disk you are in is in, and
then in `/coco/dsk`. `*` and `?` work. Like `CD`, it lasts until power-off, so a program
cannot change what you picked in **F12**. It is refused with `?AO ERROR` while a file is
open on that drive, or when another drive has the disk.

## The trash

In a folder, `KILL` and saving over a file move the old one to `/coco/trash`. If the name
is taken there it becomes `NAME (2).BAS`, and so on. (`EDIT` does not keep the old text.)

    DIR"/COCO/TRASH"                         see what is there
    RENAME"/COCO/TRASH/X.BAS" TO "/COCO"     get one back
    KILL"/COCO/TRASH/*"                      delete them all for good

Nothing empties it by itself.

## Errors

| Error | Usually means |
|---|---|
| `?NE` | No such file, or no such folder |
| `?AE` | That name is taken: `COPY`, `RENAME` and `MKDIR` never write over anything |
| `?AO` | In use: a file is open, or a drive holds that disk or folder |
| `?FM` | The wrong kind of file for that command. Also `OPEN"A"` inside a `.DSK` |
| `?WP` | Locked: in a folder locked with **W** in **F12**, or a read-only file. Also `OPEN"D"` in a folder, which cannot be done yet |
| `?FN` | A name that cannot be used there, such as a long one going into a `.DSK` |
| `?DF` | No room on the disk or card |
| `?IO` | Nothing in that drive, or the card could not be read |

## Not yet

- **Record files (`OPEN"D"`, `GET`, `PUT`) in a folder** (PIZERO-355). Use a `.DSK`.
- **BASIC programs saved as text on a Mac or PC** may not `LOAD`: BASIC wants CR at the end
  of each line, and they write LF (PIZERO-377). The editor's own files are fine.
- **BREAK does not stop a `COPY`** (PIZERO-381).
- **A game started with `RUN` does not get its own settings file**, such as one that says
  `machine = coco3`. Starting it from F12 or F9 does, and so does a cartridge.
- **A program that uses the new commands** needs a CoCo Zero. On a real CoCo they give
  `?SN ERROR`.

## More about INFO

`INFO` by itself is longer than a CoCo 2 screen, so it waits for a key at each
screenful; **BREAK** stops it. In a program it does not wait.

- **`BOARD`** is the chip's own factory ID, different on every CoCo Zero. The F1
  page calls it `SERIAL`. The SD card's `SERIAL` is the card's own.
- **`SPEED`** is how many frames the last second had (60 is right) and how much of
  the time allowed the slowest one took. **`LATE`** counts frames that took too
  long, and **`FREEZES`** the times the board had to restart itself. A few late
  frames are normal: starting a program or changing disks can cause one.
- **Dates on files the CoCo Zero saved are approximate.** The board has no
  battery clock: at power-on it carries on from the newest file on the card.
- **`FREE`** on the card is the count the card itself keeps. It is left out when
  the card has none, because counting would take several seconds.

`INFO""` is the folder or disk you are in, and `INFO":1"` what is in drive 1.
Without an extension, `INFO"X"` looks for `X.BAS`, `X.BIN`, `X.DSK` and `X.TXT`.
