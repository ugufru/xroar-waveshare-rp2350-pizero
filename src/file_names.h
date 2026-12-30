// file_names.h: which file on the card a typed name means (PIZERO-364). Pure
// logic, host-tested (test/test_file_names). The rules are in
// docs/directory-drives-proposal.md under Names:
//
//   ZAXXON           ZAXXON.BAS (the command's own extension), else ZAXXON
//   ZAXXON.BIN       as typed, else ZAXXON.BIN.BAS
//   LICENSE.         LICENSE, with no extension
//   GAMES/ZAXXON     in the folder GAMES; /COCO/X from the top of the card
//   GAME/BAS         GAME.BAS: no such path, and 1 to 3 characters
//                    after the /, so it is Disk BASIC's other dot
//   ZAX*             the first match by name, with the command's extension if
//                    there is one
//   1:GAME, GAME:1   drive 1
//
// Case does not matter; the card sees to that.

#ifndef FILE_NAMES_H
#define FILE_NAMES_H

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "dir_command.h"        // dirc_match
#include "drive_browse.h"

static inline char fnm_up(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }

struct fnm_card {
    // Is this a file (not a folder)?
    bool (*is_file)(const char *path);
    bool (*is_folder)(const char *path);        // not asked about the top of the card
    // The first file in folder, by name, that matches pattern (* and ?): one
    // ending in .ext if there is any (fnm_better), read in one pass.
    bool (*first)(const char *folder, const char *pattern, const char *ext, char *name, size_t n);
};

static inline bool fnm_has_ext(const char *name, const char *ext) {
    const char *d = strrchr(name, '.');
    return *ext && d && !strcasecmp(d + 1, ext);
}
// The pattern may leave the command's extension off: ZAXXO? is ZAXXON.BAS.
static inline bool fnm_matches(const char *pattern, const char *name, const char *ext) {
    if (dirc_match(pattern, name)) return true;
    char stem[BRW_PATH_MAX];
    size_t l = strrchr(name, '.') ? (size_t)(strrchr(name, '.') - name) : 0;
    if (!fnm_has_ext(name, ext) || l >= sizeof stem) return false;
    memcpy(stem, name, l);
    stem[l] = '\0';
    return dirc_match(pattern, stem);
}
// Whether `name`, which matches, comes before the best so far ("" for none).
static inline bool fnm_better(const char *name, const char *best, const char *ext) {
    if (!best[0]) return true;
    bool a = fnm_has_ext(name, ext), b = fnm_has_ext(best, ext);
    return a != b ? a : strcasecmp(name, best) < 0;
}

// Take a drive number off either end. False for a bad one or a stray colon.
static inline bool fnm_drive(char *name, unsigned *drive) {
    size_t n = strlen(name);
    if (n >= 2 && name[1] == ':' && name[0] >= '0' && name[0] <= '3') {
        *drive = (unsigned)(name[0] - '0');
        memmove(name, name + 2, n - 1);
    } else if (n >= 2 && name[n - 2] == ':' && name[n - 1] >= '0' && name[n - 1] <= '3') {
        *drive = (unsigned)(name[n - 1] - '0');
        name[n - 2] = '\0';
    }
    return !strchr(name, ':');
}

static inline bool fnm_try(const struct fnm_card *c, char *path, size_t n, const char *ext) {
    size_t l = strlen(path);
    if (*ext && (size_t)snprintf(path + l, n - l, ".%s", ext) >= n - l) { path[l] = '\0'; return false; }
    bool ok = c->is_file(path);
    if (!ok) path[l] = '\0';
    return ok;
}
static inline bool fnm_wild(const struct fnm_card *c, char *path, size_t n, const char *ext) {
    char dir[BRW_PATH_MAX], name[BRW_PATH_MAX];
    snprintf(dir, sizeof dir, "%s", path);
    brw_up(dir);
    return c->first(dir, strrchr(path, '/') + 1, ext, name, sizeof name) && brw_join(dir, name, path, n);
}

// here: the folder the drive is in. name: as typed, without a drive number.
// ext: the command's extension, "" for none. path gets the file's.
static inline bool fnm_find(const struct fnm_card *c, const char *here, const char *name, const char *ext, char *path, size_t n) {
    size_t l = strlen(name);
    if (!l || name[l - 1] == '/' || !brw_go(here, name, path, n) || brw_is_root(path)) return false;
    char *leaf = strrchr(path, '/') + 1;
    if (strpbrk(leaf, "*?")) return fnm_wild(c, path, n, ext);
    size_t k = strlen(leaf);
    if (k > 1 && leaf[k - 1] == '.') {
        leaf[k - 1] = '\0';
        return fnm_try(c, path, n, "");
    }
    bool dotted = strchr(leaf, '.') != NULL;
    if (!dotted && *ext && fnm_try(c, path, n, ext)) return true;
    if (fnm_try(c, path, n, "")) return true;
    if (dotted && *ext && fnm_try(c, path, n, ext)) return true;
    const char *s = strrchr(name, '/');
    if (!s || s == name || strlen(s + 1) > 3 || strchr(s + 1, '.')) return false;
    char other[256];
    if (l >= sizeof other) return false;
    strcpy(other, name);
    other[s - name] = '.';
    return brw_go(here, other, path, n) && !brw_is_root(path) && fnm_try(c, path, n, "");
}

// The path for a file that does not exist yet, by the same rules: its folder
// must be there. fnm_find comes first; this does not look for the file.
static inline bool fnm_new(const struct fnm_card *c, const char *here, const char *name, const char *ext, char *path, size_t n) {
    size_t l = strlen(name);
    char other[256], dir[BRW_PATH_MAX];
    if (!l || l >= sizeof other || name[l - 1] == '/' || strpbrk(name, "*?<>|\"\\:")) return false;
    strcpy(other, name);
    for (int again = 0; again < 2; again++) {
        if (!brw_go(here, other, path, n) || brw_is_root(path)) return false;
        snprintf(dir, sizeof dir, "%s", path);
        brw_up(dir);
        if (brw_is_root(dir) || c->is_folder(dir)) {
            char *leaf = strrchr(path, '/') + 1;
            size_t k = strlen(path);
            if (leaf[0] == '.') return false;
            if (path[k - 1] == '.') path[k - 1] = '\0';
            else if (*ext && !strchr(leaf, '.') && (size_t)snprintf(path + k, n - k, ".%s", ext) >= n - k) return false;
            return !c->is_folder(path);
        }
        char *s = strrchr(other, '/');              // GAME/BAS, with no folder GAME
        if (!s || s == other || strlen(s + 1) > 3 || strchr(s + 1, '.')) return false;
        *s = '.';
    }
    return false;
}

// What Disk BASIC sees of the name, 8 + 3 at $094C. Its own reading when it
// has one, so that a command we do not handle finds the same file on the
// made-up floppy; else a name no file can have, so it finds none.
static inline void fnm_stand_in(const char *name, const char ext[3], char out[11]) {
    memset(out, ' ', 8);
    memcpy(out + 8, ext, 3);
    const char *dot = strpbrk(name, "./");
    size_t nl = dot ? (size_t)(dot - name) : strlen(name), el = dot ? strlen(dot + 1) : 0;
    if (nl >= 1 && nl <= 8 && el <= 3 && !(dot && strpbrk(dot + 1, "./"))) {
        for (size_t i = 0; i < nl; i++) out[i] = fnm_up(name[i]);
        if (dot) { memset(out + 8, ' ', 3); for (size_t i = 0; i < el; i++) out[8 + i] = fnm_up(dot[1 + i]); }
        return;
    }
    memset(out, 1, 8);
}

#endif  // FILE_NAMES_H
