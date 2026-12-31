// zero_files.h: LOAD, LIST and STAT for the Zero port (PIZERO-396), a small
// step at a time, each only when the frame has time left for it (PIZERO-395:
// gmplay leaves 1.2 ms in its worst frame; 2K takes 2 ms, opening a file 2.7).
// Pure logic, host-tested (test/test_zero_port); the card is struct zf_card.
//
// A disk image is read like a folder. A name is split where a part ending in
// .DSK is a file: /COCO/DSK/BACH.DSK/*.MID.
//
// A LIST entry: its length, 1 for a folder, the size (4 bytes), the date and
// the time as FAT keeps them (2 and 2, 0 in a disk image), the name and a NUL.
// A zero byte ends the list. By name, folders first, as DIR does.
#ifndef ZERO_FILES_H
#define ZERO_FILES_H

#include <stdlib.h>
#include "../lib/coco_machine/src/zero_port.h"
#include "decb_steps.h"
#include "dir_command.h"

struct zf_card {
    const struct decbs_card *files;
    // A folder's names, one at a time: 1, 0 at the end, -1 on an error.
    void *(*dir_open)(const char *path);
    int  (*dir_next)(void *dir, struct dirc_item *it, uint32_t *when);
    void (*dir_close)(void *dir);
    bool (*stat)(const char *path, struct dirc_item *it, uint32_t *when);
    // A disk image, in a drive or not.
    void *(*img_open)(const char *path);
    int  (*img_read)(void *img, unsigned track, unsigned sector, uint8_t *out, int count);   // sectors in a row, on one track
    void (*img_close)(void *img);
    void (*report)(char *out, size_t n);
};

#define ZF_WIN     8                    // names kept in one pass over a folder
#define ZF_BIG     2048u
#define ZF_SMALL   512u
#define ZF_US_OPEN  5000                // what must be left of the frame for each kind of step
#define ZF_US_BIG   2500
#define ZF_US_IMG   3300                // the same from an image: half a pair, then the rest
#define ZF_US_SMALL 1300
#define ZF_US_MOST  6000                // and the most a slow read makes later ones ask for
#define ZF_WAIT    30                   // frames with no room at all, and then a step anyway

enum { ZF_BEGIN = 0, ZF_IMAGE, ZF_FIND, ZF_READ, ZF_SCAN, ZF_GIVE };

struct zf_item { struct dirc_item it; uint32_t when; };

struct zf_work {                        // on the heap while a transfer runs
    char path[BRW_PATH_MAX], pattern[ZP_NAME];
    void *file, *dir, *img;
    uint32_t size, at;
    uint8_t chain[RSDOS_GRANULES], n_chain;
    struct dirc_dsk dsk;
    uint8_t sec[256];
    bool found, more;
    uint8_t n, order[ZF_WIN];
    struct zf_item tmp, best, win[ZF_WIN];
};

struct zf {
    uint32_t worst[6];                  // the longest step of each kind, microseconds
    unsigned over;                      // steps that ran past the end of their frame
    const struct zf_card *card;
    uint8_t drive;                      // Disk BASIC's current drive when last seen
    uint8_t step;
    bool begun;                         // w belongs to the transfer numbered `serial`
    uint32_t serial;
    unsigned waited;
    uint32_t big, small;                // what a read of each size has needed in this transfer
    struct zf_work *w;
    bool listed;                        // last is where a LIST stopped
    struct dirc_item last;
};

static inline void zf_drop(struct zf *f) {
    struct zf_work *w = f->w;
    if (w) {
        if (w->file) f->card->files->close(w->file);
        if (w->dir) f->card->dir_close(w->dir);
        if (w->img) f->card->img_close(w->img);
        free(w);
    }
    f->w = NULL;
    f->begun = false;
}

static inline bool zf_is_dsk(const char *s, size_t n) { return n > 4 && !strncasecmp(s + n - 4, ".DSK", 4); }

// Where the name leads: *image true when path is a disk image and pattern the
// name in it; else path is a folder and pattern a name in that.
static inline uint8_t zf_place(struct zf *f, const char *asked, bool *image) {
    struct zf_work *w = f->w;
    char name[ZP_NAME], full[BRW_PATH_MAX];
    unsigned d = f->drive;
    strcpy(name, asked);
    if (!fnm_drive(name, &d)) return ZPE_BAD_REQUEST;
    const char *here = f->card->files->holds(d);
    if (!here && name[0] != '/') return ZPE_NOT_FOUND;
    size_t l = strlen(name);
    if (!l || name[l - 1] == '/' || !brw_go(here, name, full, sizeof full) || brw_is_root(full)) return ZPE_BAD_REQUEST;
    *image = false;
    for (char *s = strchr(full + 3, '/'); s; s = strchr(s + 1, '/')) {
        if (!zf_is_dsk(full, (size_t)(s - full))) continue;
        *s = '\0';
        if (f->card->files->names.is_file(full)) {
            if (strchr(s + 1, '/')) return ZPE_NOT_FOUND;       // no folders inside
            *image = true;
            strcpy(w->path, full);
            strcpy(w->pattern, s + 1);
            return ZPE_OK;
        }
        *s = '/';
    }
    strcpy(w->pattern, strrchr(full, '/') + 1);
    strcpy(w->path, full);
    brw_up(w->path);
    return ZPE_OK;
}

static inline int zf_dsk_read(void *ctx, unsigned t, unsigned s, uint8_t out[256]) {
    struct zf *f = (struct zf *)ctx;
    return f->card->img_read(f->w->img, t, s, out, 1);
}
static inline int zf_next(struct zf *f) {
    struct zf_work *w = f->w;
    w->tmp.when = 0;
    return w->img ? dirc_dsk_next(&w->dsk, &w->tmp.it) : f->card->dir_next(w->dir, &w->tmp.it, &w->tmp.when);
}

// Keep the item if it is among the next ZF_WIN after the last one given.
static inline void zf_keep(struct zf *f) {
    struct zf_work *w = f->w;
    if (f->listed && dirc_cmp(&w->tmp.it, &f->last) <= 0) return;
    int at = w->n;
    while (at > 0 && dirc_cmp(&w->tmp.it, &w->win[w->order[at - 1]].it) < 0) at--;
    if (w->n == ZF_WIN) w->more = true;
    if (at == ZF_WIN) return;
    uint8_t slot = w->n < ZF_WIN ? w->n++ : w->order[ZF_WIN - 1];
    for (int k = w->n - 1; k > at; k--) w->order[k] = w->order[k - 1];
    w->order[at] = slot;
    w->win[slot] = w->tmp;
}

// One entry, leaving `spare` bytes of the buffer. False if it does not fit.
static inline bool zf_entry(struct zp_job *j, const struct dirc_item *it, uint32_t when, uint32_t spare) {
    size_t n = strlen(it->name);
    if (n > 243) n = 243;
    uint8_t h[10] = { (uint8_t)(n + 11), it->kind == DIRC_FOLDER, (uint8_t)(it->size >> 24), (uint8_t)(it->size >> 16),
                      (uint8_t)(it->size >> 8), (uint8_t)it->size, (uint8_t)(when >> 24), (uint8_t)(when >> 16),
                      (uint8_t)(when >> 8), (uint8_t)when };
    if (n + 11 + spare > j->count - j->moved) return false;
    return zp_put(j, h, 10) && zp_put(j, it->name, (uint32_t)n) && zp_put(j, "", 1);
}

static inline uint8_t zf_open_dir(struct zf *f) {
    struct zf_work *w = f->w;
    w->n = 0; w->more = false;
    if (w->img) { dirc_dsk_rewind(&w->dsk); return ZPE_OK; }
    if (w->dir) f->card->dir_close(w->dir);
    w->dir = f->card->dir_open(w->path);
    return w->dir ? ZPE_OK : ZPE_NOT_FOUND;
}

// The file's sectors in an image, from the entry just found.
static inline bool zf_chain(struct zf_work *w, const uint8_t *entry) {
    if (rsdos_file_size(w->dsk.fat, entry, &w->size) != RSDOS_OK) return false;
    w->n_chain = 0;
    for (uint8_t g = entry[13]; g < RSDOS_GRANULES && w->n_chain < RSDOS_GRANULES; g = w->dsk.fat[g]) w->chain[w->n_chain++] = g;
    return true;
}

// The next bytes of the file, straight into the program's memory.
static inline int zf_read(struct zf *f, struct zp_job *j, uint32_t want) {
    struct zf_work *w = f->w;
    uint32_t left = w->size - w->at, room = j->count - j->moved, run;
    if (want > left) want = left;
    if (want > room) want = room;
    uint8_t *to = zp_ram(&j->map, j->phys, j->buf + j->moved, &run);
    if (!to) return -1;
    if (want > run) want = run;
    if (!w->img) {
        int got = f->card->files->read(w->file, w->at, to, (int)want);
        if (got <= 0) return -1;
        w->at += (uint32_t)got; j->moved += (uint32_t)got;
        return got;
    }
    // An image: sectors that follow each other, in one read. The card works in
    // pairs of them, so a read ends on a pair: half a pair costs a whole trip.
    uint32_t q = w->at / 256, off = w->at % 256;
    if (!want) return 0;
    if (q / RSDOS_GRAN_SECTORS >= w->n_chain) return -1;
    unsigned t, sec;
    rsdos_granule_ts(w->chain[q / RSDOS_GRAN_SECTORS], &t, &sec);
    sec += q % RSDOS_GRAN_SECTORS;
    if (off || want < 256) {
        uint32_t n = 256 - off < want ? 256 - off : want;
        if (f->card->img_read(w->img, t, sec, w->sec, 1)) return -1;
        memcpy(to, w->sec + off, n);
        want = n;
    } else {
        unsigned n = want / 256, gran = RSDOS_GRAN_SECTORS - q % RSDOS_GRAN_SECTORS;
        if (n > gran) n = gran;
        if (n > 1 && ((t * 18 + sec - 1 + n) & 1)) n--;
        if (f->card->img_read(w->img, t, sec, to, (int)n)) return -1;
        want = n * 256;
    }
    w->at += want; j->moved += want;
    return (int)want;
}

// What the next step needs of the frame, in microseconds.
static inline int32_t zf_needs(const struct zf *f) {
    return !f->begun || f->step == ZF_IMAGE || (f->step == ZF_FIND && !f->w->img) ? ZF_US_OPEN
         : f->step == ZF_READ ? (int32_t)f->small : ZF_US_SMALL;
}

// One step. Returns 0 to go on, or 1 + the result when the transfer is over.
static inline int zf_do(struct zf *f, struct zp_job *j, int32_t left) {
    struct zf_work *w = f->w;
#define ZF_END(e) return 1 + (e)
    switch (f->step) {
    case ZF_BEGIN: {
        if (j->cmd == ZP_REPORT) {
            char *t = (char *)malloc(1024);
            if (!t) ZF_END(ZPE_NO_MEMORY);
            f->card->report(t, 1024);
            uint32_t n = (uint32_t)strlen(t) + 1;
            bool fits = n <= j->count;
            zp_put(j, t, fits ? n : j->count);
            free(t);
            ZF_END(fits ? ZPE_OK : ZPE_TOO_BIG);
        }
        if (j->cmd == ZP_LIST) {
            if (j->pos == 0) f->listed = false;
            else if (j->pos != ZP_ON || !f->listed) ZF_END(ZPE_BAD_REQUEST);
        }
        bool image;
        uint8_t e = zf_place(f, j->name, &image);
        if (e) ZF_END(e);
        if (image) { f->step = ZF_IMAGE; return 0; }
        if (j->cmd == ZP_LIST) {
            if ((e = zf_open_dir(f))) ZF_END(e);
            f->step = ZF_SCAN;
            return 0;
        }
        f->step = ZF_FIND;
        return 0;
    }
    case ZF_IMAGE:
        w->img = f->card->img_open(w->path);
        if (!w->img) ZF_END(ZPE_CARD);
        w->dsk.read = zf_dsk_read; w->dsk.read_ctx = f; w->dsk.path = w->path;
        if (zf_dsk_read(f, RSDOS_FAT_TRACK, RSDOS_FAT_SECTOR, w->dsk.fat)) ZF_END(ZPE_CARD);
        dirc_dsk_rewind(&w->dsk);
        f->step = j->cmd == ZP_LIST ? ZF_SCAN : ZF_FIND;
        return 0;
    case ZF_FIND: {
        if (w->img) {                                   // eight entries: one sector
            for (int k = 0; k < 8; k++) {
                int r = zf_next(f);
                if (r < 0) ZF_END(ZPE_CARD);
                if (r) {
                    if (!dirc_match(w->pattern, w->tmp.it.name) || (w->found && dirc_cmp(&w->tmp.it, &w->best.it) >= 0)) continue;
                    if (!zf_chain(w, w->dsk.sec + 32 * (w->dsk.entry - 1))) continue;
                    w->found = true;
                    w->best = w->tmp;
                    continue;
                }
                if (!w->found) ZF_END(ZPE_NOT_FOUND);
                w->size = w->best.it.size;
                break;
            }
            if (!w->dsk.end && w->dsk.sector <= RSDOS_DIR_LAST_SEC) return 0;
            if (!w->found) ZF_END(ZPE_NOT_FOUND);
            w->size = w->best.it.size;
        } else {
            char full[BRW_PATH_MAX];
            if (strpbrk(w->pattern, "*?")) {
                char leaf[ZP_NAME];
                if (!f->card->files->names.first(w->path, w->pattern, "", leaf, sizeof leaf)) ZF_END(ZPE_NOT_FOUND);
                strcpy(w->pattern, leaf);
            }
            if (!brw_join(w->path, w->pattern, full, sizeof full)) ZF_END(ZPE_BAD_REQUEST);
            if (j->cmd == ZP_STAT) {
                if (!f->card->stat(full, &w->best.it, &w->best.when)) ZF_END(ZPE_NOT_FOUND);
            } else {
                if (f->card->files->names.is_folder(full)) ZF_END(ZPE_NOT_FOUND);
                w->file = f->card->files->open(full, &w->size);
                if (!w->file) ZF_END(ZPE_NOT_FOUND);
            }
        }
        if (j->cmd == ZP_STAT) ZF_END(zf_entry(j, &w->best.it, w->best.when, 0) ? ZPE_OK : ZPE_TOO_BIG);
        w->at = j->pos == ZP_ON ? 0 : j->pos;
        if (w->at > w->size) ZF_END(ZPE_BAD_REQUEST);
        f->step = ZF_READ;
        f->big = w->img ? ZF_US_IMG : ZF_US_BIG;
        f->small = ZF_US_SMALL;
        return 0;
    }
    case ZF_READ:
        if (w->at == w->size) ZF_END(ZPE_OK);
        if (j->moved == j->count) ZF_END(ZPE_TOO_BIG);
        if (zf_read(f, j, left >= (int32_t)f->big ? ZF_BIG : ZF_SMALL) < 0) ZF_END(ZPE_CARD);
        if (w->at == w->size) ZF_END(ZPE_OK);
        return 0;
    case ZF_SCAN:
        for (int k = 0; k < 8; k++) {
            int r = zf_next(f);
            if (r < 0) ZF_END(ZPE_CARD);
            if (!r) { f->step = ZF_GIVE; return 0; }
            if (dirc_match(w->pattern, w->tmp.it.name)) zf_keep(f);
        }
        return 0;
    default:                                            // ZF_GIVE
        for (int k = 0; k < w->n; k++) {
            const struct zf_item *i = &w->win[w->order[k]];
            if (!zf_entry(j, &i->it, i->when, 1)) {
                bool any = j->moved != 0;
                zp_put(j, "", 1);
                ZF_END(any ? ZPE_MORE : ZPE_TOO_BIG);
            }
            f->last = i->it;
            f->listed = true;
        }
        if (w->more) {
            uint8_t e = zf_open_dir(f);
            if (e) ZF_END(e);
            f->step = ZF_SCAN;
            return 0;
        }
        zp_put(j, "", 1);
        ZF_END(j->moved > 1 || j->pos == ZP_ON ? ZPE_OK : ZPE_NOT_FOUND);
    }
#undef ZF_END
}

// Do one step if `left` microseconds are enough for it. True: call again.
static inline bool zf_step(struct zf *f, struct zero_port *z, int32_t left) {
    if (f->begun && f->serial != z->serial) zf_drop(f);         // stopped, or reset
    if (!z->active) { f->waited = 0; return false; }
    if (left < zf_needs(f) && f->waited < ZF_WAIT) return false;
    if (!f->begun) {
        f->begun = true;
        f->serial = z->serial;
        f->step = ZF_BEGIN;
        f->w = (struct zf_work *)calloc(1, sizeof *f->w);
        if (!f->w) { zp_finish(z, ZPE_NO_MEMORY); zf_drop(f); return false; }
    }
    f->waited = 0;
    int r = zf_do(f, &z->job, left);
    if (r) { zp_finish(z, (uint8_t)(r - 1)); zf_drop(f); return false; }
    return true;
}

// Once a frame: as many steps as fit. next_us is when the next frame is due.
template <typename Clock>
static inline void zf_frame(struct zf *f, struct zero_port *z, uint32_t next_us, Clock now_us) {
    if (!z->active && !f->begun) return;
    bool any = false, more = true;
    if (!f->begun) { memset(f->worst, 0, sizeof f->worst); f->over = 0; }
    while (more) {
        uint32_t t0 = now_us(), t1;
        int k = f->begun ? f->step : ZF_BEGIN;
        uint32_t had = z->job.moved;
        more = zf_step(f, z, (int32_t)(next_us - t0));
        t1 = now_us();
        if (t1 - t0 > f->worst[k]) f->worst[k] = t1 - t0;    // for the log
        if ((int32_t)(next_us - t0) > 0 && (int32_t)(next_us - t1) < 0) f->over++;
        // How long a disk image takes depends on where the card has it: up to
        // twice as long for one as for another (PIZERO-399). So learn from it.
        if (k == ZF_READ && z->job.moved != had) {
            uint32_t us = t1 - t0 + 100, *c = z->job.moved - had > ZF_SMALL ? &f->big : &f->small;
            if (us > ZF_US_MOST) us = ZF_US_MOST;
            if (us > *c) *c = us;
        }
        any |= more;
    }
    if (!any && z->active) {
        f->waited++;
        if (f->small > ZF_US_SMALL) f->small -= (f->small - ZF_US_SMALL + 7) / 8;    // no room: ask for less again
    }
}

#endif
