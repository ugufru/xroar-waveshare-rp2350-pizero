// soak_log.h: the board's own soak record on the SD card (PIZERO-201).
//
// With soak_log = on in settings.txt, each boot opens the next
// /coco/log/soak-NNN.txt, writes a header, and once a minute appends the
// [run] and [aud] telemetry lines, timestamped from the clock, then syncs.
// A soak then needs no laptop: power the board from a supply, pull the card
// a day later and run scripts/soak.py analyse on the file.
//
// The clock is the RP2350's always-on timer (no RTC, no backup cell on this
// board): it runs while powered and through a watchdog reboot, and at
// power-on it is seeded from the newest file time on the card, which the
// Mac wrote with real time. See coco_boot_clock_init().

#ifndef SOAK_LOG_H
#define SOAK_LOG_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Open this boot's log file and write its header. Returns false when the
// file could not be made (the soak carries on without it). postmortem is the
// last freeze's [watchdog] post-mortem line (PIZERO-227), or empty.
bool soak_log_begin(const char *fw, const char *env, bool watchdog_reboot,
                    uint32_t freezes, const char *freeze_phase, const char *reset_reason,
                    const char *postmortem);

// Called once a second with this second's telemetry lines; writes every
// 60th, and the first. Cheap when nothing is due.
void soak_log_tick(const char *run_line, const char *aud_line);

bool soak_log_active(void);

// PIZERO-379: the running log is held open, which keeps readers out. Is path
// it? Then let go of it to be read, and take it back straight after.
bool soak_log_is(const char *path);
void soak_log_release(void);
void soak_log_resume(void);

// PIZERO-208: add this board to /coco/log/boards.txt when it is not the last
// board listed there, so a card records which boards it has been in.
void soak_log_note_board(const char *fw);

#ifdef __cplusplus
}
#endif
#endif
