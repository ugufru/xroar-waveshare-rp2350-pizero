# Working with files from BASIC

The CoCo Zero's own commands, and what Disk BASIC's do on the card. How it works
underneath, and what that means for old software, is in
[`virtual-disks.md`](virtual-disks.md).

    CD"/COCO/BASIC"           go to a folder on the card
    DIR                       see what is there
    RUN"ZAXXON"               run something, whatever kind of program it is
    SAVE"MY FIRST PROGRAM"    an ordinary file on the card
    EDIT"NOTES"               write some notes

They work typed or in a program, on every machine type except the stock `coco2` and
`coco3`, which leave BASIC as Tandy made it. `basic_commands` in
[`SETTINGS.md`](../SETTINGS.md) turns them on or off, for one game too. They need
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
  in a folder. `DIR`, `KILL` and `COPY` take them all.
- **`GAME/BAS` still means `GAME.BAS`**, as in old listings, unless there is a folder
  `GAME` with a file `BAS` in it.
- **`:1` on the end means drive 1**, as always: `LOAD"GAME:1"`.

## The commands

| Command | In a folder | Inside a `.DSK` |
|---|---|---|
| `DIR`, `DIR"*.BIN"`, `DIR"/COCO/BIN"`, `DIR 1` | Folders first, then files by name, with type and size. Stops at each screenful when typed; BREAK ends it | The same, and how much is free |
| `RUN"X"` | `X.BAS`; or else `X.BIN`, like `LOADM"X":EXEC`; or else `X.DSK`: goes into it and runs its first program | `X.BAS`, or else `X.BIN` |
| `RUNM"X"` | Straight to `X.BIN` | The same |
| `LOAD` `MERGE` `LOADM` | Files of any size | As on a floppy |
| `SAVE` `SAVEM` | An ordinary file. One it replaces goes to the trash | As on a floppy: the old one is gone |
| `OPEN"I"` `OPEN"O"`, with `PRINT#` `INPUT#` and so on | Ordinary files of any size | As on a floppy |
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
  `machine = coco3`. Starting it from F12 or F9 does.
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
