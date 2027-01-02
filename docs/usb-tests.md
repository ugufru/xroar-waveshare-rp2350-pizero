# USB tests

Every USB claim the project makes, what tests it, and how it last went (PIZERO-424).

| Command | What it does | Time |
|---|---|---|
| `make usb` | The two below, one after the other | about 1.5 minutes |
| `make usb-host` | The USB code's own tests, on the Mac. No board | seconds |
| `make usb-board` | The real board by itself: ports, serial typing, MIDI, frame times | about 80 seconds |
| `make usb-hands` | Says what to press or plug in, and checks what the CoCo received. One part: `make usb-hands T=pad` | a few minutes |

The board must be on this computer's USB and at the `OK` prompt. Python needs
`pyserial`, `mido` and `python-rtmidi`. The BASIC program in memory is lost, and
nothing is written to the card. Each run's whole serial log is kept in `build/usb/`.

**How it sees what the CoCo received.** The script types in
[`usb-checks/usbtest.bas`](usb-checks/usbtest.bas), which reads the keyboard and the
joysticks as any program would and sends what it got to the computer through the
emulated MIDI Pak. So a pass covers the whole way: USB, our decoding, the CoCo's own
hardware and its ROM.

`usb-hands` waits 45 seconds for each thing it asks (`WAIT=90 make usb-hands` for
longer), then calls it a failure and goes on. Its parts are `keys`, `pad`, `replug`,
`new`, `midi` and `dac`.

## The keyboard and gamepad port

| Claim | Mac test | Board test | Last result |
|---|---|---|---|
| A keyboard types what its keycaps say | `test_key_translate` | `hands keys` | not run yet |
| Held keys repeat | `test_key_translate` | `hands keys` | not run yet |
| The CoCo 3's CTRL, ALT, F1 and F2 | `test_key_translate` | none: `INKEY$` cannot tell them all apart | by hand, PIZERO-215 |
| F8 to F12, Print Screen, the lists | `test_overlay_keys` | none: nothing reaches the CoCo | by hand |
| A gamepad is both joysticks, with fire buttons | `test_gamepad` (DS4, XInput, HID) | `hands pad` | not run yet |
| Buttons press CoCo keys | `test_gamepad` | `hands pad` (START) | not run yet |
| Home opens the lists, and the pad drives them | `test_gamepad` | none, as above | by hand, PIZERO-169 |
| Keyboard and gamepad at once through a simple hub | none | `hands keys pad`, with both on a hub | by hand, PIZERO-54 |
| Unplug and replug on a hub | none: it is the USB library's | `hands replug` | by hand, PIZERO-51 |
| A new device on a hub while running | none | `hands new` | **does not work**, PIZERO-423 |
| A USB MIDI instrument, both ways | `test_midi_usb_pack`, `test_acia6850` | `hands midi` | by hand, PIZERO-305 |
| A USB headphone DAC plays the sound | `test_usb_encode` | `hands dac` | by hand, PIZERO-255 |
| Volume keys, on a keyboard or a DAC | `test_hid_consumer` | none | by hand, PIZERO-255 |

## The power port, to a computer

| Claim | Mac test | Board test | Last result |
|---|---|---|---|
| Appears as CoCo Zero, with a serial port | none | `board` | pass, 2027-01-01 |
| What the computer sends is typed | `test_key_translate` | `board`, 106 characters | pass, 2027-01-01 |
| Appears as a MIDI port, notes both ways | `test_midi_usb_pack`, `test_acia6850` | `board`, 100 notes, a burst, a SysEx, 30 s flat out | pass, 2027-01-01, 2 ms there and back |
| Firmware updates without the BOOT button | none | every `pio run -t upload` | works; the first try sometimes fails |
| Installs by copying the `.uf2` | none | none | PIZERO-422 |
| USB does not slow the CoCo | none | both: 60 fps, no freeze, longest frame | pass, 2027-01-01 |

## Said not to work, or known to be faulty

| What | Issue |
|---|---|
| A rare freeze in the USB code. Cause found and fixed 2027-01-01, waiting on a long run; env `pizero_usblate` forces the fault and passes `usb-board` | PIZERO-203 |
| A freeze when MIDI arrives while a program is also sending. Fixed 2027-01-01; `board`'s flat-out test froze the old firmware in 6 s and runs its 30 s now | PIZERO-339, waiting on a real player |
| Plugging into the board itself while it is on | PIZERO-51, closed: needs hardware |
| Hubs with several chips inside | PIZERO-159 |
| Gamepads in Switch Pro mode | PIZERO-157 |
| The second port of a two-port MIDI interface | PIZERO-344 |
| High-speed-only devices | never: the port is full speed |
| Keys sent over serial while BASIC is running something are lost, as on a real CoCo. Otherwise nothing is: 210 program lines and 30 long commands arrived whole on 2027-01-01, pasted or paced, on both machines | PIZERO-158, PIZERO-394, closed |

When a result changes, change it here, with the date.
