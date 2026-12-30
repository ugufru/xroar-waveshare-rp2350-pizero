// text_command.h: a BASIC command that takes one optional string, does one
// thing on the card and may print a line: CD (PIZERO-365), EDIT (378). Pure logic,
// host-tested with the real ROMs in test/test_coco3_boot. How a command
// runs: lib/coco_machine/src/basic_words.h.

#ifndef TEXT_COMMAND_H
#define TEXT_COMMAND_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "../lib/coco_machine/src/basic_words.h"

struct txtc;
// Do it. arg is NULL when none was given. Leave a line for the screen, ending
// in 13, in reply ("" for none). 0, or twice a BASIC error number.
typedef int (*txtc_fn)(struct basic_ctx *c, const char *arg, char *reply, size_t n);

struct txtc {
    txtc_fn run;
    uint8_t step;
    uint16_t wait;                  // then pause this long (BASIC_R_DELAY), before the next statement
    uint16_t outpos;
    char arg[256], out[128];
};

static inline void txtc_begin(struct txtc *t, txtc_fn run) { memset(t, 0, sizeof *t); t->run = run; }

static inline bool txtc_step(struct txtc *t, struct basic_ctx *c) {
    bool given = true;
    for (;;) switch (t->step) {
    case 0:
        if (basic_at_end(c)) { given = false; t->step = 3; break; }
        t->step = 1;
        basic_call(c, BASIC_R_EVAL);
        return true;
    case 1:
        t->step = 2;
        basic_call(c, BASIC_R_STRING);              // ?TM ERROR for a number
        return true;
    case 2:
        for (unsigned i = 0; i < c->b; i++) t->arg[i] = (char)c->peek((uint16_t)(c->x + i));
        t->arg[c->b] = 0;
        t->step = 3;
        break;
    case 3: {
        if (!basic_at_end(c)) { basic_error(c, BASIC_E_SN); return false; }
        int e = t->run(c, given ? t->arg : NULL, t->out, sizeof t->out);
        if (e) { basic_error(c, (uint8_t)e); return false; }
        t->step = 4;
        break;
    }
    default:
        if (t->out[t->outpos]) { c->a = (uint8_t)t->out[t->outpos++]; basic_call(c, BASIC_R_PUT); return true; }
        if (t->wait) { c->x = t->wait; t->wait = 0; basic_call(c, BASIC_R_DELAY); return true; }
        basic_done(c);
        return false;
    }
}

// EDIT is Extended BASIC's too: EDIT 10 edits line 10. Ours is followed by a
// string, so never by a digit, a dot or nothing.
static inline bool txtc_edit_is_ours(struct basic_ctx *c) {
    uint8_t t = c->peek(basic_peek16(c, BASIC_CHARAD));
    return !basic_at_end(c) && t != '.' && !(t >= '0' && t <= '9');
}
// Long enough that the main loop has opened the editor, and so stopped the
// machine, before the next statement: over a frame at double speed.
#define TXTC_EDIT_WAIT 5000

// Disk BASIC's count of files open on a drive: the first byte of its copy of
// the drive's FAT (disk11.rom $C755, $C79D). Moving then would write one
// disk's FAT to another.
#define DECB_DEFDRV 0x095A
static inline bool decb_files_open(struct basic_ctx *c, unsigned drive) {
    return c->peek((uint16_t)(0x0800 + 0x4A * drive)) != 0;
}

#endif  // TEXT_COMMAND_H
