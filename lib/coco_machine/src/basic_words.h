// PIZERO-349: commands of our own in BASIC, with the ROMs unchanged. Every
// statement passes BASIC_STATEMENT with the text pointer at its first
// character; basic_word_match says whether one of our words is there.
// docs/basic-commands.md is the reference. Host-tested by test_coco3_boot.
#ifndef BASIC_WORDS_H
#define BASIC_WORDS_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define BASIC_STATEMENT 0xADC6      // reached only by jumps and calls
#define BASIC_CHARAD    0xA6        // the text pointer
// The ROM's own bytes at BASIC_STATEMENT: anything else there is
// a program's code, not BASIC.
#define BASIC_STATEMENT_BYTES { 0x27, 0x78, 0x4D }

struct basic_word { const char *text; int id; };   // as BASIC stores it: "\xCE" is DIR

// The id of the word at `at`, and where its arguments start; 0 for none.
// peek(addr) reads the 6809's memory. A name used as a variable (CD=5, CD$,
// CD(1), CDX=5) is not a match.
template <typename Peek>
static int basic_word_match(const struct basic_word *words, int n, Peek peek, uint16_t at, uint16_t *args) {
    for (int i = 0; i < n; i++) {
        const char *t = words[i].text;
        uint16_t p = at;
        while (*t && peek(p) == (uint8_t)*t) { t++; p++; }
        if (*t) continue;
        bool token = (uint8_t)t[-1] >= 0x80;
        uint8_t c = peek(p);
        if (!token && c && c != ':' && c != '"' && c != ' ') continue;
        // A line is at most 255 characters: never run on through memory.
        for (int k = 0; k < 255 && c == ' '; k++) c = peek(++p);
        if (!token && (c == '=' || c == '(')) continue;
        *args = p;
        return words[i].id;
    }
    return 0;
}

// ---- running a command, a step at a time ----
//
// A command calls ROM routines (to print, to work out an argument), and the
// CPU must run them. So it is a list of steps: each sets up one ROM call and
// returns, and the next runs when that routine comes back to BASIC_RETURN.
// It may never come back: an error or BREAK goes to the prompt instead. The
// machine then calls cancel, at the next statement or reset.

#define BASIC_RETURN  0xADC5        // the middle of an instruction: never run otherwise
#define BASIC_VALTYP  0x06          // 0 after a number, $FF after a string
#define BASIC_CURLIN  0x68          // the line number; high byte $FF at the prompt
#define BASIC_DEVNUM  0x6F          // where output goes: 0 is the screen
#define BASIC_HRWIDTH 0xE7          // CoCo 3: 0, 1, 2 for 32, 40, 80 columns

#define BASIC_R_EVAL   0xB156       // evaluate an expression: BASIC_VALTYP says what it was
#define BASIC_R_STRING 0xB654       // after that, a string: X = address, B = length
#define BASIC_R_BYTE   0xB70E       // after that, a number: B = 0-255, or ?FC ERROR
#define BASIC_R_PUT    0xA282       // print A
#define BASIC_R_CHRGET 0x9F         // the next character, and its flags
#define BASIC_R_POLL   0xA1CB       // a key if one is down: A, and zero if none. BASIC 1.2 and later
#define BASIC_R_POLL_BYTES { 0x34, 0x54, 0xCE }
#define BASIC_R_KEY    0xA171       // wait for a key, cursor blinking: A
#define BASIC_R_BREAK  0xA549       // stop if BREAK is down; Shift-@ pauses
#define BASIC_R_DELAY  0xA7D3       // 8 cycles times X
#define BASIC_R_LOADM  0xCFC3       // Disk BASIC 1.1's LOADM, the text pointer at the name
#define BASIC_R_EXEC   0xA545       // JMP [$9D]: run what LOADM loaded
#define BASIC_LINBUF   0x02DC       // the line that was typed
#define BASIC_R_ERROR  0xAC46       // B = twice the error number

enum { BASIC_E_SN = 0x02, BASIC_E_OM = 0x0C, BASIC_E_AO = 0x24, BASIC_E_DN = 0x26, BASIC_E_IO = 0x28, BASIC_E_NE = 0x34 };

struct basic_ctx {
    uint8_t (*peek)(uint16_t a);
    void (*poke)(uint16_t a, uint8_t v);
    uint16_t pc, s, x;
    uint8_t a, b, cc;
    uint16_t at;                    // for start: where the statement begins
};

// What start and step say. LEAVE (start only) gives the statement to the ROM;
// HOLD stops the 6809 until a reset; RUN goes on to the first step; ERROR is
// after basic_error, with nothing begun.
enum { BASIC_LEAVE = 0, BASIC_RUN, BASIC_HOLD, BASIC_ERROR };

struct basic_commands {
    const struct basic_word *words;
    int n;
    int  (*start)(int id, struct basic_ctx *c);     // BASIC_*; after RUN comes the first step
    bool (*step)(struct basic_ctx *c);              // false when the command is over
    void (*cancel)(void);           // forget the command in progress, if any
    // Disk BASIC's own routines (PIZERO-350): the CPU landed somewhere in
    // `blocks` (bit n: the 2 KB at n * $800). True if it did the work.
    uint32_t blocks;
    bool (*routine)(struct basic_ctx *c);
    void (*reset)(void);            // the machine was reset: close everything
    // PIZERO-370: the CPU is at BASIC_R_POLL. Called only while
    // coco_machine_want_keys is on. True if it gave a key.
    bool (*poll)(struct basic_ctx *c);
};

static inline uint16_t basic_peek16(struct basic_ctx *c, uint16_t a) {
    return (uint16_t)(c->peek(a) << 8 | c->peek((uint16_t)(a + 1)));
}
static inline void basic_call(struct basic_ctx *c, uint16_t rom) {
    c->s = (uint16_t)(c->s - 2);
    c->poke(c->s, BASIC_RETURN >> 8);
    c->poke((uint16_t)(c->s + 1), BASIC_RETURN & 0xFF);
    c->pc = rom;
}
// The command is over: back to BASIC, which reads on from the text pointer.
static inline void basic_done(struct basic_ctx *c) {
    c->pc = basic_peek16(c, c->s);
    c->s = (uint16_t)(c->s + 2);
}
// Give the statement at `at` to the ROM after all, with nothing left on the
// stack: CHRGET reads its first character again and returns to the
// dispatcher. That lands on us once more, and start must say LEAVE.
static inline void basic_to_rom(struct basic_ctx *c, uint16_t at) {
    at--;
    c->poke(BASIC_CHARAD, (uint8_t)(at >> 8));
    c->poke(BASIC_CHARAD + 1, (uint8_t)at);
    c->s = (uint16_t)(c->s - 2);
    c->poke(c->s, BASIC_STATEMENT >> 8);
    c->poke((uint16_t)(c->s + 1), BASIC_STATEMENT & 0xFF);
    c->pc = BASIC_R_CHRGET;
}
// LOADM, and then EXEC, for the name at the text pointer. Nothing of ours is
// left waiting, so a program may start itself while it loads.
static inline void basic_loadm_exec(struct basic_ctx *c) {
    c->s = (uint16_t)(c->s - 2);
    c->poke(c->s, BASIC_R_EXEC >> 8);
    c->poke((uint16_t)(c->s + 1), BASIC_R_EXEC & 0xFF);
    c->pc = BASIC_R_LOADM;
}
static inline void basic_error(struct basic_ctx *c, uint8_t twice) { c->b = twice; c->pc = BASIC_R_ERROR; }
static inline bool basic_at_end(struct basic_ctx *c) {
    uint8_t t = c->peek(basic_peek16(c, BASIC_CHARAD));
    return t == 0 || t == ':';
}

// The CPU landed at c->pc, with BASIC's own ROM there. LEAVE: carry on as if
// nothing happened. RUN: the registers changed. `on` false starts nothing new
// but lets a command in progress finish.
static inline int basic_landed(const struct basic_commands *k, bool on, bool *active, struct basic_ctx *c) {
    if (c->pc == BASIC_RETURN) {
        if (*active) *active = k->step(c);
        else basic_done(c);                     // forgotten part way: end it quietly
        return BASIC_RUN;
    }
    if (c->pc != BASIC_STATEMENT) return on && k->routine && k->routine(c) ? BASIC_RUN : BASIC_LEAVE;
    if (*active) { k->cancel(); *active = false; }
    if (!on) return BASIC_LEAVE;
    uint16_t args, at = basic_peek16(c, BASIC_CHARAD);
    int id = basic_word_match(k->words, k->n, c->peek, at, &args);
    if (!id) return BASIC_LEAVE;
    c->poke(BASIC_CHARAD, (uint8_t)(args >> 8));
    c->poke(BASIC_CHARAD + 1, (uint8_t)args);
    c->at = at;
    int r = k->start(id, c);
    if (r == BASIC_ERROR) return BASIC_RUN;         // the registers are set up for it
    if (r == BASIC_RUN) *active = k->step(c);
    else if (r == BASIC_LEAVE) {
        c->poke(BASIC_CHARAD, (uint8_t)(at >> 8));
        c->poke(BASIC_CHARAD + 1, (uint8_t)at);
    }
    return r;
}

#endif
