// dir_command.h: the CoCo Zero's DIR (PIZERO-359). Pure logic, host-tested
// against the real ROMs in test/test_coco3_boot; the card's half is in
// coco_boot.cpp. How a command runs: lib/coco_machine/src/basic_words.h.
//
//   /COCO/BASIC
//   GAMES             FOLDER
//   ADVENTURE         BASIC     12K
//   NOTES.TXT         TEXT       2K
//   ZAXXON            PROGRAM   24K
//   48 FILES, 1 FOLDER
//
// The name is what you would type: .BAS and .BIN are left off when the word
// beside it says so. Folders first, then files, each by name.
//
// MEMORY. A folder can hold any number of files and a CoCo 3 has about 25 KB
// free, so the list is never held whole: each pass over it keeps the next
// DIRC_WIN names after the last one printed. TIME. The CoCo stands still
// while we run, so a pass is done a few entries at a time with a short ROM
// delay between, and a file is opened for its type just before its line.

#ifndef DIR_COMMAND_H
#define DIR_COMMAND_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../lib/coco_machine/src/basic_words.h"
#include "decb_files.h"
#include "rsdos_dir.h"
#include "rsdos_file.h"

#define DIRC_WIN    12
#define DIRC_CHUNK  8               // entries looked at in one step
// ROM delays, 8 cycles each, so that the card work is spread over frames
// (14,900 cycles): two bites of the list a frame, and one file opened.
#define DIRC_WAIT_SCAN 900
#define DIRC_WAIT_FILE 1700
#define DIRC_NAME   256             // the longest name FAT holds, and its NUL

enum dirc_kind { DIRC_UNKNOWN = 0, DIRC_FOLDER, DIRC_BASIC, DIRC_PROGRAM, DIRC_TEXT, DIRC_DATA, DIRC_DISK, DIRC_CART, DIRC_ROM };

#define DIRC_EMPTY (-1)

struct dirc_item {
    uint32_t size;
    uint8_t kind;                   // DIRC_UNKNOWN: ask the source for it
    char name[DIRC_NAME];
};

// Where the names come from: a folder on the card, or a disk image.
struct dirc_src {
    // Open drive's folder or disk; arg is DIR's string, "" for none. Fills
    // title and pattern ("" for all). 0, twice a BASIC error number, or
    // DIRC_EMPTY for a drive with nothing in it.
    int  (*open)(void *ctx, unsigned drive, const char *arg, char *title, size_t title_n, char *pattern, size_t pattern_n);
    bool (*rewind)(void *ctx);
    int  (*next)(void *ctx, struct dirc_item *out);     // 1, 0 at the end, -1 on an error
    void (*kind)(void *ctx, struct dirc_item *it);      // look inside the file
    long (*free_k)(void *ctx);                          // K free, or -1 not to say
    void (*close)(void *ctx);
};

struct dirc {
    const struct dirc_src *src;
    void *ctx;
    uint8_t step, next;             // DC_*; where to go when the text is out
    bool open, more, pause;
    uint8_t cols, rows, line, drive;
    uint8_t erase;                  // characters of the prompt to take back
    uint8_t n, i;                   // the window: entries, and the next to print
    uint32_t files, folders;
    bool first;                     // the first pass, which counts
    uint16_t outpos;
    char out[DIRC_NAME + 96];
    char title[DIRC_NAME];
    char pattern[64];
    uint8_t order[DIRC_WIN];
    struct dirc_item last, tmp, win[DIRC_WIN];
};

static inline char dirc_up(char c) { return decb_upper(c); }

static inline int dirc_cmp(const struct dirc_item *a, const struct dirc_item *b) {
    int fa = a->kind != DIRC_FOLDER, fb = b->kind != DIRC_FOLDER;
    if (fa != fb) return fa - fb;
    const char *p = a->name, *q = b->name;
    while (*p && dirc_up(*p) == dirc_up(*q)) { p++; q++; }
    return (int)(uint8_t)dirc_up(*p) - (int)(uint8_t)dirc_up(*q);
}

// * is any run of characters, ? any one; case does not matter.
static inline bool dirc_match(const char *pat, const char *s) {
    const char *star = NULL, *from = NULL;
    while (*s) {
        if (*pat == '*') { star = pat++; from = s; }
        else if (*pat && (*pat == '?' || dirc_up(*pat) == dirc_up(*s))) { pat++; s++; }
        else if (star) { pat = star + 1; s = ++from; }
        else return false;
    }
    while (*pat == '*') pat++;
    return !*pat;
}
static inline bool dirc_is_pattern(const char *s) { return strpbrk(s, "*?") != NULL; }

// The extension: 3 characters, upper case and padded, as decb_sniff wants it.
static inline void dirc_ext(const char *name, char ext[3]) {
    memset(ext, ' ', 3);
    const char *dot = strrchr(name, '.');
    if (!dot || strlen(dot + 1) > 3) return;
    for (int i = 0; dot[1 + i]; i++) ext[i] = dirc_up(dot[1 + i]);
}
static inline uint8_t dirc_kind_of_type(uint8_t type, uint8_t ascii) {
    if (type == DECB_T_BASIC) return DIRC_BASIC;
    if (type == DECB_T_ML) return DIRC_PROGRAM;
    return ascii || type == DECB_T_TEXT ? DIRC_TEXT : DIRC_DATA;
}
static inline uint8_t dirc_kind_of_ext(const char *name) {     // no need to look inside
    char e[3];
    dirc_ext(name, e);
    if (decb_ext_is(e, "DSK") || decb_ext_is(e, "DMK")) return DIRC_DISK;
    if (decb_ext_is(e, "CCC")) return DIRC_CART;
    if (decb_ext_is(e, "ROM")) return DIRC_ROM;
    return DIRC_UNKNOWN;
}

// One entry's text, lines ending in 13. Returns how many lines it takes. A
// line stops one short of the width: a full one would add an empty line.
static inline int dirc_format(const struct dirc_item *it, unsigned cols, char *out, size_t n) {
    static const char *const word[] = { "", "FOLDER", "BASIC", "PROGRAM", "TEXT", "DATA", "DISK", "CART", "ROM" };
    char name[DIRC_NAME], ext[3], size[12] = "";
    size_t len = 0;
    for (; it->name[len]; len++) {
        unsigned char c = (unsigned char)it->name[len];
        name[len] = c < 0x20 || c > 0x7E ? '?' : dirc_up((char)c);
    }
    name[len] = 0;
    dirc_ext(name, ext);
    if ((it->kind == DIRC_BASIC && decb_ext_is(ext, "BAS")) || (it->kind == DIRC_PROGRAM && decb_ext_is(ext, "BIN")))
        if (len > 4) name[len -= 4] = 0;
    if (it->kind != DIRC_FOLDER) {
        uint32_t k = it->size / 1024 + (it->size % 1024 != 0);
        if (k < 10000) snprintf(size, sizeof size, "%luK", (unsigned long)k);
        else snprintf(size, sizeof size, "%luM", (unsigned long)((k + 1023) / 1024));
    }
    unsigned w = cols - 15;
    if (w > 40) w = 40;
    size_t o = 0;
    int lines = 1;
    const char *p = name;
    for (; strlen(p) > w; lines++) {                // a long name runs over
        int c = snprintf(out + o, n - o, "%.*s\r", (int)(cols - 1), p);
        o += (size_t)c;
        p += c - 1;
    }
    int c = snprintf(out + o, n - o, "%-*s %-8s%5s", (int)w, p, word[it->kind], size);
    o += (size_t)c;
    while (o && out[o - 1] == ' ') o--;
    out[o] = '\r'; out[o + 1] = 0;
    return lines;
}

enum { DC_EVAL = 0, DC_VALUE, DC_DRIVE, DC_STRING, DC_OPEN, DC_TITLE, DC_SCAN, DC_ENTRY, DC_CHECKED, DC_KNOWN, DC_LINE,
       DC_TOTAL, DC_ASK, DC_KEY, DC_DONE, DC_OUT };

static inline void dirc_say(struct dirc *d, uint8_t next) { d->outpos = 0; d->step = DC_OUT; d->next = next; }

static inline void dirc_close(struct dirc *d) {
    if (d->open) d->src->close(d->ctx);
    d->open = false;
}
static inline void dirc_new_pass(struct dirc *d) { d->n = d->i = 0; d->more = false; }

// drive: Disk BASIC's current one, for a DIR that names none.
static inline void dirc_begin(struct dirc *d, const struct dirc_src *src, void *ctx, unsigned drive, bool coco3) {
    memset(d, 0, sizeof *d);
    d->src = src; d->ctx = ctx; d->drive = (uint8_t)drive;
    d->cols = 32; d->rows = 16;
    if (coco3) d->cols = 0;                         // read when it runs
}

// Keep the item if it is among the next DIRC_WIN after the last one printed.
static inline void dirc_keep(struct dirc *d) {
    const struct dirc_item *t = &d->tmp;
    if (!d->first && dirc_cmp(t, &d->last) <= 0) return;
    int at = d->n;
    while (at > 0 && dirc_cmp(t, &d->win[d->order[at - 1]]) < 0) at--;
    if (d->n == DIRC_WIN) d->more = true;
    if (at == DIRC_WIN) return;
    uint8_t slot = d->n < DIRC_WIN ? d->n++ : d->order[DIRC_WIN - 1];
    for (int k = d->n - 1; k > at; k--) d->order[k] = d->order[k - 1];
    d->order[at] = slot;
    d->win[slot] = *t;
}

static inline void dirc_total(const struct dirc *d, bool asking, char *out, size_t n) {
    int c = snprintf(out, n, "%lu FILE%s", (unsigned long)d->files, d->files == 1 ? "" : "S");
    if (asking) { snprintf(out + c, n - (size_t)c, "  ANY KEY FOR MORE "); return; }
    if (d->folders) c += snprintf(out + c, n - (size_t)c, ", %lu FOLDER%s", (unsigned long)d->folders, d->folders == 1 ? "" : "S");
    long k = d->src->free_k(d->ctx);
    if (k >= 0) c += snprintf(out + c, n - (size_t)c, ", %ldK FREE", k);
    snprintf(out + c, n - (size_t)c, "\r");
}

// One step. False when the command is over (done, or an error raised).
static inline bool dirc_step(struct dirc *d, struct basic_ctx *c) {
    for (;;) switch (d->step) {
    case DC_EVAL:
        if (d->cols == 0) {
            uint8_t w = c->peek(BASIC_HRWIDTH);
            d->cols = w == 2 ? 80 : w == 1 ? 40 : 32;
            d->rows = w ? 24 : 16;
        }
        // Stop at each screenful for someone typing, not for a program.
        d->pause = c->peek(BASIC_CURLIN) == 0xFF && c->peek(BASIC_DEVNUM) == 0;
        if (basic_at_end(c)) { d->step = DC_OPEN; break; }
        d->step = DC_VALUE;
        basic_call(c, BASIC_R_EVAL);
        return true;
    case DC_VALUE:
        d->step = c->peek(BASIC_VALTYP) ? DC_STRING : DC_DRIVE;
        basic_call(c, d->step == DC_STRING ? BASIC_R_STRING : BASIC_R_BYTE);
        return true;
    case DC_DRIVE:
        if (c->b > 3) { basic_error(c, BASIC_E_DN); return false; }
        d->drive = c->b;
        d->step = DC_OPEN;
        break;
    case DC_STRING:
        for (unsigned i = 0; i < c->b; i++) d->out[i] = (char)c->peek((uint16_t)(c->x + i));
        d->out[c->b] = 0;
        d->step = DC_OPEN;
        break;
    case DC_OPEN: {
        if (!basic_at_end(c)) { basic_error(c, BASIC_E_SN); return false; }
        char at[12] = "";
        if (d->drive) snprintf(at, sizeof at, "DRIVE %u  ", d->drive);
        size_t k = strlen(at);
        memcpy(d->title, at, k);
        int e = d->src->open(d->ctx, d->drive, d->out, d->title + k, sizeof d->title - k, d->pattern, sizeof d->pattern);
        if (e == DIRC_EMPTY) {                      // Disk BASIC says ?IO ERROR, as for a bad disk
            snprintf(d->out, sizeof d->out, "DRIVE %u IS EMPTY\r", d->drive);
            dirc_say(d, DC_DONE);
            break;
        }
        if (e) { basic_error(c, (uint8_t)e); return false; }
        d->open = d->first = true;
        dirc_new_pass(d);
        d->step = DC_SCAN;
        break;
    }
    case DC_SCAN: {
        int r = 1;
        for (int k = 0; k < DIRC_CHUNK && (r = d->src->next(d->ctx, &d->tmp)) == 1; k++) {
            if (d->pattern[0] && !dirc_match(d->pattern, d->tmp.name)) continue;
            if (d->first) { if (d->tmp.kind == DIRC_FOLDER) d->folders++; else d->files++; }
            dirc_keep(d);
        }
        if (r < 0) { dirc_close(d); basic_error(c, BASIC_E_IO); return false; }
        if (r) { c->x = DIRC_WAIT_SCAN; basic_call(c, BASIC_R_DELAY); return true; }
        if (d->first && !d->n && d->pattern[0]) { dirc_close(d); basic_error(c, BASIC_E_NE); return false; }
        d->step = d->first ? DC_TITLE : DC_ENTRY;
        break;
    }
    case DC_TITLE: {
        d->first = false;
        size_t len = strlen(d->title);
        for (size_t i = 0; i <= len; i++) d->out[i] = dirc_up(d->title[i]);
        d->out[len] = '\r'; d->out[len + 1] = 0;
        d->line = (uint8_t)(1 + (len ? (len - 1) / d->cols : 0));
        dirc_say(d, DC_ENTRY);
        break;
    }
    case DC_ENTRY:
        if (d->i == d->n) {
            if (!d->more) { d->step = DC_TOTAL; break; }
            dirc_new_pass(d);
            if (!d->src->rewind(d->ctx)) { dirc_close(d); basic_error(c, BASIC_E_IO); return false; }
            d->step = DC_SCAN;
            break;
        }
        d->step = DC_CHECKED;
        basic_call(c, BASIC_R_BREAK);
        return true;
    case DC_CHECKED: {
        struct dirc_item *it = &d->win[d->order[d->i]];
        if (it->kind == DIRC_UNKNOWN) it->kind = dirc_kind_of_ext(it->name);
        d->step = DC_KNOWN;
        if (it->kind != DIRC_UNKNOWN) break;
        d->src->kind(d->ctx, it);
        c->x = DIRC_WAIT_FILE;
        basic_call(c, BASIC_R_DELAY);
        return true;
    }
    case DC_KNOWN: {
        const struct dirc_item *it = &d->win[d->order[d->i]];
        int lines = dirc_format(it, d->cols, d->out, sizeof d->out);
        if (d->pause && d->line + lines > d->rows - 1) { d->step = DC_ASK; break; }
        d->step = DC_LINE;
        break;
    }
    case DC_LINE: {
        const struct dirc_item *it = &d->win[d->order[d->i++]];
        d->line = (uint8_t)(d->line + dirc_format(it, d->cols, d->out, sizeof d->out));
        d->last = *it;
        dirc_say(d, DC_ENTRY);
        break;
    }
    case DC_ASK:
        dirc_total(d, true, d->out, sizeof d->out);
        d->erase = (uint8_t)strlen(d->out);
        dirc_say(d, DC_KEY);
        break;
    case DC_KEY:
        if (d->erase) {                             // the first time here: wait for the key
            memset(d->out, 8, d->erase);
            d->out[d->erase] = 0;
            d->erase = 0;
            basic_call(c, BASIC_R_KEY);
            return true;
        }
        d->line = 0;
        if (c->a == 3) { strcpy(d->out, "\r"); dirc_say(d, DC_DONE); break; }
        dirc_say(d, DC_LINE);
        break;
    case DC_TOTAL:
        dirc_total(d, false, d->out, sizeof d->out);
        dirc_say(d, DC_DONE);
        break;
    case DC_OUT:
        if (d->out[d->outpos]) { c->a = (uint8_t)d->out[d->outpos++]; basic_call(c, BASIC_R_PUT); return true; }
        d->step = d->next;
        break;
    default:                                        // DC_DONE
        dirc_close(d);
        basic_done(c);
        return false;
    }
}

// ---- a disk image as the source ----

struct dirc_dsk {
    rsdos_read_fn read;             // of the drive, with `read_ctx`
    void *read_ctx;
    const char *path;               // for the title
    uint8_t sector, entry;          // the next one to look at
    bool loaded, end;
    uint8_t fat[256], sec[256];
};

static inline int dirc_dsk_open(void *ctx, unsigned, const char *arg, char *title, size_t title_n, char *pattern, size_t pattern_n) {
    struct dirc_dsk *k = (struct dirc_dsk *)ctx;
    if (strlen(arg) >= pattern_n || strchr(arg, '/')) return BASIC_E_NE;      // no folders inside
    strcpy(pattern, arg);
    snprintf(title, title_n, "%s", k->path);
    k->sector = RSDOS_DIR_FIRST_SEC; k->entry = 0; k->loaded = k->end = false;
    return k->read(k->read_ctx, RSDOS_FAT_TRACK, RSDOS_FAT_SECTOR, k->fat) ? BASIC_E_IO : 0;
}
static inline bool dirc_dsk_rewind(void *ctx) {
    struct dirc_dsk *k = (struct dirc_dsk *)ctx;
    k->sector = RSDOS_DIR_FIRST_SEC; k->entry = 0; k->loaded = k->end = false;
    return true;
}
static inline int dirc_dsk_next(void *ctx, struct dirc_item *it) {
    struct dirc_dsk *k = (struct dirc_dsk *)ctx;
    for (;;) {
        if (k->entry == 8) { k->entry = 0; k->sector++; k->loaded = false; }
        if (k->end || k->sector > RSDOS_DIR_LAST_SEC) return 0;
        if (!k->loaded) {
            if (k->read(k->read_ctx, RSDOS_DIR_TRACK, k->sector, k->sec)) return -1;
            k->loaded = true;
        }
        const uint8_t *e = k->sec + 32 * k->entry++;
        if (e[0] == 0xFF) { k->end = true; return 0; }
        if (e[0] == 0) continue;                    // deleted
        int n = 0;
        for (int i = 0; i < 8; i++) it->name[n++] = (char)e[i];
        while (n && it->name[n - 1] == ' ') n--;
        if (e[8] != ' ' || e[9] != ' ' || e[10] != ' ') {
            it->name[n++] = '.';
            for (int i = 8; i < 11; i++) it->name[n++] = (char)e[i];
            while (it->name[n - 1] == ' ') n--;
        }
        it->name[n] = 0;
        it->kind = dirc_kind_of_type(e[11], e[12]);
        if (rsdos_file_size(k->fat, e, &it->size) != RSDOS_OK) it->size = 0;
        return 1;
    }
}
static inline void dirc_dsk_kind(void *, struct dirc_item *it) { it->kind = DIRC_DATA; }
static inline long dirc_dsk_free(void *ctx) {
    const struct dirc_dsk *k = (const struct dirc_dsk *)ctx;
    long g = 0;
    for (int i = 0; i < RSDOS_GRANULES; i++) g += k->fat[i] == 0xFF;
    return g * RSDOS_GRAN_SECTORS * 256 / 1024;
}
static inline void dirc_dsk_close(void *) {}
static const struct dirc_src dirc_dsk_src = { dirc_dsk_open, dirc_dsk_rewind, dirc_dsk_next, dirc_dsk_kind, dirc_dsk_free, dirc_dsk_close };

#endif  // DIR_COMMAND_H
