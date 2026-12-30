// disk_overlay.h: the F12 overlay (PIZERO-81, PIZERO-114, PIZERO-136).
//
// F12 opens a 6847-style screen over the running machine, which pauses: the
// four drives. Left/Right go to the programs, cartridges, files and INFO; see
// disk_overlay.cpp for what each list's keys do. F12 or ESC close it and the
// machine carries on. Key rules: overlay_keys.h.

#ifndef DISK_OVERLAY_H
#define DISK_OVERLAY_H

#include <stddef.h>
#include <stdint.h>

// How the overlay puts the finished 32x16 card on screen; main.cpp owns the
// framebuffer(s), so it supplies this.
typedef void (*disk_overlay_present_fn)(void);

// ENTER on a program or cartridge: kind is enum cat_kind (dsk_catalog.h), path
// the FatFs path. CTRL-ESC (PIZERO-293): kind CAT_DSK and an empty path,
// reboot with the drives as they are. Return true to accept, and the overlay closes; the caller performs
// the launch from loop(). Return false with a short reason in msg (card
// text, upper case, at most msg_sz - 1 characters) and the overlay stays.
typedef bool (*disk_overlay_launch_fn)(int kind, const char *path,
                                       char *msg, size_t msg_sz);

void disk_overlay_init(disk_overlay_present_fn present, disk_overlay_launch_fn launch);

// PIZERO-156: the INFO page (F1). Fill up to `max` lines of card text (at
// most 32 characters each) and return how many. main.cpp supplies it, since
// it knows the chip, the clock and the USB devices.
typedef int (*disk_overlay_info_fn)(char lines[][33], int max);
void disk_overlay_set_info(disk_overlay_info_fn fn);

// Feed a HID report (modifier byte and six key codes; the text editor needs
// Shift and Ctrl). Returns true when the report
// belongs to the overlay and must not reach the CoCo. *closed is set when
// this report closed it (ESC, F12 or an accepted launch), so the caller can
// resync its own key state.
bool disk_overlay_key(uint8_t mods, const uint8_t codes[6], uint32_t frame, bool *closed);

// Once a frame while open: key repeat and redraw-if-changed.
void disk_overlay_frame(uint32_t frame);

bool disk_overlay_is_open(void);

// Open from something other than F12 (the BOOT button, PIZERO-128; the pad's
// Home). held: the overlay keys down now, so they are not taken as new
// presses, or NULL.
void disk_overlay_open(const uint8_t held[6]);

// PIZERO-378: straight into the editor, for BASIC's EDIT, and straight back to
// the machine when it closes. path: a card file, which may not exist yet; or
// with drive >= 0 the name of a file inside that drive's disk (view: only to
// look at).
// held: as above. False if it could not be opened.
bool disk_overlay_edit(const char *path, int drive, bool view, const uint8_t held[6]);

#endif  // DISK_OVERLAY_H
