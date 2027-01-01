// tab_complete.h: Tab finishes a file name at the BASIC prompt (PIZERO-370).
// Pure logic, host-tested with the real ROMs in test/test_coco3_boot.
//
//   LOADM"ZA <Tab>     LOADM"ZAXXON.BIN; Tab again for the next match, and
//                      round to the first
//   RUN"GA <Tab>       RUN"GAMES/, and Tab again goes into it if it was the
//                      only match
//
// The command decides what is offered (tabc_words): its own kind of file and
// folders, or any file when there is none of those.
//
// How it works, with the ROM unchanged. While BASIC waits for a key it calls
// its keyboard routine, TABC_POLL, over and over. The line input routine at
// $A390 is waiting below it on the stack, with the line's length in B and its
// end in X. So:
//   WANT   Tab was pressed: at the next TABC_POLL, find them and copy the line
//   SCAN   read the folder or disk, a little each frame (tabc_tick)
//   TYPE   give the rest of the name to TABC_POLL's caller, a character a
//          call, as if it had been typed; BASIC puts it on the screen
// Only in WANT and TYPE does the CPU need to stop at TABC_POLL: tabc_listens.
// Not at the prompt, nothing of ours is found on the stack, and Tab does nothing.

#ifndef TAB_COMPLETE_H
#define TAB_COMPLETE_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../lib/coco_machine/src/basic_words.h"
#include "dir_command.h"

#define TABC_POLL     BASIC_R_POLL
#define TABC_LINE     0x02DD        // where $A390 puts the line
#define TABC_RETURN   0xA39D        // where its call for a key returns to
#define TABC_PROMPT   0xAC7F        // and that, when the prompt called it: INPUT does too
#define TABC_LINE_MAX 248           // it takes 249
#define TABC_WAIT     30            // frames to find the prompt, or for it to take a character

enum { TABC_IDLE = 0, TABC_WANT, TABC_SCAN, TABC_TYPE };
enum { TABC_BAS = 1, TABC_BIN = 2, TABC_DSK = 4, TABC_CART = 8, TABC_TXT = 16, TABC_ANY = 32, TABC_ONLY = 64 };

struct tabc {
    uint8_t state, wait;
    uint8_t offer;                  // TABC_*: what the command takes
    uint8_t drive;
    bool open;
    uint8_t len, base;              // the line's length, and up to where it was typed by hand
    uint8_t part;                   // where the name's last part begins
    uint8_t out_n, out_i;
    unsigned count[2];              // matches: what the command takes and folders; other files
    char line[256], out[256];
    char done[256];                 // the line as we last left it, "" for none
    bool after;                     // look for the one after last
    struct dirc_item tmp, last, first[2], next[2];
};

static inline bool tabc_listens(const struct tabc *t) { return t->state == TABC_WANT || t->state == TABC_TYPE; }
static inline void tabc_press(struct tabc *t) {
    if (t->state != TABC_IDLE) return;
    t->state = TABC_WANT;
    t->wait = TABC_WAIT;
}

// What the command just before the quote takes, 0 for not a file name.
static inline uint8_t tabc_offer(const char *s, int quote) {
    static const struct { const char *word; uint8_t offer; } k[] = {
        { "CLOADM", 0 }, { "CLOAD", 0 }, { "CSAVEM", 0 }, { "CSAVE", 0 },       // tape
        { "LOADM", TABC_BIN }, { "SAVEM", TABC_BIN }, { "LOAD", TABC_BAS }, { "MERGE", TABC_BAS }, { "SAVE", TABC_BAS },
        { "RUN", TABC_BAS | TABC_BIN | TABC_DSK | TABC_CART }, { "CD", TABC_DSK | TABC_ONLY }, { "RMDIR", TABC_ONLY },
        { "DIR", TABC_ONLY }, { "EDIT", TABC_TXT }, { "KILL", TABC_ANY }, { "RENAME", TABC_ANY }, { "COPY", TABC_ANY },
        { "INFO", TABC_ANY }, { "TO", TABC_ANY } };
    int n = quote, from = 0;
    while (n && s[n - 1] == ' ') n--;
    for (const auto &w : k) {
        int l = (int)strlen(w.word);
        if (n >= l && !strncasecmp(s + n - l, w.word, (size_t)l)) return w.offer;
    }
    if (!n || s[n - 1] != ',') return 0;
    // DRIVE 1,"  and  OPEN"I",#1,"
    bool in = false;
    for (int i = 0; i < n; i++) { if (s[i] == '"') in = !in; else if (s[i] == ':' && !in) from = i + 1; }
    while (from < n && (s[from] == ' ' || (s[from] >= '0' && s[from] <= '9'))) from++;
    if (n - from > 5 && !strncasecmp(s + from, "DRIVE", 5)) return TABC_DSK | TABC_ONLY;
    return n - from > 4 && !strncasecmp(s + from, "OPEN", 4) ? TABC_ANY : 0;
}

// Read the line: which drive and folder, and how the name begins.
static inline bool tabc_parse(struct tabc *t, unsigned drive) {
    int quote = -1;
    for (int i = 0; i < t->len; i++) if (t->line[i] == '"') quote = quote < 0 ? i : -1;
    if (quote < 0 || !(t->offer = tabc_offer(t->line, quote))) return false;
    int p = quote + 1;
    if (t->len - p >= 2 && t->line[p + 1] == ':' && t->line[p] >= '0' && t->line[p] <= '3') { drive = (unsigned)(t->line[p] - '0'); p += 2; }
    if (strpbrk(t->line + p, "*?:")) return false;
    const char *s = strrchr(t->line + p, '/');
    t->drive = (uint8_t)drive;
    t->part = (uint8_t)(s ? s + 1 - t->line : p);
    t->base = t->len;
    return true;
}

// At the prompt's line input? Find its length and end on the stack. BASIC_CURLIN
// does not tell: it is $FF only once a line has been entered.
static inline bool tabc_read_line(struct basic_ctx *c, char *line, uint8_t *len) {
    if (c->peek(BASIC_DEVNUM)) return false;
    for (int i = 0; i < 24; i++) {
        if (basic_peek16(c, (uint16_t)(c->s + i)) != TABC_RETURN || basic_peek16(c, (uint16_t)(c->s + i + 2)) != TABC_PROMPT) continue;
        for (int j = i - 3; j >= 0; j--) {
            uint8_t b = c->peek((uint16_t)(c->s + j));
            if (b && basic_peek16(c, (uint16_t)(c->s + j + 1)) == TABC_LINE + b - 1) {
                for (int k = 0; k < b - 1; k++) line[k] = (char)c->peek((uint16_t)(TABC_LINE + k));
                line[b - 1] = '\0';
                *len = (uint8_t)(b - 1);
                return true;
            }
        }
        return false;
    }
    return false;
}

// The CPU is at TABC_POLL. True if the registers changed: a key is given.
static inline bool tabc_poll(struct tabc *t, struct basic_ctx *c, unsigned drive) {
    if (t->state == TABC_WANT) {
        if (!tabc_read_line(c, t->line, &t->len)) return false;
        t->state = TABC_IDLE;
        t->after = false;
        bool again = t->done[0] && !strcmp(t->line, t->done);
        if (again && t->count[t->count[0] ? 0 : 1] > 1) t->after = true;      // what it was typed from still holds
        else if ((again && t->last.kind != DIRC_FOLDER) || !tabc_parse(t, drive)) return false;
        t->count[0] = t->count[1] = 0;
        t->state = TABC_SCAN;
        return false;
    }
    if (t->state != TABC_TYPE) return false;
    if (!t->out_i) {                                // something was typed while we looked?
        uint8_t len;                                // tmp is free by now: no room on the stack for a line
        if (!tabc_read_line(c, t->tmp.name, &len) || strcmp(t->tmp.name, t->line)) { t->state = TABC_IDLE; t->done[0] = '\0'; return false; }
    }
    c->a = (uint8_t)t->out[t->out_i++];
    c->cc &= (uint8_t)~0x04;                        // not zero: there is a key
    t->wait = TABC_WAIT;
    if (t->out_i == t->out_n) t->state = TABC_IDLE;
    basic_done(c);
    return true;
}

// 0 for what the command takes, 1 for a folder, 2 for another file, -1 not offered.
static inline int tabc_class(const struct tabc *t, const struct dirc_item *it) {
    for (const char *s = it->name; *s; s++) if (*s < 0x20 || *s > 0x7E || *s == '"') return -1;
    if (strncasecmp(it->name, t->line + t->part, (size_t)(t->base - t->part))) return -1;
    if (it->kind == DIRC_FOLDER) return 1;
    if (t->offer & TABC_ANY) return 0;
    uint8_t k = dirc_kind_of_ext(it->name);
    if (k == DIRC_UNKNOWN) k = it->kind;            // a disk's directory says
    char e[3];
    dirc_ext(it->name, e);
    uint8_t is = k == DIRC_DISK ? TABC_DSK : k == DIRC_CART || k == DIRC_ROM ? TABC_CART
               : decb_ext_is(e, "BAS") || k == DIRC_BASIC ? TABC_BAS : decb_ext_is(e, "BIN") || k == DIRC_PROGRAM ? TABC_BIN
               : decb_ext_is(e, "TXT") ? TABC_TXT : 0;
    return t->offer & is ? 0 : t->offer & TABC_ONLY ? -1 : 2;
}
// The command's own files first, then folders, each by name.
static inline int tabc_cmp(const struct dirc_item *a, const struct dirc_item *b) {
    int f = (a->kind == DIRC_FOLDER) - (b->kind == DIRC_FOLDER);
    return f ? f : strcasecmp(a->name, b->name);
}
static inline void tabc_keep(struct tabc *t) {
    int k = tabc_class(t, &t->tmp);
    if (k < 0) return;
    int g = k == 2;
    if (!t->count[g]++ || tabc_cmp(&t->tmp, &t->first[g]) < 0) t->first[g] = t->tmp;
    if (t->after && tabc_cmp(&t->tmp, &t->last) > 0 && (!t->next[g].name[0] || tabc_cmp(&t->tmp, &t->next[g]) < 0)) t->next[g] = t->tmp;
}

// The list is read: what to type. False if nothing matches, or it does not fit.
static inline bool tabc_choose(struct tabc *t) {
    int g = t->count[0] ? 0 : 1;
    if (!t->count[g]) return false;
    t->last = t->after && t->next[g].name[0] ? t->next[g] : t->first[g];
    bool folder = t->last.kind == DIRC_FOLDER;
    const char *rest = t->last.name + (t->base - t->part);
    size_t l = strlen(rest), back = (size_t)(t->len - t->base);
    if (t->base + l + folder > TABC_LINE_MAX || back + l + folder >= sizeof t->out) return false;
    memcpy(t->done, t->line, t->base);
    char *o = t->out, *d = t->done + t->base;
    memset(o, 8, back);
    o += back;
    for (; *rest; rest++) *o++ = *d++ = dirc_up(*rest);     // as DIR shows them
    if (folder) *o++ = *d++ = '/';
    *d = '\0';
    t->out_n = (uint8_t)(o - t->out);
    t->out_i = 0;
    return t->out_n != 0;
}

static inline void tabc_stop(struct tabc *t, const struct dirc_src *src, void *ctx) {
    if (t->open) src->close(ctx);
    t->open = false;
    t->state = TABC_IDLE;
}
// Once a frame. ctx is the source's, needed only in TABC_SCAN. more: is there
// time for another name? One step is taken whatever it says.
static inline void tabc_tick(struct tabc *t, const struct dirc_src *src, void *ctx, bool (*more)(void)) {
    if (tabc_listens(t) && !t->wait--) { t->state = TABC_IDLE; t->done[0] = '\0'; }
    if (t->state != TABC_SCAN) return;
    if (!t->open) {
        char dir[DIRC_NAME], title[DIRC_NAME], pattern[64] = "";
        int from = t->part;
        while (from && t->line[from - 1] != '"' && t->line[from - 1] != ':') from--;
        int n = t->part - from;
        if (n > 1) n--;                             // without its last /, unless that is all
        if ((size_t)n >= sizeof dir) { t->state = TABC_IDLE; return; }
        memcpy(dir, t->line + from, (size_t)n);
        dir[n] = '\0';
        t->next[0].name[0] = t->next[1].name[0] = '\0';
        int e = src->open(ctx, t->drive, dir, title, sizeof title, pattern, sizeof pattern);
        t->open = !e;
        if (e || pattern[0]) tabc_stop(t, src, ctx);        // no such folder
        return;
    }
    int r;
    do if ((r = src->next(ctx, &t->tmp)) > 0) tabc_keep(t); while (r > 0 && more());
    if (r > 0) return;
    tabc_stop(t, src, ctx);
    if (r < 0 || !tabc_choose(t)) return;
    t->state = TABC_TYPE;
    t->wait = TABC_WAIT;
}

#endif  // TAB_COMPLETE_H
