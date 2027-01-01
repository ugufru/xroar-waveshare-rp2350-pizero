/*
 * coco_boot.cpp: front-end glue between the XRoar core and the AMOLED panel.
 *
 *   * coco_boot_load_rom_from_sd() reads /coco/extbas11.rom and
 *     /coco/bas12.rom from the mounted SD card and concatenates them
 *     into a 16 KB image (ECB low half, BASIC high half, so that
 *     ROM[A & 0x3FFF] resolves correctly for A in $8000-$BFFF and
 *     for the reset vector at $FFFE).
 *
 *   * coco_boot_blit_vdg() takes the live 256x192 palette-index buffer
 *     from coco_machine and writes it 1x, centred, into the landscape
 *     448x368 framebuffer. Rotation to the panel-native 368x448 portrait
 *     is inlined here (see src/main.cpp::plot() for the convention).
 *
 *   * coco_boot_blit_vdg_src() is the same blit with the source pointer
 *     passed in directly, used by main.cpp before XRoar is wired up
 *     so the blitter can be tested in isolation.
 */

#include <Arduino.h>
#include <stdint.h>
#include <string.h>

extern "C" {
#include "ff.h"
#include "f_util.h"
#include "coco_machine.h"
#include "hot.h"
}

#include "coco_boot.h"
#include "dsk_catalog.h"        // PIZERO-81a, host-tested
#include "settings.h"           // PIZERO-145, host-tested
#include "text_lines.h"         // PIZERO-294: CR, LF or CRLF line ends, host-tested
#include "decb_files.h"         // PIZERO-289: decb_is_text, host-tested
#include "rsdos_file.h"         // PIZERO-309: files inside a .DSK, host-tested
#include "rsdos_dir.h"          // the directory track and sectors
#include "dmk.h"                // PIZERO-320: DMK images, host-tested
#define SWN_LOG(...) Serial.printf(__VA_ARGS__)
#include "swap_note.h"          // PIZERO-418: renames a power cut stopped, tools/powercut
#include "drive_browse.h"       // PIZERO-293: card paths, host-tested
#include "dir_drive.h"          // PIZERO-290: a directory as a floppy, host-tested
#include "dir_command.h"
#include "zero_files.h"        // PIZERO-359: DIR, host-tested
#include "soak_log.h"           // PIZERO-379: reading the log that is running
#include "copy_command.h"       // PIZERO-357, 358: RENAME and COPY, host-tested
#include "folder_command.h"     // PIZERO-366: MKDIR and RMDIR, host-tested
#include "info_command.h"       // PIZERO-385: INFO, host-tested
#include "decb_steps.h"         // PIZERO-350: LOAD from a folder, host-tested

#define COCO_NDRIVE 4           // drives 0-3 (PIZERO-114)
#include "png_write.h"          // PIZERO-165, host-tested
#include "hardware/watchdog.h"   // PIZERO-165: fed while a screenshot writes
#include <time.h>
#include "pico/aon_timer.h"      // PIZERO-201: the clock

// Panel native: must match src/main.cpp.
#define LCD_W   368
#define LCD_H   448

// Logical landscape: must match src/main.cpp.
#define SCREEN_W  448  // = LCD_H
#define SCREEN_H  368  // = LCD_W

// Full-screen anamorphic blit: source 256x192 stretched to 448x368 landscape
// via nearest-neighbor lookup tables. Horizontal ratio 1.75, vertical ratio
// ~1.917, close to the real CoCo's wide NTSC pixel aspect.
//
// Two tables built once at boot:
//   g_cx_byte_for_py[]: panel row py (= landscape sx) -> source byte column
//     (cx >> 1) in 0..127, since vdg_buffer is nibble-packed (2 indices/byte).
//   g_nibble_shift_for_py[]: 0 if cx is even (low nibble), 4 if odd (high).
//   g_src_off_for_px[]: panel column px -> byte offset into the source row
//     for the matching cy (= ymap[LCD_W-1-px] * (COCO_VDG_W/2)).
//
// Hot loop is panel-row-major: writes to fb are contiguous (one full panel
// row of 368 RGB565 pixels per iteration), source reads are stride-(COCO_VDG_W/2)
// down a single column of the VDG buffer (whole VDG fits in cache anyway).

static uint8_t  g_cx_byte_for_py[LCD_H];       //  448 entries
static uint8_t  g_nibble_shift_for_py[LCD_H];  //  448 entries
static uint16_t g_src_off_for_px[LCD_W];       //  368 entries × 2 = 736 B
static bool     g_maps_ready = false;

static void build_maps() {
    for (int py = 0; py < LCD_H; py++) {
        // py == landscape sx; map to 0..COCO_VDG_W-1, then split into
        // byte-column and nibble parity for the packed buffer.
        int cx = (py * COCO_VDG_W) / LCD_H;
        g_cx_byte_for_py[py]      = (uint8_t)(cx >> 1);
        g_nibble_shift_for_py[py] = (uint8_t)((cx & 1) ? 4 : 0);
    }
    for (int px = 0; px < LCD_W; px++) {
        int sy = (LCD_W - 1) - px;                // landscape sy in 0..LCD_W-1
        int cy = (sy * COCO_VDG_H) / LCD_W;       // 0..191
        g_src_off_for_px[px] = (uint16_t)(cy * (COCO_VDG_W / 2));
    }
    g_maps_ready = true;
}

// VDG palette (12 entries; indices 12..15 padded black). Each value is
// stored byte-swapped: the SH8601 over QSPI consumes MSB-first, so the
// framebuffer holds wire-order bytes. See AMOLED-21.
#define BS(v) (uint16_t)(((uint16_t)(v) >> 8) | ((uint16_t)(v) << 8))
static const uint16_t g_vdg_rgb565[16] = {
    BS(0x07E0),  // 0  VDG_GREEN
    BS(0xFFE0),  // 1  VDG_YELLOW
    BS(0x001F),  // 2  VDG_BLUE
    BS(0xF800),  // 3  VDG_RED
    BS(0xFFFF),  // 4  VDG_WHITE
    BS(0x07FF),  // 5  VDG_CYAN
    BS(0xF81F),  // 6  VDG_MAGENTA
    BS(0xFC00),  // 7  VDG_ORANGE
    BS(0x0000),  // 8  VDG_BLACK
    BS(0x0320),  // 9  VDG_DARK_GREEN
    BS(0x8200),  // 10 VDG_DARK_ORANGE
    BS(0xFCA0),  // 11 VDG_BRIGHT_ORANGE
    BS(0x0000), BS(0x0000), BS(0x0000), BS(0x0000),
};
#undef BS

// PIZERO-319: the FIL (about 600 bytes) is on the heap, not the stack: a
// machine switch reads the ROMs from loop(), and with this on the stack core
// 0 reached 3,880 of its 4,096 bytes, 216 short of core 1's stack below it.
static size_t read_rom_file(const char *path, uint8_t *out, size_t want) {
    FIL *f = (FIL *)malloc(sizeof *f);
    if (!f) {
        Serial.printf("[rom] %s: no memory to open it\n", path);
        return 0;
    }
    FRESULT fr = f_open(f, path, FA_READ);
    if (fr != FR_OK) {
        free(f);
        Serial.printf("[rom] open %s failed: %s (%d)\n", path, FRESULT_str(fr), fr);
        return 0;
    }
    UINT br = 0;
    fr = f_read(f, out, want, &br);
    f_close(f);
    free(f);
    if (fr != FR_OK) {
        Serial.printf("[rom] read %s failed: %s (%d)\n", path, FRESULT_str(fr), fr);
        return 0;
    }
    Serial.printf("[rom] %s: %u bytes\n", path, (unsigned)br);
    return br;
}

// AMOLED-58: path resolver. Try /coco/<subdir>/<name> first (typed
// layout the user is encouraged to use), then /coco/<name> (flat
// fallback for users who just dump everything in the root). Both are
// case-insensitive thanks to FatFs. If `name` doesn't already have a
// dot in it, also try with the conventional extension for the subdir
// appended (so "@DIRECT ORBIT" finds "ORBIT.BIN").
// AMOLED-58 resolver: tries the typed subdir, then flat /coco/.
// Subdir naming: ROMs live in "roms" (plural); bins/disks in "bin"/"dsk"
// (singular). All types also fall back to flat /coco/ so a card that
// just dumps everything in the root still boots.
extern "C" bool coco_boot_resolve(const char *subdir, const char *name,
                                  char *out, size_t out_sz) {
    if (!name || !*name || !out || out_sz < 32) return false;
    FILINFO fi;

    auto try_path = [&](const char *p) -> bool {
        return f_stat(p, &fi) == FR_OK;
    };

    // Candidate subdirs in priority order. The caller passes the logical
    // type ("rom"/"bin"/"dsk"); ROMs map to the plural folder "roms".
    const char *sub_candidates[2] = { nullptr, nullptr };
    int nsub = 0;
    if (subdir && *subdir) {
        sub_candidates[nsub++] = (!strcmp(subdir, "rom")) ? "roms" : subdir;
    }
    sub_candidates[nsub++] = "";  // flat /coco/<name>

    // First pass: literal `name`.
    for (int i = 0; i < nsub; i++) {
        const char *s = sub_candidates[i];
        if (*s) snprintf(out, out_sz, "0:/coco/%s/%s", s, name);
        else    snprintf(out, out_sz, "0:/coco/%s",    name);
        if (try_path(out)) return true;
    }

    // Second pass: append conventional extension if `name` has no dot.
    if (!strchr(name, '.')) {
        const char *ext = nullptr;
        if (subdir) {
            if      (!strcmp(subdir, "bin")) ext = "BIN";
            else if (!strcmp(subdir, "dsk")) ext = "DSK";
            else if (!strcmp(subdir, "rom")) ext = "ROM";
            else if (!strcmp(subdir, "cart")) ext = "CCC";
        }
        if (ext) {
            for (int i = 0; i < nsub; i++) {
                const char *s = sub_candidates[i];
                if (*s) snprintf(out, out_sz, "0:/coco/%s/%s.%s", s, name, ext);
                else    snprintf(out, out_sz, "0:/coco/%s.%s",    name, ext);
                if (try_path(out)) return true;
            }
        }
    }
    return false;
}

// AMOLED-58: find the first .dsk (alphabetical) in /coco/dsk/ or /coco/.
static bool scan_dir_for_dsk(const char *dir, char *best_name, size_t name_sz) {
    DIR d;
    if (f_opendir(&d, dir) != FR_OK) return false;
    FILINFO fi;
    bool found = false;
    best_name[0] = '\0';
    while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
        if (fi.fattrib & AM_DIR) continue;
        if (fi.fname[0] == '.') continue;   // skip dotfiles incl. macOS ._* AppleDouble
        const char *ext = strrchr(fi.fname, '.');
        if (!ext || (strcasecmp(ext, ".dsk") != 0 && strcasecmp(ext, ".dmk") != 0)) continue;
        if (!found || strcasecmp(fi.fname, best_name) < 0) {
            strncpy(best_name, fi.fname, name_sz - 1);
            best_name[name_sz - 1] = '\0';
            found = true;
        }
    }
    f_closedir(&d);
    return found;
}

extern "C" bool coco_boot_find_default_dsk(char *out, size_t out_sz) {
    char best[64];
    if (scan_dir_for_dsk("0:/coco/dsk", best, sizeof(best))) {
        snprintf(out, out_sz, "0:/coco/dsk/%s", best);
        return true;
    }
    if (scan_dir_for_dsk("0:/coco", best, sizeof(best))) {
        snprintf(out, out_sz, "0:/coco/%s", best);
        return true;
    }
    return false;
}

// PIZERO-81a/136: the list the F12 overlay shows, of one kind at a time
// (disks, programs or cartridges). The rules (what counts, order, cap,
// duplicates) are in dsk_catalog.h and tested on the host; this is only the
// FatFs walk. The kind's folder first, then /coco, so a name in both is
// listed from the kind's folder, as coco_boot_resolve would find it.
// PIZERO-273: the list (about 8 KB) is on the heap, taken by a rescan and
// given back by coco_boot_catalog_release when the overlay closes, so the
// machine has it the rest of the time. Null when not held.
static struct dsk_catalog *g_cat;
#define g_dsk_cat (*g_cat)

static void cat_scan_dir(const char *dir, uint8_t which) {
    DIR d;
    if (f_opendir(&d, dir) != FR_OK) return;
    FILINFO fi;
    while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
        if (fi.fattrib & (AM_HID | AM_SYS)) continue;
        dsk_cat_add(&g_dsk_cat, fi.fname, (fi.fattrib & AM_DIR) != 0, which);
    }
    f_closedir(&d);
}

// PIZERO-296: the FILES list's walk of /coco and its folders. Everything it
// needs is in one heap block, taken only for the scan. It runs inside the USB
// key handler, already deep on core 0's 4 KB stack, and a FIL (with its
// 512-byte sector buffer), a FILINFO and a 512-byte sample on the stack
// overflowed it into core 1's: a hard fault on core 1 at a stack address.
#define TEXT_SUBS_MAX 16
// Folders one level down are scanned too only with FILES_SCAN_FOLDERS=1: the
// walk opens every file it might list, and with a card's log and game folders
// that made F11 slow to come up (user, 2026-11-01). Kept for later, PIZERO-308.
#ifndef FILES_SCAN_FOLDERS
#define FILES_SCAN_FOLDERS 0
#endif
struct text_scan_ws {
    DIR     d;
    FILINFO fi;
    FIL     f;
    uint8_t head[512];
    char    dir[48];
    char    path[DSK_NAME_MAX + 16];
    char    subs[TEXT_SUBS_MAX][32];
};

// Is w->path text, by its first 512 bytes (decb_is_text)?
static bool file_is_text(struct text_scan_ws *w) {
    if (f_open(&w->f, w->path, FA_READ) != FR_OK) return false;
    UINT br = 0;
    bool ok = f_read(&w->f, w->head, sizeof w->head, &br) == FR_OK && decb_is_text(w->head, (int)br);
    f_close(&w->f);
    return ok;
}

// Walk /coco/<sub>. At the top level (top) the folders found are noted in
// w->subs for a second pass, so only one directory is ever open at a time.
// The rules are dsk_catalog.h's.
static int text_scan_dir(struct text_scan_ws *w, const char *sub, bool top) {
    snprintf(w->dir, sizeof w->dir, sub[0] ? "0:/coco/%s" : "0:/coco", sub);
    if (f_opendir(&w->d, w->dir) != FR_OK) return 0;
    int nsub = 0;
    while (f_readdir(&w->d, &w->fi) == FR_OK && w->fi.fname[0]) {
        const char *name = w->fi.fname;
        if (w->fi.fattrib & (AM_HID | AM_SYS)) continue;
        if (w->fi.fattrib & AM_DIR) {
            if (top && nsub < TEXT_SUBS_MAX && strlen(name) < 32 && !text_cat_skip_dir(name))
                snprintf(w->subs[nsub++], 32, "%s", name);
            continue;
        }
        if (text_cat_skip(sub, name)) continue;
        if (strlen(sub) + 1 + strlen(name) >= DSK_NAME_MAX) {   // counted, not opened
            text_cat_add(&g_dsk_cat, sub, name);
            continue;
        }
        snprintf(w->path, sizeof w->path, "%s/%s", w->dir, name);
        if (file_is_text(w)) text_cat_add(&g_dsk_cat, sub, name);
        watchdog_update();
    }
    f_closedir(&w->d);
    return nsub;
}

extern "C" int coco_boot_rescan(int kind) {
    if (!g_cat) g_cat = (struct dsk_catalog *)malloc(sizeof *g_cat);
    if (!g_cat) {
        Serial.printf("[dsk] no memory for the list (%u bytes)\r\n", (unsigned)sizeof *g_cat);
        return 0;
    }
    dsk_cat_clear(&g_dsk_cat, kind);
    if (kind == CAT_TEXT) {
        struct text_scan_ws *w = (struct text_scan_ws *)malloc(sizeof *w);
        if (!w) { Serial.print("[files] no memory to scan\r\n"); return 0; }
        int nsub = text_scan_dir(w, "", FILES_SCAN_FOLDERS != 0);
        for (int i = 0; i < nsub; i++) text_scan_dir(w, w->subs[i], false);
        dsk_cat_sort(&g_dsk_cat);
        int on_card = g_dsk_cat.n;
        // PIZERO-309: then the text files on each mounted disk, in directory
        // order, after the card's (so appended after the sort). The same
        // image in two drives is listed once.
        for (unsigned d = 0; d < COCO_NDRIVE; d++) {
            const char *p = coco_boot_drive_path(d);
            bool seen = !p;
            for (unsigned e = 0; e < d && !seen; e++) {
                const char *q = coco_boot_drive_path(e);
                seen = q && !strcasecmp(p, q);
            }
            if (seen) continue;
            for (unsigned s = RSDOS_DIR_FIRST_SEC; s <= RSDOS_DIR_LAST_SEC; s++) {
                if (coco_boot_disk_read_sector(d, RSDOS_DIR_TRACK, s, w->head) != 0) break;
                bool end = false;
                for (int k = 0; k < 8 && !end; k++) {
                    const uint8_t *ent = w->head + k * 32;
                    if (ent[0] == 0xFF) { end = true; break; }
                    char name[16];
                    if (rsdos_entry_is_ascii(ent) && rsdos_entry_name(ent, d, name, sizeof name))
                        text_cat_add_disk(&g_dsk_cat, d, name);
                }
                if (end) break;
            }
        }
        free(w);
        Serial.printf("[files] %d text file(s) on the card, %d on disks, %d name(s) too long, %d over the cap\r\n",
                      on_card, g_dsk_cat.n - on_card, g_dsk_cat.skipped_long, g_dsk_cat.skipped_full);
        return g_dsk_cat.n;
    }
    // PIZERO-312: the disks in the drives first, so a full card can never
    // push a mounted disk out of the list.
    if (kind == CAT_DSK)
        for (unsigned d = 0; d < COCO_NDRIVE; d++) dsk_cat_add_path(&g_dsk_cat, coco_boot_drive_path(d));
    cat_scan_dir(cat_kind_dir(kind), DSK_DIR_DSK);
    cat_scan_dir("0:/coco", DSK_DIR_ROOT);
    dsk_cat_sort(&g_dsk_cat);
    return g_dsk_cat.n;
}

// PIZERO-293: one folder for the drive browser. What the drives hold from
// it goes in first, so a full folder never hides it (as PIZERO-312).
extern "C" int coco_boot_browse(const char *dir) {
    if (!g_cat) g_cat = (struct dsk_catalog *)malloc(sizeof *g_cat);
    struct ws { DIR d; FILINFO fi; char path[BRW_PATH_MAX]; };
    struct ws *w = (struct ws *)malloc(sizeof *w);
    if (!g_cat || !w) {
        Serial.print("[dsk] no memory to browse\r\n");
        free(w);
        return -1;
    }
    dsk_cat_clear(&g_dsk_cat, CAT_DSK);
    if (f_opendir(&w->d, dir) != FR_OK) { free(w); return -1; }
    for (unsigned d = 0; d < COCO_NDRIVE; d++) {
        const char *p = coco_boot_drive_path(d);
        if (!p || !brw_norm(p, w->path, sizeof w->path) || brw_is_root(w->path)) continue;
        char leaf[DSK_NAME_MAX];
        if (snprintf(leaf, sizeof leaf, "%s", brw_leaf(w->path)) >= (int)sizeof leaf) continue;
        if (brw_up(w->path) && !strcasecmp(w->path, dir))
            dsk_cat_add_browse(&g_dsk_cat, leaf, coco_boot_drive_is_dir(d));
    }
    while (f_readdir(&w->d, &w->fi) == FR_OK && w->fi.fname[0]) {
        if (w->fi.fattrib & (AM_HID | AM_SYS)) continue;
        dsk_cat_add_browse(&g_dsk_cat, w->fi.fname, (w->fi.fattrib & AM_DIR) != 0);
    }
    f_closedir(&w->d);
    free(w);
    watchdog_update();
    dsk_cat_sort(&g_dsk_cat);
    return g_dsk_cat.n;
}

extern "C" const struct dsk_catalog *coco_boot_dsk_catalog(void) {
    return g_cat;
}

extern "C" void coco_boot_catalog_release(void) {
    free(g_cat);
    g_cat = nullptr;
}

// PIZERO-145: read /coco/settings.txt into *out, starting from the defaults.
// Every bad line is reported on serial and skipped; nothing here is fatal.
// Returns false (with defaults in *out) when there is no file.
extern "C" bool coco_boot_load_settings(struct coco_settings *out) {
    return coco_boot_load_settings_for(nullptr, out, nullptr);
}

// PIZERO-294: files are read a line at a time through text_lines.h, so a
// line may end in CR (the CoCo), LF (the Mac) or CRLF (Windows). f_gets ends
// a line at LF only, so a CR file read as one line.
static int fil_read(void *ctx, char *buf, int n) {
    UINT br = 0;
    return f_read((FIL *)ctx, buf, (UINT)n, &br) == FR_OK ? (int)br : 0;
}

// PIZERO-319: working memory on the heap (about 900 bytes), as
// read_rom_file: a save in F11 runs this from the USB key handler.
static bool apply_settings_file(const char *path, struct coco_settings *out, bool quiet) {
    struct { FIL f; struct tl_reader rd; char line[96], name[32]; } *w = (decltype(w))malloc(sizeof *w);
    if (!w) {
        Serial.printf("[settings] %s: no memory to read it\r\n", path);
        return false;
    }
    FIL &f = w->f;
    char *line = w->line, *name = w->name;
    if (f_open(&f, path, FA_READ) != FR_OK) { free(w); return false; }
    int n = 0;
    struct tl_reader &rd = w->rd;
    tl_reader_init(&rd, fil_read, &f);
    while (tl_gets(&rd, line, sizeof w->line)) {
        n++;
        name[0] = '\0';
        int r = settings_parse_line(out, line, name, sizeof w->name);
        if (quiet) continue;
        if (r == SET_UNKNOWN)   Serial.printf("[settings] %s line %d: unknown setting '%s', ignored\r\n", path, n, name);
        if (r == SET_BAD_VALUE) Serial.printf("[settings] %s line %d: bad value for '%s', ignored\r\n", path, n, name);
        if (r == SET_SYNTAX)    Serial.printf("[settings] %s line %d: expected 'name = value', ignored\r\n", path, n);
    }
    f_close(&f);
    free(w);
    return true;
}

// PIZERO-154: apply one settings-format file on top of *out, as it stands.
// Returns false when there is no such file (and *out is unchanged).
extern "C" bool coco_boot_apply_settings_file(const char *path, struct coco_settings *out) {
    return apply_settings_file(path, out, false);
}

// PIZERO-242: the settings in force, in layers: the machine profile, then
// settings.txt, then the game's own file (game_file, or NULL). The machine
// is the last machine line of the two files, so it is found first, quietly.
// *game_found says whether game_file existed. Returns whether settings.txt did.
extern "C" bool coco_boot_load_settings_for(const char *game_file, struct coco_settings *out,
                                            bool *game_found) {
    static struct coco_settings t;
    settings_defaults(&t);
    apply_settings_file("0:/coco/settings.txt", &t, true);
    if (game_file) apply_settings_file(game_file, &t, true);
    settings_defaults(out);
    settings_profile(out, t.machine);
    bool have = apply_settings_file("0:/coco/settings.txt", out, false);
    bool game = game_file && apply_settings_file(game_file, out, false);
    if (game_found) *game_found = game;
    return have;
}

// PIZERO-201: the clock. The RP2350 has no RTC and this board no backup
// cell; the power manager's always-on timer runs while powered and through
// a watchdog reboot, and the SD library stamps files from it (get_fattime).
// At power-on it is seeded from the newest file time on the card, which the
// Mac wrote with real time, so the date is right to within "when the card
// was last touched" and the board's own files keep it monotonic.
static char g_clock_src[24] = "none";

static time_t fat_to_time(const FILINFO *fi) {
    struct tm t;
    memset(&t, 0, sizeof t);
    t.tm_year = (fi->fdate >> 9) + 80;
    t.tm_mon  = ((fi->fdate >> 5) & 15) - 1;
    t.tm_mday = fi->fdate & 31;
    t.tm_hour = fi->ftime >> 11;
    t.tm_min  = (fi->ftime >> 5) & 63;
    t.tm_sec  = (fi->ftime & 31) * 2;
    return mktime(&t);
}

extern "C" void coco_boot_clock_init(void) {
    // A running timer with a real date is a reboot, not a power-on: keep it,
    // unless a file on the card is newer than it says, which proves it wrong
    // (the core may also start the timer itself at boot with no date in it).
    struct timespec now = { 0, 0 };
    bool running = aon_timer_is_running();
    if (running) aon_timer_get_time(&now);
    // The newest file time anywhere the Mac writes: the disks, programs,
    // cartridges and ROMs it copied carry its clock, and the board's own
    // files carry this clock once it has been set.
    time_t best = 0;
    char best_name[80] = "";
    const char *dirs[] = { "0:/coco", "0:/coco/dsk", "0:/coco/bin", "0:/coco/cart", "0:/coco/roms", "0:/coco/log" };
    FILINFO fi;
    DIR d;
    for (const char *dir : dirs) {
        if (f_opendir(&d, dir) != FR_OK) continue;
        time_t dir_best = 0; char dir_name[40] = "";
        while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
            if (fi.fattrib & AM_DIR) continue;
            time_t t = fat_to_time(&fi);
            if (t > dir_best) { dir_best = t; snprintf(dir_name, sizeof dir_name, "%s", fi.fname); }
            if (t > best) { best = t; snprintf(best_name, sizeof best_name, "%s/%s", dir, fi.fname); }
        }
        f_closedir(&d);
        if (dir_best) {
            char txt[40]; struct tm bt; localtime_r(&dir_best, &bt);
            strftime(txt, sizeof txt, "%Y-%m-%d %H:%M:%S", &bt);
            Serial.printf("[clock]   newest in %s: %s %s\r\n", dir, dir_name, txt);
        }
    }
    {   // PIZERO-201: name the newest file, so a wrong clock can be traced to it
        char txt[40]; struct tm bt; localtime_r(&best, &bt);
        strftime(txt, sizeof txt, "%Y-%m-%d %H:%M:%S", &bt);
        Serial.printf("[clock] newest file on the card: %s, %s\r\n", best_name[0] ? best_name : "none", txt);
    }
    if (running && now.tv_sec >= 1700000000 && now.tv_sec >= best) {
        strcpy(g_clock_src, "kept");
        char txt[40]; struct tm t; localtime_r(&now.tv_sec, &t);
        strftime(txt, sizeof txt, "%Y-%m-%d %H:%M:%S", &t);
        Serial.printf("[clock] kept across the reboot: %s\r\n", txt);
        return;
    }
    struct tm t;
    memset(&t, 0, sizeof t);
    if (best < 1700000000) {                                 // before 2023-11: no usable file time
        // 2000-01-01 is below the threshold, so a later boot that finds a
        // real file time still takes it, and files written meanwhile are
        // never mistaken for a seed.
        t.tm_year = 2000 - 1900; t.tm_mday = 1;
        strcpy(g_clock_src, "unset");
    } else {
        best += 60;                                          // later than the newest file
        localtime_r(&best, &t);
        strcpy(g_clock_src, "card");
    }
    if (running) aon_timer_set_time_calendar(&t); else aon_timer_start_calendar(&t);
    char txt[40];
    strftime(txt, sizeof txt, "%Y-%m-%d %H:%M:%S", &t);
    if (best < 1700000000) Serial.printf("[clock] no file time on the card: %s, uptime only\r\n", txt);
    else Serial.printf("[clock] set from the card's newest file: %s (approximate)\r\n", txt);
}

extern "C" bool coco_boot_clock_text(char *out, size_t n, char *src, size_t src_n) {
    if (src) snprintf(src, src_n, "%s", g_clock_src);
    struct tm t;
    if (!aon_timer_is_running() || !aon_timer_get_time_calendar(&t)) { snprintf(out, n, "no clock"); return false; }
    strftime(out, n, "%Y-%m-%d %H:%M:%S", &t);
    return true;
}

// PIZERO-146: text files the on-screen editor opens and saves. Load reads up
// to max bytes; it returns false (with *len = 0) when there is no file.
// PIZERO-296: a file longer than max is refused, not cut short. Truncating
// it let a save (the editor, F8, the volume keys) write back only the first
// max bytes and lose the rest.
static int read_text(const char *path, char *buf, uint32_t max, uint32_t *len, bool tail) {
    *len = 0;
    FIL f;
    FRESULT fo = f_open(&f, path, FA_READ);
    if (fo == FR_NO_FILE || fo == FR_NO_PATH) return COCO_TEXT_MISSING;
    if (fo != FR_OK) return COCO_TEXT_ERROR;
    if (tail && f_size(&f) > max && f_lseek(&f, f_size(&f) - max) != FR_OK) { f_close(&f); return COCO_TEXT_ERROR; }
    if (!tail && f_size(&f) > max) {
        Serial.printf("[text] %s: %lu bytes, over the %lu limit, not read\r\n", path,
                      (unsigned long)f_size(&f), (unsigned long)max);
        f_close(&f);
        return COCO_TEXT_TOO_BIG;
    }
    UINT br = 0;
    FRESULT fr = f_read(&f, buf, max, &br);
    f_close(&f);
    if (fr != FR_OK) return COCO_TEXT_ERROR;
    *len = br;
    return COCO_TEXT_OK;
}

extern "C" int coco_boot_read_text(const char *path, char *buf, uint32_t max, uint32_t *len) {
    return read_text(path, buf, max, len, false);
}

// PIZERO-379: a log, to look at. The one being written is let go of while it
// is read; one over max gives its last lines, from the start of a line.
extern "C" bool coco_boot_is_log(const char *path) { return !strncasecmp(path, "0:/coco/log/", 12); }
extern "C" int coco_boot_read_log(const char *path, char *buf, uint32_t max, uint32_t *len) {
    bool live = soak_log_is(path);
    if (live) soak_log_release();
    int rc = read_text(path, buf, max, len, true);
    if (live) soak_log_resume();
    if (rc == COCO_TEXT_OK && *len == max) {
        const char *nl = (const char *)memchr(buf, '\n', max);
        if (nl) { uint32_t k = (uint32_t)(nl + 1 - buf); memmove(buf, nl + 1, max - k); *len = max - k; }
    }
    return rc;
}

extern "C" bool coco_boot_load_text(const char *path, char *buf, uint32_t max, uint32_t *len) {
    return coco_boot_read_text(path, buf, max, len) == COCO_TEXT_OK;
}

// PIZERO-309: read the text file `name` ("README.TXT:1", as listed) from the
// disk in drive d into buf, following its granule chain through the FDC's
// own sector read. COCO_TEXT_OK, _TOO_BIG (*len the true size), _MISSING or
// _ERROR. Working memory on the heap: this runs from the USB key handler.
// PIZERO-290: a directory drive's file is on the card, so it is read from
// there. Not through the FAT sector, which would refresh the drive's view
// while the paused program may have a file open on it. False: not one.
static bool dirv_read_text(unsigned d, const char *name, char *buf, uint32_t max, uint32_t *len, int *rc);

static int dsk_read_cb(void *ctx, unsigned t, unsigned s, uint8_t out[256]) {
    return coco_boot_disk_read_sector(*(unsigned *)ctx, t, s, out);
}

extern "C" int coco_boot_dsk_read_text(unsigned d, const char *name, char *buf, uint32_t max, uint32_t *len) {
    *len = 0;
    if (d >= COCO_NDRIVE || !coco_boot_drive_path(d)) return COCO_TEXT_MISSING;
    int drc;
    if (dirv_read_text(d, name, buf, max, len, &drc)) return drc;
    struct { uint8_t sec[256]; uint8_t fat[256]; uint8_t entry[32]; } *w = (decltype(w))malloc(sizeof *w);
    if (!w) return COCO_TEXT_ERROR;
    int rc = COCO_TEXT_MISSING;
    if (coco_boot_disk_read_sector(d, RSDOS_FAT_TRACK, RSDOS_FAT_SECTOR, w->fat) != 0) rc = COCO_TEXT_ERROR;
    for (unsigned s = RSDOS_DIR_FIRST_SEC; s <= RSDOS_DIR_LAST_SEC && rc == COCO_TEXT_MISSING; s++) {
        if (coco_boot_disk_read_sector(d, RSDOS_DIR_TRACK, s, w->sec) != 0) { rc = COCO_TEXT_ERROR; break; }
        for (int k = 0; k < 8; k++) {
            const uint8_t *ent = w->sec + k * 32;
            if (ent[0] == 0xFF) { s = RSDOS_DIR_LAST_SEC; break; }
            char n[16];
            if (!rsdos_entry_name(ent, d, n, sizeof n) || strcmp(n, name)) continue;
            memcpy(w->entry, ent, 32);
            unsigned drive = d;
            int r = rsdos_read_file(dsk_read_cb, &drive, w->fat, w->entry, w->sec, buf, max, len);
            rc = r == RSDOS_OK ? COCO_TEXT_OK : r == RSDOS_TOO_BIG ? COCO_TEXT_TOO_BIG : COCO_TEXT_ERROR;
            break;
        }
    }
    free(w);
    return rc;
}

// PIZERO-380: the editor's save into a disk. The caller has made sure that
// the CoCo has no file open on it.
static int dsk_write_cb(void *ctx, unsigned t, unsigned s, const uint8_t in[256]) {
    return coco_boot_disk_write_sector(*(unsigned *)ctx, t, s, in);
}
extern "C" int coco_boot_dsk_write_text(unsigned d, const char *name, const char *buf, uint32_t len) {
    char leaf[16], n11[11];
    snprintf(leaf, sizeof leaf, "%s", name);
    if (char *colon = strrchr(leaf, ':')) *colon = '\0';
    if (d >= COCO_NDRIVE || !coco_boot_drive_path(d) || coco_boot_drive_is_dir(d) || coco_boot_drive_protected(d)
        || !rsdos_name11(leaf, n11)) return COCO_TEXT_ERROR;
    struct { uint8_t sec[256], fat[256]; } *w = (decltype(w))malloc(sizeof *w);
    if (!w) return COCO_TEXT_ERROR;
    uint8_t type = !memcmp(n11 + 8, "BAS", 3) ? 0 : !memcmp(n11 + 8, "ASM", 3) ? 3 : 1;
    unsigned drive = d;
    int rc = rsdos_write_text(dsk_read_cb, dsk_write_cb, &drive, n11, type, buf, len, w->sec, w->fat);
    free(w);
    coco_boot_flush_drives();
    Serial.printf("[save] %s in drive %u: %lu bytes, %s (%d)\r\n", leaf, d, (unsigned long)len, rc ? "FAILED" : "saved", rc);
    return rc == RSDOS_OK ? COCO_TEXT_OK : rc == RSDOS_FULL ? COCO_TEXT_TOO_BIG : COCO_TEXT_ERROR;
}

// PIZERO-296: can the editor open this file without changing what it does
// not show? Too big (over max) or CR line ends (the editor would join its
// lines and save them back as LF, until PIZERO-295) say no. *size is set
// when the file exists.
extern "C" int coco_boot_text_check(const char *path, uint32_t max, uint32_t *size) {
    *size = 0;
    // On the heap, not the stack: this runs from the USB key handler too.
    struct { FIL f; char head[512]; } *w = (decltype(w))malloc(sizeof *w);
    if (!w) return COCO_TEXT_ERROR;
    int rc = COCO_TEXT_OK;
    bool live = soak_log_is(path);               // PIZERO-379
    if (live) soak_log_release();
    FRESULT fo = f_open(&w->f, path, FA_READ);
    if (fo == FR_NO_FILE || fo == FR_NO_PATH) rc = COCO_TEXT_MISSING;
    else if (fo != FR_OK) rc = COCO_TEXT_ERROR;
    else {
        *size = (uint32_t)f_size(&w->f);
        UINT br = 0;
        FRESULT fr = f_read(&w->f, w->head, sizeof w->head, &br);
        f_close(&w->f);
        if (fr != FR_OK) rc = COCO_TEXT_ERROR;
        else if (br && !decb_is_text((const uint8_t *)w->head, (int)br)) rc = COCO_TEXT_BINARY;
        else if (*size > max) rc = coco_boot_is_log(path) ? COCO_TEXT_OK : COCO_TEXT_TOO_BIG;
        else if (tl_convention(w->head, (int)br) == TL_CR) rc = COCO_TEXT_CR;
    }
    if (live) soak_log_resume();
    free(w);
    return rc;
}

// Save safely: write the whole text to PATH.tmp, then swap it in for PATH.
// A power cut during the write leaves the old file untouched; one during the
// swap is finished at the next boot (swap_note.h).
static void tmp_path_for(const char *path, char *out, size_t n) {
    snprintf(out, n, "%s.tmp", path);
}

// PIZERO-295: eol is what each LF in buf is written as ("\r" for a CoCo
// file, "\r\n" for Windows), or NULL to write buf as it is. The FIL and the
// chunk buffer are on the heap: saves run from the USB key handler, where
// core 0's stack is already deep (PIZERO-296's crash).
extern "C" bool coco_boot_save_text_eol(const char *path, const char *buf, uint32_t len, const char *eol) {
    char tmp[96];
    tmp_path_for(path, tmp, sizeof tmp);
    struct { FIL f; char out[256]; } *w = (decltype(w))malloc(sizeof *w);
    if (!w) { Serial.printf("[save] %s: no memory\r\n", path); return false; }
    FRESULT fr = f_open(&w->f, tmp, FA_WRITE | FA_CREATE_ALWAYS);
    if (fr != FR_OK) { Serial.printf("[save] %s: open failed (%d)\r\n", tmp, fr); free(w); return false; }
    uint32_t written = 0;
    bool ok = true;
    for (int pos = 0; ok && pos < (int)len;) {
        int n = tl_out_chunk(buf, (int)len, &pos, eol, w->out, (int)sizeof w->out);
        UINT bw = 0;
        ok = f_write(&w->f, w->out, (UINT)n, &bw) == FR_OK && bw == (UINT)n;
        written += bw;
    }
    FRESULT fc = f_close(&w->f);              // close flushes to the card
    free(w);
    if (!ok || fc != FR_OK) {
        Serial.printf("[save] %s: write failed (%d, %lu bytes written)\r\n", tmp, fc, (unsigned long)written);
        f_unlink(tmp);
        return false;
    }
    len = written;
    fr = swn_replace(path, nullptr);
    if (fr != FR_OK) { Serial.printf("[save] %s: swapping it in failed (%d)\r\n", path, fr); return false; }
    Serial.printf("[save] %s: %lu bytes%s\r\n", path, (unsigned long)len,
                  eol && eol[0] == '\r' ? (eol[1] ? " (CRLF)" : " (CR)") : "");
    return true;
}

extern "C" bool coco_boot_save_text(const char *path, const char *buf, uint32_t len) {
    return coco_boot_save_text_eol(path, buf, len, nullptr);
}

// PIZERO-165: save the screen as the next /coco/screendumps/SCRnnnn.PNG.
// Written straight through FatFS a 512-byte buffer at a time, so it needs no
// big buffer; the caller pauses the machine while it runs (about 77 KB).
#define SHOT_DIR "0:/coco/screendumps"
struct shot_ctx {
    FIL      f;
    uint8_t  buf[512];
    uint16_t used;
    bool     failed;
    const uint16_t *fb;
    const uint8_t  *fb8;               // PIZERO-134: palette indices, rows saved twice
    int      w;
    uint16_t pal[256];
    int      npal;
};

static void shot_flush(struct shot_ctx *c) {
    if (!c->used || c->failed) { c->used = 0; return; }
    UINT bw = 0;
    if (f_write(&c->f, c->buf, c->used, &bw) != FR_OK || bw != c->used) c->failed = true;
    c->used = 0;
    watchdog_update();                         // a slow card must not look like a hang
}

static void shot_sink(void *ctx, const uint8_t *p, size_t n) {
    struct shot_ctx *c = (struct shot_ctx *)ctx;
    while (n) {
        size_t k = sizeof c->buf - c->used;
        if (k > n) k = n;
        memcpy(c->buf + c->used, p, k);
        c->used = (uint16_t)(c->used + k);
        p += k; n -= k;
        if (c->used == sizeof c->buf) shot_flush(c);
    }
}

static void shot_row(void *ctx, int y, uint8_t *out) {
    struct shot_ctx *c = (struct shot_ctx *)ctx;
    if (c->fb8) { memcpy(out, c->fb8 + (size_t)(y / 2) * (size_t)c->w, (size_t)c->w); return; }
    const uint16_t *px = c->fb + (size_t)y * (size_t)c->w;
    for (int x = 0; x < c->w; x++) {
        int i = png_palette_index(c->pal, &c->npal, 256, px[x]);
        out[x] = (uint8_t)(i < 0 ? 0 : i);
    }
}

static bool shot_save(const uint16_t *fb, const uint8_t *fb8, const uint16_t *pal565,
                      int w, int h, char *name, size_t name_sz) {
    FRESULT fr = f_mkdir(SHOT_DIR);
    if (fr != FR_OK && fr != FR_EXIST) { Serial.printf("[shot] %s: cannot create (%d)\r\n", SHOT_DIR, fr); return false; }
    char path[64];
    FILINFO fi;
    unsigned k;
    for (k = 1; k <= 9999; k++) {
        snprintf(path, sizeof path, SHOT_DIR "/SCR%04u.PNG", k);
        if (f_stat(path, &fi) != FR_OK) break;
    }
    if (k > 9999) { Serial.printf("[shot] %s is full\r\n", SHOT_DIR); return false; }
    // The FIL and buffers (about 2 KB) come from the heap only while saving:
    // the double-buffered builds have no static RAM to spare.
    struct shot_ctx *cp = (struct shot_ctx *)malloc(sizeof *cp);
    uint8_t *row = (uint8_t *)malloc((size_t)w + 256 * 3);
    if (!cp || !row) { free(cp); free(row); Serial.printf("[shot] no memory\r\n"); return false; }
    struct shot_ctx &c = *cp;
    uint8_t *pal_rgb = row + w;
    // The palette first, so the PLTE chunk can go ahead of the pixels.
    c.npal = 0;
    if (fb8) {
        // The indices are the PNG's own palette, so rows go out as they are.
        c.npal = 256;
        for (int i = 0; i < 256; i++) png_rgb565_to_888(pal565[i], &pal_rgb[i * 3]);
    } else {
        for (int i = 0; i < w * h; i++) png_palette_index(c.pal, &c.npal, 256, fb[i]);
        for (int i = 0; i < c.npal; i++) png_rgb565_to_888(c.pal[i], &pal_rgb[i * 3]);
    }
    fr = f_open(&c.f, path, FA_WRITE | FA_CREATE_ALWAYS);
    if (fr != FR_OK) {
        Serial.printf("[shot] %s: open failed (%d)\r\n", path, fr);
        free(cp); free(row);
        return false;
    }
    c.used = 0; c.failed = false; c.fb = fb; c.fb8 = fb8; c.w = w;
    uint32_t t0 = millis();
    size_t n = png_write_indexed(shot_sink, &c, w, h, pal_rgb, c.npal ? c.npal : 1,
                                 shot_row, &c, row);
    shot_flush(&c);
    FRESULT fc = f_close(&c.f);
    bool ok = !c.failed && fc == FR_OK;
    unsigned npal = (unsigned)c.npal;
    free(cp); free(row);
    if (!ok) {
        Serial.printf("[shot] %s: write failed\r\n", path);
        f_unlink(path);
        return false;
    }
    Serial.printf("[shot] %s: %lu bytes, %u colors, %lu ms\r\n", path, (unsigned long)n,
                  npal, (unsigned long)(millis() - t0));
    if (name) snprintf(name, name_sz, "%s", path);
    return true;
}

extern "C" bool coco_boot_screenshot(const uint16_t *fb, int w, int h, char *name, size_t name_sz) {
    return shot_save(fb, nullptr, nullptr, w, h, name, name_sz);
}

extern "C" bool coco_boot_screenshot8(const uint8_t *fb, const uint16_t *pal565, int w, int h,
                                      char *name, size_t name_sz) {
    return shot_save(nullptr, fb, pal565, w, 2 * h, name, name_sz);
}

extern "C" void coco_boot_finish_swap(void) { swn_recover(); }

// Finish a save a power cut interrupted: PATH gone, PATH.tmp present.
extern "C" void coco_boot_recover_text(const char *path) {
    char tmp[96];
    tmp_path_for(path, tmp, sizeof tmp);
    FILINFO fi;
    if (f_stat(path, &fi) == FR_OK || f_stat(tmp, &fi) != FR_OK) return;
    if (f_rename(tmp, path) == FR_OK)
        Serial.printf("[save] recovered %s from an interrupted save\r\n", path);
}

// PIZERO-92: the caller needs to tell a MISSING ROM from a DAMAGED one, because
// the advice differs and "NO ROM FOUND" while the file is sitting on the card
// sends someone hunting for something they already have.
static struct coco_rom_status g_rom_status;

extern "C" const struct coco_rom_status *coco_boot_rom_status(void) {
    return &g_rom_status;
}

extern "C" bool coco_boot_load_rom_from_sd(uint8_t *rom16k) {
    memset(rom16k, 0xFF, 16384);
    char path[80];
    size_t n_ecb = 0, n_bas = 0;
    g_rom_status = (struct coco_rom_status){};
    g_rom_status.bas_found = coco_boot_resolve("rom", "bas12.rom", path, sizeof(path));
    if (g_rom_status.bas_found)
        n_bas = read_rom_file(path, &rom16k[0x2000], 8192);
    g_rom_status.bas_bytes = (uint32_t)n_bas;
    g_rom_status.ecb_found = coco_boot_resolve("rom", "extbas11.rom", path, sizeof(path));
    if (g_rom_status.ecb_found)
        n_ecb = read_rom_file(path, &rom16k[0x0000], 8192);
    g_rom_status.ecb_bytes = (uint32_t)n_ecb;
    if (n_bas != 8192) {
        Serial.printf("[rom] bas12.rom %s (looked in /coco/roms/ then /coco/)\\r\\n",
                      g_rom_status.bas_found ? "is the wrong size" : "is required");
        return false;
    }
    if (n_ecb != 8192) {
        Serial.println("[rom] extbas11.rom not found in /coco/roms/ or /coco/, "
                       "running Color BASIC only (no Extended/Disk BASIC)");
        memset(&rom16k[0x0000], 0xFF, 0x2000);
    }
    Serial.printf("[rom] reset vector -> $%02X%02X\n",
                  rom16k[0x3FFE], rom16k[0x3FFF]);
    return true;
}

// PIZERO-133: coco3.rom, from /coco/roms/ then /coco/, exactly 32 KB.
extern "C" bool coco_boot_load_coco3_rom(uint8_t *rom32k) {
    char path[80];
    g_rom_status = (struct coco_rom_status){};
    g_rom_status.c3_found = coco_boot_resolve("rom", "coco3.rom", path, sizeof(path));
    if (g_rom_status.c3_found)
        g_rom_status.c3_bytes = (uint32_t)read_rom_file(path, rom32k, 32768);
    if (g_rom_status.c3_bytes != 32768) {
        Serial.printf("[rom] coco3.rom %s (looked in /coco/roms/ then /coco/)\r\n",
                      g_rom_status.c3_found ? "is the wrong size" : "is required");
        return false;
    }
    Serial.printf("[rom] coco3.rom, reset vector -> $%02X%02X\r\n",
                  rom32k[0x7FFE], rom32k[0x7FFF]);
    return true;
}

// AMOLED-58: cart loader takes a bare filename so autorun.txt can
// pick an alternate cart (e.g. a game .ccc) via @CART.
// PIZERO-142: where a cartridge name lives, in the loader's search order.
extern "C" bool coco_boot_resolve_cart(const char *name, char *out, size_t out_sz) {
    return coco_boot_resolve("cart", name, out, out_sz) ||
           coco_boot_resolve("rom", name, out, out_sz);
}

// PIZERO-142: read exactly len bytes of a file (a banked cart's image).
extern "C" bool coco_boot_load_file(const char *path, uint8_t *buf, uint32_t len) {
    return read_rom_file(path, buf, len) == len;
}

// PIZERO-136/139: load a plain cartridge from an exact path: any size the
// machine maps directly (2, 4, 8 or 16 KB) that fits the buffer. Cartridges
// (.ccc) live in /coco/cart; coco_boot_resolve_cart finds one by name. The
// buffer is only touched once the size is known to be good, so a refused
// file leaves the installed cartridge intact.
extern "C" bool coco_boot_load_cart_path(const char *path, uint8_t *buf,
                                         uint32_t max, uint32_t *len) {
    FILINFO fi;
    if (f_stat(path, &fi) != FR_OK || !cat_cart_size_ok((unsigned long)fi.fsize, max)) {
        Serial.printf("[cart] %s: not a 2/4/8/16 KB cart that fits %lu bytes\n",
                      path, (unsigned long)max);
        return false;
    }
    size_t n = read_rom_file(path, buf, (size_t)fi.fsize);
    if (n != fi.fsize) return false;
    if (len) *len = (uint32_t)n;
    return true;
}

// AMOLED-58: autorun.txt parser. Tiny state-machine: skips blanks and
// '#' comments, recognises '@DIRECTIVE arg' lines, treats the rest as
// autotype. See AUTORUN.md for the spec.
static char *trim_leading(char *s) {
    while (*s == ' ' || *s == '\t') s++;
    return s;
}

static void trim_trailing(char *s) {
    size_t n = strlen(s);
    while (n > 0 && (s[n-1] == ' ' || s[n-1] == '\t' ||
                     s[n-1] == '\r' || s[n-1] == '\n')) {
        s[--n] = '\0';
    }
}

static bool prefix_eq(const char *line, const char *kw, const char **arg_out) {
    size_t kl = strlen(kw);
    if (strncasecmp(line, kw, kl) != 0) return false;
    if (line[kl] != ' ' && line[kl] != '\t') return false;
    const char *p = line + kl;
    while (*p == ' ' || *p == '\t') p++;
    *arg_out = p;
    return true;
}

extern "C" bool coco_boot_load_autorun(struct coco_autorun *out) {
    memset(out, 0, sizeof(*out));
    FIL f;
    if (f_open(&f, "0:/coco/autorun.txt", FA_READ) != FR_OK) return false;

    char line[260];
    size_t at_used = 0;
    struct tl_reader rd;                         // PIZERO-294
    tl_reader_init(&rd, fil_read, &f);
    while (tl_gets(&rd, line, sizeof line)) {
        char *p = trim_leading(line);
        trim_trailing(p);
        if (*p == '\0' || *p == '#') continue;
        if (*p == '@') {
            char *body = p + 1;
            const char *arg;
            if (prefix_eq(body, "DISK", &arg)) {
                // PIZERO-183: drive 0 is the remembered drive now.
                Serial.printf("[autorun] @DISK is no longer used, ignored: %s\n", arg);
            } else if (prefix_eq(body, "CART", &arg)) {
                strncpy(out->cart_name, arg, sizeof(out->cart_name) - 1);
            } else if (prefix_eq(body, "DIRECT", &arg)) {
                strncpy(out->direct_name, arg, sizeof(out->direct_name) - 1);
            } else {
                Serial.printf("[autorun] unknown directive: %s\n", body);
            }
            continue;
        }
        // Autotype line: append + '\r'. Truncate if buffer is full.
        size_t ll = strlen(p);
        if (at_used + ll + 1 < sizeof(out->autotype)) {
            memcpy(&out->autotype[at_used], p, ll);
            at_used += ll;
            out->autotype[at_used++] = '\r';
            out->autotype[at_used] = '\0';
        } else {
            Serial.println("[autorun] autotype buffer full, truncating");
        }
    }
    f_close(&f);
    Serial.printf("[autorun] parsed: cart='%s' direct='%s' autotype=%u bytes\n",
                  out->cart_name, out->direct_name,
                  (unsigned)at_used);
    return true;
}

// Disk images, one per drive (PIZERO-114). CoCo standard: 35 tracks,
// 18 sectors/track, 256 bytes/sector, single-sided = 161 280 bytes.
// Sector numbers from BASIC/DECB are 1-based; track is 0-based.
//
// The data stays on the card and is read and written a sector at a time:
// there is no PSRAM here and one image is larger than all free RAM. Both
// directions run synchronously on core 0 inside the FDC command, while the
// emulated CPU is halted waiting on the drive (PIZERO-66); core 1 only scans
// out video, so nothing else touches the card. A write changes no FAT chain
// (the image is already full size), so a power cut mid-write can lose one
// sector but not the filesystem. Mounting and ejecting happen from the F12
// overlay while the machine is paused, so they never race a transfer.
// (COCO_NDRIVE, the four drives, is defined at the top: the FILES scan uses it too.)
static FIL  g_dsk_file[COCO_NDRIVE];
static bool g_dsk_open[COCO_NDRIVE];
// Per-drive flags, one byte each (pizero_wavmeas has no RAM to spare).
#define DSK_RW    0x01                    // opened writable (else the file refused)
#define DSK_WP    0x02                    // the user's write-protect tab
#define DSK_DIRTY 0x04                    // written since the last f_sync
#define DSK_DMK   0x08                    // a DMK image (PIZERO-320), not a JVC .DSK
#define DSK_DIR   0x10                    // a host directory (PIZERO-290), not an image
static uint8_t g_dsk_flags[COCO_NDRIVE];
#define g_dsk_rw(d)    ((g_dsk_flags[d] & DSK_RW) != 0)
#define g_dsk_wp(d)    ((g_dsk_flags[d] & DSK_WP) != 0)
#define g_dsk_dirty(d) ((g_dsk_flags[d] & DSK_DIRTY) != 0)
#define g_dsk_dmk(d)   ((g_dsk_flags[d] & DSK_DMK) != 0)
#define g_dsk_dir(d)   ((g_dsk_flags[d] & DSK_DIR) != 0)
static char g_dsk_path[COCO_NDRIVE][96];

// PIZERO-320: a DMK drive's geometry, and the sectors of the track it last
// read (about 80 bytes a drive), rebuilt from the track's ID fields when
// the head moves. Side 0 only: Disk BASIC is single-sided.
static struct dmk_geom g_dmk_geom[COCO_NDRIVE];
static struct dmk_map  g_dmk_map[COCO_NDRIVE];

// PIZERO-290: a directory drive's made-up disk, on the heap while mounted.
// g_dsk_file is then the host file last read from, if any (g_dirv_open is
// its index in the view, or -1): kept open so a LOAD opens it once.
static struct dirv *g_dirv[COCO_NDRIVE];
static int8_t g_dirv_open[COCO_NDRIVE] = { -1, -1, -1, -1 };

static void dirv_close_file(unsigned d) {
    if (g_dirv_open[d] < 0) return;
    f_close(&g_dsk_file[d]);
    g_dirv_open[d] = -1;
}

// The host path of file f in drive d's directory. False if it is too long.
static bool dirv_path(unsigned d, const struct dirv_file *f, char *out, size_t out_sz) {
    char name[13];
    if (!decb_to_host(f->name, f->name + 8, name, sizeof name)) return false;
    return brw_join(g_dsk_path[d], name, out, out_sz);
}

// List drive d's directory and, if it is not what the view was built from,
// build the view again. The listing alone is read when nothing changed, so
// the refresh before every DIR and LOAD is cheap; only a rebuild opens the
// files, to tell their types. On an error the view stays as it was.
// Working memory on the heap (about 1 KB), only while this runs.
static bool dirv_refresh(unsigned d, bool force) {
    struct ws { DIR dir; FILINFO fi; uint8_t head[512]; char path[112]; };
    struct ws *w = (struct ws *)malloc(sizeof *w);
    if (!w) { Serial.printf("[dir] drive %u: no memory to list it\n", d); return false; }
    struct dirv *v = g_dirv[d];
    dirv_close_file(d);
    uint32_t t0 = micros(), h = DIRV_HASH_INIT;
    FRESULT fr = f_opendir(&w->dir, g_dsk_path[d]);
    if (fr == FR_OK) {
        while ((fr = f_readdir(&w->dir, &w->fi)) == FR_OK && w->fi.fname[0]) {
            if ((w->fi.fattrib & AM_DIR) || !decb_is_83(w->fi.fname)) continue;
            h = dirv_hash(h, w->fi.fname, strlen(w->fi.fname) + 1);
            h = dirv_hash(h, &w->fi.fsize, sizeof w->fi.fsize);
            h = dirv_hash(h, &w->fi.fdate, sizeof w->fi.fdate);
            h = dirv_hash(h, &w->fi.ftime, sizeof w->fi.ftime);
        }
        if (fr == FR_OK && (force || h != v->listing)) fr = f_rewinddir(&w->dir);
        else if (fr == FR_OK) { f_closedir(&w->dir); free(w); watchdog_update(); return true; }
    }
    if (fr != FR_OK) {
        Serial.printf("[dir] drive %u: cannot list %s: %s (%d)\n", d, g_dsk_path[d], FRESULT_str(fr), fr);
        f_closedir(&w->dir);
        free(w);
        return false;
    }
    dirv_clear(v);
    while ((fr = f_readdir(&w->dir, &w->fi)) == FR_OK && w->fi.fname[0]) {
        if (w->fi.fattrib & AM_DIR) continue;
        FSIZE_t fs = w->fi.fsize;
        uint32_t size = fs > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)fs;
        int rc = dirv_add(v, w->fi.fname, size);
        if (rc == DIRV_NOT_83) continue;
        if (rc != DIRV_ADDED) {
            Serial.printf("[dir] drive %u: %s not shown: %s\n", d, w->fi.fname,
                          rc == DIRV_TOO_BIG ? "over 156,672 bytes"
                          : rc == DIRV_NO_ROOM ? "no granules left" : "past the 72nd file");
            continue;
        }
        struct dirv_file *f = &v->f[v->n - 1];
        uint8_t tail[5] = {}, type = DECB_T_DATA, ascii = DECB_BINARY;
        UINT hn = 0, tn = 0;
        FIL *fp = &g_dsk_file[d];
        if (dirv_path(d, f, w->path, sizeof w->path) && f_open(fp, w->path, FA_READ) == FR_OK) {
            bool ok = f_read(fp, w->head, sizeof w->head, &hn) == FR_OK;
            if (ok && size >= 10)
                ok = f_lseek(fp, size - 5) == FR_OK && f_read(fp, tail, 5, &tn) == FR_OK;
            f_close(fp);
            if (ok) decb_sniff(w->head, (int)hn, tn == 5 ? tail : nullptr, size, f->name + 8, &type, &ascii);
        }
        dirv_set_type(f, type, ascii);
        watchdog_update();                   // up to 72 files to open
    }
    v->listing = fr == FR_OK ? h : 0;        // cut short: look again next time
    f_closedir(&w->dir);
    free(w);
    Serial.printf("[dir] drive %u: %s, %u files, %u of 68 granules, %u not shown (%lu us)\n", d,
                  g_dsk_path[d], v->n, v->used, v->skip_big + v->skip_room + v->skip_full,
                  (unsigned long)(micros() - t0));
    return fr == FR_OK;
}

static bool dirv_read_text(unsigned d, const char *name, char *buf, uint32_t max, uint32_t *len, int *rc) {
    if (!g_dsk_dir(d)) return false;
    const char *colon = strrchr(name, ':');
    int nl = colon ? (int)(colon - name) : (int)strlen(name);
    char path[112];
    snprintf(path, sizeof path, "%s/%.*s", g_dsk_path[d], nl, name);
    *rc = coco_boot_read_text(path, buf, max, len);
    if (*rc == COCO_TEXT_TOO_BIG) {
        FILINFO fi;
        if (f_stat(path, &fi) == FR_OK) *len = (uint32_t)fi.fsize;
    }
    return true;
}

// A sector of a directory drive.
static int dirv_read_sector(unsigned d, unsigned track, unsigned sector, uint8_t *out256) {
    if (track > 34 || sector < 1 || sector > 18) {
        Serial.printf("[dsk] reject read d=%u t=%u s=%u (range)\n", d, track, sector);
        return 1;
    }
    struct dirv *v = g_dirv[d];
    if (dirv_is_refresh(track, sector) && !dirv_refresh(d, false)) return 1;
    if (track == RSDOS_FAT_TRACK) { dirv_track17(v, sector, out256); return 0; }
    memset(out256, 0xFF, 256);
    uint32_t off = 0;
    int i = dirv_locate(v, track, sector, &off);
    if (i < 0) return 0;                     // a free granule: a blank sector
    FIL *f = &g_dsk_file[d];
    FRESULT fr = FR_OK;
    if (g_dirv_open[d] != i) {
        char path[112];
        dirv_close_file(d);
        if (!dirv_path(d, &v->f[i], path, sizeof path)) return 1;
        fr = f_open(f, path, FA_READ);
        if (fr != FR_OK) {
            Serial.printf("[dir] open %s failed: %s (%d)\n", path, FRESULT_str(fr), fr);
            return 1;
        }
        g_dirv_open[d] = (int8_t)i;
    }
    if (off >= dirv_size(&v->f[i])) return 0;   // past the end of the file, in its last granule
    UINT br = 0;
    fr = f_lseek(f, (FSIZE_t)off);
    if (fr == FR_OK) fr = f_read(f, out256, 256, &br);
    if (fr != FR_OK) {
        Serial.printf("[dir] read d=%u t=%u s=%u failed: %d\n", d, track, sector, fr);
        return 1;
    }
    return 0;
}

static unsigned dmk_fat_read(void *ctx, uint32_t off, uint8_t *buf, unsigned n) {
    FIL *f = (FIL *)ctx;
    UINT br = 0;
    if (f_lseek(f, (FSIZE_t)off) != FR_OK || f_read(f, buf, n, &br) != FR_OK) return 0;
    return (unsigned)br;
}

static bool path_is_dmk(const char *path) {
    const char *ext = strrchr(path, '.');
    return ext && !strcasecmp(ext, ".dmk");
}

// PIZERO-66: write timing, printed when the drive syncs, so the worst case
// over a SAVE is on the serial log. The ~90 ms audio ring is the budget.
static struct { uint32_t n, us_max, us_total; } g_dskw_stat[COCO_NDRIVE];
static uint32_t g_dskw_last_ms;           // when the last sector was written

// PIZERO-183: /coco/drives.txt, one line per drive, "N = path" ("N =" for
// an empty drive; "N ro = path" for a write-protected one, PIZERO-66).
// Written by the board, so it is plain and fixed; read back leniently.
// g_drives_saved is what the file holds, so an unchanged state is never
// rewritten; g_drives_quiet holds saving off during the restore.
#define DRIVES_PATH "0:/coco/drives.txt"
static uint32_t g_drives_saved_hash;      // FNV-1a of the file's text (PIZERO-201: a copy was 416 bytes)
static bool g_drives_quiet = false;
static int  g_drives_eol = TL_NONE;       // PIZERO-294: the line ends the file had (LF if new)

static uint32_t text_hash(const char *t) {
    uint32_t h = 2166136261u;
    for (; *t; t++) { h ^= (uint8_t)*t; h *= 16777619u; }
    return h;
}

// PIZERO-365: CD moves a drive for now, F12 for good. While CD has a drive
// somewhere else, this is what drives.txt says of it: 'R' (locked) or ' ',
// then the path. On the heap; NULL when the drive is where the file says.
static char *g_drive_home[COCO_NDRIVE];
static void home_forget(unsigned d) { free(g_drive_home[d]); g_drive_home[d] = nullptr; }

static void drives_save(void) {
    if (g_drives_quiet) return;
    // PIZERO-324: the text on the heap, not the stack: the F12 list mounts,
    // ejects and renames from inside the USB key handler.
    const size_t cap = COCO_NDRIVE * 104;
    char *text = (char *)malloc(cap);
    if (!text) { Serial.print("[dsk] drives not saved: no memory\n"); return; }
    int k = 0;
    for (unsigned d = 0; d < COCO_NDRIVE; d++)
        k += snprintf(text + k, cap - k, "%u%s = %s%s", d,
                      (g_drive_home[d] ? g_drive_home[d][0] == 'R' : g_dsk_open[d] && g_dsk_wp(d)) ? " ro" : "",
                      g_drive_home[d] ? g_drive_home[d] + 1 : g_dsk_open[d] ? g_dsk_path[d] : "", tl_eol(g_drives_eol));
    if (text_hash(text) != g_drives_saved_hash && coco_boot_save_text(DRIVES_PATH, text, (uint32_t)k)) {
        g_drives_saved_hash = text_hash(text);
        Serial.print("[dsk] drives saved\n");
    }
    free(text);
}

// Push a drive's pending writes to the card, timed and logged with the
// write statistics gathered since the last sync.
static void dsk_sync(unsigned d) {
    if (!g_dsk_open[d] || !g_dsk_dirty(d)) return;
    uint32_t t0 = micros();
    FRESULT fr = f_sync(&g_dsk_file[d]);
    uint32_t us = micros() - t0;
    watchdog_update();
    g_dsk_flags[d] &= (uint8_t)~DSK_DIRTY;
    Serial.printf("[dsk] drive %u synced: %lu writes, max %lu us, mean %lu us, sync %lu us%s\n",
                  d, (unsigned long)g_dskw_stat[d].n, (unsigned long)g_dskw_stat[d].us_max,
                  (unsigned long)(g_dskw_stat[d].n ? g_dskw_stat[d].us_total / g_dskw_stat[d].n : 0),
                  (unsigned long)us, fr == FR_OK ? "" : " FAILED");
    memset(&g_dskw_stat[d], 0, sizeof g_dskw_stat[d]);
}

extern "C" void coco_boot_flush_drives(void) {
    for (unsigned d = 0; d < COCO_NDRIVE; d++) {
        dsk_sync(d);
        // PIZERO-290: FatFs will not let an open file be saved over or
        // renamed, so a directory drive keeps none open past its motor.
        dirv_close_file(d);
    }
}

// Once a frame from the main loop: a drive left dirty for 1.5 s syncs even
// if the guest never turned the motor off (or we never saw it do so).
extern "C" void coco_boot_disk_tick(void) {
    if ((uint32_t)(millis() - g_dskw_last_ms) < 1500) return;
    for (unsigned d = 0; d < COCO_NDRIVE; d++)
        if (g_dsk_dirty(d)) { Serial.printf("[dsk] drive %u idle 1.5 s\n", d); dsk_sync(d); }
}

static void eject_quiet(unsigned drive) {
    if (g_dsk_open[drive]) {
        dsk_sync(drive);
        if (g_dsk_dir(drive)) {                  // PIZERO-290
            dirv_close_file(drive);
            free(g_dirv[drive]);
            g_dirv[drive] = nullptr;
        } else f_close(&g_dsk_file[drive]);
        Serial.printf("[dsk] drive %u ejected %s\n", drive, g_dsk_path[drive]);
    }
    g_dsk_open[drive] = false;
    g_dsk_flags[drive] = 0;
    g_dsk_path[drive][0] = '\0';
}

extern "C" void coco_boot_eject_drive(unsigned drive) {
    if (drive >= COCO_NDRIVE) return;
    eject_quiet(drive);
    home_forget(drive);
    drives_save();
}

// PIZERO-290: a directory in a drive, read-only (PIZERO-292 is writing).
// The drive is already empty. A trailing slash in drives.txt is dropped.
// PIZERO-365: CD leaves the made-up disk (every file opened for its type)
// until Disk BASIC first asks for it: dirv_read_sector refreshes then.
static bool g_mount_lazy;
static bool mount_dir(unsigned drive, const char *path) {
    g_dirv[drive] = (struct dirv *)malloc(sizeof(struct dirv));
    if (!g_dirv[drive]) {
        Serial.printf("[dir] drive %u: no memory for %s\n", drive, path);
        return false;
    }
    dirv_clear(g_dirv[drive]);
    strcpy(g_dsk_path[drive], path);         // the caller checked the length
    size_t l = strlen(g_dsk_path[drive]);
    while (l > 1 && g_dsk_path[drive][l - 1] == '/' && g_dsk_path[drive][l - 2] != ':')
        g_dsk_path[drive][--l] = '\0';
    if (!g_mount_lazy && !dirv_refresh(drive, true)) {
        free(g_dirv[drive]);
        g_dirv[drive] = nullptr;
        g_dsk_path[drive][0] = '\0';
        return false;
    }
    g_dsk_open[drive] = true;
    g_dsk_flags[drive] = DSK_DIR;            // not DSK_RW: write-protected
    Serial.printf("[dsk] drive %u mounted %s (a folder)\n", drive, g_dsk_path[drive]);
    return true;
}

static bool path_is_dir(const char *path) {
    DIR dir;
    if (f_opendir(&dir, path) != FR_OK) return false;
    f_closedir(&dir);
    return true;
}

extern "C" bool coco_boot_mount_drive(unsigned drive, const char *path) {
    if (drive >= COCO_NDRIVE || !path) return false;
    eject_quiet(drive);
    if (!g_drives_quiet) home_forget(drive);     // F12's choice is the one to keep
    if (strlen(path) >= sizeof g_dsk_path[drive]) { drives_save(); return false; }
    // Writable when the file allows it; a read-only file (its attribute set
    // on a PC, say) still mounts, and the FDC reports it write-protected.
    FRESULT fr = f_open(&g_dsk_file[drive], path, FA_READ | FA_WRITE);
    bool rw = (fr == FR_OK);
    if (!rw) fr = f_open(&g_dsk_file[drive], path, FA_READ);
    if (fr != FR_OK && path_is_dir(path)) {   // PIZERO-290: f_open refuses a directory
        bool ok = mount_dir(drive, path);
        drives_save();
        return ok;
    }
    if (fr != FR_OK) {
        Serial.printf("[dsk] drive %u open %s failed: %s (%d)\n",
                      drive, path, FRESULT_str(fr), fr);
        drives_save();
        return false;
    }
    // PIZERO-320: a .DMK, or any image whose header reads as one (DMKs are
    // often passed around named .DSK), finds its sectors by track scan.
    FIL *f = &g_dsk_file[drive];
    uint32_t size = (uint32_t)f_size(f);
    uint8_t hdr[DMK_HEADER];
    bool dmk = false;
    if (dmk_fat_read(f, 0, hdr, sizeof hdr) == sizeof hdr) {
        bool named = path_is_dmk(path);
        if (named || dmk_sniff(hdr, size)) {
            int pr = dmk_parse_header(hdr, size, &g_dmk_geom[drive]);
            if (pr != DMK_OK) {
                Serial.printf("[dsk] drive %u: %s is not a DMK this reads (%d)\n", drive, path, pr);
                f_close(f);
                drives_save();
                return false;
            }
            dmk = true;
            g_dmk_map[drive].n_ok = 0;
            if (g_dmk_geom[drive].protect) rw = false;   // the header says read-only
        }
    }
    g_dsk_open[drive] = true;
    g_dsk_flags[drive] = (uint8_t)((rw ? DSK_RW : 0) | (dmk ? DSK_DMK : 0));
    strcpy(g_dsk_path[drive], path);
    if (dmk)
        Serial.printf("[dsk] drive %u mounted %s (DMK, %u tracks, %u side%s, track %u bytes%s)\n",
                      drive, path, g_dmk_geom[drive].tracks, g_dmk_geom[drive].sides,
                      g_dmk_geom[drive].sides == 1 ? "" : "s", g_dmk_geom[drive].track_len,
                      rw ? "" : ", read-only");
    else
        Serial.printf("[dsk] drive %u mounted %s (%lu bytes%s)\n",
                      drive, path, (unsigned long)size, rw ? "" : ", read-only file");
    drives_save();
    return true;
}

extern "C" bool coco_boot_drive_is_dir(unsigned drive) {
    return drive < COCO_NDRIVE && g_dsk_open[drive] && g_dsk_dir(drive);
}

extern "C" bool coco_boot_drive_protected(unsigned drive) {
    return drive < COCO_NDRIVE && g_dsk_open[drive] && (g_dsk_wp(drive) || (!g_dsk_rw(drive) && !g_dsk_dir(drive)));
}

extern "C" bool coco_boot_set_drive_protected(unsigned drive, bool on) {
    if (drive >= COCO_NDRIVE || !g_dsk_open[drive]) return false;
    if (!g_dsk_rw(drive) && !g_dsk_dir(drive)) return false;    // the file decides, not the tab
    if (g_dsk_wp(drive) != on) {
        if (on) g_dsk_flags[drive] |= DSK_WP; else g_dsk_flags[drive] &= (uint8_t)~DSK_WP;
        if (on) dsk_sync(drive);
        drives_save();
    }
    return true;
}

extern "C" bool coco_boot_restore_drives(char *path0, size_t path0_sz) {
    coco_boot_recover_text(DRIVES_PATH);
    char text[COCO_NDRIVE * 104];
    uint32_t n = 0;
    if (!coco_boot_load_text(DRIVES_PATH, text, sizeof text - 1, &n)) return false;
    text[n] = '\0';
    // What the file says is what is saved, even where a disk is now missing,
    // so the next real change rewrites it rather than a failed mount here.
    g_drives_saved_hash = text_hash(text);
    g_drives_eol = tl_convention(text, (int)n);   // PIZERO-294: kept when rewritten
    g_drives_quiet = true;
    for (int pos = 0, ls, ll; pos < (int)n;) {
        pos = tl_next(text, (int)n, pos, &ls, &ll);   // CR, LF or CRLF
        char *line = text + ls;
        line[ll] = '\0';                               // the line end, or the final NUL
        char *eq = strchr(line, '=');
        if (!eq || line[0] < '0' || line[0] > '3') continue;
        unsigned d = (unsigned)(line[0] - '0');
        bool ro = strstr(line, "ro") && strstr(line, "ro") < eq;   // "N ro = path"
        char *p = eq + 1;
        while (*p == ' ' || *p == '\t') p++;
        size_t l = strlen(p);
        while (l && (p[l - 1] == '\r' || p[l - 1] == ' ' || p[l - 1] == '\t')) p[--l] = '\0';
        if (!*p) continue;
        if (!coco_boot_mount_drive(d, p))
            Serial.printf("[dsk] drive %u: remembered %s is gone\n", d, p);
        else if (ro)
            coco_boot_set_drive_protected(d, true);
    }
    g_drives_quiet = false;
    const char *p0 = coco_boot_drive_path(0);
    if (p0) snprintf(path0, path0_sz, "%s", p0);
    return p0 != nullptr;
}

extern "C" const char *coco_boot_drive_path(unsigned drive) {
    return (drive < COCO_NDRIVE && g_dsk_open[drive]) ? g_dsk_path[drive] : nullptr;
}

// Boot: the default disk goes to drive 0 when nothing is remembered.
extern "C" bool coco_boot_attach_dsk(const char *path) {
    return coco_boot_mount_drive(0, path);
}

// PIZERO-193: a new blank disk, DIR/NAME.DSK (PIZERO-293: in the folder on
// show). 35 tracks x 18 sectors
// x 256 bytes of $FF is exactly what DSKINI leaves: every FAT granule free,
// every directory entry unused. Written as .tmp and renamed, so a power cut
// never leaves a short image under the real name. The machine is paused
// under the overlay, so the ~160 KB write may take its time; the watchdog
// is fed per block. Returns 0, or COCO_NEWDSK_EXISTS / COCO_NEWDSK_FAILED.
extern "C" int coco_boot_create_blank_dsk(const char *dir, const char *base, char *name, size_t name_sz) {
    FRESULT fr;
    // PIZERO-324: working memory on the heap (about 1.4 KB), only while the
    // disk is written: this runs inside the F12 key handler, under the USB
    // task, and on the stack it took core 0 to about 3,800 of its 4,096.
    struct { FIL f; FILINFO fi; char path[96], tmp[100]; uint8_t blank[512]; } *w =
        (decltype(w))malloc(sizeof *w);
    if (!w) { Serial.printf("[dsk] new: no memory\n"); return COCO_NEWDSK_FAILED; }
    char *path = w->path, *tmp = w->tmp;
    uint8_t *blank = w->blank;
    FIL &f = w->f;
    snprintf(name, name_sz, "%s.DSK", base);
    if (!brw_join(dir, name, path, sizeof w->path)) { free(w); return COCO_NEWDSK_FAILED; }
    if (f_stat(path, &w->fi) == FR_OK) { free(w); return COCO_NEWDSK_EXISTS; }
    snprintf(tmp, sizeof w->tmp, "%s.tmp", path);
    fr = f_open(&f, tmp, FA_WRITE | FA_CREATE_ALWAYS);
    if (fr != FR_OK) {
        Serial.printf("[dsk] new: open %s failed (%d)\n", tmp, fr);
        free(w);
        return COCO_NEWDSK_FAILED;
    }
    memset(blank, 0xFF, sizeof w->blank);
    uint32_t t0 = micros();
    bool ok = true;
    for (int i = 0; i < 161280 / 512 && ok; i++) {
        UINT bw = 0;
        ok = f_write(&f, blank, sizeof w->blank, &bw) == FR_OK && bw == sizeof w->blank;
        watchdog_update();
    }
    if (f_close(&f) != FR_OK) ok = false;
    if (ok) ok = swn_rename(tmp, path) == FR_OK;
    if (!ok) {
        Serial.printf("[dsk] new: writing %s failed\n", tmp);
        f_unlink(tmp);
        free(w);
        return COCO_NEWDSK_FAILED;
    }
    Serial.printf("[dsk] new: %s (%lu us)\n", path, (unsigned long)(micros() - t0));
    free(w);
    return 0;
}

// PIZERO-196: rename a disk in place, in its own directory, keeping its
// extension (.DSK, or .DMK since PIZERO-320).
// A disk in a drive is ejected from every drive holding it, renamed, and
// put back with its write-protect tab, so the handle and drives.txt stay
// right. Returns 0, COCO_NEWDSK_EXISTS or COCO_NEWDSK_FAILED.
extern "C" int coco_boot_rename_dsk(const char *old_path, const char *base,
                                    char *name, size_t name_sz) {
    const char *slash = strrchr(old_path, '/');
    if (!slash) return COCO_NEWDSK_FAILED;
    char path[96];
    snprintf(name, name_sz, "%s.%s", base, path_is_dmk(old_path) ? "DMK" : "DSK");
    int len = snprintf(path, sizeof path, "%.*s/%s", (int)(slash - old_path), old_path, name);
    if (len <= 0 || (size_t)len >= sizeof path) return COCO_NEWDSK_FAILED;
    if (!strcmp(path, old_path)) return 0;
    FILINFO fi;
    if (strcasecmp(path, old_path) && f_stat(path, &fi) == FR_OK) return COCO_NEWDSK_EXISTS;
    bool held[COCO_NDRIVE], wp[COCO_NDRIVE];
    for (unsigned d = 0; d < COCO_NDRIVE; d++) {
        held[d] = g_dsk_open[d] && !strcmp(g_dsk_path[d], old_path);
        wp[d] = held[d] && g_dsk_wp(d);
        if (held[d]) eject_quiet(d);
    }
    FRESULT fr = swn_rename(old_path, path);
    for (unsigned d = 0; fr == FR_OK && d < COCO_NDRIVE; d++) {     // a drive CD has moved away from it
        if (!g_drive_home[d] || strcmp(g_drive_home[d] + 1, old_path)) continue;
        char *h = (char *)malloc(strlen(path) + 2);
        if (!h) continue;
        h[0] = g_drive_home[d][0];
        strcpy(h + 1, path);
        free(g_drive_home[d]);
        g_drive_home[d] = h;
    }
    const char *back = (fr == FR_OK) ? path : old_path;
    if (fr != FR_OK) Serial.printf("[dsk] rename %s -> %s failed (%d)\n", old_path, path, fr);
    else Serial.printf("[dsk] renamed %s -> %s\n", old_path, path);
    g_drives_quiet = true;
    for (unsigned d = 0; d < COCO_NDRIVE; d++)
        if (held[d] && coco_boot_mount_drive(d, back) && wp[d]) coco_boot_set_drive_protected(d, true);
    g_drives_quiet = false;
    drives_save();
    return fr == FR_OK ? 0 : COCO_NEWDSK_FAILED;
}

// PIZERO-320: a DMK sector's data offset, from the track's map (rebuilt when
// the track changes), or -1 when the track has no such sector.
static int32_t dmk_offset(const char *what, unsigned drive, unsigned track,
                          unsigned sector, int *rc, uint8_t *mark) {
    struct dmk_map *m = &g_dmk_map[drive];
    if (!m->n_ok || m->track != track) {
        int n = dmk_build_map(&g_dmk_geom[drive], track, 0, dmk_fat_read, &g_dsk_file[drive], m);
        if (n < 0)
            Serial.printf("[dsk] dmk d=%u t=%u: off the disk or unreadable\n", drive, track);
        else if (n == 0)
            Serial.printf("[dsk] dmk d=%u t=%u: no 256-byte DD sectors\n", drive, track);
    }
    uint32_t off = m->n_ok ? dmk_map_find(&g_dmk_geom[drive], m, sector, mark) : 0;
    if (!off) {
        Serial.printf("[dsk] reject %s d=%u t=%u s=%u (not on the DMK track)\n", what, drive, track, sector);
        *rc = 1;
        return -1;
    }
    *rc = 0;
    return (int32_t)off;
}

// A sector's offset in the image, or -1 when the drive is empty or the
// address is off the 35-track, 18-sector, single-sided disk (PIZERO-68
// covers more). *rc is the FDC's answer in that case. For a DMK, *mark
// (when asked for) is the data mark the sector has.
static int32_t dsk_offset(const char *what, unsigned drive, unsigned track,
                          unsigned sector, int *rc, uint8_t *mark = nullptr) {
    if (drive >= COCO_NDRIVE || !g_dsk_open[drive]) {
        *rc = COCO_DISK_NOT_READY;           // empty drive, as a real one reports
        return -1;
    }
    if (g_dsk_dmk(drive)) return dmk_offset(what, drive, track, sector, rc, mark);
    if (track > 34 || sector < 1 || sector > 18) {
        Serial.printf("[dsk] reject %s d=%u t=%u s=%u (range)\n", what, drive, track, sector);
        *rc = 1;
        return -1;
    }
    *rc = 0;
    return (int32_t)(((uint32_t)track * 18 + (sector - 1)) * 256);
}

// PIZERO-66: the FDC's write. Probed with in256 == NULL when the command
// arrives, then given the sector. Synchronous: measured, not deferred (see
// the note above the drive table; PIZERO-65 is the queue if the numbers
// ever say so). A write of over 50 ms gets its own line.
extern "C" int coco_boot_disk_write_sector(unsigned drive, unsigned track,
                                           unsigned sector, const uint8_t *in256) {
    int rc;
    uint8_t mark = 0xFB;
    int32_t off = dsk_offset("write", drive, track, sector, &rc, &mark);
    if (off < 0) return rc;
    if (g_dsk_wp(drive) || !g_dsk_rw(drive)) return COCO_DISK_WRITE_PROTECT;
    if (!in256) return 0;                    // the probe: this drive takes writes
    FIL *f = &g_dsk_file[drive];
    uint32_t t0 = micros();
    UINT bw = 0;
    FRESULT fr = FR_OK;
    if (g_dsk_dmk(drive) && mark != 0xFB) {
        // PIZERO-320: Write Sector puts down a normal $FB mark, so a deleted
        // sector stops being one; the cached map is rebuilt to say so.
        static const uint8_t fb = 0xFB;
        UINT b1 = 0;
        fr = f_lseek(f, (FSIZE_t)(off - 1));
        if (fr == FR_OK) fr = f_write(f, &fb, 1, &b1);
        g_dmk_map[drive].n_ok = 0;
    }
    if (fr == FR_OK) fr = f_lseek(f, (FSIZE_t)off);
    if (fr == FR_OK) fr = f_write(f, in256, 256, &bw);
    if (fr == FR_OK && bw == 256 && g_dsk_dmk(drive)) {
        // The data field's CRC, right after it, or a real controller (and
        // XRoar) would read the sector back as a CRC error.
        uint16_t crc = dmk_data_crc(0xFB, in256, 256);
        uint8_t c[2] = { (uint8_t)(crc >> 8), (uint8_t)crc };
        UINT b2 = 0;
        fr = f_write(f, c, 2, &b2);
        if (fr == FR_OK && b2 != 2) bw = 0;
    }
    uint32_t us = micros() - t0;
    watchdog_update();                       // a slow card must not look like a hang
    g_dsk_flags[drive] |= DSK_DIRTY;
    g_dskw_last_ms = millis();
    if (g_dskw_stat[drive].n < 3)            // the first few of a burst, for the log
        Serial.printf("[dsk] write d=%u t=%u s=%u: %lu us\n", drive, track, sector, (unsigned long)us);
    g_dskw_stat[drive].n++;
    g_dskw_stat[drive].us_total += us;
    if (us > g_dskw_stat[drive].us_max) g_dskw_stat[drive].us_max = us;
    if (fr != FR_OK || bw != 256) {
        Serial.printf("[dsk] write d=%u t=%u s=%u failed: fr=%d bw=%u\n",
                      drive, track, sector, fr, (unsigned)bw);
        return 1;
    }
    if (us > 50000)
        Serial.printf("[dsk] slow write d=%u t=%u s=%u: %lu us\n", drive, track, sector,
                      (unsigned long)us);
    return 0;
}

extern "C" int coco_boot_disk_read_sector(unsigned drive, unsigned track,
                                          unsigned sector, uint8_t *out256) {
    int rc;
    if (drive < COCO_NDRIVE && g_dsk_dir(drive)) return dirv_read_sector(drive, track, sector, out256);
    int32_t off = dsk_offset("read", drive, track, sector, &rc);
    if (off < 0) return rc;
    FIL *f = &g_dsk_file[drive];
    FRESULT fr = f_lseek(f, (FSIZE_t)off);
    if (fr != FR_OK) {
        Serial.printf("[dsk] seek d=%u t=%u s=%u failed: %d\n", drive, track, sector, fr);
        return 1;
    }
    UINT br = 0;
    fr = f_read(f, out256, 256, &br);
    if (fr != FR_OK || br != 256) {
        Serial.printf("[dsk] read d=%u t=%u s=%u failed: fr=%d br=%u\n",
                      drive, track, sector, fr, (unsigned)br);
        return 1;
    }
#ifdef FDC_TRACE
    // PIZERO-194: a checksum per sector read, to compare with the image.
    { uint32_t sum = 0; for (unsigned i = 0; i < 256; i++) sum += out256[i];
      FDC_TRACE_PORT.printf("[dsk] rd d=%u t=%u s=%u sum=%05lu\r\n", drive, track, sector, (unsigned long)sum); }
    // PIZERO-190: the boot track, for disassembling what DOS runs.
    if (track == 34) {
        for (unsigned i = 0; i < 256; i += 32) {
            FDC_TRACE_PORT.printf("[t34] %02u %02x ", sector, i);
            for (unsigned j = 0; j < 32; j++) FDC_TRACE_PORT.printf("%02x", out256[i + j]);
            FDC_TRACE_PORT.print("\r\n");
        }
    }
#endif
    return 0;
}

// AMOLED-26 step 1: parse a CoCo DECB LOADM .bin file straight off the SD,
// walking the segment chain.
//
// LOADM format:
//   [1 byte: type] [2 bytes BE: len] [2 bytes BE: addr] [len bytes: data]
//   type = $00 → data segment, then another segment follows
//   type = $FF → end marker, the two "addr" bytes are the entry vector,
//                len bytes (usually 0) are ignored
//
// `cb` is called once per data segment with (addr, src_buf, len), caller
// decides whether to write into emulator RAM or just diagnose. Returns the
// entry vector via *entry_out, or returns false on malformed file / I/O.
typedef void (*coco_loadm_seg_cb)(uint16_t addr, const uint8_t *data, uint16_t len, void *ctx);

extern "C" bool coco_boot_parse_loadm(const char *path,
                                      coco_loadm_seg_cb cb, void *ctx,
                                      uint16_t *entry_out) {
    // PIZERO-324: the FIL and buffer on the heap (about 800 bytes), not the
    // stack: the F12 launch check runs this inside the USB key handler.
    struct { FIL f; uint8_t buf[256]; } *w = (decltype(w))malloc(sizeof *w);
    if (!w) { Serial.println("[loadm] no memory"); return false; }
    FIL &f = w->f;
    uint8_t *buf = w->buf;
    FRESULT fr = f_open(&f, path, FA_READ);
    if (fr != FR_OK) {
        Serial.printf("[loadm] open %s failed: %s (%d)\n",
                      path, FRESULT_str(fr), fr);
        free(w);
        return false;
    }
    bool ok = false;
    while (true) {
        uint8_t hdr[5];
        UINT br = 0;
        if (f_read(&f, hdr, 5, &br) != FR_OK || br != 5) {
            Serial.println("[loadm] short header");
            break;
        }
        uint8_t type = hdr[0];
        uint16_t len  = ((uint16_t)hdr[1] << 8) | hdr[2];
        uint16_t addr = ((uint16_t)hdr[3] << 8) | hdr[4];
        if (type == 0xFF) {
            // End marker: addr is the entry vector.
            if (entry_out) *entry_out = addr;
            Serial.printf("[loadm] END entry=$%04X\n", addr);
            ok = true;
            break;
        }
        if (type != 0x00) {
            Serial.printf("[loadm] bad type $%02X at file offset %lu\n",
                          type, (unsigned long)f_tell(&f) - 5);
            break;
        }
        // Read segment data in chunks (segment can be >256 bytes).
        Serial.printf("[loadm] SEG addr=$%04X len=%u\n", addr, len);
        uint16_t left = len;
        uint16_t curr = addr;
        while (left > 0) {
            UINT want = (left > sizeof w->buf) ? sizeof w->buf : left;
            if (f_read(&f, buf, want, &br) != FR_OK || br != want) {
                Serial.println("[loadm] short read");
                goto done;
            }
            if (cb) cb(curr, buf, br, ctx);
            curr += br;
            left -= br;
        }
    }
done:
    f_close(&f);
    free(w);
    return ok;
}

extern "C" void HOT_FUNC(coco_boot_blit_vdg_src)(const uint8_t *src, uint16_t *fb) {
    if (!g_maps_ready) build_maps();
    for (int py = 0; py < LCD_H; py++) {
        const uint8_t *scol = &src[g_cx_byte_for_py[py]];
        const int shift = g_nibble_shift_for_py[py];
        uint16_t *frow = &fb[py * LCD_W];
        for (int px = 0; px < LCD_W; px++) {
            frow[px] = g_vdg_rgb565[(scol[g_src_off_for_px[px]] >> shift) & 0x0F];
        }
    }
}

extern "C" void coco_boot_blit_vdg(uint16_t *fb) {
    coco_boot_blit_vdg_src(coco_machine_get_vdg_buffer(), fb);
}

// AMOLED-54 experiment: 1:1 blit into a 192×256 panel-window framebuffer.
// CoCo native 256×192 → centered in landscape 448×368 at offset (96, 88).
// In panel coords that's window (88, 96)..(280, 352) = 192 wide × 256 tall.
// Layout: small_fb[wpy * 192 + wpx], panel row-major.
//
//   landscape sx = 96 + wpy            (so coco_x = wpy)
//   landscape sy = 279 - wpx           (so coco_y = 191 - wpx)
//
// Reads jump rows in the packed VDG buffer (whole buffer fits in cache
// so it doesn't hurt). Writes are sequential per row.
extern "C" void HOT_FUNC(coco_boot_blit_vdg_1to1_src)(const uint8_t *src, uint16_t *small_fb) {
    for (int wpy = 0; wpy < 256; wpy++) {
        int coco_x = wpy;
        unsigned cx_byte  = (unsigned)coco_x >> 1;
        unsigned cx_shift = (coco_x & 1) ? 4 : 0;
        uint16_t *frow = &small_fb[wpy * 192];
        // wpx 0..191 → coco_y 191..0. Walk the VDG column upward instead
        // so the inner loop's source pointer moves contiguously.
        const uint8_t *scol = &src[coco_x >> 1] + (191 * 128);
        for (int wpx = 0; wpx < 192; wpx++) {
            uint8_t byte = *scol;
            scol -= 128;
            frow[wpx] = g_vdg_rgb565[(byte >> cx_shift) & 0x0F];
        }
        (void)cx_byte;  // expressed via pointer math above
    }
}

extern "C" void coco_boot_blit_vdg_1to1(uint16_t *small_fb) {
    coco_boot_blit_vdg_1to1_src(coco_machine_get_vdg_buffer(), small_fb);
}

// PIZERO-07: blit into a 320x240 RGB565 framebuffer for libdvi (which scales
// it 2x to 640x480). Unlike the AMOLED path this is NATIVE RGB565 byte order
// (libdvi consumes it straight, no wire byte-swap) and NO rotation. The CoCo's
// 256x192 is centered at offset (32, 24), leaving a black border that the 2x
// doubling renders as the README's 512x384-in-640x480 image.
#define PIZERO_FB_W 320
#define PIZERO_FB_H 240
#define PIZERO_X0   ((PIZERO_FB_W - COCO_VDG_W) / 2)  // 32
#define PIZERO_Y0   ((PIZERO_FB_H - COCO_VDG_H) / 2)  // 24

// PIZERO-55/85: the palette is the writable register file owned by
// coco_machine (it is what sees the guest's writes to $FFB0-$FFBF). The blit
// hoists the pointer once per frame rather than reloading a global per pixel.

// Only the active 256x192 region is written each frame. The black border is
// painted once by the caller (memset of g_fb at init) and never changes, so
// re-clearing it every frame would be ~27K wasted pixel writes per frame.
extern "C" void HOT_FUNC(coco_boot_blit_vdg_pizero_src)(const uint8_t *src, uint16_t *fb) {
    const uint16_t *pal = coco_machine_palette();
    for (int cy = 0; cy < COCO_VDG_H; cy++) {
        const uint8_t *srow = &src[cy * (COCO_VDG_W / 2)];
        uint16_t *frow = &fb[(PIZERO_Y0 + cy) * PIZERO_FB_W + PIZERO_X0];
        for (int cx = 0; cx < COCO_VDG_W; cx += 2) {
            uint8_t byte = srow[cx >> 1];           // two pixels packed per byte
            frow[cx]     = pal[byte & 0x0F];        // even = low nibble
            frow[cx + 1] = pal[(byte >> 4) & 0x0F]; // odd  = high nibble
        }
    }
}

// PIZERO-135: a CoCo 2 on the 640-wide framebuffer. The palette (writable,
// PIZERO-55) is copied into the scanout's slots each frame, and each pixel's
// index is written twice: the same picture as the RGB565 blit.
extern "C" void HOT_FUNC(coco_boot_blit_vdg_pizero8)(uint8_t *fb, uint16_t *pal565, int base) {
    const uint16_t *pal = coco_machine_palette();
    for (int i = 0; i < 16; i++) pal565[base + i] = pal[i];
    const uint8_t *src = coco_machine_get_vdg_buffer();
    // Two packed source pixels make four output bytes, one 32-bit store.
    uint32_t quad[256];
    for (int b = 0; b < 256; b++) {
        uint32_t lo = (uint32_t)(base + (b & 0x0F)), hi = (uint32_t)(base + (b >> 4));
        quad[b] = lo | lo << 8 | hi << 16 | hi << 24;
    }
    for (int cy = 0; cy < COCO_VDG_H; cy++) {
        const uint8_t *srow = &src[cy * (COCO_VDG_W / 2)];
        uint32_t *frow = (uint32_t *)&fb[(PIZERO_Y0 + cy) * (2 * PIZERO_FB_W) + 2 * PIZERO_X0];
        for (int i = 0; i < COCO_VDG_W / 2; i++) frow[i] = quad[srow[i]];
    }
}

// ---------------------------------------------------------------------------
// PIZERO-92: a 32x16 text card, drawn in the machine's own 8x12 font and
// palette so a diagnostic looks like it came from the CoCo rather than from
// some other device.
//
// Why this exists: every failure before coco_machine_init leaves libdvi
// running and the framebuffer black, and a monitor that syncs to a black
// picture is indistinguishable from a dead unit. We ship no ROMs, so EVERY
// unit fails that way on first power-up by design.
//
// 512 bytes of character grid, not a 24 KB VDG buffer: the card is rendered
// straight into the framebuffer a glyph row at a time. PIZERO-81b can reuse
// this for the launcher; it is the same 32x16 card with different content.

extern "C" const uint8_t font_6847t1[];   // 128 glyphs x 12 rows
extern "C" const uint8_t font_6847t2[];   // PIZERO-166: the card draws with ours

// ---- files in folders, for Disk BASIC's own routines (PIZERO-350, decb_steps.h) ----

static const char *ff_folder(unsigned d) { return coco_boot_drive_is_dir(d) ? g_dsk_path[d] : nullptr; }

// PIZERO-408: one file RUN looked into, open for whoever loads it.
static struct ff_kept { void *f; uint32_t size; char path[BRW_PATH_MAX]; } *g_kept;

static bool ff_is_file(const char *path) {
    if (g_kept && !strcmp(path, g_kept->path)) return true;
    FILINFO *fi = (FILINFO *)malloc(sizeof *fi);
    bool ok = fi && f_stat(path, fi) == FR_OK && !(fi->fattrib & AM_DIR);
    free(fi);
    return ok;
}

static bool ff_is_folder(const char *path) {
    FILINFO *fi = (FILINFO *)malloc(sizeof *fi);
    bool ok = fi && f_stat(path, fi) == FR_OK && (fi->fattrib & AM_DIR);
    free(fi);
    return ok;
}

static bool ff_first(const char *folder, const char *pattern, const char *ext, char *name, size_t n) {
    struct ws { DIR d; FILINFO fi; } *w = (struct ws *)malloc(sizeof(struct ws));
    if (!w) return false;
    name[0] = 0;
    if (f_opendir(&w->d, folder) == FR_OK) {
        while (f_readdir(&w->d, &w->fi) == FR_OK && w->fi.fname[0]) {
            const char *f = w->fi.fname;
            if (f[0] == '.' || (w->fi.fattrib & (AM_DIR | AM_HID | AM_SYS)) || strlen(f) >= n) continue;
            if (fnm_matches(pattern, f, ext) && fnm_better(f, name, ext)) strcpy(name, f);
        }
        f_closedir(&w->d);
    }
    free(w);
    return name[0] != 0;
}

static void *ff_open(const char *path, uint32_t *size) {
    if (g_kept && !strcmp(path, g_kept->path)) {
        void *f = g_kept->f;
        *size = g_kept->size;
        free(g_kept);
        g_kept = nullptr;
        return f;
    }
    coco_boot_keep(nullptr, nullptr, 0);
    FIL *f = (FIL *)malloc(sizeof *f);
    if (!f) { Serial.printf("[file] no memory to open %s\r\n", path); return nullptr; }
    FRESULT fr = f_open(f, path, FA_READ);
    if (fr != FR_OK) {
        Serial.printf("[file] %s: %s (%d)\r\n", path, FRESULT_str(fr), fr);
        free(f);
        return nullptr;
    }
    *size = (uint32_t)f_size(f);
    Serial.printf("[file] open %s, %lu bytes\r\n", path, (unsigned long)*size);
    return f;
}

static int ff_read(void *f, uint32_t off, uint8_t *out, int n) {
    FIL *fp = (FIL *)f;
    UINT got = 0;
    if (f_tell(fp) != off && f_lseek(fp, off) != FR_OK) return -1;
    return f_read(fp, out, (UINT)n, &got) == FR_OK ? (int)got : -1;
}

static void ff_close(void *f) { f_close((FIL *)f); free(f); }

void coco_boot_keep(void *f, const char *path, uint32_t size) {
    if (g_kept) { ff_close(g_kept->f); free(g_kept); g_kept = nullptr; }
    if (!f) return;
    g_kept = (struct ff_kept *)malloc(sizeof *g_kept);
    if (!g_kept || strlen(path) >= sizeof g_kept->path) { free(g_kept); g_kept = nullptr; ff_close(f); return; }
    g_kept->f = f;
    g_kept->size = size;
    strcpy(g_kept->path, path);
}

// The lock of the folder F12 put there goes with it when CD moves on.
// PIZERO-383: where the file is decides, not how it was named. A drive CD has
// moved still locks the place F12 gave it.
static bool ff_locked(const char *path) {
    for (unsigned d = 0; d < COCO_NDRIVE; d++) {
        if (g_dsk_open[d] && g_dsk_wp(d) && brw_inside(g_dsk_path[d], path)) return true;
        if (g_drive_home[d] && g_drive_home[d][0] == 'R' && brw_inside(g_drive_home[d] + 1, path)) return true;
    }
    return false;
}

#define TRASH_DIR "0:/coco/trash"

// The name path takes in the trash: NAME.BAS, NAME (2).BAS and so on. The
// caller frees it. NULL if there is none.
static char *trash_name(const char *path) {
    FRESULT fr = f_mkdir(TRASH_DIR);
    if (fr != FR_OK && fr != FR_EXIST) return nullptr;
    const char *leaf = strrchr(path, '/') + 1, *dot = strrchr(leaf, '.');
    int stem = dot && dot != leaf ? (int)(dot - leaf) : (int)strlen(leaf);
    struct ws { FILINFO fi; char to[BRW_PATH_MAX + 24]; } *w = (struct ws *)malloc(sizeof(struct ws));
    if (!w) return nullptr;
    auto name = [&](unsigned k) {
        if (k == 1) snprintf(w->to, sizeof w->to, TRASH_DIR "/%s", leaf);
        else snprintf(w->to, sizeof w->to, TRASH_DIR "/%.*s (%u)%s", stem, leaf, k, leaf + stem);
        return f_stat(w->to, &w->fi) != FR_NO_FILE;      // taken
    };
    // They are numbered in turn, so look in steps: a hundred copies is not a
    // hundred searches.
    unsigned lo = 0, hi = 1;
    while (hi < 60000 && name(hi)) { lo = hi; hi *= 2; }
    while (hi - lo > 1) { unsigned m = (lo + hi) / 2; if (name(m)) lo = m; else hi = m; }
    char *to = name(hi) ? nullptr : strdup(w->to);
    free(w);
    return to;
}

static bool to_trash(const char *path) {
    char *to = trash_name(path);
    FRESULT fr = to ? swn_rename(path, to) : FR_EXIST;
    Serial.printf("[file] %s to %s (%d)\r\n", path, to ? to : "the trash", fr);
    free(to);
    return fr == FR_OK;
}

// ---- KILL (PIZERO-356) ----

static bool in_trash(const char *path) { return !strncasecmp(path, TRASH_DIR "/", sizeof TRASH_DIR); }

// One file: to the trash, or for good if it is there already. 0, or twice a
// BASIC error number.
static int kill_one(const char *path) {
    FILINFO *fi = (FILINFO *)malloc(sizeof *fi);
    if (!fi) return BASIC_E_OM;
    FRESULT fr = f_stat(path, fi);
    bool ro = fr == FR_OK && (fi->fattrib & AM_RDO);
    free(fi);
    if (fr != FR_OK) return fr == FR_NO_FILE || fr == FR_NO_PATH ? BASIC_E_NE : BASIC_E_IO;
    if (ro) return DECBS_E_WP;
    // Something open cannot be moved: a file in use, or a disk in a drive.
    FIL *f = (FIL *)malloc(sizeof *f);
    if (!f) return BASIC_E_OM;
    fr = f_open(f, path, FA_WRITE | FA_OPEN_EXISTING);
    if (fr == FR_OK) f_close(f);
    free(f);
    if (fr != FR_OK) return fr == FR_LOCKED ? BASIC_E_AO : BASIC_E_IO;
    if (!in_trash(path)) return to_trash(path) ? 0 : BASIC_E_IO;
    fr = f_unlink(path);
    Serial.printf("[file] %s deleted (%d)\r\n", path, fr);
    return fr == FR_OK ? 0 : BASIC_E_IO;
}

extern "C" int coco_boot_kill(const char *here, const char *name, bool *for_good, unsigned *count, bool only_count) {
    char path[BRW_PATH_MAX];
    if (!strpbrk(name, "*?")) {
        if (!fnm_find(&coco_boot_files.names, here ? here : BRW_ROOT, name, "", path, sizeof path)) return BASIC_E_NE;
        *for_good = in_trash(path);
        *count = 1;
        return only_count ? 0 : kill_one(path);
    }
    if (!only_count) {                          // the first that matches, one a call
        if (!fnm_find(&coco_boot_files.names, here ? here : BRW_ROOT, name, "", path, sizeof path)) { *count = 0; return 0; }
        *count = 1;
        return kill_one(path);
    }
    *count = 0;
    if (!brw_go(here ? here : BRW_ROOT, name, path, sizeof path)) return BASIC_E_NE;
    char *leaf = strrchr(path, '/') + 1;
    char pat[BRW_PATH_MAX];
    strcpy(pat, leaf);
    brw_up(path);
    if (strpbrk(path, "*?")) return BASIC_E_NE;                 // no wild folders
    struct ws { DIR d; FILINFO fi; } *w = (struct ws *)malloc(sizeof(struct ws));
    if (!w) return BASIC_E_OM;
    FRESULT fr = f_opendir(&w->d, path);
    if (fr == FR_OK) {
        while (f_readdir(&w->d, &w->fi) == FR_OK && w->fi.fname[0])
            if (w->fi.fname[0] != '.' && !(w->fi.fattrib & (AM_DIR | AM_HID | AM_SYS)) && dirc_match(pat, w->fi.fname)) ++*count;
        f_closedir(&w->d);
    }
    free(w);
    *for_good = !strcasecmp(path, TRASH_DIR);
    return *count ? 0 : BASIC_E_NE;
}

struct ff_out { FIL f; char path[BRW_PATH_MAX]; bool add; uint32_t was; };   // add: in place, from was on

static void *ff_create(const char *path, uint8_t *err) {
    coco_boot_keep(nullptr, nullptr, 0);
    struct ff_out *o = (struct ff_out *)malloc(sizeof *o);
    FILINFO *fi = (FILINFO *)malloc(sizeof *fi);
    *err = 0;
    if (!o || !fi) *err = BASIC_E_OM;
    else {
        o->add = false;
        strcpy(o->path, path);
        FRESULT fr = f_stat(path, fi);
        if (fr == FR_OK) {
            strcpy(strrchr(o->path, '/') + 1, "");       // keep the name's own capitals
            size_t l = strlen(o->path);
            if (l + strlen(fi->fname) + 5 > sizeof o->path) *err = DECBS_E_FN;
            else strcpy(o->path + l, fi->fname);
            if (fi->fattrib & AM_RDO) *err = DECBS_E_WP;
            else if (!*err) {                            // is it open, or a disk in a drive?
                fr = f_open(&o->f, o->path, FA_WRITE | FA_OPEN_EXISTING);
                if (fr == FR_OK) f_close(&o->f);
                else *err = fr == FR_LOCKED ? BASIC_E_AO : BASIC_E_IO;
            }
        } else if (fr == FR_INVALID_NAME) *err = DECBS_E_FN;
        else if (fr != FR_NO_FILE) *err = BASIC_E_IO;
        if (!*err) {
            char tmp[BRW_PATH_MAX + 4];
            tmp_path_for(o->path, tmp, sizeof tmp);
            fr = f_open(&o->f, tmp, FA_WRITE | FA_CREATE_ALWAYS);
            if (fr != FR_OK) *err = fr == FR_DENIED ? (uint8_t)DECBS_E_DF : (uint8_t)BASIC_E_IO;
        }
    }
    free(fi);
    if (*err) { Serial.printf("[file] cannot write %s (error %u)\r\n", path, *err / 2); free(o); return nullptr; }
    return o;
}

// PIZERO-354: the card keeps the old length until the file is closed, so a
// power cut leaves it as it was.
static void *ff_append(const char *path, uint32_t *size, uint8_t *err) {
    coco_boot_keep(nullptr, nullptr, 0);
    struct ff_out *o = (struct ff_out *)malloc(sizeof *o);
    if (!o) { *err = BASIC_E_OM; return nullptr; }
    FRESULT fr = f_open(&o->f, path, FA_WRITE | FA_OPEN_EXISTING);
    if (fr == FR_OK) {
        o->add = true;
        o->was = *size = (uint32_t)f_size(&o->f);
        strcpy(o->path, path);
        if ((fr = f_lseek(&o->f, o->was)) == FR_OK) {
            Serial.printf("[file] add to %s, %lu bytes\r\n", path, (unsigned long)o->was);
            return o;
        }
        f_close(&o->f);
    }
    *err = fr == FR_DENIED ? (uint8_t)DECBS_E_WP : fr == FR_LOCKED ? (uint8_t)BASIC_E_AO : (uint8_t)BASIC_E_IO;
    Serial.printf("[file] cannot add to %s: %s\r\n", path, FRESULT_str(fr));
    free(o);
    return nullptr;
}

static bool ff_write(void *f, const uint8_t *in, int n) {
    UINT did = 0;
    return f_write(&((struct ff_out *)f)->f, in, (UINT)n, &did) == FR_OK && did == (UINT)n;
}

static bool ff_finish(void *f, bool keep) {
    struct ff_out *o = (struct ff_out *)f;
    if (o->add) {
        bool ok = keep || (f_lseek(&o->f, o->was) == FR_OK && f_truncate(&o->f) == FR_OK);
        unsigned long n = (unsigned long)f_size(&o->f);
        if (f_close(&o->f) != FR_OK) ok = false;
        Serial.printf("[file] %s %s, %lu bytes\r\n", !ok ? "CANNOT FINISH" : keep ? "added to" : "put back", o->path, n);
        free(o);
        return ok;
    }
    char tmp[BRW_PATH_MAX + 4];
    tmp_path_for(o->path, tmp, sizeof tmp);
    unsigned long n = (unsigned long)f_size(&o->f);
    bool ok = f_close(&o->f) == FR_OK;
    if (keep && ok) {
        char *old = ff_is_file(o->path) ? trash_name(o->path) : nullptr;
        ok = old || !ff_is_file(o->path);
        if (ok) ok = swn_replace(o->path, old) == FR_OK;
        if (old) Serial.printf("[file] %s to %s\r\n", o->path, old);
        free(old);
        Serial.printf("[file] %s %s, %lu bytes\r\n", ok ? "saved" : "NOT RENAMED, left as .tmp:", o->path, n);
    } else {
        f_unlink(tmp);
        Serial.printf("[file] %s not saved\r\n", o->path);
    }
    free(o);
    return ok;
}

static bool ff_writing(void *f, const char *path) { return !strcasecmp(((struct ff_out *)f)->path, path); }

const struct decbs_card coco_boot_files = { ff_folder, { ff_is_file, ff_is_folder, ff_first }, ff_open, ff_read, ff_close,
    ff_locked, ff_create, ff_write, ff_finish, ff_writing, coco_boot_drive_path, ff_append };

// ---- COPY and RENAME (PIZERO-357, 358, copy_command.h) ----

static bool cp_is_disk(unsigned d) { return d < COCO_NDRIVE && g_dsk_open[d] && !g_dsk_dir(d); }

static bool cp_next(const char *folder, const char *pattern, const char *after, char *name, size_t n) {
    struct ws { DIR d; FILINFO fi; } *w = (struct ws *)malloc(sizeof(struct ws));
    if (!w) return false;
    name[0] = 0;
    if (f_opendir(&w->d, folder) == FR_OK) {
        while (f_readdir(&w->d, &w->fi) == FR_OK && w->fi.fname[0]) {
            const char *f = w->fi.fname;
            if (f[0] == '.' || (w->fi.fattrib & (AM_DIR | AM_HID | AM_SYS)) || strlen(f) >= n) continue;
            if (dirc_match(pattern, f) && strcasecmp(f, after) > 0 && (!name[0] || strcasecmp(f, name) < 0)) strcpy(name, f);
        }
        f_closedir(&w->d);
    }
    free(w);
    return name[0] != 0;
}

// Is it, or something in it, what a drive holds or goes back to?
static bool in_a_drive(const char *path) {
    size_t l = strlen(path);
    for (unsigned d = 0; d < COCO_NDRIVE; d++) {
        const char *at[2] = { g_dsk_open[d] ? g_dsk_path[d] : nullptr, g_drive_home[d] ? g_drive_home[d] + 1 : nullptr };
        for (const char *p : at) if (p && !strncasecmp(p, path, l) && (!p[l] || p[l] == '/')) return true;
    }
    return false;
}

static int cp_rename(const char *from, const char *to) {
    if (in_a_drive(from) || !strcasecmp(from, "0:/coco")) return BASIC_E_AO;
    FRESULT fr = swn_rename(from, to);
    Serial.printf("[file] %s renamed %s (%d)\r\n", from, to, fr);
    switch (fr) {
    case FR_OK:           return 0;
    case FR_LOCKED:       return BASIC_E_AO;
    case FR_EXIST:        return COPY_E_AE;
    case FR_INVALID_NAME: return DECBS_E_FN;
    default:              return BASIC_E_IO;
    }
}

const struct copy_env coco_boot_copy = { &coco_boot_files, cp_is_disk, coco_boot_drive_protected, dsk_read_cb, dsk_write_cb,
    cp_next, cp_rename };

// ---- MKDIR and RMDIR (PIZERO-366, folder_command.h) ----

static int fo_make(const char *path) {
    FRESULT fr = f_mkdir(path);
    Serial.printf("[file] folder %s made (%d)\r\n", path, fr);
    switch (fr) {
    case FR_OK:           return 0;
    case FR_EXIST:        return COPY_E_AE;
    case FR_NO_PATH:      return BASIC_E_NE;
    case FR_INVALID_NAME: return DECBS_E_FN;
    case FR_DENIED:       return DECBS_E_DF;
    default:              return BASIC_E_IO;
    }
}

static int fo_remove(const char *path) {
    if (in_a_drive(path) || !strcasecmp(path, "0:/coco")) return BASIC_E_AO;
    FRESULT fr = f_rmdir(path);                     // only ever an empty one
    Serial.printf("[file] folder %s removed (%d)\r\n", path, fr);
    switch (fr) {
    case FR_OK:     return 0;
    case FR_LOCKED: return BASIC_E_AO;
    case FR_DENIED: return DECBS_E_WP;
    default:        return BASIC_E_IO;
    }
}

static bool fo_holds(const char *path, struct folder_holds *h) {
    struct ws { DIR d; FILINFO fi; } *w = (struct ws *)malloc(sizeof(struct ws));
    if (!w) return false;
    FRESULT fr = f_opendir(&w->d, path);
    if (fr == FR_OK) {
        while ((fr = f_readdir(&w->d, &w->fi)) == FR_OK && w->fi.fname[0]) {
            if (w->fi.fname[0] == '.' || (w->fi.fattrib & (AM_HID | AM_SYS))) {
                if (!h->hidden++) snprintf(h->name, sizeof h->name, "%s", w->fi.fname);
            } else if (w->fi.fattrib & AM_DIR) h->folders++;
            else h->files++;
        }
        f_closedir(&w->d);
    }
    free(w);
    return fr == FR_OK;
}

const struct folder_env coco_boot_folders = { &coco_boot_files, cp_is_disk, fo_make, fo_remove, fo_holds };

// ---- INFO (PIZERO-385, info_command.h) ----

extern "C" bool coco_boot_stat(const char *path, struct info_stat *st) {
    FILINFO *fi = (FILINFO *)malloc(sizeof *fi);
    bool ok = fi && f_stat(path, fi) == FR_OK;
    if (ok) { st->size = (uint32_t)fi->fsize; st->date = fi->fdate; st->time = fi->ftime; }
    free(fi);
    return ok;
}

// From what the card says and FatFs already holds: f_getfree would read the
// whole FAT when the count is not known, which takes seconds.
extern "C" void coco_boot_card_room(uint32_t *size_mb, uint32_t *free_mb) {
    *size_mb = *free_mb = 0;
    DIR *d = (DIR *)malloc(sizeof *d);
    if (d && f_opendir(d, "0:/") == FR_OK) {
        const FATFS *fs = d->obj.fs;
        *size_mb = (uint32_t)((uint64_t)(fs->n_fatent - 2) * fs->csize / 2048);
        if (fs->free_clst <= fs->n_fatent - 2) *free_mb = (uint32_t)((uint64_t)fs->free_clst * fs->csize / 2048);
        f_closedir(d);
    }
    free(d);
}

// ---- CD (PIZERO-365, 372): go somewhere, by putting it in the drive ----

// arg as typed. 0, or twice a BASIC error number with the drive as it was.
extern "C" int coco_boot_cd(unsigned drive, const char *arg) {
    if (drive >= COCO_NDRIVE) return BASIC_E_DN;
    struct ws { char to[BRW_PATH_MAX], from[BRW_PATH_MAX]; FILINFO fi; } *w = (struct ws *)malloc(sizeof(struct ws));
    if (!w) return BASIC_E_OM;
    int e = 0;
    const char *here = coco_boot_drive_path(drive);
    snprintf(w->from, sizeof w->from, "%s", here ? here : "");
    if (!brw_go(here, arg, w->to, sizeof w->to)) e = BASIC_E_NE;
    else if (!brw_is_root(w->to)) {
        FRESULT fr = f_stat(w->to, &w->fi);
        if (fr == FR_NO_FILE || fr == FR_NO_PATH || fr == FR_INVALID_NAME) e = BASIC_E_NE;
        else if (fr != FR_OK) e = BASIC_E_IO;
        else {
            // The card's own spelling, where it is the same length (it always is).
            char *leaf = strrchr(w->to, '/') + 1;
            if (strlen(leaf) == strlen(w->fi.fname)) strcpy(leaf, w->fi.fname);
            if (!(w->fi.fattrib & AM_DIR)) {
                if (dirc_kind_of_ext(w->to) != DIRC_DISK) e = BASIC_E_NE;      // a file, but not a place
                for (unsigned d = 0; d < COCO_NDRIVE; d++)                     // one image, two drives: unsafe
                    if (d != drive && g_dsk_open[d] && !strcasecmp(g_dsk_path[d], w->to)) e = BASIC_E_AO;
            }
        }
    }
    if (!e && strcasecmp(w->to, w->from)) {
        if (!g_drive_home[drive]) {
            char *h = (char *)malloc(strlen(w->from) + 2);
            if (h) { h[0] = here && g_dsk_wp(drive) ? 'R' : ' '; strcpy(h + 1, w->from); g_drive_home[drive] = h; }
            else e = BASIC_E_OM;
        }
        bool locked = here && g_dsk_wp(drive), quiet = g_drives_quiet;
        g_drives_quiet = g_mount_lazy = true;
        if (!e && !coco_boot_mount_drive(drive, w->to)) {
            e = BASIC_E_IO;
            if (w->from[0] && coco_boot_mount_drive(drive, w->from) && locked) coco_boot_set_drive_protected(drive, true);
        }
        // Back where F12 put it: with F12's lock.
        const char *h = g_drive_home[drive], *now = coco_boot_drive_path(drive);
        if (h && !strcasecmp(h + 1, now ? now : "")) {
            if (h[0] == 'R') coco_boot_set_drive_protected(drive, true);
            home_forget(drive);
        }
        g_drives_quiet = quiet;
        g_mount_lazy = false;
    }
    free(w);
    return e;
}

// PIZERO-367: DRIVE n,UNLOAD. As CD, it leaves F12's choice to come back to.
extern "C" void coco_boot_unload(unsigned drive) {
    const char *here = coco_boot_drive_path(drive);
    if (!here) return;
    if (!g_drive_home[drive]) {
        char *h = (char *)malloc(strlen(here) + 2);
        if (!h) return;
        h[0] = g_dsk_wp(drive) ? 'R' : ' ';
        strcpy(h + 1, here);
        g_drive_home[drive] = h;
    }
    eject_quiet(drive);
    if (!g_drive_home[drive][1]) home_forget(drive);        // F12 has it empty too
}

// ---- DIR's names (PIZERO-359, dir_command.h): the folder or disk in a drive ----

struct dir_ctx {
    bool img, listing;              // a disk image; a folder being read
    unsigned drive;
    struct dirc_dsk dsk;
    DIR dir;
    FILINFO fi;
    FIL f;
    uint8_t head[512];
    char path[DIRC_NAME], tmp[DIRC_NAME + 96];
};

static int dir_dsk_read(void *ctx, unsigned track, unsigned sector, uint8_t out[256]) {
    return coco_boot_disk_read_sector(((struct dir_ctx *)ctx)->drive, track, sector, out);
}

static int dir_open(void *ctx, unsigned d, const char *arg, char *title, size_t title_n, char *pattern, size_t pattern_n) {
    struct dir_ctx *k = (struct dir_ctx *)ctx;
    memset(k, 0, sizeof *k);
    k->drive = d;
    if (!g_dsk_dir(d) && arg[0] != '/') {
        if (!g_dsk_open[d]) return DIRC_EMPTY;
        k->img = true;
        k->dsk.read = dir_dsk_read; k->dsk.read_ctx = k; k->dsk.path = g_dsk_path[d] + 2;
        return dirc_dsk_open(&k->dsk, d, arg, title, title_n, pattern, pattern_n);
    }
    // "GAMES" is a folder if there is one, else a name; "GAMES/Z*" is both.
    // A leading / starts from the top of the card, whatever the drive holds.
    pattern[0] = 0;
    const char *base = arg[0] == '/' ? "0:/" : g_dsk_path[d];
    while (*arg == '/') arg++;
    if (!brw_go(base, arg, k->path, sizeof k->path)) return BASIC_E_NE;
    if (!brw_is_root(k->path) && arg[0] && (dirc_is_pattern(k->path) || f_stat(k->path, &k->fi) != FR_OK || !(k->fi.fattrib & AM_DIR))) {
        const char *name = strrchr(k->path, '/') + 1;
        if (strlen(name) >= pattern_n) return BASIC_E_NE;
        strcpy(pattern, name);
        brw_up(k->path);
    }
    FRESULT fr = f_opendir(&k->dir, k->path);
    if (fr != FR_OK) return fr == FR_NO_PATH || fr == FR_NO_FILE || fr == FR_INVALID_NAME ? BASIC_E_NE : BASIC_E_IO;
    k->listing = true;
    snprintf(title, title_n, "%s", k->path + 2);
    return 0;
}

static bool dir_rewind(void *ctx) {
    struct dir_ctx *k = (struct dir_ctx *)ctx;
    return k->img ? dirc_dsk_rewind(&k->dsk) : f_rewinddir(&k->dir) == FR_OK;
}

static int dir_next(void *ctx, struct dirc_item *it) {
    struct dir_ctx *k = (struct dir_ctx *)ctx;
    if (k->img) return dirc_dsk_next(&k->dsk, it);
    for (;;) {
        if (f_readdir(&k->dir, &k->fi) != FR_OK) return -1;
        if (!k->fi.fname[0]) return 0;
        if (k->fi.fname[0] != '.' && !(k->fi.fattrib & (AM_HID | AM_SYS))) break;
    }
    snprintf(it->name, sizeof it->name, "%s", k->fi.fname);
    it->size = k->fi.fsize > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)k->fi.fsize;
    it->kind = (k->fi.fattrib & AM_DIR) ? DIRC_FOLDER : DIRC_UNKNOWN;
    return 1;
}

static void dir_kind(void *ctx, struct dirc_item *it) {
    struct dir_ctx *k = (struct dir_ctx *)ctx;
    it->kind = DIRC_DATA;
    if (!brw_join(k->path, it->name, k->tmp, sizeof k->tmp) || f_open(&k->f, k->tmp, FA_READ) != FR_OK) return;
    uint8_t tail[5], type = DECB_T_DATA, ascii = DECB_BINARY;
    UINT hn = 0, tn = 0;
    bool ok = f_read(&k->f, k->head, sizeof k->head, &hn) == FR_OK;
    if (ok && it->size >= 10) ok = f_lseek(&k->f, it->size - 5) == FR_OK && f_read(&k->f, tail, 5, &tn) == FR_OK;
    f_close(&k->f);
    char ext[3];
    dirc_ext(it->name, ext);
    if (ok) decb_sniff(k->head, (int)hn, tn == 5 ? tail : nullptr, it->size, ext, &type, &ascii);
    it->kind = dirc_kind_of_type(type, ascii);
}

static long dir_free_k(void *ctx) {
    struct dir_ctx *k = (struct dir_ctx *)ctx;
    return k->img ? dirc_dsk_free(&k->dsk) : -1;               // counting a card's takes too long
}

static void dir_close(void *ctx) {
    struct dir_ctx *k = (struct dir_ctx *)ctx;
    if (k->listing) f_closedir(&k->dir);
    k->listing = false;
}

const struct dirc_src coco_boot_dir_src = { dir_open, dir_rewind, dir_next, dir_kind, dir_free_k, dir_close };

// ---- the Zero port (PIZERO-397, 398, 399, zero_files.h) ----

struct zc_dir { DIR dir; FILINFO fi; };
static void zc_item(const FILINFO *fi, struct dirc_item *it, uint32_t *when) {
    snprintf(it->name, sizeof it->name, "%s", fi->fname);
    it->size = fi->fsize > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)fi->fsize;
    it->kind = (fi->fattrib & AM_DIR) ? DIRC_FOLDER : DIRC_UNKNOWN;
    *when = (uint32_t)fi->fdate << 16 | fi->ftime;
}
static void *zc_dir_open(const char *path) {
    struct zc_dir *d = (struct zc_dir *)malloc(sizeof *d);
    if (d && f_opendir(&d->dir, path) == FR_OK) return d;
    free(d);
    return nullptr;
}
static int zc_dir_next(void *h, struct dirc_item *it, uint32_t *when) {
    struct zc_dir *d = (struct zc_dir *)h;
    do {
        if (f_readdir(&d->dir, &d->fi) != FR_OK) return -1;
        if (!d->fi.fname[0]) return 0;
    } while (d->fi.fname[0] == '.' || (d->fi.fattrib & (AM_HID | AM_SYS)));
    zc_item(&d->fi, it, when);
    return 1;
}
static void zc_dir_close(void *h) { f_closedir(&((struct zc_dir *)h)->dir); free(h); }
static bool zc_stat(const char *path, struct dirc_item *it, uint32_t *when) {
    FILINFO *fi = (FILINFO *)malloc(sizeof *fi);
    bool ok = fi && f_stat(path, fi) == FR_OK;
    if (ok) zc_item(fi, it, when);
    free(fi);
    return ok;
}
// An image in a drive is read through the drive: FatFs does not open a file
// again that is open for writing. If F12 changes the drive, reading ends.
struct zc_img { int drive; char path[sizeof g_dsk_path[0]]; FIL f; };
static void *zc_img_open(const char *path) {
    struct zc_img *g = (struct zc_img *)malloc(sizeof *g);
    if (!g) return nullptr;
    snprintf(g->path, sizeof g->path, "%s", path);
    for (g->drive = 0; g->drive < COCO_NDRIVE; g->drive++)
        if (g_dsk_open[g->drive] && !g_dsk_dir((unsigned)g->drive) && !strcasecmp(g_dsk_path[g->drive], path)) return g;
    g->drive = -1;
    if (f_open(&g->f, path, FA_READ) == FR_OK) {
        if (f_size(&g->f) % 256 == 0) return g;          // a .DMK is not a plain image
        f_close(&g->f);
    }
    free(g);
    return nullptr;
}
static int zc_img_read(void *h, unsigned track, unsigned sector, uint8_t *out, int count) {
    struct zc_img *g = (struct zc_img *)h;
    FIL *f = &g->f;
    if (g->drive >= 0) {
        if (!g_dsk_open[g->drive] || strcasecmp(g_dsk_path[g->drive], g->path)) return 1;
        if (g_dsk_dmk(g->drive)) {                       // its sectors are not in a row
            for (int i = 0; i < count; i++)
                if (coco_boot_disk_read_sector((unsigned)g->drive, track, sector + (unsigned)i, out + 256 * i)) return 1;
            return 0;
        }
        f = &g_dsk_file[g->drive];
    }
    if (track > 34 || sector < 1 || sector + (unsigned)count > 19) return 1;
    UINT want = (UINT)count * 256, got = 0;
    if (f_lseek(f, (FSIZE_t)(track * 18 + sector - 1) * 256) != FR_OK) return 1;
    return f_read(f, out, want, &got) != FR_OK || got != want;
}
static void zc_img_close(void *h) { if (((struct zc_img *)h)->drive < 0) f_close(&((struct zc_img *)h)->f); free(h); }
struct zf_card coco_boot_zero = { &coco_boot_files, zc_dir_open, zc_dir_next, zc_dir_close, zc_stat,
    zc_img_open, zc_img_read, zc_img_close, nullptr };
const size_t coco_boot_dir_ctx_size = sizeof(struct dir_ctx);

#include "text_card.h"          // card_code / card_center_col, host-tested

// Each cell: a glyph index into font_6847t2 (bits 0-6) and CARD_INVERSE.
static uint8_t g_card[CARD_ROWS][CARD_COLS];

extern "C" void coco_boot_card_clear(void) {
    memset(g_card, CARD_SPACE, sizeof g_card);
}

extern "C" void coco_boot_card_text(int col, int row, const char *s) {
    if (!s || row < 0 || row >= CARD_ROWS) return;
    for (int c = col; c < CARD_COLS && *s; c++, s++)
        if (c >= 0) g_card[row][c] = card_code(*s);
}

// PIZERO-81b: inverse video for a whole row (the overlay's selection and
// title bars), as the 6847 draws it: paper-colored glyphs on an ink bar.
// Bit 7 of a card cell is free, since glyph indexes are $00-$7F.
#define CARD_INVERSE 0x80
extern "C" void coco_boot_card_invert_row(int row) {
    if (row < 0 || row >= CARD_ROWS) return;
    for (int c = 0; c < CARD_COLS; c++) g_card[row][c] |= CARD_INVERSE;
}

// PIZERO-146: the editor's cursor, one cell in inverse.
extern "C" void coco_boot_card_invert_cell(int col, int row) {
    if (row < 0 || row >= CARD_ROWS || col < 0 || col >= CARD_COLS) return;
    g_card[row][col] ^= CARD_INVERSE;
}

extern "C" void coco_boot_card_center(int row, const char *s) {
    if (!s) return;
    int len = 0;
    while (s[len]) len++;
    coco_boot_card_text(card_center_col(len), row, s);
}

// Render the card into the framebuffer, ink on paper. PIZERO-256: in the
// factory colors, green on black, whatever a program or a color setting has
// done to the machine's palette (it used the live palette, so a recolored
// green could leave the overlay unreadable). The machine's palette is not
// touched, so its colors are as they were when the card goes away.
#define CARD_INK   0x07E0      // the VDG's green
#define CARD_PAPER 0x0000      // black
// Draw `s` wrapped into the card from `row` down, at most `max_rows` rows.
// Returns the row after the last one used, so a caller can stack blocks.
extern "C" int coco_boot_card_wrap(int col, int row, int width, int max_rows,
                                   const char *s) {
    if (width <= 0 || width > CARD_COLS - col) width = CARD_COLS - col;
    int r = row;
    while (s && *s && r < CARD_ROWS && (r - row) < max_rows) {
        const char *next = s;
        int len = card_wrap_next(s, width, &next);
        for (int i = 0; i < len && (col + i) < CARD_COLS; i++)
            g_card[r][col + i] = card_code(s[i]);
        s = next;
        r++;
    }
    return r;
}

extern "C" void coco_boot_card_present(uint16_t *fb) {
    const uint16_t ink = CARD_INK;
    const uint16_t paper = CARD_PAPER;
    for (int r = 0; r < CARD_ROWS; r++) {
        for (int sub = 0; sub < 12; sub++) {
            int y = r * 12 + sub;
            if (y >= COCO_VDG_H) break;
            uint16_t *frow = &fb[(PIZERO_Y0 + y) * PIZERO_FB_W + PIZERO_X0];
            for (int c = 0; c < CARD_COLS; c++) {
                uint8_t cell = g_card[r][c];
                uint8_t glyph = font_6847t2[(cell & 0x7F) * 12 + sub];
                uint16_t fg = (cell & CARD_INVERSE) ? paper : ink;
                uint16_t bg = (cell & CARD_INVERSE) ? ink : paper;
                uint16_t *px = &frow[c * 8];
                for (int b = 0; b < 8; b++)
                    px[b] = (glyph & (0x80 >> b)) ? fg : bg;
            }
        }
    }
}

extern "C" void coco_boot_card_present8(uint8_t *fb, uint16_t *pal565, int base) {
    pal565[base] = CARD_INK;          // the card's own two slots
    pal565[base + 1] = CARD_PAPER;
    const uint8_t ink = (uint8_t)base, paper = (uint8_t)(base + 1);
    for (int r = 0; r < CARD_ROWS; r++) {
        for (int sub = 0; sub < 12; sub++) {
            int y = r * 12 + sub;
            if (y >= COCO_VDG_H) break;
            uint8_t *frow = &fb[(PIZERO_Y0 + y) * (2 * PIZERO_FB_W) + 2 * PIZERO_X0];
            for (int c = 0; c < CARD_COLS; c++) {
                uint8_t cell = g_card[r][c];
                uint8_t glyph = font_6847t2[(cell & 0x7F) * 12 + sub];
                uint8_t fg = (cell & CARD_INVERSE) ? paper : ink;
                uint8_t bg = (cell & CARD_INVERSE) ? ink : paper;
                uint8_t *px = &frow[c * 16];
                for (int b = 0; b < 8; b++)
                    px[2 * b] = px[2 * b + 1] = (glyph & (0x80 >> b)) ? fg : bg;
            }
        }
    }
}

extern "C" void coco_boot_blit_vdg_pizero(uint16_t *fb) {
    coco_boot_blit_vdg_pizero_src(coco_machine_get_vdg_buffer(), fb);
}
