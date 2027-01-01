// PIZERO-418: finish a rename, or a save over a file, that a power cut stopped.
// FatFs writes a file's new name, then takes the old one away. Cut between the
// two, both names hold the same data, and deleting one loses the other. And a
// save over a file is two steps, with no file of that name between them.
//
// So each is written down first, in one 512 byte file, and wiped after. What
// is still there at the next start is finished by swn_recover. The note holds
// where each file's data starts: a name that now holds anything else, because
// the card has been in another computer, is left alone.
//
// tools/powercut runs this same code and cuts the power after every write.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "ff.h"

#ifndef SWN_LOG
#define SWN_LOG(...) ((void)0)
#endif
#define SWN_FILE "0:/coco/swap.txt"             // not in log: that is slow to search
#define SWN_PATH 128
#define SWN_NONE 0xFFFFFFFFu                    // no such file
#define SWN_FA_MODIFIED 0x40                    // ff.c's own FA_MODIFIED

// note stays open from the writing to the wiping, which saves a search.
struct swn_ws { FIL f, g, note; bool open; char text[512]; char path[SWN_PATH], to[SWN_PATH], tmp[SWN_PATH + 4]; };

static inline uint32_t swn_sum(const char *s) {
    uint32_t h = 2166136261u;
    for (; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
    return h;
}

// Where path's data starts (0: it is empty), or SWN_NONE. f is left closed,
// still saying which directory entry it was.
static inline uint32_t swn_at(FIL *f, const char *path) {
    memset(f, 0, sizeof *f);
    if (f_open(f, path, FA_READ) != FR_OK) return SWN_NONE;
    uint32_t cl = (uint32_t)f->obj.sclust;
    FIL keep = *f;
    f_close(f);
    *f = keep;
    return cl;
}

static inline bool swn_put(struct swn_ws *w) {
    size_t l = strlen(w->text);
    memset(w->text + l, '\n', sizeof w->text - l);
    UINT did = 0;
    if (!w->open) w->open = f_open(&w->note, SWN_FILE, FA_WRITE | FA_OPEN_ALWAYS) == FR_OK;
    return w->open && f_lseek(&w->note, 0) == FR_OK && f_write(&w->note, w->text, 512, &did) == FR_OK && did == 512
        && f_sync(&w->note) == FR_OK;
}

// kind 'M': path becomes to. 'R': path goes to `to`, or for good if that is
// empty, and path.tmp becomes path. a: where path's data starts.
static inline void swn_note(struct swn_ws *w, char kind, const char *path, uint32_t a, const char *to) {
    char *body = w->text + 16;
    uint32_t b = SWN_NONE;
    if (kind == 'R') {
        snprintf(w->tmp, sizeof w->tmp, "%s.tmp", path);
        b = swn_at(&w->f, w->tmp);
    }
    int n = snprintf(body, 512 - 16, "%c %08lX %08lX\n%s\n%s\n", kind, (unsigned long)a, (unsigned long)b, path, to);
    if (n <= 0 || n >= 512 - 16 || strlen(path) >= SWN_PATH || strlen(to) >= SWN_PATH) return;
    char head[17];
    snprintf(head, sizeof head, "SWAP1  %08lX\n", (unsigned long)swn_sum(body));
    memcpy(w->text, head, 16);
    if (!swn_put(w)) SWN_LOG("[swap] no note for %s\r\n", path);
}

static inline void swn_wipe(struct swn_ws *w) {
    strcpy(w->text, "Nothing to finish.\n");
    swn_put(w);
    if (w->open) f_close(&w->note);
    w->open = false;
}

// With no memory for the note, or no room on the card, the job is done anyway.
static inline FRESULT swn_rename(const char *from, const char *to) {
    struct swn_ws *w = (struct swn_ws *)malloc(sizeof *w);
    // A folder, or only a change of capitals, goes without.
    if (w) w->open = false;
    uint32_t at = w && strcasecmp(from, to) ? swn_at(&w->f, from) : SWN_NONE;
    bool note = at != SWN_NONE;
    if (note) swn_note(w, 'M', from, at, to);
    FRESULT fr = f_rename(from, to);
    if (note) swn_wipe(w);
    free(w);
    return fr;
}

// path.tmp becomes path. What was there goes to `old`, or for good if NULL.
static inline FRESULT swn_replace(const char *path, const char *old) {
    struct swn_ws *w = (struct swn_ws *)malloc(sizeof *w);
    char *tmp = (char *)malloc(strlen(path) + 5);
    FRESULT fr = FR_NOT_ENOUGH_CORE;
    if (tmp) {
        strcat(strcpy(tmp, path), ".tmp");
        if (w) { w->open = false; swn_note(w, 'R', path, swn_at(&w->f, path), old ? old : ""); }
        fr = old ? f_rename(path, old) : f_unlink(path);
        if (fr == FR_OK || fr == FR_NO_FILE) fr = f_rename(tmp, path);
        if (w) swn_wipe(w);
    }
    free(tmp); free(w);
    return fr;
}

// Take a name away and leave its data, which another name holds.
static inline bool swn_drop(struct swn_ws *w, const char *path) {
    if (f_open(&w->f, path, FA_READ) != FR_OK) return false;
    bool ro = w->f.obj.attr & AM_RDO;
    if (!ro) {                                  // closing it writes the entry: no data
        w->f.obj.sclust = 0; w->f.obj.objsize = 0; w->f.obj.stat = 0;
        w->f.flag |= SWN_FA_MODIFIED;
    }
    return f_close(&w->f) == FR_OK && !ro && f_unlink(path) == FR_OK;
}

// from, whose data starts at cl, should be to.
static inline void swn_finish(struct swn_ws *w, const char *from, uint32_t cl, const char *to) {
    if (cl == SWN_NONE) return;
    uint32_t a = swn_at(&w->f, from), b = swn_at(&w->g, to);
    bool same = w->f.dir_sect == w->g.dir_sect && w->f.dir_ptr == w->g.dir_ptr
        && w->f.obj.c_scl == w->g.obj.c_scl && w->f.obj.c_ofs == w->g.obj.c_ofs;
    bool ok = true;
    if (a == SWN_NONE || (b != SWN_NONE && (b != cl || same))) return;      // done, or not ours
    if (b == SWN_NONE) { if (a != cl) return; ok = f_rename(from, to) == FR_OK; }
    else if (a == cl && cl) ok = swn_drop(w, from);
    else if (!a) ok = f_unlink(from) == FR_OK;  // empty: a drop that was cut itself
    else return;
    SWN_LOG("[swap] finished %s to %s%s\r\n", from, to, ok ? "" : ": FAILED");
}

// Once, when the card is ready and before anything else writes to it.
static inline void swn_recover(void) {
    struct swn_ws *w = (struct swn_ws *)malloc(sizeof *w);
    if (!w) return;
    w->open = false;
    UINT did = 0;
    bool ok = f_open(&w->f, SWN_FILE, FA_READ) == FR_OK;
    if (ok) { ok = f_read(&w->f, w->text, 511, &did) == FR_OK; f_close(&w->f); }
    w->text[did] = 0;
    if (ok && !strncmp(w->text, "SWAP1  ", 7)) {
        char kind = 0, *body = w->text + 16, *p = body + 20, *e, *t;
        unsigned long a = 0, b = 0;
        if (did == 511 && (e = strchr(p, '\n')) && (t = strchr(e + 1, '\n')) && e - p < SWN_PATH && t - e - 1 < SWN_PATH) {
            t[1] = 0;                           // the rest is filling
            if (strtoul(w->text + 7, NULL, 16) == swn_sum(body) && sscanf(body, "%c %lX %lX", &kind, &a, &b) == 3) {
                *e = *t = 0;
                strcpy(w->path, p); strcpy(w->to, e + 1);
                snprintf(w->tmp, sizeof w->tmp, "%s.tmp", w->path);
            } else kind = 0;
        }
        if (kind == 'M') swn_finish(w, w->path, (uint32_t)a, w->to);
        // With the .tmp gone it was all done. Until then path is the old file,
        // or has gone, or is the new one.
        uint32_t tmp = kind == 'R' ? swn_at(&w->f, w->tmp) : SWN_NONE;
        if (tmp == b || !tmp) {
            if (tmp != SWN_NONE && tmp == b) {
                if (w->to[0]) swn_finish(w, w->path, (uint32_t)a, w->to);
                else if (a != SWN_NONE && swn_at(&w->f, w->path) == a) f_unlink(w->path);
            }
            if (tmp != SWN_NONE) swn_finish(w, w->tmp, (uint32_t)b, w->path);
        }
        swn_wipe(w);
    }
    free(w);
}
