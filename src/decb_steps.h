// decb_steps.h: Disk BASIC's own file routines, for files in a folder on the
// card (PIZERO-350 to 354, 364). Pure logic, host-tested with the real ROMs in
// test/test_coco3_boot; the card is behind struct decbs_card. The map of the
// ROM is docs/decb-file-routines.md.
//
// LOAD, RUN, MERGE, LOADM, SAVE, SAVEM, OPEN "I" and OPEN "O" stay the ROM's.
// OPEN "A", to add to the end, is ours: the ROM has no such mode (PIZERO-354).
// Below them, when the
// name leads to a folder, these do the disk's part instead:
//   $C952  the name parser, with the typed string worked out
//   $C492  open
//   $C627  the next 256 bytes
//   $CBDF  write the full buffer, called by the flush at $CC6C
//   $CB04  close
//   $CE39  LOF
// A file being written has a temporary name until it is closed; then the one it
// replaces goes to the trash. One being added to is written in place, and cut
// back to its old length if that fails. None counts granules, so a file can be any size. The made-up floppy
// (dir_drive.h) still answers programs that read sectors, and commands not
// handled here.

#ifndef DECB_STEPS_H
#define DECB_STEPS_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "../lib/coco_machine/src/basic_words.h"
#include "decb_files.h"
#include "file_names.h"

#define DECBS_FILES 15                  // the most Disk BASIC can have (FILES 15)
#define DECBS_PARSED 0xC952
#define DECBS_OPEN   0xC492
#define DECBS_FILL   0xC627
#define DECBS_CLOSE  0xCB04
#define DECBS_LOF    0xCE39
#define DECBS_WRITE  0xCBDF
#define DECBS_FLUSH  0xCC7B             // where $CC6C calls it from
#define DECBS_PUTEND 0xCC6A             // the end of put byte
// The 2 KB blocks they are in, for the CPU core's check.
#define DECBS_BLOCKS ((UINT32_C(1) << (0xC492 >> 11)) | (UINT32_C(1) << (0xC952 >> 11)))

enum { DECBS_E_DF = 0x38, DECBS_E_WP = 0x3C, DECBS_E_FN = 0x3E };

struct decbs_card {
    const char *(*folder)(unsigned drive);          // the drive's, NULL if it is not a folder
    struct fnm_card names;
    void *(*open)(const char *path, uint32_t *size);    // for reading; NULL if it cannot
    // Up to n bytes at off. How many, or -1.
    int  (*read)(void *f, uint32_t off, uint8_t *out, int n);
    void (*close)(void *f);
    // Is path in a folder that is locked in F12, whichever drive holds it?
    bool (*locked)(const char *path);
    // Start writing what will be path. NULL, with twice a BASIC error in *err.
    void *(*create)(const char *path, uint8_t *err);
    bool (*write)(void *f, const uint8_t *in, int n);
    // Finished: give it its name, and close. Or with keep false, forget it.
    bool (*finish)(void *f, bool keep);
    bool (*writing)(void *f, const char *path);     // is that what create was given?
    const char *(*holds)(unsigned drive);           // the folder or disk image in it, or NULL
    // Start writing at the end of path, which is there. Then as create's.
    void *(*append)(const char *path, uint32_t *size, uint8_t *err);
};

struct decbs_file { uint16_t fcb; uint8_t drive; bool out, bad; void *f; uint32_t size, at; };

// The BASIC program last loaded or saved, for SAVE by itself (PIZERO-389):
// a file on the card, or a disk image and a name in it.
struct decbs_last { bool set, disk, ascii; char n11[11], path[BRW_PATH_MAX]; };

struct decbs {
    const struct decbs_card *card;
    bool named;                         // name, ext and drive are the last one parsed
    uint8_t drive;
    char name[256], ext[4], stand_in[11];
    struct decbs_file file[DECBS_FILES];
    struct decbs_last last, next;       // next: open now, and becomes last when it closes
    uint16_t next_fcb;
};

// The ROM's bytes at each place, or it is not Disk BASIC 1.1 that is there.
static inline bool decbs_rom_at(struct basic_ctx *c) {
    static const struct { uint16_t at; uint8_t b[3]; } k[] = {
        { DECBS_PARSED, { 0x33, 0x84, 0xC1 } }, { DECBS_OPEN, { 0x10, 0x26, 0xE1 } },
        { DECBS_FILL, { 0xA6, 0x04, 0x4C } }, { DECBS_CLOSE, { 0x0F, 0x6F, 0x9F } }, { DECBS_LOF, { 0xA6, 0x01, 0x97 } },
        { DECBS_WRITE, { 0xBD, 0xC7, 0x63 } } };
    for (const auto &e : k)
        if (e.at == c->pc) return c->peek(e.at) == e.b[0] && c->peek((uint16_t)(e.at + 1)) == e.b[1] && c->peek((uint16_t)(e.at + 2)) == e.b[2];
    return false;
}

static inline struct decbs_file *decbs_of(struct decbs *s, uint16_t fcb) {
    for (auto &f : s->file) if (f.f && f.fcb == fcb) return &f;
    return NULL;
}
// Without finishing it: a file being written is forgotten.
static inline void decbs_drop(struct decbs *s, struct decbs_file *f) {
    if (f->out) s->card->finish(f->f, false); else s->card->close(f->f);
    f->f = NULL;
}
static inline bool decbs_writing(struct decbs *s, const char *path) {
    for (auto &f : s->file) if (f.f && f.out && s->card->writing(f.f, path)) return true;
    return false;
}
static inline void decbs_reset(struct decbs *s) {
    for (auto &f : s->file) if (f.f) decbs_drop(s, &f);
    s->named = s->last.set = s->next.set = false;
}
static inline bool decbs_busy(const struct decbs *s, struct basic_ctx *c, unsigned drive) {
    for (const auto &f : s->file) if (f.f && f.drive == drive && c->peek(f.fcb)) return true;
    return false;
}

// The next 256 bytes into the control block, as $C627 leaves it.
static inline bool decbs_fill(struct decbs *s, struct decbs_file *f, struct basic_ctx *c) {
    uint8_t buf[256];
    int n = s->card->read(f->f, f->at, buf, sizeof buf);
    if (n < 0) return false;
    f->at += (uint32_t)n;
    for (int i = 0; i < n; i++) c->poke((uint16_t)(f->fcb + 25 + i), buf[i]);
    c->poke((uint16_t)(f->fcb + 24), (uint8_t)n);           // 0 means 256
    if (!n) c->poke((uint16_t)(f->fcb + 23), 0xFF);         // or the end
    return true;
}

static inline bool decbs_parsed(struct decbs *s, struct basic_ctx *c) {
    s->named = false;
    for (unsigned i = 0; i < c->b; i++) if (!(s->name[i] = (char)c->peek((uint16_t)(c->x + i)))) return false;
    s->name[c->b] = 0;
    unsigned drive = c->peek(0x00EB);
    if (!fnm_drive(s->name, &drive)) return false;          // the ROM has the right error
    if (!s->name[0]) return false;
    // On a disk, only a path from the top of the card is ours, and only for a
    // command that opens files. KILL, RENAME and COPY supply no extension, and
    // go on to write the name at $094C into the disk's directory.
    if (!s->card->folder(drive) && (s->name[0] != '/' || c->peek(0x0954) == ' ')) return false;
    int k = 0;
    char ext[3];
    for (int i = 0; i < 3; i++) if ((ext[i] = (char)c->peek((uint16_t)(0x0954 + i))) != ' ') s->ext[k++] = ext[i];
    s->ext[k] = 0;
    fnm_stand_in(s->name, ext, s->stand_in);
    for (int i = 0; i < 11; i++) c->poke((uint16_t)(0x094C + i), (uint8_t)s->stand_in[i]);
    c->poke(0x00EB, (uint8_t)drive);
    s->drive = (uint8_t)drive;
    s->named = true;
    c->s++;                                                 // the parser's own byte
    basic_done(c);
    return true;
}

// Open for output: nothing is on the card under its own name until close.
static inline uint8_t decbs_create(struct decbs *s, struct decbs_file *f, const char *here, char *path, size_t n) {
    if (strpbrk(s->name, "*?<>|\"\\")) return DECBS_E_FN;
    if (!fnm_new(&s->card->names, here ? here : BRW_ROOT, s->name, s->ext, path, n)) return BASIC_E_NE;
    if (s->card->locked(path)) return DECBS_E_WP;
    if (strlen(path) + 5 > n) return DECBS_E_FN;            // .tmp
    if (decbs_writing(s, path)) return BASIC_E_AO;
    uint8_t err = BASIC_E_IO;
    f->f = s->card->create(path, &err);
    f->out = true; f->bad = false; f->size = 0;
    return f->f ? 0 : err;
}

// Open to add to the end. A file that is not there is a new one.
static inline uint8_t decbs_append(struct decbs *s, struct decbs_file *f, const char *here, char *path, size_t n) {
    if (strpbrk(s->name, "*?") || !fnm_find(&s->card->names, here ? here : BRW_ROOT, s->name, s->ext, path, n))
        return decbs_create(s, f, here, path, n);
    if (s->card->locked(path)) return DECBS_E_WP;
    if (decbs_writing(s, path)) return BASIC_E_AO;
    uint8_t err = BASIC_E_IO;
    f->f = s->card->append(path, &f->size, &err);
    f->out = true; f->bad = false;
    return f->f ? 0 : err;
}

static inline void decbs_fcb(struct decbs_file *f, struct basic_ctx *c, uint16_t fcb, uint8_t drive, uint8_t type) {
    f->fcb = fcb; f->drive = drive; f->at = 0;
    for (int i = 0; i < 25; i++) c->poke((uint16_t)(fcb + i), 0);
    c->poke((uint16_t)(fcb + 1), drive);
    c->poke((uint16_t)(fcb + 18), 0xFF);                    // no directory entry is it
    c->poke(fcb, type);
    c->poke(0x00F1, (uint8_t)(fcb >> 8));
    c->poke(0x00F2, (uint8_t)fcb);
    c->a = type;
    c->s++;                                                 // the mode
}

// Who opens it: LOAD or RUN, SAVE, or something else. The calls to $C48D are at
// $CA6C (MERGE too, which sets $095E), $CA12 and, for text, $C9FE.
static inline void decbs_note(struct decbs *s, struct basic_ctx *c) {
    uint16_t from = basic_peek16(c, (uint16_t)(c->s + 1));
    s->next.set = (from == 0xCA6E && !c->peek(0x095E)) || from == 0xCA14 || from == 0xCA00;
    if (!s->next.set) return;
    s->next_fcb = c->x;
    s->next.disk = true;                                    // until a path is found
    for (int i = 0; i < 11; i++) s->next.n11[i] = (char)c->peek((uint16_t)(0x094C + i));
    const char *p = s->card->holds ? s->card->holds(c->peek(0x00EB)) : NULL;
    snprintf(s->next.path, sizeof s->next.path, "%s", p ? p : "");
}
static inline void decbs_note_path(struct decbs *s, const char *path) {
    s->next.disk = false;
    snprintf(s->next.path, sizeof s->next.path, "%s", path);
}
// It closes. A LOAD that stopped part way leaves no program worth that name.
static inline void decbs_noted(struct decbs *s, struct basic_ctx *c) {
    if (!s->next.set || c->x != s->next_fcb || !c->peek(c->x)) return;
    s->next.set = false;
    s->next.ascii = c->peek(0x0958) != 0;
    bool in = c->peek(c->x) == 0x10;
    if (in && !s->next.ascii && c->peek(0x0957)) return;     // ?FM ERROR: the program in memory is untouched
    if (in && (s->next.ascii ? !c->peek((uint16_t)(c->x + 23)) : c->peek(0x095D) != 0)) { s->last.set = false; return; }
    s->last = s->next;
    s->last.set = true;
}

static inline bool decbs_open(struct decbs *s, struct basic_ctx *c) {
    uint16_t fcb = c->x;
    if (c->peek(fcb)) return false;                         // in use: the ROM's ?AO ERROR
    struct decbs_file *f = decbs_of(s, fcb);
    if (f) decbs_drop(s, f);                                // closed behind our back
    if (!s->named || c->peek(0x00EB) != s->drive) return false;
    for (int i = 0; i < 11; i++) if (c->peek((uint16_t)(0x094C + i)) != (uint8_t)s->stand_in[i]) return false;
    s->named = false;
    const char *here = s->card->folder(s->drive);
    uint8_t mode = c->peek(c->s);
    if (mode != 'I' && mode != 'O' && mode != 'A') {
        if (here) return false;                             // records: not yet, the ROM says ?WP
        basic_error(c, DECBS_E_FN);                         // the stand-in must not reach a disk
        return true;
    }
    for (auto &e : s->file) if (!e.f) { f = &e; break; }
    char path[BRW_PATH_MAX];
    if (f && mode != 'I') {
        uint8_t e = mode == 'O' ? decbs_create(s, f, here, path, sizeof path) : decbs_append(s, f, here, path, sizeof path);
        if (e) { basic_error(c, e); return true; }
        decbs_note_path(s, path);
        decbs_fcb(f, c, fcb, s->drive, 0x20);
        f->at = f->size;                                    // 0 for a new one
        basic_done(c);
        return true;
    }
    if (!f || !fnm_find(&s->card->names, here ? here : BRW_ROOT, s->name, s->ext, path, sizeof path)) {
        basic_error(c, BASIC_E_NE);
        return true;
    }
    if (decbs_writing(s, path)) { basic_error(c, BASIC_E_AO); return true; }
    decbs_note_path(s, path);
    f->f = s->card->open(path, &f->size);
    f->out = false;
    if (!f->f) { basic_error(c, BASIC_E_IO); return true; }
    // What kind of file it is, as DIR and the made-up floppy tell it.
    uint8_t head[256], tail[5], type, ascii;
    int n = s->card->read(f->f, 0, head, sizeof head);
    bool t = f->size >= 10 && s->card->read(f->f, f->size - 5, tail, 5) == 5;
    char ext[3] = { ' ', ' ', ' ' };
    const char *dot = strrchr(strrchr(path, '/'), '.');
    if (dot && strlen(dot + 1) <= 3) for (int i = 0; dot[1 + i]; i++) ext[i] = decb_upper(dot[1 + i]);
    if (n >= 0) decb_sniff(head, n, t ? tail : NULL, f->size, ext, &type, &ascii);
    uint8_t was = c->a;
    uint16_t sp = c->s;
    decbs_fcb(f, c, fcb, s->drive, 0x10);
    if (n < 0 || !decbs_fill(s, f, c)) {
        c->poke(fcb, 0); c->a = was; c->s = sp;
        decbs_drop(s, f); basic_error(c, BASIC_E_IO);
        return true;
    }
    c->poke(0x0957, type);
    c->poke(0x0958, ascii);
    basic_done(c);
    return true;
}

// The first n bytes of the control block's buffer, to the card.
static inline bool decbs_put(struct decbs *s, struct decbs_file *f, struct basic_ctx *c, int n) {
    uint8_t buf[256];
    for (int i = 0; i < n; i++) buf[i] = c->peek((uint16_t)(f->fcb + 25 + i));
    if (!f->bad && n && !s->card->write(f->f, buf, n)) f->bad = true;
    f->at += (uint32_t)n;
    return !f->bad;
}

// True if the registers changed: the work is done.
static inline bool decbs_routine(struct decbs *s, struct basic_ctx *c) {
    switch (c->pc) {
    case DECBS_PARSED: case DECBS_OPEN: case DECBS_FILL: case DECBS_CLOSE: case DECBS_LOF: case DECBS_WRITE: break;
    default: return false;
    }
    if (!decbs_rom_at(c)) return false;
    if (c->pc == DECBS_PARSED) return decbs_parsed(s, c);
    if (c->pc == DECBS_OPEN) { decbs_note(s, c); return decbs_open(s, c); }
    if (c->pc == DECBS_CLOSE) decbs_noted(s, c);
    struct decbs_file *f = decbs_of(s, c->x);
    if (!f || c->peek(c->x) != (f->out ? 0x20 : 0x10)) return false;
    if (f->out ? c->pc == DECBS_FILL : c->pc == DECBS_WRITE) return false;
    if (c->pc == DECBS_FILL) {
        if (!decbs_fill(s, f, c)) basic_error(c, BASIC_E_IO);
        else basic_done(c);
    } else if (c->pc == DECBS_WRITE) {
        if (basic_peek16(c, c->s) != DECBS_FLUSH) return false;
        // Two bytes of return address and Y and U, which have not changed.
        c->s = (uint16_t)(c->s + 6);
        c->pc = DECBS_PUTEND;
        c->poke((uint16_t)(c->x + 24), 0);
        if (!decbs_put(s, f, c, 256)) basic_error(c, DECBS_E_DF);   // which closes it, and so forgets it
    } else if (c->pc == DECBS_CLOSE) {
        bool ok = true;
        if (f->out) {
            bool said = f->bad;                             // the error is on its way already
            ok = decbs_put(s, f, c, c->peek((uint16_t)(c->x + 24)));
            bool named = s->card->finish(f->f, ok);
            f->f = NULL;
            c->poke(c->x, 0);
            if (!said && (!ok || !named)) {
                c->poke(BASIC_DEVNUM, 0);
                basic_error(c, ok ? (uint8_t)BASIC_E_IO : (uint8_t)DECBS_E_DF);
                return true;
            }
        } else decbs_drop(s, f);
        c->poke(c->x, 0);
        c->poke(BASIC_DEVNUM, 0);
        c->poke(0x00F1, (uint8_t)(c->x >> 8));
        c->poke(0x00F2, (uint8_t)c->x);
        basic_done(c);
    } else {
        uint32_t n = ((f->out ? f->at + c->peek((uint16_t)(c->x + 24)) : f->size) + 255) / 256;
        if (n > 0xFFFF) n = 0xFFFF;
        c->a = (uint8_t)(n >> 8); c->b = (uint8_t)n;
        c->pc = 0xCE55;
    }
    return true;
}

#endif  // DECB_STEPS_H
