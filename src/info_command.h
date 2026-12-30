// info_command.h: INFO (PIZERO-385). Pure logic, host-tested with the real
// ROMs in test/test_coco3_boot; the board and the card are behind struct
// info_env. How a command runs: src/text_command.h.
//
//   INFO            the machine, its board and its SD card
//   INFO"ZAXXON"    a file or a folder: kind, size, date, where it loads
//   INFO":1"        what is in drive 1
//
// The text is made first, then shown a line at a time, stopping for a key at
// each screenful when someone is there to press one.

#ifndef INFO_COMMAND_H
#define INFO_COMMAND_H

#include <stdarg.h>

#include "copy_command.h"
#include "folder_command.h"

struct info_stat { uint32_t size; uint16_t date, time; };       // as FAT keeps them

struct info_env {
    const struct copy_env *copy;
    bool (*stat)(const char *path, struct info_stat *st);
    bool (*holds)(const char *path, struct folder_holds *h);
    const char *(*drive_path)(unsigned drive);      // the disk or folder in it, or NULL
    void (*machine)(char *out, size_t n);           // INFO alone: lines ending in 13
};

#define INFO_SEGMENTS 24                            // of a machine-code file, looked at in one step
enum { INFO_START = 0, INFO_LOADS, INFO_SHOW };

struct info {
    const struct info_env *env;
    uint8_t phase, line, rows, cols;
    bool typed, any;
    uint16_t pos, len;
    uint32_t at, lo, hi;                            // the walk through a machine-code file
    int32_t sector;                                 // of a file on a disk: the one in src.sec
    struct copy src;                                // the file, as COPY would open it
    char text[1400];
};

static inline void info_end(struct info *k) { copy_abort(&k->src); }

static inline void info_say(struct info *k, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(k->text + k->len, sizeof k->text - k->len, fmt, ap);
    va_end(ap);
    if (n > 0) k->len = (uint16_t)(k->len + n < (int)sizeof k->text ? k->len + n : (int)sizeof k->text - 1);
}

// 161280 as 161,280.
static inline const char *info_commas(uint32_t v, char out[16]) {
    char d[12];
    int n = snprintf(d, sizeof d, "%lu", (unsigned long)v), o = 0;
    for (int i = 0; i < n; i++) { if (i && (n - i) % 3 == 0) out[o++] = ','; out[o++] = d[i]; }
    out[o] = '\0';
    return out;
}

// What the SD card says of itself (its CID register, 16 bytes).
static inline void info_card_id(const uint8_t cid[16], char *out, size_t n) {
    static const struct { uint8_t id; const char *name; } maker[] = {
        { 0x02, "TOSHIBA" }, { 0x03, "SANDISK" }, { 0x1B, "SAMSUNG" }, { 0x28, "LEXAR" }, { 0x41, "KINGSTON" }, { 0x74, "TRANSCEND" } };
    char who[12], model[6];
    snprintf(who, sizeof who, "MAKER $%02X", cid[0]);
    for (auto &m : maker) if (m.id == cid[0]) snprintf(who, sizeof who, "%s", m.name);
    for (int i = 0; i < 5; i++) model[i] = cid[3 + i] > 0x20 && cid[3 + i] < 0x7F ? (char)cid[3 + i] : ' ';
    model[5] = '\0';
    snprintf(out, n, "CARD     %s %s\rSERIAL   %02X%02X%02X%02X, MADE %u-%02u\r", who, model, cid[9], cid[10], cid[11], cid[12],
             2000u + (((cid[13] & 15u) << 4) | (cid[14] >> 4)), cid[14] & 15u);
}

static inline void info_changed(struct info *k, const char *path) {
    struct info_stat st;
    if (brw_is_root(path) || !k->env->stat(path, &st) || !st.date) return;
    info_say(k, "CHANGED  %u-%02u-%02u %02u:%02u\r", 1980u + (st.date >> 9), (st.date >> 5) & 15u, st.date & 31u,
             st.time >> 11, (st.time >> 5) & 63u);
}

// n bytes at off, of a file on the card or on a disk.
static inline bool info_get(struct info *k, uint32_t off, uint8_t *out, int n) {
    struct copy *s = &k->src;
    if (off + (uint32_t)n > s->size) return false;
    if (s->in) return s->env->card->read(s->in, off, out, n) == n;
    for (int i = 0; i < n; i++, off++) {
        if (k->sector != (int32_t)(off / 256)) {
            k->sector = -1;
            if (!copy_read(s, off & ~255u, s->sec, 256)) return false;
            k->sector = (int32_t)(off / 256);
        }
        out[i] = s->sec[off % 256];
    }
    return true;
}

// The file is open in src, its name in leaf: what it is.
static inline void info_kind(struct info *k) {
    static const char *const word[] = { "FILE", "FOLDER", "BASIC", "PROGRAM", "TEXT", "DATA", "DISK", "CARTRIDGE", "ROM" };
    struct copy *s = &k->src;
    char num[16], ext[3];
    uint8_t head[256], tail[5], type = s->type, ascii = s->ascii, kind = dirc_kind_of_ext(s->leaf);
    dirc_ext(s->leaf, ext);
    int n = s->size < 256 ? (int)s->size : 256;
    bool h = info_get(k, 0, head, n), t = h && s->size >= 10 && info_get(k, s->size - 5, tail, 5);
    if (s->in && h) decb_sniff(head, n, t ? tail : NULL, s->size, ext, &type, &ascii);
    if (kind == DIRC_UNKNOWN) kind = h || !s->in ? dirc_kind_of_type(type, ascii) : DIRC_UNKNOWN;
    info_say(k, "%-8s %s BYTE%s\r", word[kind], info_commas(s->size, num), s->size == 1 ? "" : "S");
    if (kind == DIRC_BASIC && ascii) info_say(k, "SAVED AS TEXT\r");
    k->phase = kind == DIRC_PROGRAM && t && decb_is_loadm(head, n, tail, s->size) ? INFO_LOADS : INFO_SHOW;
}

// A few more of its parts. TXTC_MORE until the last.
static inline int info_loads(struct info *k) {
    uint8_t p[5];
    for (int i = 0; i < INFO_SEGMENTS; i++) {
        if (!info_get(k, k->at, p, 5)) break;
        uint32_t n = ((uint32_t)p[1] << 8) | p[2], a = ((uint32_t)p[3] << 8) | p[4];
        if (p[0] == 0xFF) {
            if (k->any) info_say(k, "LOADS    $%04lX-$%04lX\rSTARTS   $%04lX\r", (unsigned long)k->lo, (unsigned long)k->hi, (unsigned long)a);
            k->phase = INFO_SHOW;
            return 0;
        }
        if (p[0]) break;
        if (n) {
            uint32_t e = a + n - 1 > 0xFFFF ? 0xFFFF : a + n - 1;
            if (!k->any || a < k->lo) k->lo = a;
            if (!k->any || e > k->hi) k->hi = e;
            k->any = true;
        }
        k->at += 5 + n;
        if (i == INFO_SEGMENTS - 1) return TXTC_MORE;
    }
    k->phase = INFO_SHOW;                           // not a whole one: leave the lines out
    return 0;
}

// Files and room, from a disk's own directory: in drive d, or open in src.
static inline void info_disk(struct info *k, bool mounted, unsigned d) {
    struct copy *s = &k->src;
    const uint32_t track = 18 * 256;
    if (!mounted && (!s->in || s->size < 35 * track || s->size % track)) return;    // not a plain image
    unsigned files = 0, free = 0;
    for (unsigned i = RSDOS_FAT_SECTOR; i <= RSDOS_DIR_LAST_SEC; i++) {
        if (mounted ? s->env->read(&d, RSDOS_FAT_TRACK, i, s->sec) != 0
                    : !info_get(k, RSDOS_FAT_TRACK * track + (i - 1) * 256, s->sec, 256)) return;
        if (i == RSDOS_FAT_SECTOR) { for (int g = 0; g < RSDOS_GRANULES; g++) free += s->sec[g] == 0xFF; continue; }
        bool end = false;
        for (int e = 0; e < 8 && !end; e++) {
            end = s->sec[32 * e] == 0xFF;
            files += !end && s->sec[32 * e] != 0;
        }
        if (end) break;
    }
    info_say(k, "%u FILE%s, %uK FREE\r", files, files == 1 ? "" : "S", free * RSDOS_GRAN_SECTORS * 256 / 1024);
}

static inline int info_folder(struct info *k, const char *path) {
    struct folder_holds h;
    memset(&h, 0, sizeof h);
    if (!k->env->holds(path, &h)) return BASIC_E_IO;
    info_say(k, "%s\rFOLDER   %u FILE%s, %u FOLDER%s\r", path + 2, h.files, h.files == 1 ? "" : "S", h.folders, h.folders == 1 ? "" : "S");
    if (h.hidden) info_say(k, "HIDDEN   %u\r", h.hidden);
    info_changed(k, path);
    if (k->env->copy->card->locked(path)) info_say(k, "LOCKED   W IN F12 UNLOCKS IT\r");
    return 0;
}

// Work out what the name is, and say all but where it loads.
static inline int info_about(struct info *k, struct basic_ctx *c, const char *arg) {
    static const char *const more[] = { "", "BAS", "BIN", "DSK", "TXT" };
    const struct info_env *e = k->env;
    const struct decbs_card *card = e->copy->card;
    struct copy *s = &k->src;
    char path[BRW_PATH_MAX];
    s->env = e->copy;
    k->sector = -1;
    if (!copy_side(e->copy, c, arg, &s->s)) return BASIC_E_DN;
    unsigned d = s->s.drive;
    bool disk = e->copy->is_disk(d);
    if (!s->s.name[0]) {                            // the drive, by itself
        const char *p = e->drive_path(d);
        if (!p) { info_say(k, "DRIVE %u IS EMPTY\r", d); return txtc_typed(c) ? 0 : BASIC_E_IO; }
        if (!disk) return info_folder(k, p);
        struct info_stat st;
        char num[16];
        info_say(k, "%s\r", p + 2);
        if (e->stat(p, &st)) info_say(k, "DISK     %s BYTES\r", info_commas(st.size, num));
        info_disk(k, true, d);
        info_changed(k, p);
        info_say(k, "IN DRIVE %u%s\r", d, e->copy->disk_locked(d) ? ", LOCKED" : "");
        return 0;
    }
    if (s->s.disk) {
        if (!disk) return BASIC_E_IO;
        if (e->copy->read(&d, RSDOS_FAT_TRACK, RSDOS_FAT_SECTOR, s->sfat)) return BASIC_E_IO;
        s->wild = dirc_is_pattern(s->s.name);
        size_t l = strlen(s->s.name);
        bool dotted = strpbrk(s->s.name, "./") != NULL;
        int r = BASIC_E_NE;
        for (int i = 0; r == BASIC_E_NE && i < (dotted || s->wild ? 1 : 5); i++) {
            snprintf(s->s.name + l, sizeof s->s.name - l, "%s%s", i ? "." : "", more[i]);
            s->entry = -1;
            r = copy_disk_next(s);
        }
        if (r) return r;
        const char *in = e->drive_path(d);
        info_say(k, "%s\r", s->leaf);
        info_kind(k);
        if (in) info_say(k, "ON DISK  %s\r", brw_leaf(in));
        return 0;
    }
    const char *here = copy_here(e->copy, &s->s);
    if (brw_go(here, s->s.name, path, sizeof path) && (brw_is_root(path) || card->names.is_folder(path))) return info_folder(k, path);
    bool found = false;
    for (int i = 0; !found && i < 5; i++) found = fnm_find(&card->names, here, s->s.name, more[i], path, sizeof path);
    if (!found) return BASIC_E_NE;
    snprintf(s->leaf, sizeof s->leaf, "%s", brw_leaf(path));
    info_say(k, "%s\r", path + 2);
    if (!(s->in = card->open(path, &s->size))) {    // a disk in a drive is open for writing already
        struct info_stat st;
        char num[16];
        int in = -1;
        for (unsigned i = 0; i < 4; i++) { const char *p = e->drive_path(i); if (p && !strcasecmp(p, path)) in = (int)i; }
        if (!e->stat(path, &st)) return BASIC_E_IO;
        info_say(k, "%-8s %s BYTES\r", in < 0 ? "FILE" : "DISK", info_commas(st.size, num));
        if (in >= 0) { info_disk(k, true, (unsigned)in); info_say(k, "IN DRIVE %d\r", in); }
        k->phase = INFO_SHOW;
    } else {
        info_kind(k);
        if (dirc_kind_of_ext(s->leaf) == DIRC_DISK) info_disk(k, false, 0);
    }
    info_changed(k, path);
    if (card->locked(path)) info_say(k, "LOCKED\r");
    return 0;
}

// The next line, or a stop for a key. 0 when there are none.
static inline int info_show(struct info *k, char *reply, size_t n) {
    const char *p = k->text + k->pos, *e = strchr(p, '\r');
    if (!e) return 0;
    int l = (int)(e - p), lines = l / k->cols + 1;  // a full line adds an empty one
    if (k->typed && k->line && k->line + lines > k->rows - 2) {
        k->line = 0;
        snprintf(reply, n, "ANY KEY FOR MORE ");
        return TXTC_KEY;
    }
    k->line = (uint8_t)(k->line + lines);
    k->pos = (uint16_t)(k->pos + l + 1);
    if (l > (int)n - 2) l = (int)n - 2;
    for (int i = 0; i < l; i++) reply[i] = p[i] < 0x20 || p[i] > 0x7E ? '?' : decb_upper(p[i]);
    reply[l] = '\r'; reply[l + 1] = '\0';
    return TXTC_PRINT;
}

static inline int info_run(struct info *k, struct basic_ctx *c, bool coco3, const char *arg, char *reply, size_t n) {
    if (k->phase == INFO_START) {
        uint8_t w = coco3 ? c->peek(BASIC_HRWIDTH) : 0;
        k->cols = w == 2 ? 80 : w == 1 ? 40 : 32;
        k->rows = w ? 24 : 16;
        k->typed = txtc_typed(c);
        k->phase = INFO_SHOW;
        if (arg) { int r = info_about(k, c, arg); if (r) return r; }
        else { k->env->machine(k->text, sizeof k->text); k->len = (uint16_t)strlen(k->text); }
    }
    if (k->phase == INFO_LOADS && info_loads(k) == TXTC_MORE) return TXTC_MORE;
    copy_abort(&k->src);                            // nothing stays open while a key is waited for
    return info_show(k, reply, n);
}

#endif  // INFO_COMMAND_H
