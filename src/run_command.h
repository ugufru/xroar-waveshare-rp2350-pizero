// run_command.h: RUN"X" runs X, whatever kind of program it is (PIZERO-369).
// Pure logic, host-tested with the real ROMs in test/test_coco3_boot. How a
// command runs: src/text_command.h.
//
//   RUN"X"     X.BAS if there is one, exactly as the ROM does it; or else
//              X.BIN, as LOADM"X":EXEC; or else X.DSK: CD into it and run its
//              first program, the one autorun would start
//              or else X.CCC or X.ROM: start the cartridge, as F10 does
//   RUN"X.BIN" or RUN"X.CCC"  that one, whatever else is called X. Machine
//              code takes LOADM's offset: RUN"X.BIN",&H1000
//
// There is no RUNM or RUNP (user, 2026-12-30): one RUN for everything.
// What is in a file decides, not only its name. RUN and RUN 100 are the ROM's.

#ifndef RUN_COMMAND_H
#define RUN_COMMAND_H

#include "copy_command.h"
#include "rsdos_dir.h"

struct run_env {
    const struct copy_env *copy;
    int (*cd)(struct basic_ctx *c, unsigned drive, const char *path);     // 0, or twice a BASIC error
    // Restart with this cartridge. False if it cannot, with why in reply.
    bool (*cart)(const char *path, char *reply, size_t n);
    uint32_t (*frame)(void);            // a number that changes with every frame
    // Instead of closing a file RUN has looked into: LOADM or the ROM's RUN
    // is about to open the same one.
    void (*keep)(void *f, const char *path, uint32_t size);
};

// One look at the card a frame (PIZERO-408). Each costs about 5 ms on the board,
// found or not, and RUN needs several: in one frame they stopped the sound.
// So run_run may be called many times for one RUN. Every time it starts again
// from the top, and the looks already made are answered from this list, in the
// same order. At the first new one in a frame that has had its look, everything
// after is false and run_run says TXTC_MORE. Nothing may be changed before
// run_rested says so.
#define RUN_LOOKS 32                    // more than any RUN makes; past it they are not spread out
struct run {
    const struct run_env *env;
    struct { int val; char *name; } did[RUN_LOOKS];
    uint8_t n, at;
    bool looked, wait;
    uint32_t frame;                     // of the last look
};
static struct run *run_now;             // the card's functions take no context

static inline void run_end(struct run *r) {
    for (int i = 0; i < r->n; i++) free(r->did[i].name);
    r->n = 0;
}
static inline bool run_rested(struct run *r) {
    if (r->looked && r->frame == r->env->frame()) r->wait = true;
    return !r->wait;
}
// The answer from before, or -1: look now, and give it to run_did. 0 while waiting.
static inline int run_look(struct run *r, const char **name) {
    if (r->wait) return 0;
    if (r->at < r->n) { if (name) *name = r->did[r->at].name; return r->did[r->at++].val; }
    if (r->n < RUN_LOOKS && !run_rested(r)) return 0;
    r->looked = true;
    r->frame = r->env->frame();
    return -1;
}
static inline int run_did(struct run *r, int val, const char *name) {
    if (r->n == RUN_LOOKS) return val;
    char *copy = name ? strdup(name) : NULL;
    if (name && !copy) return 0;        // no memory: not found
    r->did[r->n].val = val;
    r->did[r->n++].name = copy;
    r->at = r->n;
    return val;
}
static inline bool run_is_file(const char *path) {
    int v = run_look(run_now, NULL);
    return v >= 0 ? v : run_did(run_now, run_now->env->copy->card->names.is_file(path), NULL);
}
static inline bool run_first(const char *folder, const char *pattern, const char *ext, char *name, size_t n) {
    const char *was = NULL;
    int v = run_look(run_now, &was);
    if (v < 0) {
        v = run_now->env->copy->card->names.first(folder, pattern, ext, name, n);
        return run_did(run_now, v, v ? name : NULL);
    }
    if (v) snprintf(name, n, "%s", was);
    return v;
}

enum { RUN_NONE, RUN_BASIC, RUN_ML, RUN_DISK, RUN_CART };
#define RUN_CARTS "0:/coco/cart"    // looked in when it is not where you are

// Is this the Disk BASIC whose LOADM we know how to enter?
static inline bool run_rom_ok(struct basic_ctx *c) {
    return c->peek(BASIC_R_LOADM) == 0x8D && c->peek(BASIC_R_LOADM + 1) == 0xF6
        && c->peek(BASIC_R_EXEC) == 0x6E && c->peek(BASIC_R_EXEC + 1) == 0x9F;
}

// Ours has a string straight after it, so never a line number or nothing.
static inline bool run_is_ours(struct basic_ctx *c) {
    return run_rom_ok(c) && c->peek(basic_peek16(c, BASIC_CHARAD)) == '"';
}

static inline int run_kind(struct run *r, const char *path) {
    const struct decbs_card *card = r->env->copy->card;
    uint8_t x = dirc_kind_of_ext(path);
    if (x == DIRC_DISK) return RUN_DISK;
    if (x == DIRC_CART || x == DIRC_ROM) return RUN_CART;
    int was = run_look(r, NULL);
    if (was >= 0) return was;                       // RUN_NONE while waiting
    struct ws { uint8_t head[512], tail[5]; } *w = (struct ws *)malloc(sizeof(struct ws));
    if (!w) return run_did(r, RUN_NONE, NULL);
    int kind = RUN_NONE;
    uint32_t size = 0;
    void *f = card->open(path, &size);
    if (f) {
        int n = card->read(f, 0, w->head, 512);
        bool t = size >= 10 && card->read(f, size - 5, w->tail, 5) == 5;
        r->env->keep(f, path, size);
        char ext[3];
        uint8_t type, ascii;
        dirc_ext(strrchr(path, '/') + 1, ext);
        if (decb_is_loadm(w->head, n, t ? w->tail : NULL, size)) kind = RUN_ML;
        else {
            decb_sniff(w->head, n, t ? w->tail : NULL, size, ext, &type, &ascii);
            if (type == DECB_T_BASIC) kind = RUN_BASIC;
        }
    }
    free(w);
    return run_did(r, kind, NULL);
}

// The type of a file on a disk, or -1.
static inline int run_disk_type(const struct copy_env *e, unsigned d, const char name[11]) {
    uint8_t *sec = (uint8_t *)malloc(256);
    int type = -1;
    for (unsigned s = RSDOS_DIR_FIRST_SEC; sec && type < 0 && s <= RSDOS_DIR_LAST_SEC; s++) {
        if (e->read(&d, RSDOS_DIR_TRACK, s, sec)) break;
        int i = 0;
        for (; i < 8 && sec[32 * i] != 0xFF; i++)
            if (!memcmp(sec + 32 * i, name, 11)) { type = sec[32 * i + 11]; break; }
        if (i < 8) break;
    }
    free(sec);
    return type;
}

// Into the disk, and a new line for BASIC that runs its first program.
static inline int run_disk(const struct run_env *e, struct basic_ctx *c, unsigned d, const char *path, char *reply, size_t n) {
    int r = e->cd(c, d, path + 2);
    if (r) return r;
    uint8_t *sec = (uint8_t *)malloc(256);
    if (!sec) return BASIC_E_OM;
    char name[9], line[24];
    int type, got = 0;
    for (unsigned s = RSDOS_DIR_FIRST_SEC; !got && s <= RSDOS_DIR_LAST_SEC; s++)
        got = e->copy->read(&d, RSDOS_DIR_TRACK, s, sec) ? -1 : rsdos_scan_sector(sec, name, &type);
    free(sec);
    if (got != 1) {
        if (!txtc_typed(c)) return BASIC_E_NE;
        snprintf(reply, n, "NO PROGRAM TO RUN ON THIS DISK.\rYOU ARE IN IT NOW: TRY DIR\r");
        return 0;
    }
    int l = snprintf(line, sizeof line, "%c\"%s:%u\"", (char)0x8E, name, d);
    for (int i = 0; i < l + 3; i++) c->poke((uint16_t)(BASIC_LINBUF + i), i < l ? (uint8_t)line[i] : 0);
    return TXTC_LINE;
}

// Restart with the cartridge. A refusal is words when typed, else an error.
static inline int run_cart(const struct run_env *e, struct basic_ctx *c, const char *path, char *reply, size_t n) {
    char why[64] = "";
    if (e->cart(path, why, sizeof why)) return 0;
    if (!txtc_typed(c)) return BASIC_E_IO;
    snprintf(reply, n, "%s\r", why);
    return 0;
}

// A cartridge by that name: where you are, unless that is a disk, then in /coco/cart.
static inline bool run_find_cart(struct run *r, const struct fnm_card *names, const char *here, const char *name, char *path, size_t n) {
    static const char *const ext[2] = { "CCC", "ROM" };
    const char *base[2] = { here ? here : name[0] == '/' ? BRW_ROOT : NULL, strchr(name, '/') ? NULL : RUN_CARTS };
    for (int b = 0; b < 2; b++)
        for (int i = 0; base[b] && i < 2; i++)
            if (fnm_find(names, base[b], name, ext[i], path, n) && run_kind(r, path) == RUN_CART) return true;
    return false;
}

// RUN"Z*" in a disk, whose ROM takes no wildcards: the first BASIC program that
// matches, or else machine code, as a new line with its whole name. 0 for none.
static inline int run_disk_wild(const struct run_env *e, struct basic_ctx *c, unsigned d, const char *pattern) {
    uint8_t *sec = (uint8_t *)malloc(256);
    if (!sec) return BASIC_E_OM;
    char best[2][16] = { "", "" }, name[16], line[40];
    bool end = false;
    for (unsigned s = RSDOS_DIR_FIRST_SEC; !end && s <= RSDOS_DIR_LAST_SEC; s++) {
        if (e->copy->read(&d, RSDOS_DIR_TRACK, s, sec)) { free(sec); return BASIC_E_IO; }
        for (int i = 0; i < 8 && !end; i++) {
            const uint8_t *f = sec + 32 * i;
            end = f[0] == 0xFF;
            if (end || !rsdos_entry_name(f, 0, name, sizeof name)) continue;
            *strrchr(name, ':') = '\0';
            int k = f[11] == RSDOS_ML ? 1 : f[11] == DECB_T_BASIC ? 0 : -1;
            const char *x = k ? "BIN" : "BAS";
            if (k >= 0 && !strchr(name, '"') && fnm_matches(pattern, name, x) && fnm_better(name, best[k], x)) strcpy(best[k], name);
        }
    }
    free(sec);
    if (!best[0][0] && !best[1][0]) return 0;
    int l;
    if (best[0][0]) l = snprintf(line, sizeof line, "\x8E\"%s:%u\"", best[0], d);
    else if (!txtc_typed(c)) return DECBS_E_FN;     // the program could not go on after it
    else l = snprintf(line, sizeof line, "\xD3M\"%s:%u\":\xA2", best[1], d);
    for (int i = 0; i < l + 3; i++) c->poke((uint16_t)(BASIC_LINBUF + i), i < l ? (uint8_t)line[i] : 0);
    return TXTC_LINE;
}

// The same, as one of RUN's looks.
static inline int run_type(struct run *r, unsigned d, const char name[11]) {
    int v = run_look(r, NULL);
    return (v >= 0 ? v : run_did(r, run_disk_type(r->env->copy, d, name) + 1, NULL)) - 1;
}

static inline int run_pick(struct run *r, struct basic_ctx *c, const char *arg, char *reply, size_t n) {
    const struct run_env *e = r->env;
    const struct decbs_card *card = e->copy->card;
    const struct fnm_card names = { run_is_file, card->names.is_folder, run_first };
    char name[256], path[BRW_PATH_MAX];
    unsigned d = c->peek(DECB_DEFDRV) & 3;
    snprintf(name, sizeof name, "%s", arg ? arg : "");
    if (!fnm_drive(name, &d) || !name[0]) return TXTC_ROM;
    const char *here = card->folder(d);
    if (!here && name[0] != '/') {
        char n11[11];
        if (!e->copy->is_disk(d)) return TXTC_ROM;
        if (strpbrk(name, "*?")) {
            if (run_look(r, NULL) < 0) { int v = run_disk_wild(e, c, d, name); if (v) return v; run_did(r, 0, NULL); }
        }
        else if (rsdos_name11(name, n11)) {
            int type;
            bool plain = !memcmp(n11 + 8, "   ", 3);
            if (plain) memcpy(n11 + 8, "BAS", 3);
            if ((type = run_type(r, d, n11)) < 0 && plain) {
                memcpy(n11 + 8, "BIN", 3);
                type = run_type(r, d, n11);
            }
            if (type >= 0) return type == RSDOS_ML && (!plain || n11[9] == 'I') ? TXTC_LOADM : TXTC_ROM;
        }
        return run_find_cart(r, &names, NULL, name, path, sizeof path) && run_rested(r) ? run_cart(e, c, path, reply, n) : TXTC_ROM;
    }
    // Each is looked for the way the command that will load it looks, so that
    // both find the same file.
    static const char *const ext[3] = { "BAS", "BIN", "DSK" }, *const all[5] = { "BAS", "BIN", "DSK", "CCC", "ROM" };
    bool wild = strpbrk(name, "*?") != NULL;
    for (int i = 0; i < 3; i++) {
        if (!fnm_find(&names, here ? here : BRW_ROOT, name, ext[i], path, sizeof path)) continue;
        // A pattern finds some file even when none has this extension: leave
        // one of a later kind for its turn.
        bool later = false;
        for (int j = 0; wild && j < 5; j++) later |= j != i && fnm_has_ext(path, all[j]);
        if (later) continue;
        int kind = run_kind(r, path);
        if (!run_rested(r)) return TXTC_MORE;
        if (kind == RUN_CART) return run_cart(e, c, path, reply, n);
        if (kind == RUN_DISK) return run_disk(e, c, d, path, reply, n);
        if (i == 0 && (kind == RUN_BASIC || (kind == RUN_NONE && !wild))) return TXTC_ROM;
        if (i == 1 && kind == RUN_ML) return TXTC_LOADM;
    }
    if (run_find_cart(r, &names, here, name, path, sizeof path) && run_rested(r)) return run_cart(e, c, path, reply, n);
    return TXTC_ROM;                                // which says what is wrong
}

static inline int run_run(struct run *r, struct basic_ctx *c, const char *arg, char *reply, size_t n) {
    run_now = r;
    r->at = 0;
    r->wait = false;
    int v = run_pick(r, c, arg, reply, n);
    // What the ROM does next looks at the card too, so that waits as well.
    if (r->wait || ((v == TXTC_ROM || v == TXTC_LOADM) && !run_rested(r))) return TXTC_MORE;
    return v;
}

#endif  // RUN_COMMAND_H
