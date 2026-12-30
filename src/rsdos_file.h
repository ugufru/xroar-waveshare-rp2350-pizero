// rsdos_file.h: reading one file out of a Disk BASIC disk (PIZERO-309), and
// writing one into it (PIZERO-380).
//
// Pure logic, host-tested (test/test_rsdos_file); the sector reads are the
// caller's, through a callback, so the board reads a mounted .DSK through
// coco_boot_disk_read_sector (the path the FDC uses) and the tests read an
// image built in memory.
//
// The layout (Disk BASIC 1.1, confirmed in disk11.rom; see
// docs/directory-drives-proposal.md):
//   * 35 tracks of 18 sectors of 256 bytes, sectors numbered from 1
//   * track 17 is the directory: sector 2 the FAT, sectors 3-11 the entries
//   * the rest is 68 granules of 9 sectors, two to a track, tracks 0-16 then
//     18-34: granule g is track g/2 (plus one from 17 on), sectors 1-9 for an
//     even g and 10-18 for an odd one
//   * FAT byte for a granule: the next granule ($00-$43), or $C0 + the
//     number of sectors used in this last one (1-9); $FF is free
//   * a directory entry is 32 bytes: name (8), extension (3), type, ASCII
//     flag ($FF ASCII, $00 binary), first granule, then at 14-15 the bytes
//     used in the last sector (big-endian); first byte $00 deleted, $FF the
//     end of the directory

#ifndef RSDOS_FILE_H
#define RSDOS_FILE_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define RSDOS_GRANULES     68
#define RSDOS_GRAN_SECTORS  9
#define RSDOS_FAT_TRACK    17
#define RSDOS_FAT_SECTOR    2

enum { RSDOS_OK = 0, RSDOS_TOO_BIG = 1, RSDOS_BROKEN = 2, RSDOS_READ_ERROR = 3,
       RSDOS_FULL = 4, RSDOS_WRITE_ERROR = 5 };

// Where granule g starts.
static inline void rsdos_granule_ts(int g, unsigned *track, unsigned *sector) {
    unsigned t = (unsigned)g / 2;
    if (t >= RSDOS_FAT_TRACK) t++;
    *track = t;
    *sector = (g & 1) ? 10u : 1u;
}

// The bytes used in the last sector, from a directory entry. Disk BASIC
// never writes 0 for a file that has a last sector; read 0 as a full one.
static inline unsigned rsdos_last_bytes(const uint8_t *entry) {
    unsigned n = ((unsigned)entry[14] << 8) | entry[15];
    return (n == 0 || n > 256) ? 256u : n;
}

// The file's length from its chain, without reading it. RSDOS_BROKEN for a
// chain that loops, runs off the disk or ends on a free granule.
static inline int rsdos_file_size(const uint8_t fat[RSDOS_GRANULES], const uint8_t *entry, uint32_t *size) {
    int g = entry[13];
    uint32_t sectors = 0;
    for (int steps = 0; steps < RSDOS_GRANULES; steps++) {
        if (g < 0 || g >= RSDOS_GRANULES) return RSDOS_BROKEN;
        uint8_t v = fat[g];
        if (v >= 0xC0 && v <= 0xC9) {
            unsigned used = v & 0x0F;
            if (used == 0) { *size = sectors * 256u; return RSDOS_OK; }   // an empty last granule
            // One sector with none of it used is how Disk BASIC keeps an empty file.
            if (sectors == 0 && used == 1 && entry[14] == 0 && entry[15] == 0) { *size = 0; return RSDOS_OK; }
            *size = (sectors + used - 1) * 256u + rsdos_last_bytes(entry);
            return RSDOS_OK;
        }
        if (v >= RSDOS_GRANULES) return RSDOS_BROKEN;
        sectors += RSDOS_GRAN_SECTORS;
        g = v;
    }
    return RSDOS_BROKEN;
}

// Read one 256-byte sector; return 0 on success.
typedef int (*rsdos_read_fn)(void *ctx, unsigned track, unsigned sector, uint8_t out[256]);

// Read the whole file into out (at most max bytes). sec is a 256-byte
// scratch sector. RSDOS_TOO_BIG, with *len the true size, if it does not fit.
static inline int rsdos_read_file(rsdos_read_fn rd, void *ctx, const uint8_t fat[RSDOS_GRANULES],
                                  const uint8_t *entry, uint8_t sec[256],
                                  char *out, uint32_t max, uint32_t *len) {
    uint32_t size;
    int rc = rsdos_file_size(fat, entry, &size);
    *len = size;
    if (rc != RSDOS_OK) return rc;
    if (size > max) return RSDOS_TOO_BIG;
    uint32_t k = 0;
    int g = entry[13];
    while (k < size) {
        unsigned t, s;
        rsdos_granule_ts(g, &t, &s);
        for (int i = 0; i < RSDOS_GRAN_SECTORS && k < size; i++) {
            if (rd(ctx, t, s + (unsigned)i, sec) != 0) return RSDOS_READ_ERROR;
            uint32_t n = size - k < 256u ? size - k : 256u;
            memcpy(out + k, sec, n);
            k += n;
        }
        uint8_t v = fat[g];
        if (v >= 0xC0) break;
        g = v;
    }
    return RSDOS_OK;
}

// A directory entry's name as Disk BASIC writes it with a drive:
// "NAME.EXT:d", or "NAME:d" for a blank extension. Returns false for an
// entry that is not a file (deleted, never used, or no name). out needs 15.
static inline bool rsdos_entry_name(const uint8_t *entry, unsigned drive, char *out, size_t out_sz) {
    if (out_sz < 15 || entry[0] == 0x00 || entry[0] == 0xFF) return false;
    int nl = 8, el = 3, k = 0;
    while (nl > 0 && entry[nl - 1] == ' ') nl--;
    while (el > 0 && entry[8 + el - 1] == ' ') el--;
    if (nl == 0) return false;
    for (int i = 0; i < nl; i++) {
        char c = (char)entry[i];
        out[k++] = (c >= 0x20 && c < 0x7F) ? c : '?';
    }
    if (el) {
        out[k++] = '.';
        for (int i = 0; i < el; i++) {
            char c = (char)entry[8 + i];
            out[k++] = (c >= 0x20 && c < 0x7F) ? c : '?';
        }
    }
    out[k++] = ':';
    out[k++] = (char)('0' + (drive & 3));
    out[k] = '\0';
    return true;
}

// Is this entry a text file (Disk BASIC's ASCII flag)?
static inline bool rsdos_entry_is_ascii(const uint8_t *entry) {
    return entry[0] != 0x00 && entry[0] != 0xFF && entry[12] == 0xFF;
}

// "NOTES.TXT" or "GAME/BAS" as a directory entry has it, in upper case. False
// if Disk BASIC could not have the name: over 8 + 3, or with a character of
// its own in it.
static inline bool rsdos_name11(const char *name, char out[11]) {
    memset(out, ' ', 11);
    int k = 0, end = 8;
    for (const char *p = name; *p; p++) {
        char c = *p;
        if ((c == '.' || c == '/') && end == 8 && k) { k = 8; end = 11; continue; }
        if (c < 0x20 || c > 0x7E || strchr("./:\"*?", c) || k == end) return false;
        out[k++] = c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
    }
    return out[0] != ' ';
}

typedef int (*rsdos_write_fn)(void *ctx, unsigned track, unsigned sector, const uint8_t in[256]);

// Write a text file, new or over an old one of that name. The order is for a
// power cut: the data goes into free granules, then the FAT claims them, then
// the entry changes over in one sector, and only then are the old granules
// freed. At worst some space is lost, never the old text and the new. So it
// needs room for both. No file may be open on the disk: Disk BASIC would hold
// an old copy of the FAT. type is for a new file. sec and fat are 256 bytes.
static inline int rsdos_write_text(rsdos_read_fn rd, rsdos_write_fn wr, void *ctx, const char name[11],
                                   uint8_t type, const char *data, uint32_t len, uint8_t *sec, uint8_t *fat) {
    if (rd(ctx, RSDOS_FAT_TRACK, RSDOS_FAT_SECTOR, fat)) return RSDOS_READ_ERROR;
    for (int g = 0; g < RSDOS_GRANULES; g++)        // is it a Disk BASIC disk at all?
        if (fat[g] != 0xFF && fat[g] >= RSDOS_GRANULES && !(fat[g] >= 0xC0 && fat[g] <= 0xC9)) return RSDOS_BROKEN;
    int slot = -1, old = -1;
    bool end = false;
    for (int s = 3; s <= 11 && !end && old < 0; s++) {
        if (rd(ctx, RSDOS_FAT_TRACK, (unsigned)s, sec)) return RSDOS_READ_ERROR;
        for (int k = 0; k < 8 && !end && old < 0; k++) {
            const uint8_t *e = sec + 32 * k;
            int i = (s - 3) * 8 + k;
            end = e[0] == 0xFF;
            if ((end || e[0] == 0x00) && slot < 0) slot = i;
            else if (!end && e[0] && !memcmp(e, name, 11)) old = i;
        }
    }
    if (old >= 0) slot = old;
    if (slot < 0) return RSDOS_FULL;
    uint32_t sectors = len ? (len + 255) / 256 : 1;
    int need = (int)((sectors + RSDOS_GRAN_SECTORS - 1) / RSDOS_GRAN_SECTORS);
    uint8_t mine[RSDOS_GRANULES];
    int n = 0;
    for (int d = 0; d < RSDOS_GRANULES && n < need; d++) {      // nearest the directory first
        int g = d & 1 ? 33 - d / 2 : 34 + d / 2;
        if (g < RSDOS_GRANULES && g >= 0 && fat[g] == 0xFF) mine[n++] = (uint8_t)g;
    }
    if (n < need) return RSDOS_FULL;
    for (uint32_t i = 0; i < sectors; i++) {
        unsigned t, s;
        rsdos_granule_ts(mine[i / RSDOS_GRAN_SECTORS], &t, &s);
        uint32_t at = i * 256, k = at < len ? (len - at < 256 ? len - at : 256) : 0;
        memset(sec, 0, 256);
        memcpy(sec, data + at, k);
        if (wr(ctx, t, s + i % RSDOS_GRAN_SECTORS, sec)) return RSDOS_WRITE_ERROR;
    }
    for (int i = 0; i < n; i++)
        fat[mine[i]] = i + 1 < n ? mine[i + 1] : (uint8_t)(0xC0 + (sectors - (uint32_t)(n - 1) * RSDOS_GRAN_SECTORS));
    if (wr(ctx, RSDOS_FAT_TRACK, RSDOS_FAT_SECTOR, fat)) return RSDOS_WRITE_ERROR;
    unsigned ds = (unsigned)(3 + slot / 8);
    if (rd(ctx, RSDOS_FAT_TRACK, ds, sec)) return RSDOS_READ_ERROR;
    uint8_t *e = sec + 32 * (slot % 8);
    uint8_t was[32];
    memcpy(was, e, 32);
    memset(e, 0, 32);
    memcpy(e, name, 11);
    e[11] = old >= 0 ? was[11] : type;
    e[12] = 0xFF;                                   // ASCII
    e[13] = mine[0];
    uint32_t last = len ? len - (sectors - 1) * 256 : 0;
    e[14] = (uint8_t)(last >> 8); e[15] = (uint8_t)last;
    if (wr(ctx, RSDOS_FAT_TRACK, ds, sec)) return RSDOS_WRITE_ERROR;
    uint32_t size;
    if (old < 0 || rsdos_file_size(fat, was, &size) != RSDOS_OK) return RSDOS_OK;    // a broken chain is left alone
    for (int g = was[13]; g < RSDOS_GRANULES;) { uint8_t v = fat[g]; fat[g] = 0xFF; g = v; }
    return wr(ctx, RSDOS_FAT_TRACK, RSDOS_FAT_SECTOR, fat) ? RSDOS_WRITE_ERROR : RSDOS_OK;
}

#endif  // RSDOS_FILE_H
