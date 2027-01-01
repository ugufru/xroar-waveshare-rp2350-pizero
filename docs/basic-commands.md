# Intercepting BASIC commands

How to take over one of BASIC's commands, or add one, from the emulator, without
changing a ROM. A working reference: add what you learn, and say how you know.

**Status, 2026-12-30:** in the product build and run on the board as both
machines: RESTART, DIR, CD, EDIT, KILL, RENAME, COPY, MKDIR, RMDIR, INFO and RUN
(`basic_commands` in settings.txt turns them off).
What the commands do is in [`commands.md`](commands.md); the whole picture,
with what is and is not intercepted, is in [`virtual-disks.md`](virtual-disks.md).
Host tests with the real `coco3.rom` and `disk11.rom`: `test_basic_commands`,
`test_dir_command`, `test_cd_command` and `test_folder_files` in
`test/test_coco3_boot`. Marks below: **[T]** a test checks it, **[R]** read in
the ROM or our code, **[?]** not tried.

## The method

Every BASIC statement passes through one address, **`$ADC6`**: at the prompt, in
a program, after a colon, after THEN and ELSE **[T]**. Stop the CPU there and:

1. Read the text pointer at `$A6`. It points at the statement as BASIC stored it.
2. Compare it with our list of words. No match: do nothing, the ROM carries on.
3. Match: move `$A6` past the word, do the work in C.
4. Return as the ROM would: pull the return address off S into PC, with `$A6` at
   the end of the statement (a 0 byte or a colon). Anything else there gives
   `?SN ERROR` **[T]**, which is what a mistyped command should do.

That is all. No command tables, no RAM used, no new tokens.

One address does for both machines: BASIC 1.2 and the CoCo 3 have the same bytes
from `$A1CB` to `$BFF1` **[R]**. RESTART ran on both on the board.

## What to match

- **Our own words are stored as plain letters**: `MKDIR"N"` is the bytes
  `MKDIR"N"`, even though DIR is a BASIC word **[T]**. They LIST correctly, and
  a saved program holds nothing odd.
- **BASIC's words are one byte, a token**: DIR is `$CE`. Match that to take over
  the original **[T]**. Disk BASIC's are `$CE` (DIR) to `$E1`, in the order of
  its list at `$C192`: DIR, DRIVE, FIELD, FILES, KILL, LOAD, LSET, MERGE, RENAME,
  RSET, SAVE, WRITE, VERIFY, UNLOAD, DSKINI, BACKUP, COPY, DSKI$, DSKO$, DOS.
  What other disk systems added is in [`disk-systems.md`](disk-systems.md).
- **Tell a command from a variable.** `CD=5` and `CD$="V"` are ordinary BASIC and
  must keep working **[T]**. Take a word of ours only if what follows is a quote,
  the end of the statement, or a space that is not followed by `=` or `(`.
- **Spaces are kept** in the text, so skip them after the word.

## Using the ROM from inside a command

To run a ROM routine: push `$ADC5` as its return address, set PC, and let the CPU
go. `$ADC5` is the second byte of an instruction, so it is never run otherwise:
when PC gets there, our routine has returned, and we go on with the next step.
A command is therefore a small list of steps, not one C function **[T]**.

| Routine | Does |
| --- | --- |
| `$8748` | evaluates a string (`"X"`, `A$+"Y"`): X = address, B = length **[T]** |
| `$B70B` | evaluates a number 0 to 255 into B **[T]** |
| `$B26D` | steps over a comma, or `?SN ERROR` **[T]** |
| `$A282` | prints A on the current device; 13 ends a line **[T]** |
| `$AC46` | raises an error, B = its number * 2: `$02` SN, `$34` NE **[T]** |

Print through `$A282`, not into screen memory, or the CoCo 3's 40 and 80 columns
and printer output go wrong **[R]**.

## Caveats

- **A ROM routine may never come back.** `CD 5` raises `?TM ERROR` inside the
  ROM. Forget any unfinished command whenever a new statement starts **[T]**.
- **Copy the string at once.** It can move when BASIC tidies its memory **[R]**.
- **Do not take an early return for the end of a line**: only `$A6` says where
  the statement ends.
- **BASIC's words cannot begin a variable name.** `DIRX=3` is an error, on a real
  CoCo too, but `XDIR=3` is fine **[T]**: only the start of a name is checked.
  This is why our words must not go into BASIC's own tables: CD would then break
  every variable starting with CD.
- **Other machines.** A program using our words gives `?SN ERROR` on a real CoCo
  **[T]**.
- **Only with BASIC there.** A game may have its own code at `$ADC6`. `guest_landed`
  checks for the ROM's bytes (`27 78 4D`) as the 6809 would read them, so with
  something else mapped in nothing happens **[R]**.
- **Time.** The CoCo stands still while C code runs; the audio ring holds about
  90 ms. Split long work into steps, as DIR, KILL and COPY do **[T]**.
- **Functions are not statements.** `X=FREE(0)` does not pass `$ADC6` with FREE
  at the front. Functions go through `$B2C9` instead **[R]**, not tried **[?]**.
- **Lower case** letters are not matched **[?]**.

## Cost on the board

The core checks only when a jump, call or return lands (`landed()` in
`lib/xroar_core/src/mc6809/mc6809.c`, built with `-DCPU_TRAPS`, PIZERO-349): one
test of a bit for the 2 KB block it landed in, and the handler is called only
for a marked block. In the host's run of Disk BASIC's file commands, 0.9% of
instructions were such landings **[T]**.

Measured on the board, 2026-12-30, `cpu=` in the `[run]` line, mean
microseconds of a 16,667 us frame, looking for one word (RESTART):

| | Without | With |
|---|---|---|
| CoCo 2, at the prompt | 5600 | 5545 |
| CoCo 2, a BASIC loop of GOSUBs | 5599 | 5662 |
| CoCo 3, at the prompt | 7067 | 7080 |
| CoCo 3, the same loop | 7326 | 7420 |

At most 0.1 ms a frame, and that is BASIC at its busiest. More words will add to
the loop's figure. A CoCo 3
machine-code game (101 Ants) took 0.1 ms more as well: about 12.15 against
12.25 ms, at 60 fps.

**What it cannot see: code that runs on into an address without a jump.**
`$ADC6` is only ever jumped to, and all 59 arrivals were caught **[T]**. Six
of Disk BASIC's file addresses are run into; `decb-file-routines.md` lists them,
with the address to use instead for five.

On the board, `guest_landed` in `lib/coco_machine/src/coco_machine.cpp` checks
that the ROM's own bytes are at `$ADC6`, and `basic_word_match`
(`basic_words.h`) looks for our words. The host test uses the same matcher.

## Command or routine?

Trap the **command** here when the whole thing is ours: DIR, CD, MKDIR, RMDIR,
DRIVE with a name, RUN, and KILL, RENAME and COPY in a folder. Trap the **routines underneath**
when BASIC still does most of the work: LOAD, SAVE, OPEN and PRINT# share four of
them, and the name parser, in `docs/decb-file-routines.md`. Which commands go which
way, and why, is in [`directory-drives-proposal.md`](directory-drives-proposal.md).

## DIR (PIZERO-359)

The first command with arguments and ROM calls on the board. `src/dir_command.h` is
the command, `basic_landed` and `struct basic_commands` (`basic_words.h`) run any
command a step at a time, and `coco_boot.cpp` (`coco_boot_dir_src`) reads the card.
What it taught us:

- **Take any argument with `$B156`**, then look at `$06`: not zero is a string, and
  `$B654` gives X and B; zero is a number, and `$B70E` gives B **[T]**.
- **Wait for a key with `$A171`** and check for BREAK with `$A549`, which does not
  come back if BREAK is down **[T]**. `$68` is `$FF` at the prompt **[T]**.
- **Spread card work out.** Opening a few files in one frame took 33 ms. Call the
  ROM's delay, `$A7D3` with X (8 cycles each), between them: 60 fps on the board,
  with a late frame or two as a listing opens.
- **Keep memory on the heap and give it back in `cancel`**: BREAK, an error or a
  reset can end a command at any ROM call **[T]**.

## CD (PIZERO-365, 372)

`src/text_command.h` runs any command that takes one optional string, so MKDIR and
RMDIR can use it. `coco_boot_cd` puts the folder or disk in the current drive.

- **Never move a drive with files open on it.** Disk BASIC would write one disk's
  FAT to another. Its count of open files is the first byte of its copy of the
  drive's FAT, at `$0800` + 74 for each drive **[T]**.
- **Any BASIC error closes the files first**, which can write to the disk and take a
  second or more before the message shows **[T]**.
- **The pretend floppy of a folder is built when Disk BASIC first asks for it**, not
  by CD: it opens every file.

## KILL (PIZERO-356), and giving a command back to the ROM

- **Which of us a command is for can depend on its argument**, which is only
  known once it is evaluated. `basic_to_rom` then hands the whole statement
  back: the text pointer goes to the character before it, `$ADC6` goes on the
  stack as a return address, and the CPU goes to CHRGET at `$9F`, so A and the
  flags are as the ROM expects **[T]**. That lands on our own check once more, so
  `start` has to let the next statement by. The argument is evaluated twice.
- **A question** (`TXTC_ASK`) waits at `$A171`; anything but Y is no, BREAK
  included. Ask only at the prompt (`txtc_typed`), never in a program **[T]**.
- **Long work is done in parts** (`TXTC_MORE`): one file, then the ROM's delay, so
  the picture and sound go on.

## RUN (PIZERO-369)

`src/run_command.h` only decides; the ROM does the loading.

- **One look at the card a frame** (PIZERO-408). Finding a path costs about 5 ms on
  the board whether it is there or not, and more in a big folder. RUN needs three to
  a dozen, and the sound lost to a long frame is not made up. So RUN starts again
  from the top each frame, with the answers it already has kept in a list
  (`struct run`), and makes one new look. The file it looked into stays open
  (`coco_boot_keep`) for LOADM or the ROM's RUN. Starting gmplay went from one frame
  of 44 ms to none over 15.1; a name that is nowhere still costs a few late frames,
  up to 19 ms, without a gap in the sound. RUN of a `.DSK` still has a gap:
  putting it in the drive and reading its directory are one step (PIZERO-416).

- **Entering a ROM command part way in.** `basic_loadm_exec` puts the text pointer
  at the name, pushes `$A545` (EXEC's `JMP [$9D]`) as the return address, and goes
  to `$CFC3`, LOADM after its `M` **[T]**. No step of ours waits for it, so a
  program that starts itself while loading leaves nothing behind. `$CFC3` is Disk
  BASIC 1.1's; `run_rom_ok` checks the bytes and otherwise RUN is the ROM's.
- **A new line for BASIC** (`TXTC_LINE`): write tokens to the line buffer at
  `$02DC`, three zeros after them, and go through `basic_to_rom`. The three zeros
  end the line and the program, so it is only for a command that does not return
  to the old line **[T]**.
- **A pattern in a disk (PIZERO-387).** The ROM takes none, so `run_disk_wild` finds the
  name and gives BASIC a new line with it, `TXTC_LINE`. In a program that line would lose
  the rest of the program, so machine code found by a pattern inside a disk gives
  `?FN ERROR` there; `RUN"NAME"` in full works **[T]**.
- **A cartridge** goes through `overlay_launch_request`, as F10 does; BASIC is held until
  the restart.

## SAVE by itself (PIZERO-389)

`src/save_command.h`; the name is kept by `decb_steps.h` (`struct decbs_last`).

- **Which file.** At the open trap, `$C492`, the return address on the stack tells who is
  opening: `$CA6E` LOAD or RUN (or MERGE, which has set `$095E`), `$CA14` SAVE, `$CA00`
  SAVE as text **[T]**. The name counts when the file closes, not before, so one that was
  not found changes nothing. A load that stopped early is told by `$095D` not back at 0
  (tokens) or by no end of file at 23,X (text) **[T]**.
- **Entering SAVE part way in** (`TXTC_JUMP`). `$C9E8` is SAVE just after its name is
  parsed, `$C9FE` the same for text, with `$0957` 0 and `$0958` `$FF`. The text pointer is
  at the end of the statement, so the rest of the line runs **[T]**.

## DRIVE (PIZERO-367)

`src/drive_command.h`. `drive_is_ours` looks ahead for a comma outside quotes and
brackets: with none, `DRIVE 1` is given to the ROM untouched **[T]**. The number is
evaluated before the comma is stepped over (`struct txtc`'s `drive`). `UNLOAD` is a
token, `$DB`.

## MKDIR and RMDIR (PIZERO-366)

`src/folder_command.h`. **A message or an error?** At the prompt a refusal can
explain itself in words, but a program would run on past it. `folder_say` prints
the words when typed, and in a program gives an error as well **[T]**.

## INFO (PIZERO-385)

`src/info_command.h`; the board's own lines are `info_machine` in `src/main.cpp`.
It makes its whole text first, then shows it a line at a time with two answers
any command can use: `TXTC_PRINT` (print this and call me again) and `TXTC_KEY`
(wait for a key, then rub the prompt out) **[T]**. Finding where a machine-code
file loads means stepping through all its parts, so that is done a few at a time.
A disk that is in a drive is already open for writing and cannot be opened again,
so its directory is read through the drive.

## RENAME and COPY (PIZERO-357, 358)

`src/copy_command.h`, with the card behind `struct copy_env`.

- **A second argument after TO** (`two` in `struct txtc`): the token is `$A5`. The
  first string is copied out before the second is evaluated. It may be a number,
  a drive; `$06` says which it was **[T]**.
- **Plain names with a disk on both sides go back to the ROM**, wildcards and
  `TO 0` excepted. The ROM's COPY uses BASIC's free memory; ours does not.
- **A copy into a disk** writes its data to free granules, then the FAT, then the
  directory entry (`rsdos_plan_file`, `rsdos_commit_file`). It is refused with
  `?AO ERROR` while a file is open on that disk, because Disk BASIC then has its
  own copy of the FAT. With none open it reads the FAT again **[T]**.

## EDIT (PIZERO-378)

- **A ROM command can be shared by what follows it.** `EDIT 10` is Extended
  BASIC's; `txtc_edit_is_ours` takes `EDIT` followed by anything but a digit, a
  dot or nothing, and `start` returns `BASIC_LEAVE` for the rest **[T]**.
- **A command that opens a screen of ours** asks `loop()` to do it before the
  next frame, and calls the ROM's delay for over a frame meanwhile. The machine
  is paused by then, so the next statement runs when the screen closes **[T]**.

- **Writing to a disk image behind Disk BASIC's back is safe only with no file
  open on that drive** (`$0800` + 74 for each drive is 0). It then reads the FAT
  from the disk again at the next command (`$C79D`) **[T]**.

## Tab (PIZERO-370)

`src/tab_complete.h`. Not a command: it steps in at the ROM's keyboard poll,
`$A1CB`, which BASIC calls over and over while it waits for a key. The CPU stops
there only from the press of Tab until the line is read, and while characters are
being given (`coco_machine_want_keys`), so it costs nothing the rest of the time.

- **Is it the prompt?** The stack says. The line input routine `$A390` is waiting
  with `$A39D` as its return address, and above that `$AC7F`, the prompt's own
  call. `INPUT` has another address there. `CURLIN` (`$68`) does not tell: it
  holds 0, not `$FF`, until a first line has been entered.
- **The line.** `$A1B1` has pushed B, the length plus 1, and X, its end. X must be
  `$02DC` + B, so a wrong reading shows itself. True at 32, 40 and 80 columns.
- **Typing.** Each poll returns one character with Z clear, as if a key were down.
  BASIC prints it, so the screen is right. A later match is backspaces first.
- **The folder** is read by `DIR`'s own reader, in what is left of each frame. A
  key typed meanwhile wins: the line is compared before the first character.

Over the serial port, Ctrl-I is Tab.

## Commands that are not about disks

| Command | Does | State |
| --- | --- | --- |
| `RESTART` | Reboots the CoCo at once, with the drives as they are: Ctrl-Esc without the question (PIZERO-374) | The word is recognised **[T]**; it reboots on the board, from the prompt and from a program |
