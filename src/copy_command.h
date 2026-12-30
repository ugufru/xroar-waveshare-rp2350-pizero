// copy_command.h: COPY and RENAME where a folder is involved (PIZERO-357, 358).
// Pure logic, host-tested with the real ROMs in test/test_coco3_boot; the card
// is behind struct copy_env. How a command runs: src/text_command.h.
//
//   COPY"A.BAS" TO "B.BAS"       a second one; also paths, either side
//   COPY"A.BAS" TO "GAMES"       the same name, in that folder
//   COPY"A.BAS:1" TO "0"         or TO 0: the same name, on drive 0
//   COPY"*.BAS:1" TO 0           asks first, when typed
//   RENAME"A.BAS" TO "B.BAS"     also moves: the new name is a path too
//
// Either side can be a folder or the inside of a .DSK. With plain names and a
// disk on both sides the command is the ROM's. A name that is taken is
// ?AE ERROR, as in the ROM. A copy has a temporary name, or no directory
// entry, until it is whole.

#ifndef COPY_COMMAND_H
#define COPY_COMMAND_H

#include <stdlib.h>

#include "decb_steps.h"
#include "rsdos_file.h"
#include "text_command.h"

enum { COPY_E_AE = 0x42 };

struct copy_env {
    const struct decbs_card *card;
    bool (*is_disk)(unsigned drive);                // a disk image, not a folder or nothing
    bool (*disk_locked)(unsigned drive);
    rsdos_read_fn read;                             // ctx is the drive: unsigned *
    rsdos_write_fn write;
    // The first file in folder after `after` by name that matches; "" to start.
    bool (*next)(const char *folder, const char *pattern, const char *after, char *name, size_t n);
    int (*rename)(const char *from, const char *to);    // 0, or twice a BASIC error
};

struct copy_side { bool disk; unsigned drive; char name[256]; };

struct copy {
    const struct copy_env *env;
    bool ready, busy, wild;
    struct copy_side s, d;
    char folder[BRW_PATH_MAX], pattern[BRW_PATH_MAX];   // a wildcard's
    char leaf[BRW_PATH_MAX];                        // the file being copied, or the last one
    int entry;                                      // or its place in the disk's directory
    unsigned count;
    void *in, *out;                                 // card files, NULL for a disk side
    uint32_t size, at;
    uint8_t first, type, ascii;
    char n11[11];
    struct rsdos_plan plan;
    uint8_t sfat[256], dfat[256], sec[256];
};

static inline void copy_abort(struct copy *k) {
    if (k->in) k->env->card->close(k->in);
    if (k->out) k->env->card->finish(k->out, false);
    k->in = k->out = NULL;
    k->busy = false;
}

static inline bool copy_side(const struct copy_env *e, struct basic_ctx *c, const char *text, struct copy_side *s) {
    s->drive = c->peek(DECB_DEFDRV) & 3;
    if (strlen(text) >= sizeof s->name) return false;
    strcpy(s->name, text);
    if (!fnm_drive(s->name, &s->drive)) return false;
    s->disk = !e->card->folder(s->drive) && s->name[0] != '/';
    return true;
}

static inline const char *copy_here(const struct copy_env *e, const struct copy_side *s) {
    const char *h = e->card->folder(s->drive);
    return h ? h : BRW_ROOT;
}

// Is it a folder, or nothing but a drive? Then the file keeps its name.
static inline bool copy_place(const struct copy_env *e, const struct copy_side *s, char *path, size_t n) {
    if (s->disk) return !s->name[0];
    return brw_go(copy_here(e, s), s->name, path, n) && (brw_is_root(path) || e->card->names.is_folder(path));
}

// The path a file gets there. 0, or twice a BASIC error.
static inline int copy_target(const struct copy_env *e, const struct copy_side *d, const char *leaf, char *path, size_t n) {
    char dir[BRW_PATH_MAX];
    if (copy_place(e, d, dir, sizeof dir)) { if (!brw_join(dir, leaf, path, n)) return DECBS_E_FN; }
    else {
        if (strpbrk(d->name, "*?<>|\"\\")) return DECBS_E_FN;
        if (!fnm_new(&e->card->names, copy_here(e, d), d->name, "", path, n)) return BASIC_E_NE;
    }
    return strlen(path) + 5 > n ? DECBS_E_FN : 0;   // .tmp
}

// The next entry of the source disk that matches, into leaf and the rest.
static inline int copy_disk_next(struct copy *k) {
    char want[11];
    if (!k->wild && !rsdos_name11(k->s.name, want)) return DECBS_E_FN;
    int loaded = -1;
    while (++k->entry < 72) {
        if (loaded != k->entry / 8) {
            loaded = k->entry / 8;
            if (k->env->read(&k->s.drive, RSDOS_FAT_TRACK, (unsigned)(3 + loaded), k->sec)) return BASIC_E_IO;
        }
        const uint8_t *e = k->sec + 32 * (k->entry % 8);
        if (e[0] == 0xFF) break;
        char name[16];
        if (!rsdos_entry_name(e, 0, name, sizeof name)) continue;
        *strrchr(name, ':') = '\0';
        if (k->wild ? !dirc_match(k->s.name, name) : memcmp(e, want, 11) != 0) continue;
        strcpy(k->leaf, name);
        k->first = e[13]; k->type = e[11]; k->ascii = e[12];
        return rsdos_file_size(k->sfat, e, &k->size) == RSDOS_OK ? 0 : BASIC_E_IO;
    }
    return BASIC_E_NE;
}

static inline bool copy_read(struct copy *k, uint32_t off, uint8_t *out, int n) {       // n at most 256
    if (k->in) return k->env->card->read(k->in, off, out, n) == n;
    unsigned t, s;
    return rsdos_chain_ts(k->sfat, k->first, off / 256, &t, &s) && !k->env->read(&k->s.drive, t, s, out);
}

// Find the next source file and open both ends. BASIC_E_NE when there is none.
static inline int copy_open(struct copy *k) {
    const struct copy_env *e = k->env;
    char from[BRW_PATH_MAX], to[BRW_PATH_MAX];
    int r;
    if (k->s.disk) { if ((r = copy_disk_next(k))) return r; }
    else {
        if (k->wild) {
            char last[BRW_PATH_MAX];
            strcpy(last, k->leaf);
            if (!e->next(k->folder, k->pattern, last, k->leaf, sizeof k->leaf)) return BASIC_E_NE;
            if (!brw_join(k->folder, k->leaf, from, sizeof from)) return DECBS_E_FN;
        } else {
            if (!fnm_find(&e->card->names, copy_here(e, &k->s), k->s.name, "", from, sizeof from)) return BASIC_E_NE;
            strcpy(k->leaf, strrchr(from, '/') + 1);
        }
    }
    if (!k->d.disk) {
        if ((r = copy_target(e, &k->d, k->leaf, to, sizeof to))) return r;
        if (e->card->names.is_file(to)) return COPY_E_AE;
    } else if (!rsdos_name11(k->d.name[0] ? k->d.name : k->leaf, k->n11)) return DECBS_E_FN;
    if (!k->s.disk && !(k->in = e->card->open(from, &k->size))) return BASIC_E_IO;
    k->busy = true;
    k->at = 0;
    if (!k->d.disk) {
        uint8_t err = BASIC_E_IO;
        k->out = e->card->create(to, &err);
        return k->out ? 0 : err;
    }
    if (k->in) {                                    // the type its entry should say
        uint8_t tail[5];
        int n = k->size < 256 ? (int)k->size : 256;
        bool t = k->size >= 10;
        if ((n && !copy_read(k, 0, k->sec, n)) || (t && !copy_read(k, k->size - 5, tail, 5))) return BASIC_E_IO;
        decb_sniff(k->sec, n, t ? tail : NULL, k->size, k->n11 + 8, &k->type, &k->ascii);
    }
    r = rsdos_plan_file(e->read, &k->d.drive, k->n11, k->size, &k->plan, k->sec, k->dfat);
    if (r == RSDOS_FULL) return DECBS_E_DF;
    if (r) return BASIC_E_IO;
    return k->plan.old >= 0 ? COPY_E_AE : 0;
}

// A few sectors more, or the end of the file.
static inline int copy_some(struct copy *k) {
    const struct copy_env *e = k->env;
    for (int i = 0; i < 8 && k->at < k->size; i++) {
        int n = k->size - k->at < 256 ? (int)(k->size - k->at) : 256;
        if (!copy_read(k, k->at, k->sec, n)) return BASIC_E_IO;
        if (k->out) { if (!e->card->write(k->out, k->sec, n)) return DECBS_E_DF; }
        else {
            unsigned t, s;
            memset(k->sec + n, 0, (size_t)(256 - n));
            rsdos_plan_ts(&k->plan, k->at / 256, &t, &s);
            if (e->write(&k->d.drive, t, s, k->sec)) return BASIC_E_IO;
        }
        k->at += (uint32_t)n;
    }
    if (k->at < k->size) return TXTC_MORE;
    if (k->in) { e->card->close(k->in); k->in = NULL; }
    if (k->out) {
        void *o = k->out;
        k->out = NULL;
        if (!e->card->finish(o, true)) return BASIC_E_IO;
    } else if (rsdos_commit_file(e->read, e->write, &k->d.drive, k->n11, k->type, k->ascii, &k->plan, k->sec, k->dfat)) return BASIC_E_IO;
    k->busy = false;
    k->count++;
    return 0;
}

// COPY's work, one part a call. env is set and the rest zero before the first.
static inline int copy_run(struct copy *k, struct basic_ctx *c, const char *arg, const char *to, char *reply, size_t n) {
    const struct copy_env *e = k->env;
    if (!k->ready) {
        if (!arg || !arg[0] || !copy_side(e, c, arg, &k->s)) return TXTC_ROM;
        if (!to && k->s.disk) return TXTC_ROM;
        if (!to) return BASIC_E_SN;
        if (!copy_side(e, c, to, &k->d)) return TXTC_ROM;
        // A bare drive number: "0" as well as 0.
        if (k->d.name[0] >= '0' && k->d.name[0] <= '3' && !k->d.name[1]) {
            char n1[4] = { ':', k->d.name[0], 0, 0 };
            copy_side(e, c, n1, &k->d);
        }
        k->wild = strpbrk(k->s.name, "*?") != NULL;
        if (k->s.disk && k->d.disk && !k->wild && k->d.name[0]) return TXTC_ROM;
        if ((k->s.disk && !e->is_disk(k->s.drive)) || (k->d.disk && !e->is_disk(k->d.drive))) return BASIC_E_IO;
        if (k->d.disk ? e->disk_locked(k->d.drive) : e->card->folder(k->d.drive) && k->d.name[0] != '/' && e->card->locked(k->d.drive)) return DECBS_E_WP;
        // With a file open there Disk BASIC has its own copy of the FAT.
        if ((k->s.disk && decb_files_open(c, k->s.drive)) || (k->d.disk && decb_files_open(c, k->d.drive))) return BASIC_E_AO;
        if (k->s.disk && e->read(&k->s.drive, RSDOS_FAT_TRACK, RSDOS_FAT_SECTOR, k->sfat)) return BASIC_E_IO;
        k->entry = -1;
        if (k->wild) {
            char dir[BRW_PATH_MAX];
            if (!copy_place(e, &k->d, dir, sizeof dir)) return DECBS_E_FN;
            if (!k->s.disk) {
                if (!brw_go(copy_here(e, &k->s), k->s.name, k->folder, sizeof k->folder)) return BASIC_E_NE;
                strcpy(k->pattern, strrchr(k->folder, '/') + 1);
                brw_up(k->folder);
                if (strpbrk(k->folder, "*?")) return BASIC_E_NE;
            }
        }
        k->ready = true;
        if (k->wild && txtc_typed(c)) {
            unsigned hits = 0;
            if (k->s.disk) { int r; while (!(r = copy_disk_next(k))) hits++; if (r != BASIC_E_NE) return r; k->entry = -1; }
            else {
                char last[BRW_PATH_MAX] = "";
                while (e->next(k->folder, k->pattern, last, k->leaf, sizeof k->leaf)) { hits++; strcpy(last, k->leaf); }
            }
            k->leaf[0] = 0;
            if (!hits) return BASIC_E_NE;
            snprintf(reply, n, "COPY %u FILE%s? ", hits, hits == 1 ? "" : "S");
            return TXTC_ASK;
        }
    }
    int r = k->busy ? copy_some(k) : copy_open(k);
    if (!k->busy && r == BASIC_E_NE && k->wild && k->count) return 0;       // no more of them
    if (!r) return k->busy || k->wild ? TXTC_MORE : 0;
    if (r != TXTC_MORE) copy_abort(k);
    return r;
}

static inline int rename_run(const struct copy_env *e, struct basic_ctx *c, const char *arg, const char *to) {
    struct sides { struct copy_side s, d; } *w;
    if (!arg || !to || !arg[0] || !to[0]) return TXTC_ROM;
    if (!(w = (struct sides *)malloc(sizeof *w))) return BASIC_E_OM;
    char from[BRW_PATH_MAX], path[BRW_PATH_MAX];
    int r = 0;
    if (!copy_side(e, c, arg, &w->s)) r = TXTC_ROM;
    else {
        unsigned d = w->s.drive;                    // the new name is on the same drive unless it says
        if (!copy_side(e, c, to, &w->d)) r = TXTC_ROM;
        else if (!strchr(to, ':')) { w->d.drive = d; w->d.disk = !e->card->folder(d) && w->d.name[0] != '/'; }
        if (!r && w->s.disk && w->d.disk) r = TXTC_ROM;
        else if (!r && (w->s.disk || w->d.disk)) r = DECBS_E_FN;            // that is COPY's work
    }
    if (!r && strpbrk(w->s.name, "*?")) r = DECBS_E_FN;
    if (!r && ((e->card->folder(w->s.drive) && w->s.name[0] != '/' && e->card->locked(w->s.drive))
            || (e->card->folder(w->d.drive) && w->d.name[0] != '/' && e->card->locked(w->d.drive)))) r = DECBS_E_WP;
    if (!r && !fnm_find(&e->card->names, copy_here(e, &w->s), w->s.name, "", from, sizeof from)
           && !(brw_go(copy_here(e, &w->s), w->s.name, from, sizeof from) && !brw_is_root(from) && e->card->names.is_folder(from))) r = BASIC_E_NE;
    if (!r) {
        r = copy_target(e, &w->d, strrchr(from, '/') + 1, path, sizeof path);
        size_t l = strlen(from);
        // A folder named again in other capitals is not a move into itself.
        if (r == 0 && !strncasecmp(path, from, l) && path[l] == '/') {
            if (!brw_go(copy_here(e, &w->d), w->d.name, path, sizeof path) || strcasecmp(path, from)) r = DECBS_E_FN;
        }
        if (!r && strcasecmp(from, path) && (e->card->names.is_file(path) || e->card->names.is_folder(path))) r = COPY_E_AE;
        if (!r) r = e->rename(from, path);
    }
    free(w);
    return r;
}

#endif  // COPY_COMMAND_H
