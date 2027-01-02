# The dev unit's soak logs, 2026-11-05 to 2026-12-31

Board 1D21CC1CBE17D6F6, `soak_log = on`, `usb_audio = off` (no DAC stream). Read off the
card on 2027-01-01 through the Zero port and the MIDI Pak, without moving it.
`heads.jsonl` has each log's number, size, first 1,100 and last 650 bytes; the whole
logs, soak-119 to 353, are still on the card.

483 hours logged in 236 starts, normal use and idle mixed. Freezes with a post-mortem:

- 203: the wait in PIO-USB: 28
- 339: IRQ 51: 13
- other: 5
- probably a firmware upload, not a freeze: 3

Every freeze of the first kind is at one of two addresses, which are one loop compiled in
two places: `while (*pc < PIO_USB_TX_ENCODED_DATA_COMP)` in `pio_usb_bus_usb_transfer`
(PIZERO-203). Eight more starts say `watchdog-reboot` with no post-mortem; they are not explained.

| Log | Clock | Firmware | Phase | pc | Ran for | Kind |
|---|---|---|---|---|---|---|
| 126 | 2026-11-06 15:37:10 | v0.7.2-512-g2a7a28a | emulate | `1002e1f0` | 0.8 h | 339: IRQ 51 |
| 127 | 2026-11-06 15:42:17 | v0.7.2-512-g2a7a28a | emulate | `20010600` | 0.1 h | 339: IRQ 51 |
| 128 | 2026-11-06 15:44:38 | v0.7.2-512-g2a7a28a | emulate | `1002df54` | 0.0 h | 339: IRQ 51 |
| 129 | 2026-11-06 15:48:12 | v0.7.2-512-g2a7a28a | emulate | `200105c2` | 0.1 h | 339: IRQ 51 |
| 130 | 2026-11-06 15:50:28 | v0.7.2-512-g2a7a28a | emulate | `1002e1f6` | 0.0 h | 339: IRQ 51 |
| 131 | 2026-11-06 15:52:30 | v0.7.2-512-g2a7a28a | emulate | `20010600` | 0.0 h | 339: IRQ 51 |
| 132 | 2026-11-06 15:54:52 | v0.7.2-512-g2a7a28a | emulate | `1002e1f0` | 0.0 h | 339: IRQ 51 |
| 133 | 2026-11-06 18:42:59 | v0.7.2-512-g2a7a28a | emulate | `200105bc` | 2.8 h | 339: IRQ 51 |
| 134 | 2026-11-06 18:46:45 | v0.7.2-512-g2a7a28a | emulate | `1002e202` | 0.1 h | 339: IRQ 51 |
| 135 | 2026-11-06 18:55:52 | v0.7.2-512-g2a7a28a | emulate | `1002df54` | 0.2 h | 339: IRQ 51 |
| 141 | 2026-11-07 12:01:20 | v0.7.2-512-g2a7a28a | frame-pace | `2000138c` | 9.3 h | 203: the wait in PIO-USB |
| 142 | 2026-11-07 12:40:58 | v0.7.2-512-g2a7a28a | frame-pace | `2000138c` | 0.7 h | 203: the wait in PIO-USB |
| 143 | 2026-11-07 13:53:14 | v0.7.2-512-g2a7a28a | emulate | `20010600` | 1.2 h | 339: IRQ 51 |
| 144 | 2026-11-07 14:00:47 | v0.7.2-512-g2a7a28a | emulate | `200105bc` | 0.1 h | 339: IRQ 51 |
| 146 | 2026-11-07 14:10:34 | v0.7.2-512-g2a7a28a | emulate | `1002e204` | 0.0 h | 339: IRQ 51 |
| 163 | 2026-12-02 11:30:24 | v0.7.2-521-gca58bc4 | frame-pace | `20001388` | 0.4 h | 203: the wait in PIO-USB |
| 165 | 2026-12-03 02:15:40 | v0.7.2-521-gca58bc4 | emulate | `2000138c` | 14.3 h | 203: the wait in PIO-USB |
| 166 | 2026-12-03 09:36:57 | v0.7.2-521-gca58bc4 | frame-pace | `2000138c` | 7.4 h | 203: the wait in PIO-USB |
| 167 | 2026-12-03 19:21:21 | v0.7.2-521-gca58bc4 | frame-pace | `20001388` | 9.7 h | 203: the wait in PIO-USB |
| 168 | 2026-12-03 19:55:14 | v0.7.2-521-gca58bc4 | emulate | `20000ecc` | 0.6 h | 203: the wait in PIO-USB |
| 169 | 2026-12-04 07:08:13 | v0.7.2-521-gca58bc4 | emulate | `2000138c` | 11.2 h | 203: the wait in PIO-USB |
| 182 | 2026-12-05 16:15:39 | v0.8.0-8-g5e7ad22 | frame-pace | `2000138c` | 22.7 h | 203: the wait in PIO-USB |
| 184 | 2026-12-06 04:15:24 | v0.8.0-8-g5e7ad22 | emulate | `20000ec8` | 0.9 h | 203: the wait in PIO-USB |
| 185 | 2026-12-06 05:06:36 | v0.8.0-8-g5e7ad22 | emulate | `2000138c` | 0.9 h | 203: the wait in PIO-USB |
| 187 | 2026-12-06 15:06:41 | v0.8.0-8-g5e7ad22 | frame-pace | `2000138c` | 4.7 h | 203: the wait in PIO-USB |
| 188 | 2026-12-06 17:39:20 | v0.8.0-8-g5e7ad22 | emulate | `2000138c` | 2.5 h | 203: the wait in PIO-USB |
| 192 | 2026-12-08 10:24:45 | v0.8.0-8-g5e7ad22 | emulate | `20000ec8` | 0.5 h | 203: the wait in PIO-USB |
| 193 | 2026-12-08 17:59:54 | v0.8.0-8-g5e7ad22 | frame-pace | `20001388` | 7.6 h | 203: the wait in PIO-USB |
| 197 | 2026-12-09 01:12:49 | v0.8.0-8-g5e7ad22 | emulate | `2000138c` | 1.9 h | 203: the wait in PIO-USB |
| 200 | 2026-12-10 10:08:16 | v0.8.0-8-g5e7ad22 | emulate | `2000138c` | 11.0 h | 203: the wait in PIO-USB |
| 212 | 2026-12-15 05:25:16 | v0.8.0-8-g5e7ad22 | frame-pace | `2000138c` | 1.7 h | 203: the wait in PIO-USB |
| 216 | 2026-12-18 14:31:41 | v0.8.0-8-g5e7ad22 | emulate | `20001388` | 0.0 h | 203: the wait in PIO-USB |
| 219 | 2026-12-27 18:34:06 | v0.8.0-8-g5e7ad22 | USBHost.task | `200101c2` | 0.0 h | other |
| 222 | 2026-12-28 00:19:22 | v0.8.0-8-g5e7ad22 | frame-pace | `2000138c` | 3.4 h | 203: the wait in PIO-USB |
| 223 | 2026-12-28 01:13:24 | v0.8.0-8-g5e7ad22 | USBHost.task | `200101c2` | 0.9 h | other |
| 230 | 2026-12-28 05:10:49 | v0.8.0-8-g5e7ad22 | soak-log | `200101c2` | 0.3 h | other |
| 238 | 2026-12-28 08:00:36 | v0.8.0-8-g5e7ad22 | emulate | `2000138c` | 2.0 h | 203: the wait in PIO-USB |
| 258 | 2026-12-28 20:59:22 | v0.8.0-8-g5e7ad22 | emulate | `2000032c` | 0.0 h | other |
| 264 | 2026-12-29 10:14:58 | v0.8.0-8-g5e7ad22 | emulate | `20001388` | 12.9 h | 203: the wait in PIO-USB |
| 265 | 2026-12-29 11:45:06 | v0.8.0-8-g5e7ad22 | frame-pace | `20001388` | 1.5 h | 203: the wait in PIO-USB |
| 266 | 2026-12-29 13:17:31 | v0.8.0-8-g5e7ad22 | emulate | `20000ec8` | 1.5 h | 203: the wait in PIO-USB |
| 268 | 2026-12-29 15:06:11 | v0.8.0-8-g5e7ad22 | emulate | `20000ec8` | 0.5 h | 203: the wait in PIO-USB |
| 329 | 2026-12-31 14:27:51 | v0.8.0-36-g025d124-dirty | frame-pace | `000007a4` | 0.1 h | probably a firmware upload, not a freeze |
| 336 | 2026-12-31 16:17:07 | v0.8.0-44-g0bc465f-dirty | frame-pace | `000007a4` | 0.3 h | probably a firmware upload, not a freeze |
| 343 | 2026-12-31 18:05:05 | v0.8.0-52-g249de3d-dirty | emulate | `none` | 0.0 h | other |
| 347 | 2026-12-31 18:24:42 | v0.8.0-52-g249de3d-dirty | emulate | `000007a4` | 0.2 h | probably a firmware upload, not a freeze |
| 350 | 2026-12-31 19:00:36 | v0.8.0-54-gee7b102-dirty | frame-pace | `20000ec8` | 0.2 h | 203: the wait in PIO-USB |
| 351 | 2026-12-31 19:17:43 | v0.8.0-54-gee7b102-dirty | frame-pace | `2000138c` | 0.3 h | 203: the wait in PIO-USB |
| 353 | 2026-12-31 20:40:43 | v0.8.0-54-gee7b102-dirty | emulate | `2000138c` | 0.0 h | 203: the wait in PIO-USB |
