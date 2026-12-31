# The Zero port: a way for programs to use the CoCo Zero directly

**Status: proposal, 2026-12-30, for discussion. Nothing here is built.** Tracked as PIZERO-72.

## Why

A program written for the CoCo Zero should be able to ask "is this a CoCo Zero, and what can it
do?", and then use the SD card by file name. Today it cannot. Our file commands belong to BASIC,
so a program that has taken over the machine is left with the floppy controller, and a floppy's
limits: four drives, 156K each, 72 files, 8.3 names.

It serves the second of two goals, and leaves the first alone:

1. **Old software runs as it always did.** The floppy controller stays, for that.
2. **New software written for the CoCo Zero is faster and leaner**, and can still carry a
   fallback for real hardware if its author wants one.

## The test case: gmplay

`gmplay` (in the `coco-gm-synth` project) plays MIDI files through the Symphony-12. BASIC is gone
by the time it runs, so it has its own floppy code.

| | Today | With the Zero port |
| --- | --- | --- |
| Finding songs | Reads the directory of drives 0 to 3, sector by sector | Asks for `*.MID` in its folder |
| The Bach set | Four disk images. In one folder it finds 4 songs | One folder, every song |
| Loading a song | A sector at a time into a buffer, then copied through an 8K window into spare memory | One request: "put this file at `$60000`" |
| While it loads | The 6809 is busy, and halted for each sector | The 6809 is free; the screen keeps moving |
| Names | 8.3 | Long |
| Code | About 1.1K of floppy code and 335 bytes of buffers | A few short routines; the floppy code only if it wants the fallback |

It keeps its own limit of 128 songs. Changing `gmplay` is that project's work, not this one's.

## Is it there?

Four addresses, `$FF64` to `$FF67`:

| Address | Read | Write |
| --- | --- | --- |
| `$FF64` | Status: `$80` while a transfer runs, plus the last command's result, `0` if accepted | A command: starts it |
| `$FF65` | The answer to a quick question, one byte | Nothing |
| `$FF66`-`$FF67` | Always the letters `ZR` | The address of the request, for commands that need one |

```
        LDD     $FF66
        CMPD    #$5A52          ; "ZR"
        BNE     NOTZERO
```

Looking only reads, so it is meant to be safe on a real CoCo. It is off on the stock `coco2` and
`coco3`, which stay as Tandy made them, and on for `coco2+` and `cocozero`.

## Commands

One byte, written to `$FF64`. **Below `$80` a command asks something and changes nothing. From
`$80` up it does something.** So a program, or a person debugging one, can try everything below
`$80` safely.

| Range | For | Answer |
| --- | --- | --- |
| `$01`-`$3F` | A quick question | One byte, in `$FF65`. No request needed |
| `$40`-`$7F` | A question with a longer answer | In the program's buffer |
| `$80`-`$8F` | The machine and the port | |
| `$90`-`$9F` | Files | |
| `$A0`-`$AF` | Sound devices of our own | |
| `$B0`-`$EF` | Free | |
| `$F0`-`$FF` | Experiments. Never in a released program | |

### Implementation chart

As in a MIDI manual: every command, whether it needs a request (the pointer in `$FF66`), when it
finishes, and whether this firmware has it. **At once** means it has finished by the 6809's next
instruction. **Later** means it runs while the program carries on. Nothing is built yet, so the
last column is the planned step, from the order of work below.

| No. | Command | Request | Finishes | Does or answers | Step |
| --- | --- | --- | --- | --- | --- |
| `$01` | `VERSION` | No | At once | The interface's version | 3 |
| `$10` | `MACHINE` | No | At once | 0 `coco2`, 1 `coco2+`, 2 `coco3`, 3 `cocozero` | 3 |
| `$11` | `RAM` | No | At once | The CoCo's memory, in 16K blocks | 3 |
| `$20` | `HAS_FILES` | No | At once | Bits: read, write, folders, inside a `.DSK` | 3 |
| `$21` | `HAS_SOUND` | No | At once | Bits: SN76489, CoCo PSG, Symphony-12, Orchestra-90, SID | 3 |
| `$22` | `HAS_MIDI` | No | At once | Bits: the Pak is on, something is connected | 3 |
| `$23` | `HAS_CLOCK` | No | At once | Bits: the date and time are set | 3 |
| `$30` | `TEMPERATURE` | No | At once | The chip's, in C | 3 |
| `$31` | `SPEED` | No | At once | Percent of full speed over the last second | 3 |
| `$32` | `LATE` | No | At once | Late frames in the last second | 3 |
| `$40` | `CHART` | Yes | At once | This chart: 32 bytes, a bit for each command this firmware has | 3 |
| `$41` | `PROFILE` | Yes | At once | The answers to `$00` to `$3F` together, 64 bytes | 3 |
| `$42` | `REPORT` | Yes | Later | The text `INFO` prints: firmware, board, chip, card, memory | 3 |
| `$43` | `TIME` | Yes | At once | The date and time | 3 |
| `$80` | `STOP` | No | At once | Abandons a transfer | 3 |
| `$81` | `CLOSEALL` | No | At once | Closes every file. One being written is forgotten, the old one kept | 6 |
| `$82` | `RESTART` | Yes | At once | A cold start. It needs a request so that a stray store cannot do it. Can be switched off | 6 |
| `$83` | `LOG` | Yes | At once | Adds a line of text to the board's log | 3 |
| `$90` | `LOAD` | Yes | Later | A whole file into memory, by name | 3 |
| `$91` | `SAVE` | Yes | Later | Memory to a whole file, by name | 6 |
| `$92` | `LIST` | Yes | Later | The next names matching a pattern, with size, date and whether each is a folder | 3 |
| `$93` | `STAT` | Yes | Later | One file's size and date | 3 |
| `$94` | `OPEN` | Yes | Later | Opens a file | 6 |
| `$95` | `READ` | Yes | Later | Part of an open file | 6 |
| `$96` | `WRITE` | Yes | Later | Part of an open file | 6 |
| `$97` | `CLOSE` | Yes | Later | A new file gets its name now | 6 |
| `$98` | `CHDIR` | Yes | Later | As `CD` | 6 |
| `$99` | `MKDIR` | Yes | Later | As `MKDIR` | 6 |
| `$9A` | `RMDIR` | Yes | Later | As `RMDIR` | 6 |
| `$9B` | `RENAME` | Yes | Later | As `RENAME` | 6 |
| `$9C` | `DELETE` | Yes | Later | As `KILL` | 6 |
| `$A0` | `SID_RESET` | No | At once | Silence, every register zero | Idea |
| `$A1` | `SID_ALL` | Yes | At once | All 25 writable registers from the buffer | Idea |
| `$A2` | `SID_SOME` | Yes | At once | Pairs from the buffer: register, value | Idea |

`LIST` and `LOAD` are all `gmplay` needs.

**Is a command there?** Ask `CHART`, or just try it: one this firmware does not have gives an error
and does nothing. A number, once given, never changes its meaning.

**A machine's profile, for a log or a bug report,** is `PROFILE` and `CHART`, 96 bytes that say what
the machine is and can do, with `REPORT` for people to read. `REPORT` includes the board's own
serial number, so a program should not send it anywhere without asking.

### Giving one

A quick question:

```
        LDA     #MACHINE
        STA     $FF64
        LDB     $FF65           ; the answer
```

One with a request, which runs while the program carries on:

```
        LDX     #REQUEST
        ORCC    #$50            ; no interrupts between these two stores
        STX     $FF66           ; where the request is
        LDA     #LOAD
        STA     $FF64           ; go
        ANDCC   #$AF
WAIT    LDA     REQUEST+19      ; this request's own status
        BMI     WAIT            ; $80: still running
        BNE     FAILED          ; 0 is done, anything else is an error
```

### The request

| Bytes | Field |
| --- | --- |
| 0 | The request's length, 24 |
| 1 | Options. Bit 0: the buffer is a CoCo 3 physical address |
| 2-3 | Address of the name, ending in a zero byte |
| 4-5 | Address of a second name, for rename |
| 6-8 | Address of the buffer |
| 9-11 | How many bytes |
| 12-15 | Where in the file; all `$FF` means carry on from last time |
| 16-18 | Filled in for you: how many bytes were moved |
| 19 | Filled in for you: `$80` running, `0` done, anything else an error |
| 20 | Which open file |
| 21-23 | Zero, kept for later |

### The rules

- **One transfer at a time, and everything else in between.** While a "later" command runs, another
  "later" one is refused, but all the "at once" ones work. A player can feed a sound chip while the
  next song loads.
- **Two statuses.** `$FF64` says whether the last command was accepted (its low seven bits, `0` for
  yes) and whether a transfer is running (`$80`). How a transfer ended is in its own request, so a
  command given meanwhile cannot hide it.
- **The pointer stays** until it is changed, and commands that need no request never look at it. It
  is zero after a cold start or a reset, which means "not set".
- **Interrupts.** A program that gives commands from an interrupt as well must hold interrupts off
  between setting the pointer and storing the command, or between a question and its answer.
- **A bad request does nothing.** The command fails if the pointer is zero, if the first byte is not
  a length we know, if a reserved byte is not zero, if a name it needs is empty, or if a buffer to
  be filled runs into ROM or the I/O addresses. A wrong buffer address in RAM cannot be caught.
- **A transfer's request, names and buffer are left alone** until it ends. The CoCo 3's memory map
  is taken when the command is stored, so changing it later does not move the transfer.
- **`RESTART` can be switched off** with `program_restart = off` in `settings.txt`, or in one program's
  own `NAME.TXT`. It is on by default. When off, the command gives an error and `CHART` shows it as
  not there. Ctrl-Esc and BASIC's `RESTART` work either way.
- **A longer request** can add fields later. Old programs go on sending 24 bytes.

### A sound chip as a command

A SID has 29 registers, more than any gap left in the CoCo's I/O page. As a command it needs none:
the program keeps a copy of the registers in its own memory, changes what it likes, and sends all 25
writable ones with one store, once a frame. `SID_SOME` is for changes within a frame, such as
sampled drums. Any later device can be added the same way.

It would be new software's chip only: nothing written for a SID cartridge would find it. Whether the
board has the time to emulate a SID beside a CoCo 3 has not been measured.

**About files:**

- **The 6809 carries on while the card works.** A big file arrives in pieces, in the time each
  frame has left, so sound does not break up. The program watches its request's status, or gets on with something else.
- **Physical addresses** are what make a CoCo 3 load simple: a 57K song lands in spare memory with
  no window to move.
- **The same rules as BASIC:** a folder locked in F12 cannot be written, and what is deleted or
  replaced goes to the trash.
- **The same place as BASIC:** names start from the current folder, or from the top of the card
  with a leading `/`.
- **A `.DSK` can be read like a folder** (agreed 2026-12-30): `LIST`, `STAT`, `LOAD`, `OPEN` and
  `READ` work when the current place is a disk image, or with the image in the path, as in
  `/COCO/DSK/GMSONG1.DSK/*.MID`. A drive number in front, `1:*.MID`, means what is in that drive.
  So one program works from a folder or from disks with no floppy code. Files in an image have no
  date. Changing anything inside one gives an error.
- **RESTART, Ctrl-Esc and the reset button** stop any transfer and close every file.

## How fast

Measured on the board, 2026-12-30 (PIZERO-395), as a CoCo 3, reading a 55,730-byte `.MID` between
frames. The card delivers about 1 MB a second at its 12 MHz clock.

| Read each frame | Time it takes | At the BASIC prompt | While `gmplay` plays | A 57K song |
| --- | --- | --- | --- | --- |
| Nothing | | 8.4 ms to spare | 1.2 ms to spare | |
| 1K | 1.2 ms | Fine | Fine, with nothing left over | 57 frames |
| 2K | 2.0 ms | Fine | 4 frames of 240 late | 29 frames |
| 4K | 3.7 ms | Fine | 165 of 240 late, sound breaks up | 15 frames |
| 8K | 7.4 ms | Fine | Every frame late, sound breaks up | 8 frames |
| **2K at a time, only while time is left** | 2.0 ms each | 8K a frame, none late | **1.8K a frame, none late** | **8 frames, or 32** |

"To spare" is the worst frame of about four seconds. The song was at a different place in each
test, so the middle rows are a guide, not a ranking.

**So `LOAD` must fit itself into the time that is left, not move a fixed amount.** Then a 57K song
takes 0.13 seconds when the machine is quiet and about half a second under twelve voices, with no
late frame. Finding and opening the file took 2.7 ms once, which is more than a busy frame has, so
opening also has to be started in a frame with room, or be done in parts.

Not yet known: the last test while playing counted 323 missing sound samples (7 ms) with no late
frame. It came straight after the 8K test, which had drained the sound buffer, so it is probably
that test's tail. It has to be repeated by itself.

## For programs that also run on real hardware

A small library, in assembly and as Forth words, with `find`, `load` and `list`. It looks for the
port once. Without it, the program uses its own floppy code if it has any, or says it needs a CoCo
Zero. The fallback is a part you add, so a program made only for the CoCo Zero does not carry it.

## Why these addresses

From Chris Lomont's *Color Computer 1/2/3 Hardware Programming* and our own list in
[`sound.md`](sound.md):

| Addresses | Who has them |
| --- | --- |
| `$FF40`-`$FF5F` | Disk controllers, our SN76489 and CoCo PSG |
| `$FF60`-`$FF63` | Our Symphony-12; the X-Pad |
| **`$FF64`-`$FF67`** | **Listed as unused, except by the CoCo Max mouse interface** |
| `$FF68`-`$FF6F` | RS-232 Pak, Modem Pak, our MIDI Pak |
| `$FF70`-`$FF79` | Several voice, music, IDE and SCSI boards |
| `$FF7A`-`$FF7F` | Orchestra-90, the speech cartridge, the Multi-Pak |

XRoar also has the MOOH memory board using `$FF64`. We emulate neither that nor the CoCo Max
interface. The community's list on CoCopedia still has to be checked by hand, because addresses
cannot be changed once programs use them.

## Ways not taken

- **The CoCo SDC's commands** are real and documented, but they mount disk images and move sectors.
  They would give new programs the floppy's shape again.
- **The Becker port** (`$FF41`-`$FF42`) carries DriveWire to a server, and `$FF41` is our SN76489.
- **Stepping in at ROM addresses**, as our BASIC commands do, needs BASIC to be there.

## To talk about

1. **Where is a program's folder when it starts?** Suggested: wherever BASIC was, so
   `CD"/COCO/BACH"` then `RUN"GMPLAY"` finds the songs beside it.
2. **How much of the card may a program touch?** Suggested: what BASIC can already, with the same
   locks and trash.
3. **Reading first?** Suggested: yes. `gmplay` needs nothing more, and writing can follow.
4. **The name.** "Zero port" is a placeholder.

## Order of work

1. **Measure:** done, see [How fast](#how-fast).
2. **Agree the registers and the request**, and check the addresses. This is the part that cannot
   change later.
3. **The questions, `LIST`, `STAT` and `LOAD`** (step 3 in the chart), on the file code BASIC's commands already use
   (`struct decbs_card`), with a test program.
4. **The library**, in assembly and Forth.
5. **`gmplay` uses it**, in its own project. That is the proof.
6. **Writing, open files and the folder commands.**

## Source

- Chris Lomont, [*Color Computer 1/2/3 Hardware Programming*](https://www.lomont.org/software/misc/coco/Lomont_CoCoHardware.pdf), the entries from `$FF50` to `$FF7F`
