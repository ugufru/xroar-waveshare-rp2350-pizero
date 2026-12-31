// save_command.h: SAVE by itself saves again to the file last loaded or saved
// (PIZERO-389). Pure logic, host-tested with the real ROMs in
// test/test_coco3_boot. decb_steps.h keeps the name (struct decbs_last). This
// sets it up as the ROM's parser would have, and enters the ROM's SAVE just
// after that, so the ROM does the saving.

#ifndef SAVE_COMMAND_H
#define SAVE_COMMAND_H

#include "folder_command.h"

#define SAVE_NAMED 0xC9E8               // SAVE, its name parsed: at the end of the statement it saves tokens
#define SAVE_TEXT  0xC9FE               // or as text, once $0957 says so

static inline bool save_is_ours(struct basic_ctx *c) {
    return basic_at_end(c) && c->peek(SAVE_NAMED) == 0x9E && c->peek(SAVE_NAMED + 1) == 0x8A
        && c->peek(SAVE_TEXT) == 0x8D && c->peek(SAVE_TEXT + 1) == 0x04 && c->peek(SAVE_TEXT + 2) == 0x4F;
}

// NEW and CLOAD: what is in memory from now on is not that file.
static inline void save_forget(struct decbs *s, struct basic_ctx *c, bool cload) {
    if (!cload || c->peek(basic_peek16(c, BASIC_CHARAD)) != 'M') s->last.set = false;
}

static inline int save_run(struct decbs *s, struct basic_ctx *c, bool *said, char *reply, size_t n) {
    const struct decbs_last *l = &s->last;
    const uint16_t text = basic_peek16(c, 0x0019);
    const char *no = !l->set ? "NO NAME YET: SAVE\"NAME\"\r" : !basic_peek16(c, text) ? "NO PROGRAM TO SAVE\r" : NULL;
    if (no) { snprintf(reply, n, "%s", no); return folder_say(c, DECBS_E_FN); }
    unsigned drive = c->peek(DECB_DEFDRV) & 3;
    if (l->disk) {                                  // in whichever drive that disk is now
        for (drive = 0; drive < 4; drive++) {
            const char *p = s->card->folder(drive) ? NULL : s->card->holds(drive);
            if (p && !strcmp(p, l->path)) break;
        }
        if (drive == 4) {
            snprintf(reply, n, "%s IS NOT IN A DRIVE\r", strrchr(l->path, '/') + 1);
            for (; *reply; reply++) *reply = decb_upper(*reply);
            return folder_say(c, BASIC_E_NE);
        }
    }
    if (!*said && txtc_typed(c)) {
        *said = true;
        if (l->disk) snprintf(reply, n, "SAVING %.*s.%.3s IN %s\r", (int)strcspn(l->n11, " ") < 8 ? (int)strcspn(l->n11, " ") : 8, l->n11, l->n11 + 8, l->path + 2);
        else snprintf(reply, n, "SAVING %s\r", l->path + 2);
        for (; *reply; reply++) *reply = decb_upper(*reply);
        return TXTC_PRINT;
    }
    s->named = !l->disk;
    if (!l->disk) {
        snprintf(s->name, sizeof s->name, "%s", l->path + 2);
        s->ext[0] = 0;                              // the name has its own, or none
        s->drive = (uint8_t)drive;
        fnm_stand_in(strrchr(s->name, '/') + 1, "BAS", s->stand_in);
    }
    for (int i = 0; i < 11; i++) c->poke((uint16_t)(0x094C + i), (uint8_t)(l->disk ? l->n11 : s->stand_in)[i]);
    c->poke(0x00EB, (uint8_t)drive);
    c->poke(0x0957, 0);
    c->poke(0x0958, 0xFF);
    c->pc = l->ascii ? SAVE_TEXT : SAVE_NAMED;
    return TXTC_JUMP;
}

#endif  // SAVE_COMMAND_H
