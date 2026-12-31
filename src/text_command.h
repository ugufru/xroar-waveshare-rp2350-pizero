// text_command.h: a BASIC command that takes one optional string (or two,
// with TO between), does one
// thing on the card and may print a line: CD (PIZERO-365), EDIT (378), KILL (356),
// RENAME (357), COPY (358). Pure logic,
// host-tested with the real ROMs in test/test_coco3_boot. How a command
// runs: lib/coco_machine/src/basic_words.h.

#ifndef TEXT_COMMAND_H
#define TEXT_COMMAND_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "../lib/coco_machine/src/basic_words.h"

struct txtc;
#define TXTC_UNLOAD 0xDB            // and UNLOAD
#define TXTC_TO    0xA5             // the word TO, as BASIC stores it
#define TXTC_PAUSE 900              // between parts: about half a frame
// Do it. arg is NULL when none was given. Leave a line for the screen, ending
// in 13, in reply ("" for none). 0, or twice a BASIC error number, or:
//   TXTC_ROM   not ours: the ROM does the whole command (t->rom is then set,
//              and start must let the next statement by)
//   TXTC_ASK   reply is a question; the second function runs if the answer is Y
//   TXTC_MORE  only part is done; call the same function again
//   TXTC_LOADM the ROM does LOADM and EXEC with the same argument
//   TXTC_LINE  there is a new line at BASIC_LINBUF: go on with that
//   TXTC_JUMP  the function set c->pc: the ROM goes on there
//   TXTC_PRINT print reply, then call the same function again
//   TXTC_KEY   the same, but wait for a key first and take reply off the
//              screen again; BREAK ends the command
enum { TXTC_ROM = 0x100, TXTC_ASK, TXTC_MORE, TXTC_LOADM, TXTC_LINE, TXTC_PRINT, TXTC_KEY, TXTC_JUMP };
typedef int (*txtc_fn)(struct basic_ctx *c, const char *arg, const char *to, char *reply, size_t n);

struct txtc {
    txtc_fn run, yes;
    uint16_t at, args;              // where the statement begins, and its argument
    bool tail;                      // more may follow the string: the ROM will read it
    bool given, asking, again, rom, key;
    bool drive, unload;             // drive: a number and a comma come first, then a string or UNLOAD
    uint8_t num;                    // the number
    bool two, given2;               // two: there may be a TO and a second one, a string or a drive
    uint8_t step;
    uint16_t wait;                  // then pause this long (BASIC_R_DELAY), before the next statement
    uint16_t outpos;
    char arg[256], to[256], out[128];
};

static inline void txtc_begin(struct txtc *t, txtc_fn run) { memset(t, 0, sizeof *t); t->run = run; }

// At the prompt, not in a program: someone is there to answer.
static inline bool txtc_typed(struct basic_ctx *c) { return c->peek(BASIC_CURLIN) == 0xFF && c->peek(BASIC_DEVNUM) == 0; }

static inline bool txtc_step(struct txtc *t, struct basic_ctx *c) {
    for (;;) switch (t->step) {
    case 0:
        t->args = basic_peek16(c, BASIC_CHARAD);
        if (basic_at_end(c)) { t->step = 3; break; }
        t->step = t->drive ? 10 : 1;
        basic_call(c, BASIC_R_EVAL);
        return true;
    case 1:
        t->step = 2;
        basic_call(c, BASIC_R_STRING);              // ?TM ERROR for a number
        return true;
    case 2:
        for (unsigned i = 0; i < c->b; i++) t->arg[i] = (char)c->peek((uint16_t)(c->x + i));
        t->arg[c->b] = 0;
        t->given = true;
        t->step = 3;
        if (!t->two || c->peek(basic_peek16(c, BASIC_CHARAD)) != TXTC_TO) break;
        {
            uint16_t p = (uint16_t)(basic_peek16(c, BASIC_CHARAD) + 1);
            c->poke(BASIC_CHARAD, (uint8_t)(p >> 8));
            c->poke(BASIC_CHARAD + 1, (uint8_t)p);
        }
        t->step = 6;
        basic_call(c, BASIC_R_EVAL);
        return true;
    case 6:
        t->step = c->peek(BASIC_VALTYP) ? 7 : 8;
        basic_call(c, t->step == 7 ? BASIC_R_STRING : BASIC_R_BYTE);
        return true;
    case 7:
        for (unsigned i = 0; i < c->b; i++) t->to[i] = (char)c->peek((uint16_t)(c->x + i));
        t->to[c->b] = 0;
        t->given2 = true;
        t->step = 3;
        break;
    case 8:
        if (c->b > 3) { basic_error(c, BASIC_E_DN); return false; }
        t->to[0] = ':'; t->to[1] = (char)('0' + c->b); t->to[2] = 0;
        t->given2 = true;
        t->step = 3;
        break;
    case 3: {
        if (!t->tail && !basic_at_end(c)) { basic_error(c, BASIC_E_SN); return false; }
        int e = t->run(c, t->given ? t->arg : NULL, t->given2 ? t->to : NULL, t->out, sizeof t->out);
        if (e == TXTC_ROM) { t->rom = true; basic_to_rom(c, t->at); return false; }
        if (e == TXTC_JUMP) return false;
        if (e == TXTC_LINE) { basic_to_rom(c, BASIC_LINBUF); return false; }
        if (e == TXTC_LOADM) {
            c->poke(BASIC_CHARAD, (uint8_t)(t->args >> 8));
            c->poke(BASIC_CHARAD + 1, (uint8_t)t->args);
            basic_loadm_exec(c);
            return false;
        }
        if (e == TXTC_MORE) { c->x = TXTC_PAUSE; basic_call(c, BASIC_R_DELAY); return true; }
        t->asking = e == TXTC_ASK;
        t->key = e == TXTC_KEY;
        if (e == TXTC_PRINT) t->again = true;
        if (t->asking || t->key || t->again) e = 0;
        if (e) { basic_error(c, (uint8_t)e); return false; }
        t->step = 4;
        break;
    }
    case 5: {
        bool yes = c->a == 'Y' || c->a == 'y';
        strcpy(t->out, yes ? "Y\r" : "N\r");
        t->outpos = 0;
        t->asking = false;
        t->step = 4;
        if (yes) { t->run = t->yes; t->again = true; }
        break;
    }
    case 10:
        if (c->peek(BASIC_VALTYP)) { basic_error(c, 0x18); return false; }     // ?TM
        t->step = 11;
        basic_call(c, BASIC_R_BYTE);
        return true;
    case 11: {
        if (c->b > 3) { basic_error(c, BASIC_E_DN); return false; }
        t->num = c->b;
        uint16_t p = basic_peek16(c, BASIC_CHARAD);
        if (c->peek(p) != ',') { basic_error(c, BASIC_E_SN); return false; }
        do p++; while (c->peek(p) == ' ');
        t->unload = c->peek(p) == TXTC_UNLOAD;
        if (t->unload) do p++; while (c->peek(p) == ' ');
        c->poke(BASIC_CHARAD, (uint8_t)(p >> 8));
        c->poke(BASIC_CHARAD + 1, (uint8_t)p);
        if (t->unload) { t->step = 3; break; }
        t->step = 1;
        basic_call(c, BASIC_R_EVAL);
        return true;
    }
    case 9: {
        bool stop = c->a == 3;                      // BREAK
        size_t l = strlen(t->out);
        memset(t->out, 8, l);
        t->out[l] = stop ? '\r' : '\0'; t->out[l + 1] = '\0';
        t->outpos = 0;
        t->key = false;
        t->again = !stop;
        t->step = 4;
        break;
    }
    default:
        if (t->out[t->outpos]) { c->a = (uint8_t)t->out[t->outpos++]; basic_call(c, BASIC_R_PUT); return true; }
        if (t->asking) { t->step = 5; basic_call(c, BASIC_R_KEY); return true; }
        if (t->key) { t->step = 9; basic_call(c, BASIC_R_KEY); return true; }
        if (t->again) { t->again = false; t->outpos = 0; t->out[0] = 0; t->step = 3; break; }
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
