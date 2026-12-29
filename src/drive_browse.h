// drive_browse.h: card paths for the F12 drive browser (PIZERO-293).
// Pure logic, host-tested (test/test_drive_browse).
//
// A folder is written "0:/coco/dsk", the card's top "0:/". drives.txt can be
// typed by hand, so a path may also come without the "0:" or with a slash at
// the end; brw_norm settles that before anything is compared.

#ifndef DRIVE_BROWSE_H
#define DRIVE_BROWSE_H

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define BRW_PATH_MAX 96             // as coco_boot.cpp keeps a drive's path
#define BRW_ROOT     "0:/"

static inline bool brw_is_root(const char *p) { return !strcmp(p, BRW_ROOT); }

// The path in the one form used here. False if it does not fit.
static inline bool brw_norm(const char *in, char *out, size_t n) {
    if (!strncmp(in, "0:", 2)) in += 2;
    int len = snprintf(out, n, "0:%s%s", in[0] == '/' ? "" : "/", in);
    if (len < 0 || (size_t)len >= n) return false;
    while (len > 3 && out[len - 1] == '/') out[--len] = '\0';
    return true;
}

static inline const char *brw_leaf(const char *p) {
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

// dir + name. False if it does not fit.
static inline bool brw_join(const char *dir, const char *name, char *out, size_t n) {
    int len = snprintf(out, n, "%s%s%s", dir, brw_is_root(dir) ? "" : "/", name);
    return len > 0 && (size_t)len < n;
}

// Cut a normal path back to the folder it is in. False at the top.
static inline bool brw_up(char *p) {
    if (brw_is_root(p)) return false;
    char *s = strrchr(p, '/');
    if (!s) return false;
    s[s == p + 2 ? 1 : 0] = '\0';
    return true;
}

// A path for the screen: no "0:", and its end kept when it is too wide.
static inline void brw_fit(const char *p, char *out, int width) {
    if (!strncmp(p, "0:", 2)) p += 2;
    int len = (int)strlen(p);
    if (len <= width) { strcpy(out, p); return; }
    snprintf(out, (size_t)width + 1, "...%s", p + len - (width - 3));
}

#endif  // DRIVE_BROWSE_H
