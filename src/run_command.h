// run_command.h: RUN"X" runs X, whatever kind of program it is (PIZERO-369).
// Pure logic, host-tested with the real ROMs in test/test_coco3_boot. How a
// command runs: src/text_command.h.
//
//   RUN"X"     X.BAS if there is one, exactly as the ROM does it; or else
//              X.BIN, as LOADM"X":EXEC; or else X.DSK: CD into it and run its
//              first program, the one autorun would start
//   RUNM"X"    X.BIN, without looking for the others; takes LOADM's offset
//
// What is in a file decides, not only its name. RUN and RUN 100 are the ROM's.

#ifndef RUN_COMMAND_H
#define RUN_COMMAND_H

#include "copy_command.h"
#include "rsdos_dir.h"

struct run_env {
    const struct copy_env *copy;
    int (*cd)(struct basic_ctx *c, unsigned drive, const char *path);     // 0, or twice a BASIC error
};

enum { RUN_NONE, RUN_BASIC, RUN_ML, RUN_DISK };

// Is this the Disk BASIC whose LOADM we know how to enter?
static inline bool run_rom_ok(struct basic_ctx *c) {
    return c->peek(BASIC_R_LOADM) == 0x8D && c->peek(BASIC_R_LOADM + 1) == 0xF6
        && c->peek(BASIC_R_EXEC) == 0x6E && c->peek(BASIC_R_EXEC + 1) == 0x9F;
}

// At the start of the statement: TXTC_ROM (not ours), TXTC_LOADM (RUNM: the
// text pointer is now at its name), or 0, look at the name.
static inline int run_start(struct basic_ctx *c) {
    uint16_t p = basic_peek16(c, BASIC_CHARAD);
    uint8_t ch = c->peek(p);
    if (!run_rom_ok(c)) return TXTC_ROM;
    if (ch == '"') return 0;
    if (ch != 'M') return TXTC_ROM;
    do p++; while (c->peek(p) == ' ');
    c->poke(BASIC_CHARAD, (uint8_t)(p >> 8));
    c->poke(BASIC_CHARAD + 1, (uint8_t)p);
    return TXTC_LOADM;
}

static inline int run_kind(const struct decbs_card *card, const char *path) {
    if (dirc_kind_of_ext(path) == DIRC_DISK) return RUN_DISK;
    struct ws { uint8_t head[512], tail[5]; } *w = (struct ws *)malloc(sizeof(struct ws));
    if (!w) return RUN_NONE;
    int kind = RUN_NONE;
    uint32_t size = 0;
    void *f = card->open(path, &size);
    if (f) {
        int n = card->read(f, 0, w->head, 512);
        bool t = size >= 10 && card->read(f, size - 5, w->tail, 5) == 5;
        card->close(f);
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
    return kind;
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

static inline int run_run(const struct run_env *e, struct basic_ctx *c, const char *arg, char *reply, size_t n) {
    const struct decbs_card *card = e->copy->card;
    char name[256], path[BRW_PATH_MAX];
    unsigned d = c->peek(DECB_DEFDRV) & 3;
    snprintf(name, sizeof name, "%s", arg ? arg : "");
    if (!fnm_drive(name, &d) || !name[0]) return TXTC_ROM;
    const char *here = card->folder(d);
    if (!here && name[0] != '/') {
        char n11[11];
        if (!e->copy->is_disk(d) || !rsdos_name11(name, n11)) return TXTC_ROM;
        if (memcmp(n11 + 8, "   ", 3)) return run_disk_type(e->copy, d, n11) == RSDOS_ML ? TXTC_LOADM : TXTC_ROM;
        memcpy(n11 + 8, "BAS", 3);
        if (run_disk_type(e->copy, d, n11) >= 0) return TXTC_ROM;
        memcpy(n11 + 8, "BIN", 3);
        return run_disk_type(e->copy, d, n11) == RSDOS_ML ? TXTC_LOADM : TXTC_ROM;
    }
    // Each is looked for the way the command that will load it looks, so that
    // both find the same file.
    static const char *const ext[3] = { "BAS", "BIN", "DSK" };
    bool wild = strpbrk(name, "*?") != NULL;
    for (int i = 0; i < 3; i++) {
        if (!fnm_find(&card->names, here ? here : BRW_ROOT, name, ext[i], path, sizeof path)) continue;
        int kind = run_kind(card, path);
        if (kind == RUN_DISK) return run_disk(e, c, d, path, reply, n);
        if (i == 0 && (kind == RUN_BASIC || (kind == RUN_NONE && !wild))) return TXTC_ROM;
        if (i == 1 && kind == RUN_ML) return TXTC_LOADM;
    }
    return TXTC_ROM;                                // which says what is wrong
}

#endif  // RUN_COMMAND_H
