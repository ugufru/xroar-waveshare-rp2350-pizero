# Building a unit

How to assemble one of these to give away, what goes in the box, and what it
costs. There is no store and no orders: units are built in small batches at
the author's expense and handed to people who ask.

Engineering detail lives elsewhere: `README.md` (hardware, pinout, what works),
`docs/BUILD.md` (firmware builds and flashing), `AUTORUN.md` (SD card layout).
This file is only about turning a bare board into something a friend can plug in.

---

## 1. What ships, and why

The recipient supplies the obvious things. What they almost certainly **cannot**
supply are two adapters, and those are the whole reason a "kit" exists rather
than just handing someone a board.

| In the box | Why it must be included |
|---|---|
| **Waveshare RP2350-PiZero**, pre-flashed | The only irreplaceable item |
| **Case**, printed | See §5. About $0.55 in filament and screws |
| **mini video cable** (the kind sold for the Raspberry Pi Zero) | The board's video port is the **mini** size. Nobody has one of these in a drawer |
| **USB-C male → USB-A female adapter** (OTG) | The **USB host port is a Type-C**. A normal USB keyboard cannot physically reach it without this |
| **Printed card** | See §4. Cheaper than answering the same question ten times |
| microSD card *(optional)* | Not required, but see §3: a pre-laid-out card removes most of the setup friction |

| Recipient supplies | Notes |
|---|---|
| USB-C keyboard | Any **simple wired** one. One with the older USB-A plug needs a USB-C to USB-A adapter. See the USB 1.1 limit in §4 |
| USB-C gamepad *(optional)* | Works as the CoCo joysticks. A USB-A one needs the same adapter. With a keyboard too, needs a simple USB-C hub (§4) |
| microSD card | A name-brand SDHC card, 4 to 32 GB, formatted FAT32. Not every card works: see §2 |
| USB-C power | Any phone charger or battery bank |
| Display | Any TV or computer monitor with a digital video input |
| **CoCo ROMs** | `bas12.rom` (CoCo 2) or `coco3.rom` (CoCo 3) is **required**. We ship none; see §6 |
| Games, disk images, programs | Their own |

> **The two USB-C ports look identical and are not interchangeable.** One is for
> the keyboard and gamepad, the other is for power and programming. Label them on
> the case, or the first thing every recipient does is plug power into the wrong one.

## 2. Bill of materials

Costs for a batch of **10**. Prices checked 2026-08-17; treat the estimates as
placeholders and confirm at order time.

| Item | Qty | Unit | Source | Confidence |
|---|---|---|---|---|
| Waveshare RP2350-PiZero | 12 | **$9.99** direct from Waveshare | waveshare.com | **Sourced** |
| *(same board on Amazon)* | | *$17.17* | | **Sourced**, nearly 2× |
| Printed case + 4 screws | 10 | ~**$0.55** | `hardware/case/`, self-printed | **Sourced** |
| mini video cable | 10 | ~$7–10 | Amazon | *Estimate* |
| USB-C → USB-A OTG adapter | 10 | ~$3–5 (cheaper in multipacks) | Amazon | *Estimate* |
| microSD card *(optional)*: name-brand SDHC, 4 to 32 GB | 10 | ~$5 | Amazon | *Estimate* |

**Roughly $23/unit, ~$230 for ten**, before shipping. It was $28/unit until
the case became a printed part; that change takes about $55 off a batch of
ten.

Two things worth knowing:

- **Buy the boards direct from Waveshare.** At $9.99 vs $17.17 on Amazon, the
  dominant line item is nearly half price. On ten units that is the difference
  between ~$100 and ~$172.
- **Order spare boards.** Twelve for a batch of ten. It is the one part with no
  substitute, spares cost $10, and a re-order costs shipping and a week.
- **Buy name-brand microSD cards** (SanDisk, Samsung, Kingston), SDHC, 4 to
  32 GB, Class 10. The board talks to the card in SPI mode, which a computer
  never uses, so **a card that works in a computer proves nothing**. Cheap
  no-name cards are the ones that fail, especially small 2 GB "SDSC" cards: the
  board shows NO SD CARD with the card in. A pack of Lerdisk 2 GB cards did
  exactly this on 2026-10-02, every card in it (PIZERO-184). On a Mac, System
  Information (Card Reader) shows such a card's ID as product name `??asdfg`,
  manufacturer ID `0x05`, SD spec 1.1. Test one card from every pack in a
  board before buying more.

Amazon blocks automated price retrieval, so the accessory figures above are
estimates rather than quotes. Fill in real numbers when ordering.

## 3. Assembly

1. **Flash the board.** Build the default env and upload:
   ```
   pio run -e pizero_stream_60 -t upload
   ```
   Or, with no toolchain on the machine you are using, hold **BOOT** while
   plugging in USB-C and drag `firmware.uf2` onto the `RPI-RP2` drive that
   appears.

   **Pre-flash every unit.** A recipient who has to install PlatformIO and build
   a firmware will not do it, and the unit sits in a drawer. Shipping it working
   is the single biggest difference between a gift and a project.

2. **Fit the case** (§5). Nothing needs opening by hand, but still check every
   port physically before closing it: both USB-C, the mini video port, microSD, and
   **BOOT button access** with a thin wire (an ornament hook works) through the top vents. BOOT is the
   recovery path when a flash goes wrong, so confirm you can actually reach it
   on the first unit rather than discovering otherwise on the tenth.

3. **Prepare the SD card** *(if including one)*. Format FAT32 and create the
   layout from `AUTORUN.md`:
   ```
   /coco/
     roms/          <- empty; recipient adds bas12.rom (required),
                       extbas11.rom, disk11.rom, and coco3.rom
                       for the CoCo 3
     dsk/           <- empty
     autorun.txt    <- copy from sample-sd/coco/autorun.txt
     settings.txt   <- one line, autorun = on, so that the demo runs
   firmware.uf2     <- so they can re-flash without a toolchain
   ```
   The sample `autorun.txt` is a self-running graphics demo, which doubles as a
   display test. It needs BASIC, so it does nothing until ROMs are added, and
   autorun is off by default, so it also needs the `settings.txt` above. Leave
   both files off a card that should start at the BASIC prompt.

   The folder names must be exactly these: `roms`, `dsk`, `bin` (programs) and
   `cart` (cartridges). A folder called `bins`, say, is not looked in, and its
   programs never appear in the F9 list.

4. **Test before boxing.** You need a ROM-equipped SD card of your own for this.
   A unit with no ROMs only shows its NO ROM FOUND page, which proves little
   beyond the display (see §6). Power it up with a keyboard attached and confirm the BASIC `OK` prompt appears.
   Thirty seconds, and it catches a bad board, a bad flash, and a case that
   shorts something. Keep one "known-good" test card in the build kit, and
   put every card you ship in a board once too: a card that will not mount
   shows NO SD CARD (§2).

## 4. The card that goes in the box

These points account for essentially every question you will be asked.

> **CoCo on RP2350: read this first**
>
> **1. Plug the keyboard in BEFORE you switch on.** A keyboard or gamepad
> plugged straight into the board must be there when you switch on. If you swap
> it, switch the unit off and on again. On a simple USB-C hub you
> can unplug something and plug it back in, but switch off and on for a new one.
>
> **2. Use a simple wired USB-C keyboard.** The keyboard port runs at USB 1.1
> speed. Basic wired keyboards and full-speed wireless receivers work. A device
> that only works at high speed will not. A keyboard with the older USB-A plug
> needs a USB-C to USB-A adapter.
>
> **3. The two USB-C ports are different.** One is for the keyboard and
> gamepad, the other is for power. They look identical. *(Mark them before you pack the unit:
> the case does not label them. See §5.)*
>
> **4. You need to supply CoCo ROMs.** Until you do, the screen shows
> **NO ROM FOUND** (or **NO SD CARD** with no card in, or a card it cannot
> read). That does *not* mean the unit is broken. Use a name-brand microSD
> card (cheap no-name cards often do not work), format it FAT32, and put `bas12.rom` in
> `/coco/roms/`; that one is required. `extbas11.rom` and `disk11.rom` are
> strongly recommended. The unit is a CoCo 3 too: add `coco3.rom` and set
> `machine = coco3` in `settings.txt`, or in a CoCo 3 game's own settings file
> to switch when you launch it. We do not distribute ROMs; they are still under
> copyright, so dump or source your own.
>
> **5. F12 drives, F9 programs, F10 cartridges, F11 files** (`settings.txt`,
> `autorun.txt`, `drives.txt` and the other text files on the card and on the
> disks in the drives). Put disks (`.dsk`) in `/coco/dsk/`, programs (`.bin`) in
> `/coco/bin/` and cartridges (`.ccc`) in `/coco/cart/`. The key shows its
> list, ENTER starts the highlighted program or cartridge, and ESC (or the same
> key) goes back to what was running. For a disk, press ENTER on a drive in F12
> and pick it, then Ctrl-Esc to reboot and run it.
>
> **6. A USB-C gamepad works too**, as the CoCo joysticks. Its **Home** button
> opens the same lists. The D-pad moves, and A starts the game. For a keyboard
> and a gamepad together, plug both into a simple USB-C hub. (Some larger hubs,
> with several hub chips inside, do not work yet.)
>
> Everything else (the source, the build instructions, the SD layout, and how
> to update the firmware) is at:
> `github.com/ugufru/xroar-waveshare-rp2350-pizero`

## 5. Case

**Print them.** `hardware/case/` holds a two-part case designed for this board
and confirmed on hardware. See
[`hardware/case/README.md`](../hardware/case/README.md).

|  |  |
|---|---|
| Size | 69.8 x 34.8 x 18.6 mm |
| Material | About 20 g per case, roughly **$0.40 to $0.50** |
| Time | 1 to 2 hours for both parts |
| Supports | None |
| Fasteners | 4 x M2.5 countersunk, 12 mm, self-tapping. About $0.15 a set |
| Openings | mini video, both USB-C, microSD, battery connector, RUN and BOOT |

Nothing is filed, drilled or opened by hand. The ports are cut where the board
actually has them, which is the whole reason a bought shell did not work.

**What changed.** This section used to plan bought CNC aluminum shells at ~$6
with the cutouts opened by hand, budgeting 10 to 15 minutes of filing per unit.
That was the right call when it was written, because no design existed and the
break-even against buying a printer was around 40 cases. Both halves of that
arithmetic have since gone: the design exists, and so does the printer. The
comparison is now **$0.55 against $6 with no filing**, which saves roughly $55
across a batch of ten and about two hours of work.

**The real cost is printer time, not money.** Ten units is 15 to 20 hours of
printing. It is unattended and it runs in the background over a couple of days,
but it is not instant, and it is the one thing to start early when assembling a
batch.

**If a recipient owns a printer**, send them the STLs and the case leaves the
BOM entirely. That was always the argument for publishing a design, and it now
holds.

**BOOT and RUN are reachable** through the vent slots on the top, with a thin
wire such as a Christmas ornament hook, or a very thin screwdriver (confirmed on
hardware, PIZERO-104 and PIZERO-126). No disassembly, which matters because BOOT
is the recovery path when a flash goes wrong (§3). RUN is the reset button: it
restarts the machine to the BASIC prompt, skipping autorun, which is the way
out of a program that hangs (see `AUTORUN.md`). From TOP v13 a hidden funnel
under each of those two slots steers the tool onto the button: slide it along
the slot until it drops in, then push. Try it once before packing a unit so you
know the feel of it.

**Two things the case does not do yet**, both open if wanted:

- **The 40-pin GPIO header is enclosed**, not exposed. The emulator does not use
  it, and it is arguably the most interesting thing on the board for anyone who
  wants to attach a joystick or a peripheral. Opening a slot for it is a change
  to one module in the source, not a redesign.
- **The two USB-C ports are not labeled on the case.** §1 and §4 both note that
  the first thing every recipient does is plug power into the wrong one. Embossed
  text beside each port would fix that at the source instead of with a sticker.

**Buying instead.** If you would rather not print, the board is **65 x 30 mm,
the same outline as a Raspberry Pi Zero**, so Pi Zero shells match the footprint
and the mounting holes. They do **not** match the ports: a Pi Zero uses micro-USB
where this board uses USB-C, in different positions, and this board adds a second
Type-C, a 2-pin battery connector and a 3-pin debug header. Test-fit one before
buying a batch, and expect to open every cutout by hand.

## 6. Licensing

**Source.** XRoar is GPLv3, and giving a unit away is distribution, so
recipients are entitled to the corresponding source. The public repository
satisfies this; the card in §4 points at it. If the repo is private at the time
of a handout, put a source tarball on the SD card instead.

**ROMs.** Color BASIC, Disk BASIC and the CoCo 3's Super Extended Color BASIC are still under
copyright. **Ship none.**
Recipients supply their own, exactly as with any emulator.

> **A unit with no ROMs does not start the machine.** It shows a **NO ROM FOUND**
> page naming `/coco/roms/bas12.rom` (PIZERO-92), and stops there. A missing card
> shows **NO SD CARD**, a wrong-size `bas12.rom` shows **ROM FILE IS DAMAGED**,
> and a missing `extbas11.rom` shows **COLOR BASIC ONLY** for a few seconds
> before starting plain Color BASIC. The card in §4 tells recipients what the
> first one means.

**Games and disk images.** Same rule. If a card ships with content, it should be
homebrew or freely redistributable only.
