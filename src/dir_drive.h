// dir_drive.h: a host directory as a Disk BASIC floppy (PIZERO-290).
//
// Pure logic, no FatFs, host-tested (test/test_dir_drive; and against the
// real Disk BASIC ROM in test/test_coco3_boot). The board's half, which lists
// the directory and reads the files, is in coco_boot.cpp. Design:
// docs/directory-drives-proposal.md.
//
// Disk BASIC is not touched. The floppy controller asks for sectors, and
// they are made up here: the FAT (track 17 sector 2) and the directory
// (sectors 3-11) from the list of files, and every other sector from the
// host file that owns its granule, read when it is asked for. Nothing is
// copied, so a drive costs one struct dirv (about 1.2 KB).
//
// Each file has a run of consecutive granules, so its first granule and its
// size are all there is to keep. What Disk BASIC could not hold is not
// shown: a file over 68 granules, a file that does not fit in the granules
// the files before it left, and anything past the 72nd entry.

#ifndef DIR_DRIVE_H
#define DIR_DRIVE_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "decb_files.h"
#include "rsdos_dir.h"
#include "rsdos_file.h"

#define DIRV_MAX_FILES  72
#define DIRV_GRAN_BYTES (RSDOS_GRAN_SECTORS * 256u)
#define DIRV_MAX_SIZE   (RSDOS_GRANULES * DIRV_GRAN_BYTES)     // 156,672

struct dirv_file {
    char    name[11];              // 8 + 3, upper case, space-padded
    uint8_t type;                  // DECB_T_*, and bit 7 for ASCII
    uint8_t first;                 // first granule
    uint8_t size[3];               // big-endian; at most DIRV_MAX_SIZE
};

struct dirv {
    uint32_t listing;              // dirv_hash of the listing it was built from
    uint8_t  n;                    // files shown
    uint8_t  used;                 // granules used
    uint8_t  skip_big;             // left out: over 68 granules
    uint8_t  skip_room;            // left out: no granules left
    uint8_t  skip_full;            // left out: past the 72nd entry
    struct dirv_file f[DIRV_MAX_FILES];
};

enum { DIRV_ADDED = 0, DIRV_NOT_83, DIRV_TOO_BIG, DIRV_NO_ROOM, DIRV_FULL };

// ---- the listing's fingerprint: is a rebuild needed? ----

#define DIRV_HASH_INIT 2166136261u
static inline uint32_t dirv_hash(uint32_t h, const void *p, size_t n) {
    const uint8_t *b = (const uint8_t *)p;
    while (n--) { h ^= *b++; h *= 16777619u; }
    return h;
}

// ---- building ----

static inline void dirv_clear(struct dirv *v) { memset(v, 0, sizeof *v); }

static inline uint32_t dirv_size(const struct dirv_file *f) {
    return ((uint32_t)f->size[0] << 16) | ((uint32_t)f->size[1] << 8) | f->size[2];
}

// An empty file still has a granule, as one Disk BASIC makes does.
static inline unsigned dirv_granules(uint32_t size) {
    return size ? (unsigned)((size + DIRV_GRAN_BYTES - 1) / DIRV_GRAN_BYTES) : 1u;
}

static inline void dirv_bump(uint8_t *n) { if (*n < 255) (*n)++; }

// Add a host file. DIRV_ADDED makes it v->f[v->n - 1], with its type still
// to be set (dirv_set_type).
static inline int dirv_add(struct dirv *v, const char *host, uint32_t size) {
    char name[11];
    if (!decb_from_host(host, name, name + 8)) return DIRV_NOT_83;
    if (size > DIRV_MAX_SIZE) { dirv_bump(&v->skip_big); return DIRV_TOO_BIG; }
    if (v->n >= DIRV_MAX_FILES) { dirv_bump(&v->skip_full); return DIRV_FULL; }
    unsigned g = dirv_granules(size);
    if (v->used + g > RSDOS_GRANULES) { dirv_bump(&v->skip_room); return DIRV_NO_ROOM; }
    struct dirv_file *f = &v->f[v->n++];
    memcpy(f->name, name, sizeof name);
    f->type = DECB_T_DATA;
    f->first = v->used;
    f->size[0] = (uint8_t)(size >> 16);
    f->size[1] = (uint8_t)(size >> 8);
    f->size[2] = (uint8_t)size;
    v->used = (uint8_t)(v->used + g);
    return DIRV_ADDED;
}

static inline void dirv_set_type(struct dirv_file *f, uint8_t type, uint8_t ascii) {
    f->type = (uint8_t)((type & 0x7F) | (ascii ? 0x80 : 0));
}

// ---- serving ----

// Is this the read Disk BASIC makes only while no file is open on the
// drive (disk11.rom $C79D)? The one moment the view may change.
static inline bool dirv_is_refresh(unsigned track, unsigned sector) {
    return track == RSDOS_FAT_TRACK && sector == RSDOS_FAT_SECTOR;
}

// A sector of track 17.
static inline void dirv_track17(const struct dirv *v, unsigned sector, uint8_t out[256]) {
    memset(out, 0xFF, 256);
    if (sector == RSDOS_FAT_SECTOR) {
        memset(out, 0, 256);
        memset(out, 0xFF, RSDOS_GRANULES);
        for (unsigned i = 0; i < v->n; i++) {
            uint32_t size = dirv_size(&v->f[i]);
            unsigned g = v->f[i].first, last = g + dirv_granules(size) - 1;
            uint32_t in_last = size - (last - g) * DIRV_GRAN_BYTES;
            for (; g < last; g++) out[g] = (uint8_t)(g + 1);
            // An empty file: one sector, with no bytes of it used.
            out[last] = (uint8_t)(0xC0 + (in_last ? (in_last + 255) / 256 : 1));
        }
    } else if (sector >= RSDOS_DIR_FIRST_SEC && sector <= RSDOS_DIR_LAST_SEC) {
        unsigned i = (sector - RSDOS_DIR_FIRST_SEC) * 8;
        for (unsigned k = 0; k < 8 && i < v->n; k++, i++) {
            const struct dirv_file *f = &v->f[i];
            uint32_t size = dirv_size(f);
            unsigned lb = size ? (unsigned)((size - 1) % 256) + 1 : 0;   // 1-256
            uint8_t *e = out + k * 32;
            memset(e, 0, 32);
            memcpy(e, f->name, 11);
            e[11] = f->type & 0x7F;
            e[12] = (f->type & 0x80) ? DECB_ASCII : DECB_BINARY;
            e[13] = f->first;
            e[14] = (uint8_t)(lb >> 8);
            e[15] = (uint8_t)lb;
        }
    }
}

// Which file a data sector belongs to, and where in it the sector starts.
// Returns the index in v->f, or -1 for a granule no file owns.
static inline int dirv_locate(const struct dirv *v, unsigned track, unsigned sector, uint32_t *off) {
    if (track == RSDOS_FAT_TRACK || track > 34 || sector < 1 || sector > 18) return -1;
    unsigned t = track > RSDOS_FAT_TRACK ? track - 1 : track;
    unsigned g = t * 2 + (sector > 9);
    for (unsigned i = 0; i < v->n; i++) {
        const struct dirv_file *f = &v->f[i];
        if (g < f->first || g >= f->first + dirv_granules(dirv_size(f))) continue;
        *off = (g - f->first) * DIRV_GRAN_BYTES + ((sector - 1) % 9) * 256u;
        return (int)i;
    }
    return -1;
}

#endif  // DIR_DRIVE_H
