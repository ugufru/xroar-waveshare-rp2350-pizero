// drive_command.h: DRIVE as the CoCo SDC spells it (PIZERO-367). Pure logic,
// host-tested with the real ROMs in test/test_coco3_boot. How a command runs:
// src/text_command.h.
//
//   DRIVE                  what is in each drive
//   DRIVE 1,"BACH.DSK"     put a disk or a folder in one
//   DRIVE 1,UNLOAD         empty it
//   DRIVE 1                the ROM's: use that drive from now on
//
// A name is looked for where you are (the folder a disk is in, when you are in
// one), then in /coco/dsk. Like CD this lasts until power-off.

#ifndef DRIVE_COMMAND_H
#define DRIVE_COMMAND_H

#include "copy_command.h"

struct drive_env {
    const struct decbs_card *card;
    const char *(*path)(unsigned drive);            // what is in it, or NULL
    bool (*locked)(unsigned drive);
    // Fill it, or with NULL empty it. 0, or twice a BASIC error.
    int (*put)(struct basic_ctx *c, unsigned drive, const char *path);
};

// Ours are DRIVE alone and one with a comma. The ROM's has none.
static inline bool drive_is_ours(struct basic_ctx *c) {
    if (basic_at_end(c)) return true;
    bool quoted = false;
    int depth = 0;
    for (uint16_t p = basic_peek16(c, BASIC_CHARAD);; p++) {
        uint8_t t = c->peek(p);
        if (!t || (t == ':' && !quoted)) return false;
        if (t == '"') quoted = !quoted;
        if (quoted) continue;
        if (t == '(') depth++;
        if (t == ')') depth--;
        if (t == ',' && !depth) return true;
    }
}

static inline bool drive_find(const struct decbs_card *card, const char *base, const char *name, char *path, size_t n) {
    if (fnm_find(&card->names, base, name, "DSK", path, n) && dirc_kind_of_ext(path) == DIRC_DISK) return true;
    return brw_go(base, name, path, n) && (brw_is_root(path) || card->names.is_folder(path));
}

// t->num is the drive; arg NULL is the list, unless t->unload. *at counts its lines.
static inline int drive_run(const struct drive_env *e, struct basic_ctx *c, const struct txtc *t, const char *arg,
                            unsigned *at, char *reply, size_t n) {
    if (t->unload) return e->put(c, t->num, NULL);
    unsigned now = c->peek(DECB_DEFDRV) & 3;
    if (!arg) {
        if (*at == 4) {
            if (now) snprintf(reply, n, "YOU ARE IN DRIVE %u\r", now);
            return 0;
        }
        unsigned d = (*at)++;
        const char *p = e->path(d);
        snprintf(reply, n, "%u: %s%s\r", d, p ? p + 2 : "EMPTY", p && e->locked(d) ? " (LOCKED)" : "");
        for (; *reply; reply++) *reply = decb_upper(*reply);
        return TXTC_PRINT;
    }
    if (!arg[0] || strpbrk(arg, ":<>|\"\\")) return DECBS_E_FN;
    char here[BRW_PATH_MAX], path[BRW_PATH_MAX];
    const char *p = e->path(now);
    snprintf(here, sizeof here, "%s", p ? p : BRW_ROOT);
    if (p && !e->card->folder(now)) brw_up(here);   // in a disk: the folder it is in
    if (!drive_find(e->card, here, arg, path, sizeof path)
        && (arg[0] == '/' || !drive_find(e->card, "0:/coco/dsk", arg, path, sizeof path))) return BASIC_E_NE;
    return e->put(c, t->num, path);
}

#endif  // DRIVE_COMMAND_H
