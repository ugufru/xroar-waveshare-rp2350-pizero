// disk_overlay.cpp: the F12 overlay (PIZERO-81, PIZERO-114, PIZERO-136).
//
// F12 shows the four drives (PIZERO-293). Left/Right go on to the lists:
// programs (.bin), cartridges, text files, and the INFO page.
//
//   DRIVES      what is in each drive. ENTER opens the card browser on it,
//               Delete empties it, W locks it, TAB edits its disk's settings,
//               0-3 go straight to a drive's browser.
//   (browser)   one folder of the card: its folders and disk images. ENTER
//               opens a folder or puts a disk in the drive and goes back to
//               DRIVES; USE THIS FOLDER puts the folder itself in (PIZERO-290).
//               0-3 put the highlighted disk or folder in that drive and
//               stay. Left goes up, Right into a folder. N makes a blank disk
//               here, R renames one. ESC goes back to DRIVES.
//   PROGRAMS    ENTER cold-boots and loads and runs the .bin directly.
//   CARTRIDGES  ENTER installs the cartridge and cold-boots into it.
//   All         ESC goes back to the running program untouched, as does the
//               F key of the list on show (F9 programs, F10 cartridges,
//               F11 files, F12 drives; PIZERO-153). CTRL-ESC, or Start on
//               a pad, reboots the CoCo with the drives as they are; with the
//               overlay closed it asks first.
//
// Changing a drive never resets anything: it is a hot swap.
//
// Layout on the 32x16 card:
//
//   row 0      title bar, inverse, naming the list
//   rows 1-14  one entry per row, the selected row inverse (DRIVES: four
//              rows, then the keys)
//   row 15     status: the key legend, or what the last key did
//
// Everything here runs on core 0 from the USB host task or loop(), with the
// machine paused, so mounting a file never races an FDC read. Launching is
// the caller's (main.cpp owns the ROM buffers and the boot sequence): the
// overlay only asks, and closes if the request is accepted.

#include <Arduino.h>
#include <stdio.h>
#include <string.h>

#include "disk_overlay.h"
#include "overlay_keys.h"
#include "dsk_catalog.h"
#include "drive_browse.h"
#include "text_card.h"
#include "coco_boot.h"
#include "coco_machine.h"
#include "text_editor.h"
#include "text_edit_keys.h"          // tek_ascii, for the new-disk name (PIZERO-193)
#include "settings.h"
#include "file_templates.h"

#define OVL_NDRIVE 4

// The three catalogue lists, then FILES (PIZERO-146): text files to edit.
// PIZERO-296: FILES is settings.txt and autorun.txt, then every text file
// under /coco, scanned into the shared catalogue as kind CAT_TEXT.
#define OVL_FILES  CAT_TEXT
#define OVL_INFO   (CAT_KINDS + 1)      // PIZERO-156: firmware and board facts
#define OVL_LISTS  (CAT_KINDS + 2)
// PIZERO-153: the F keys name lists by overlay_keys.h's numbers.
static_assert(OVK_LIST_DSK == CAT_DSK && OVK_LIST_BIN == CAT_BIN &&
              OVK_LIST_CART == CAT_CART && OVK_LIST_FILES == OVL_FILES &&
              OVK_LIST_INFO == OVL_INFO,
              "overlay_keys.h list numbers must match the overlay's lists");
static const char *const k_title[OVL_LISTS]  = { OVL_TITLE_DSK,  OVL_TITLE_BIN,  OVL_TITLE_CART,  OVL_TITLE_FILES,  OVL_TITLE_INFO };
static const char *const k_legend[OVL_LISTS] = { OVL_LEGEND_DSK, OVL_LEGEND_BIN, OVL_LEGEND_CART, OVL_LEGEND_FILES, OVL_LEGEND_INFO };

// The files the editor can open. Listed whether or not they exist yet: the
// editor starts a missing one from a template (NULL: the settings template,
// generated from the defaults). `tidy`: a settings file, opened comments
// first and then sorted by name (PIZERO-181).
// `view`: opened read-only. PIZERO-313: drives.txt is edited like any text
// file; it is read at boot, and a mount, eject or lock in F12 rewrites it.
struct ovl_file { const char *name, *path, *tmpl; bool tidy, view; };
static const struct ovl_file k_files[] = {
    { "SETTINGS.TXT", "0:/coco/settings.txt", nullptr,          true,  false },
    { "AUTORUN.TXT",  "0:/coco/autorun.txt",  AUTORUN_TEMPLATE, false, false },   // PIZERO-147
    { "DRIVES.TXT",   "0:/coco/drives.txt",   "",               false, false },   // PIZERO-312/313: read at boot
};
#define OVL_NFILES ((int)(sizeof k_files / sizeof k_files[0]))
static const char *const k_empty[CAT_KINDS]  = { "",  OVL_EMPTY_BIN,  OVL_EMPTY_CART };

static struct ovk_state g_ovk;
static disk_overlay_present_fn g_present;
static disk_overlay_launch_fn  g_launch;
static disk_overlay_info_fn    g_info;       // PIZERO-156
static int  g_kind = CAT_DSK;   // the list on show; kept between openings
static int  g_top;              // first visible list row
static bool g_dirty;
static char g_status[CARD_COLS + 1];
static bool g_edit_only;        // PIZERO-378: opened by EDIT, with no list under the editor

static void set_status(const char *s) {
    snprintf(g_status, sizeof g_status, "%s", s);
    g_dirty = true;
}

// PIZERO-293: the card browser, over DRIVES.
static bool     g_browse;
static unsigned g_bdrive;                     // the drive being filled
static char     g_dir[BRW_PATH_MAX] = "";     // the folder on show, kept between openings
static char     g_path[BRW_PATH_MAX];         // an entry's path (not on the USB handler's stack)

static void legend(void) { set_status(g_browse ? OVL_LEGEND_BROWSE : k_legend[g_kind]); }

// The browser's rows: USE THIS FOLDER, ".." below the top, then the list.
static int browse_fixed(void) { return brw_is_root(g_dir) ? 1 : 2; }

// Row i's catalogue entry, or NULL for a fixed row.
static const struct dsk_entry *browse_entry(int i) {
    const struct dsk_catalog *cat = coco_boot_dsk_catalog();
    i -= browse_fixed();
    return (cat && i >= 0 && i < cat->n) ? &cat->e[i] : nullptr;
}

// The first drive holding this path, or -1.
static int drive_holding(const char *path) {
    static char p[BRW_PATH_MAX];
    for (int d = 0; d < OVL_NDRIVE; d++) {
        const char *q = coco_boot_drive_path((unsigned)d);
        if (q && brw_norm(q, p, sizeof p) && !strcasecmp(p, path)) return d;
    }
    return -1;
}

// "0 NAME.DSK", "2 /coco/basic/", with LOCK at the right when read-only.
static void draw_drives(void) {
    for (int d = 0; d < OVL_NDRIVE; d++) {
        char line[CARD_COLS + 1], name[CARD_COLS + 1];
        const char *p = coco_boot_drive_path((unsigned)d);
        bool lock = p && coco_boot_drive_protected((unsigned)d);
        int width = CARD_COLS - 2 - (lock ? 5 : 0);
        if (!p) snprintf(name, sizeof name, "(EMPTY)");
        else if (coco_boot_drive_is_dir((unsigned)d)) {
            brw_fit(p, name, width - 1);
            size_t l = strlen(name);
            if (l && name[l - 1] != '/') strcpy(name + l, "/");
        } else snprintf(name, (size_t)width + 1, "%s", brw_leaf(p));
        snprintf(line, sizeof line, "%d %-*s%s", d, width, name, lock ? " LOCK" : "");
        coco_boot_card_text(0, 2 + d, line);
        if (d == g_ovk.sel) coco_boot_card_invert_row(2 + d);
    }
    for (int i = 0; i < OVL_HELP_LINES; i++) coco_boot_card_text(0, 8 + i, k_ovl_drives_help[i]);
}

static void draw_browse(void) {
    int n = g_ovk.n, fixed = browse_fixed();
    g_top = ovk_top(g_ovk.sel, g_top, n);
    for (int r = 0; r < OVK_ROWS && g_top + r < n; r++) {
        int i = g_top + r;
        char line[CARD_COLS + 1];
        const struct dsk_entry *e = browse_entry(i);
        if (i == 0) snprintf(line, sizeof line, "  " OVL_USE_FOLDER);
        else if (i < fixed) snprintf(line, sizeof line, "  ..");
        else if (!e) line[0] = '\0';
        else {
            int d = brw_join(g_dir, e->name, g_path, sizeof g_path) ? drive_holding(g_path) : -1;
            bool folder = e->dir == DSK_DIR_FOLDER;
            snprintf(line, sizeof line, "%c %.*s%s", d >= 0 ? '0' + d : ' ',
                     folder ? CARD_COLS - 3 : CARD_COLS - 2, e->name, folder ? "/" : "");
        }
        coco_boot_card_text(0, 1 + r, line);
        if (i == g_ovk.sel) coco_boot_card_invert_row(1 + r);
    }
}

static void draw_confirm(void) {
    char line[CARD_COLS + 1], name[CARD_COLS + 1];
    const char *p = coco_boot_drive_path(0);
    coco_boot_card_center(4, OVL_REBOOT_ASK);
    brw_fit(!p ? "(EMPTY)" : coco_boot_drive_is_dir(0) ? p : brw_leaf(p), name, CARD_COLS - 9);
    snprintf(line, sizeof line, "DRIVE 0: %s", name);
    coco_boot_card_center(6, line);
    coco_boot_card_text(8, 9, OVL_REBOOT_YES);
    coco_boot_card_text(8, 10, OVL_REBOOT_NO);
}

// PIZERO-296: FILES row i: the fixed files first, then the scanned ones.
static const char *files_name(const struct dsk_catalog *cat, int i) {
    if (i < OVL_NFILES) return k_files[i].name;
    i -= OVL_NFILES;
    return (cat && cat->kind == CAT_TEXT && i < cat->n) ? cat->e[i].name : "";
}

static void draw(void) {
    const struct dsk_catalog *cat = coco_boot_dsk_catalog();
    coco_boot_card_clear();
    if (g_ovk.confirm) {
        draw_confirm();
        coco_boot_card_text(0, CARD_ROWS - 1, g_status);
        if (g_present) g_present();
        g_dirty = false;
        return;
    }
    if (g_browse) {
        char title[CARD_COLS + 1], where[CARD_COLS + 1];
        brw_fit(g_dir, where, CARD_COLS - 13);
        snprintf(title, sizeof title, "< DRIVE %u: %s >", g_bdrive, where);
        coco_boot_card_center(0, title);
    } else coco_boot_card_center(0, k_title[g_kind]);
    coco_boot_card_invert_row(0);

    if (g_browse) {
        draw_browse();
    } else if (g_kind == CAT_DSK) {
        draw_drives();
    } else if (g_kind == OVL_INFO) {
        char lines[CARD_ROWS - 2][CARD_COLS + 1];
        int n = g_info ? g_info(lines, CARD_ROWS - 2) : 0;
        for (int i = 0; i < n; i++) coco_boot_card_text(0, 1 + i, lines[i]);
    } else if (g_kind == OVL_FILES) {
        int n = g_ovk.n;
        g_top = ovk_top(g_ovk.sel, g_top, n);
        for (int r = 0; r < OVK_ROWS && g_top + r < n; r++) {
            int i = g_top + r;
            char line[CARD_COLS + 1];
            snprintf(line, sizeof line, "%s", files_name(cat, i));   // clipped to the row
            coco_boot_card_text(0, 1 + r, line);
            if (i == g_ovk.sel) coco_boot_card_invert_row(1 + r);
        }
    } else if (!cat || cat->n == 0) {             // PIZERO-273: no list without memory
        coco_boot_card_wrap(2, 3, 28, 6, cat ? k_empty[g_kind] : OVL_NO_MEMORY);
    } else {
        g_top = ovk_top(g_ovk.sel, g_top, cat->n);
        for (int r = 0; r < OVK_ROWS && g_top + r < cat->n; r++) {
            int i = g_top + r;
            char line[CARD_COLS + 1];
            dsk_cat_display_name(cat->e[i].name, line, CARD_COLS);
            coco_boot_card_text(0, 1 + r, line);
            if (i == g_ovk.sel) coco_boot_card_invert_row(1 + r);
        }
    }
    coco_boot_card_text(0, CARD_ROWS - 1, g_status);
    if (g_present) g_present();
    g_dirty = false;
}

// Rescan the list on show. A skipped-file notice replaces the legend until
// the next key, so it cannot hide the controls for good.
static void load_list(void) {
    g_browse = g_ovk.nested = false;
    if (g_kind == OVL_INFO)  { ovk_set_count(&g_ovk, 0); legend(); return; }
    if (g_kind == CAT_DSK)   { ovk_set_count(&g_ovk, OVL_NDRIVE); legend(); return; }
    int n = coco_boot_rescan(g_kind);                   // FILES: CAT_TEXT (PIZERO-296)
    ovk_set_count(&g_ovk, g_kind == OVL_FILES ? OVL_NFILES + n : n);
    const struct dsk_catalog *cat = coco_boot_dsk_catalog();
    if (!cat) {
        set_status(OVL_NO_MEMORY);
    } else if (cat->skipped_long) {
        char msg[CARD_COLS + 1];
        snprintf(msg, sizeof msg, OVL_SKIPPED, cat->skipped_long);
        set_status(msg);
    } else {
        legend();
    }
}

// Show the folder g_dir, with the cursor on `on` if it is there. A folder
// that cannot be read gives way to /coco, then to the top of the card.
static void browse_load(const char *on) {
    int n = g_dir[0] ? coco_boot_browse(g_dir) : -1;
    if (n < 0) { strcpy(g_dir, "0:/coco"); n = coco_boot_browse(g_dir); }
    if (n < 0) { strcpy(g_dir, BRW_ROOT);  n = coco_boot_browse(g_dir); }
    g_browse = g_ovk.nested = true;
    g_top = 0;
    ovk_set_count(&g_ovk, browse_fixed() + (n < 0 ? 0 : n));
    g_ovk.sel = n > 0 ? browse_fixed() : 0;      // not USE THIS FOLDER: a second ENTER must not take it
    g_ovk.held = 0;
    const struct dsk_catalog *cat = coco_boot_dsk_catalog();
    int i = (cat && on && on[0]) ? dsk_cat_find_name(cat, on) : -1;
    if (i >= 0) g_ovk.sel = browse_fixed() + i;
    int missed = cat ? cat->skipped_long + cat->skipped_full : 0;
    if (n < 0) set_status("CANNOT READ THE CARD");
    else if (missed) { char m[CARD_COLS + 1]; snprintf(m, sizeof m, OVL_MORE, missed); set_status(m); }
    else legend();
}

// ENTER on a drive: the browser, in the folder its disk came from and on it.
// An empty drive opens the folder last shown, /coco/dsk at first.
static void browse_open(unsigned d) {
    static char on[DSK_NAME_MAX];
    on[0] = '\0';
    g_bdrive = d;
    const char *p = coco_boot_drive_path(d);
    if (p && brw_norm(p, g_path, sizeof g_path) && !brw_is_root(g_path)) {
        snprintf(on, sizeof on, "%s", brw_leaf(g_path));
        brw_up(g_path);
        strcpy(g_dir, g_path);
    } else if (!g_dir[0]) strcpy(g_dir, cat_kind_dir(CAT_DSK));
    browse_load(on);
}

// Back to the drives, the cursor on the one that was being filled.
static void browse_close(void) {
    coco_boot_catalog_release();
    load_list();
    g_ovk.sel = (int)g_bdrive;
    g_top = 0;
}

static void browse_up(void) {
    static char left[DSK_NAME_MAX];
    snprintf(left, sizeof left, "%s", brw_leaf(g_dir));
    if (brw_up(g_dir)) browse_load(left);
}

static bool browse_into(const struct dsk_entry *e) {
    if (!e || e->dir != DSK_DIR_FOLDER) return false;
    if (!brw_join(g_dir, e->name, g_path, sizeof g_path)) { set_status("THAT PATH IS TOO LONG"); return true; }
    strcpy(g_dir, g_path);
    browse_load(nullptr);
    return true;
}

// Put g_path in drive d. The list's 8 KB goes back first: a folder drive
// needs memory of its own.
static bool put_in_drive(unsigned d) {
    coco_boot_catalog_release();
    return coco_boot_mount_drive(d, g_path);
}

static void say_drive(unsigned d, bool ok) {
    char msg[CARD_COLS + 1];
    if (ok) snprintf(msg, sizeof msg, "DRIVE %u CHANGED, NO REBOOT", d);
    else    snprintf(msg, sizeof msg, "CANNOT OPEN IT: DRIVE %u EMPTY", d);
    set_status(msg);
}

static void browse_enter(void) {
    int i = g_ovk.sel;
    const struct dsk_entry *e = browse_entry(i);
    if (i > 0 && i < browse_fixed()) { browse_up(); return; }
    if (i > 0 && (!e || browse_into(e))) return;
    if (i == 0) strcpy(g_path, g_dir);
    else if (!brw_join(g_dir, e->name, g_path, sizeof g_path)) { set_status("THAT PATH IS TOO LONG"); return; }
    bool ok = put_in_drive(g_bdrive);
    browse_close();
    say_drive(g_bdrive, ok);
}

// A digit in the browser: the highlighted disk or folder into that drive,
// and stay, so several drives can be filled from one folder.
static void browse_digit(unsigned d) {
    static char on[DSK_NAME_MAX];
    int sel = g_ovk.sel, top = g_top;
    const struct dsk_entry *e = browse_entry(sel);
    if (sel > 0 && !e) return;                      // ".."
    on[0] = '\0';
    if (e) snprintf(on, sizeof on, "%s", e->name);
    if (!e) strcpy(g_path, g_dir);
    else if (!brw_join(g_dir, e->name, g_path, sizeof g_path)) { set_status("THAT PATH IS TOO LONG"); return; }
    bool ok = put_in_drive(d);
    browse_load(on);
    if (!e) g_ovk.sel = 0;                           // it was USE THIS FOLDER
    g_top = top;
    say_drive(d, ok);
}

// On open, and in DRIVES, put the cursor on the drive the program last used,
// so F12 straight after a disk error lands on the drive concerned.
static void open_now(void) {
    coco_machine_release_all_keys();      // nothing stays held in BASIC
    coco_boot_flush_drives();             // PIZERO-66: pending writes land before a swap
    load_list();                          // a swapped card is seen at once
    if (g_kind == CAT_DSK) {
        unsigned d = coco_machine_fdc_drive();
        g_ovk.sel = d < OVL_NDRIVE ? (int)d : 0;
    }
    Serial.printf("[overlay] open: list %d, %d entries\r\n", g_kind, g_ovk.n);
}

// Show list `kind`, from its top. The key logic is told, so the F key of
// the list now on show closes the overlay.
static void go_to_list(int kind) {
    g_kind = kind;
    g_ovk.list = kind;
    g_ovk.sel = 0;
    g_top = 0;
    load_list();
}

static void switch_kind(int dir) {
    go_to_list((g_kind + dir + OVL_LISTS) % OVL_LISTS);
}

static void eject_drive(void) {
    if (g_kind != CAT_DSK || g_browse) return;
    coco_boot_eject_drive((unsigned)g_ovk.sel);
    char msg[CARD_COLS + 1];
    snprintf(msg, sizeof msg, "DRIVE %d EMPTY", g_ovk.sel);
    set_status(msg);
}

// PIZERO-66: W flips the highlighted drive's write-protect tab. A read-only
// file, or a folder (until PIZERO-292), cannot be unlocked from here.
static void toggle_protect(void) {
    if (g_kind != CAT_DSK || g_browse) return;
    unsigned d = (unsigned)g_ovk.sel;
    char msg[CARD_COLS + 1];
    bool on = !coco_boot_drive_protected(d);
    if (!coco_boot_drive_path(d)) snprintf(msg, sizeof msg, "DRIVE %u IS EMPTY", d);
    else if (coco_boot_set_drive_protected(d, on))
        snprintf(msg, sizeof msg, "DRIVE %u %s", d, on ? "LOCKED: READ-ONLY" : "WRITABLE");
    else snprintf(msg, sizeof msg, "DRIVE %u: FILE IS READ-ONLY", d);
    set_status(msg);
}

// PIZERO-193: N asks for a name in the status row, then makes the blank
// disk and lands on it, so 0-3 mounts it. PIZERO-196: R asks the same way,
// pre-filled, and renames. Letters, digits, space, - and _, as typed, up
// to 24 (what the row holds); Backspace, Enter, Esc.
#define NEW_NAME_MAX 24
static bool    g_naming;
static bool    g_renaming;                 // the prompt is R's, not N's
static char    g_new_name[NEW_NAME_MAX + 1];
static int     g_rename_sel;               // the entry R is renaming
static uint8_t g_naming_prev[6];

static void naming_show(void) {
    char msg[CARD_COLS + 1];
    snprintf(msg, sizeof msg, "NAME: %s_", g_new_name);
    set_status(msg);
}

static void new_disk(void) {
    if (!g_browse) return;
    g_naming = true;
    g_renaming = false;
    g_new_name[0] = '\0';
    naming_show();
}

static void rename_disk(void) {
    const struct dsk_entry *e = g_browse ? browse_entry(g_ovk.sel) : nullptr;
    if (!e) return;
    if (e->dir == DSK_DIR_FOLDER) { set_status("ONLY DISKS CAN BE RENAMED"); return; }
    g_rename_sel = g_ovk.sel;
    snprintf(g_new_name, sizeof g_new_name, "%s", e->name);
    size_t l = strlen(g_new_name);
    if (l > 4 && (!strcasecmp(g_new_name + l - 4, ".dsk") || !strcasecmp(g_new_name + l - 4, ".dmk")))
        g_new_name[l - 4] = '\0';
    g_naming = true;
    g_renaming = true;
    naming_show();
}

static void new_disk_commit(void) {
    static char name[NEW_NAME_MAX + 8];
    char msg[CARD_COLS + 1];
    int rc;
    if (g_renaming) {
        const struct dsk_entry *e = browse_entry(g_rename_sel);
        if (!e || !brw_join(g_dir, e->name, g_path, sizeof g_path)) return;
        rc = coco_boot_rename_dsk(g_path, g_new_name, name, sizeof name);
    } else {
        rc = coco_boot_create_blank_dsk(g_dir, g_new_name, name, sizeof name);
    }
    if (rc == COCO_NEWDSK_EXISTS) { snprintf(msg, sizeof msg, "%s ALREADY EXISTS", name); set_status(msg); return; }
    if (rc != 0) { set_status(g_renaming ? "CANNOT RENAME IT: SD CARD?" : "CANNOT MAKE THE DISK: SD CARD?"); return; }
    browse_load(name);
    snprintf(msg, sizeof msg, g_renaming ? "RENAMED TO %s" : "MADE %s", name);
    set_status(msg);
}

// The prompt's keys. Returns when the prompt has closed, with the report
// recorded as the list's previous one so the closing key is not re-read.
static void naming_key(uint8_t mods, const uint8_t codes[6]) {
    bool shift = (mods & 0x22) != 0;
    for (int i = 0; i < 6; i++) {
        uint8_t c = codes[i];
        if (!c || memchr(g_naming_prev, c, 6)) continue;      // held from before
        if (c == HK_ESC) {
            g_naming = false; legend();
        } else if (c == HK_ENTER || c == HK_KP_ENTER) {
            if (!g_new_name[0]) continue;
            g_naming = false;
            new_disk_commit();
        } else if (c == 0x2A) {                                 // Backspace
            size_t l = strlen(g_new_name);
            if (l) g_new_name[l - 1] = '\0';
            naming_show();
        } else {
            char ch = tek_ascii(c, shift);
            bool okch = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')
                        || ch == '-' || ch == '_' || (ch == ' ' && g_new_name[0]);
            size_t l = strlen(g_new_name);
            if (okch && l < NEW_NAME_MAX) { g_new_name[l] = ch; g_new_name[l + 1] = '\0'; naming_show(); }
        }
        if (!g_naming) break;
    }
    memcpy(g_naming_prev, codes, 6);
    if (!g_naming) { memcpy(g_ovk.prev, codes, 6); g_ovk.held = 0; }
}

// PIZERO-296: may the editor open this file without changing what it does
// not show? If not, say why on the status row and return false. Nothing is
// opened cut short, and a CR file waits for PIZERO-295, since today's editor
// would join its lines and save them back with LF.
static bool editable(const char *path) {
    char msg[CARD_COLS + 1];
    if (strlen(path) + 5 > 96) { set_status("PATH TOO LONG TO EDIT"); return false; }   // .tmp, g_path
    uint32_t size = 0;
    switch (coco_boot_text_check(path, TED_MAX, &size)) {
    case COCO_TEXT_OK: case COCO_TEXT_MISSING: return true;
    case COCO_TEXT_TOO_BIG:
        snprintf(msg, sizeof msg, "TOO BIG: %lu KB, LIMIT 4 KB", (unsigned long)((size + 1023) / 1024));
        set_status(msg);
        return false;
    case COCO_TEXT_CR: return true;          // PIZERO-295: the editor keeps CR now
    case COCO_TEXT_BINARY: set_status("NOT A TEXT FILE"); return false;
    default:           set_status("CANNOT READ IT: SD CARD?"); return false;
    }
}

// CoCo source opens in upper case like the BASIC prompt; prose in lower.
static bool caps_for(const char *name) {
    const char *ext = strrchr(name, '.');
    return ext && (!strcasecmp(ext, ".bas") || !strcasecmp(ext, ".asm"));
}

// PIZERO-309: a text file inside a mounted disk opens read-only, read through
// the FDC's own sector path; saving it back into the image is not done here.
struct disk_file { unsigned drive; const char *name; };
static int fill_disk_file(void *ctx, char *buf, uint32_t max, uint32_t *len) {
    const struct disk_file *f = (const struct disk_file *)ctx;
    return coco_boot_dsk_read_text(f->drive, f->name, buf, max, len);
}

static void view_disk_file(int d, const char *name, const uint8_t codes[6]) {
    struct disk_file f = { (unsigned)d, name };
    int rc = text_editor_open_view(name, fill_disk_file, &f);
    if (rc == COCO_TEXT_OK) { text_editor_hold(codes); return; }
    if (rc == COCO_TEXT_TOO_BIG) set_status("TOO BIG TO SHOW: LIMIT 4 KB");
    else if (rc == COCO_TEXT_MISSING) set_status("NOT ON THE DISK NOW");
    else set_status("CANNOT READ IT FROM THE DISK");
}

// PIZERO-312: a card file shown read-only through the PIZERO-309 view.
static int fill_card_file(void *ctx, char *buf, uint32_t max, uint32_t *len) {
    return coco_boot_read_text((const char *)ctx, buf, max, len);
}

static void view_card_file(const char *path, const char *title, const uint8_t codes[6]) {
    int rc = text_editor_open_view(title, fill_card_file, (void *)path);
    if (rc == COCO_TEXT_OK) { text_editor_hold(codes); return; }
    set_status(rc == COCO_TEXT_MISSING ? "NOT ON THE CARD YET"
             : rc == COCO_TEXT_TOO_BIG ? "TOO BIG TO SHOW: LIMIT 4 KB" : "CANNOT READ IT: SD CARD?");
}

// PIZERO-146/147: ENTER in FILES opens the editor over the list. A missing
// file starts from its template: every setting at its default for
// settings.txt, commented examples for autorun.txt. PIZERO-296: the rest of
// the list is every text file under /coco, opened as it is.
static void edit_file(const uint8_t codes[6]) {
    int i = g_ovk.sel;
    if (i < 0 || i >= g_ovk.n) return;
    if (i < OVL_NFILES) {
        if (k_files[i].view) { view_card_file(k_files[i].path, k_files[i].name, codes); return; }
        if (!editable(k_files[i].path)) return;
        static char gen[1024];               // PIZERO-164: the pad lines made it longer
        const char *tmpl = k_files[i].tmpl;
        if (!tmpl) { settings_template(gen, sizeof gen); tmpl = gen; }
        bool caps = !k_files[i].tidy;        // settings: lower case; autorun: BASIC's upper
        if (text_editor_open(k_files[i].path, k_files[i].name, tmpl, k_files[i].tidy, caps))
            text_editor_hold(codes);         // the ENTER that opened it is not typed
        return;
    }
    const struct dsk_catalog *cat = coco_boot_dsk_catalog();
    if (!cat || cat->kind != CAT_TEXT) return;
    int d = dsk_cat_drive(cat, i - OVL_NFILES);
    if (d >= 0) { view_disk_file(d, cat->e[i - OVL_NFILES].name, codes); return; }   // PIZERO-309
    char path[DSK_NAME_MAX + 16];
    if (!dsk_cat_path(cat, i - OVL_NFILES, path, sizeof path)) return;
    if (!editable(path)) return;
    const char *leaf = text_cat_leaf(cat->e[i - OVL_NFILES].name);
    if (text_editor_open(path, leaf, "", false, caps_for(leaf)))
        text_editor_hold(codes);
    else
        set_status("CANNOT OPEN IT");
}

// PIZERO-154: Tab on a disk, program or cartridge edits its own settings
// file, NAME.TXT beside it, from a template of commented examples if new.
static void edit_game_settings(const uint8_t codes[6]) {
    if (g_kind == OVL_FILES || g_kind == OVL_INFO) return;
    static char game[BRW_PATH_MAX], path[BRW_PATH_MAX];
    if (g_browse) {                          // PIZERO-293
        const struct dsk_entry *e = browse_entry(g_ovk.sel);
        if (!e || e->dir == DSK_DIR_FOLDER || !brw_join(g_dir, e->name, game, sizeof game)) return;
    } else if (g_kind == CAT_DSK) {
        const char *p = coco_boot_drive_path((unsigned)g_ovk.sel);
        if (!p) return;
        if (coco_boot_drive_is_dir((unsigned)g_ovk.sel)) { set_status("A FOLDER HAS NO SETTINGS"); return; }
        snprintf(game, sizeof game, "%s", p);
    } else {
        const struct dsk_catalog *cat = coco_boot_dsk_catalog();
        if (!cat || !dsk_cat_path(cat, g_ovk.sel, game, sizeof game)) return;
    }
    if (!settings_game_path(game, path, sizeof path)) { set_status(OVL_NO_SETTINGS); return; }
    const char *slash = strrchr(path, '/');
    if (!editable(path)) return;             // PIZERO-296
    if (text_editor_open(path, slash ? slash + 1 : path, GAME_TEMPLATE, true, false))
        text_editor_hold(codes);            // the Tab that opened it is not typed
}

// Returns true when the launch was accepted and the overlay has closed.
static bool launch(void) {
    const struct dsk_catalog *cat = coco_boot_dsk_catalog();
    char path[DSK_NAME_MAX + 16];
    if (!g_launch || !cat || !dsk_cat_path(cat, g_ovk.sel, path, sizeof path)) return false;
    char msg[CARD_COLS + 1] = "";
    if (!g_launch(g_kind, path, msg, sizeof msg)) {
        set_status(msg[0] ? msg : "CANNOT START THAT");
        return false;
    }
    g_ovk.open = false;
    g_ovk.held = 0;
    Serial.printf("[overlay] launch %s\r\n", path);
    return true;
}

// PIZERO-293: CTRL-ESC. True when accepted and the overlay has closed;
// loop() then cold-boots with the drives as they are.
static bool reboot(void) {
    char msg[CARD_COLS + 1] = "";
    if (!g_launch || !g_launch(CAT_DSK, "", msg, sizeof msg)) {
        set_status(msg[0] ? msg : "CANNOT REBOOT");
        return false;
    }
    g_ovk.open = g_ovk.confirm = false;
    g_ovk.held = 0;
    Serial.print("[overlay] reboot\r\n");
    return true;
}

void disk_overlay_init(disk_overlay_present_fn present, disk_overlay_launch_fn launch_fn) {
    ovk_init(&g_ovk);
    g_present = present;
    g_launch = launch_fn;
    g_top = 0;
}

void disk_overlay_set_info(disk_overlay_info_fn fn) { g_info = fn; }

bool disk_overlay_is_open(void) {
    return g_ovk.open;
}

void disk_overlay_open(const uint8_t held[6]) {
    if (g_ovk.open) return;
    if (held) memcpy(g_ovk.prev, held, 6);
    g_ovk.open = true;
    g_ovk.list = g_kind;
    g_ovk.held = 0;
    open_now();
}

bool disk_overlay_edit(const char *path, int drive, bool view, const uint8_t held[6]) {
    if (g_ovk.open) return false;
    coco_machine_release_all_keys();
    coco_boot_flush_drives();
    const char *leaf = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
    if (drive >= 0) {
        struct disk_file f = { (unsigned)drive, path };
        char name[16];
        snprintf(name, sizeof name, "%.*s", (int)strcspn(path, ":"), path);
        if ((view ? text_editor_open_view(path, fill_disk_file, &f)
                  : text_editor_open_disk(path, (unsigned)drive, caps_for(name))) != COCO_TEXT_OK) return false;
    } else if (view && text_editor_open_view(leaf, fill_card_file, (void *)path) == COCO_TEXT_OK) {
        // PIZERO-383: in a locked folder. That view has nowhere to save to.
    } else if (view && !coco_boot_is_log(path)) {
        return false;                            // a log it cannot read whole opens below, to view only
    } else {
        const struct ovl_file *k = nullptr;      // the settings files open as F11 opens them
        for (const auto &e : k_files) if (!strcasecmp(e.path, path)) k = &e;
        char *gen = nullptr;
        const char *tmpl = k ? k->tmpl : "";
        if (!tmpl && (gen = (char *)malloc(1024))) { settings_template(gen, 1024); tmpl = gen; }
        bool ok = text_editor_open(k ? k->path : path, k ? k->name : leaf, tmpl ? tmpl : "", k && k->tidy,
                                   k ? !k->tidy : caps_for(leaf));
        free(gen);
        if (!ok) return false;
    }
    if (held) text_editor_hold(held);
    g_ovk.open = g_edit_only = true;
    g_ovk.held = 0;
    return true;
}

bool disk_overlay_key(uint8_t mods, const uint8_t codes[6], uint32_t frame, bool *closed) {
    // PIZERO-146: while the editor is open every key is the editor's. When it
    // closes, the list takes the keyboard back as it stands, so the ESC that
    // closed the editor does not also close the overlay.
    if (text_editor_is_open()) {
        text_editor_key(mods, codes, frame);
        bool shut = false;
        if (!text_editor_is_open()) {
            memcpy(g_ovk.prev, codes, 6);
            g_ovk.held = 0;
            shut = g_edit_only;
            if (shut) g_ovk.open = g_edit_only = false;
            else legend();
        }
        if (closed) *closed = shut;
        return true;
    }
    if (g_naming) {                          // PIZERO-193: the new-disk name prompt
        naming_key(mods, codes);
        if (closed) *closed = false;
        return true;
    }
    struct ovk_result r = ovk_report(&g_ovk, mods, codes, frame);
    bool shut = (r.action == OVK_CLOSE);
    switch (r.action) {
    case OVK_OPEN:                          // PIZERO-153: opened on the F key's list
        if (r.drive != g_kind) { g_kind = r.drive; g_ovk.sel = 0; g_top = 0; }
        open_now();
        break;
    case OVK_GOTO:   go_to_list(r.drive); break;
    case OVK_EDIT:   edit_game_settings(codes); break;
    case OVK_PROTECT: toggle_protect(); break;
    case OVK_NEW:    memcpy(g_naming_prev, codes, 6); new_disk(); break;
    case OVK_RENAME: memcpy(g_naming_prev, codes, 6); rename_disk(); break;
    case OVK_CLOSE:  Serial.print("[overlay] close\r\n"); break;
    case OVK_MOVED:  legend(); break;
    case OVK_DRIVE:
        if (g_browse) browse_digit((unsigned)r.drive);
        else if (g_kind == CAT_DSK) browse_open((unsigned)r.drive);
        break;
    case OVK_KIND:
        if (!g_browse) switch_kind(r.drive);
        else if (r.drive < 0) browse_up();
        else browse_into(browse_entry(g_ovk.sel));
        break;
    case OVK_BACK:   browse_close(); break;
    case OVK_EJECT:  eject_drive(); break;
    case OVK_CONFIRM:                       // PIZERO-293: "Reboot?", over the machine
        coco_machine_release_all_keys();
        coco_boot_flush_drives();
        set_status("");
        break;
    case OVK_REBOOT: shut = reboot(); break;
    case OVK_LAUNCH:
        if (g_browse) browse_enter();
        else if (g_kind == CAT_DSK) browse_open((unsigned)g_ovk.sel);
        else if (g_kind == OVL_FILES) edit_file(codes);
        else shut = launch();
        break;
    default: break;
    }
    if (shut) coco_boot_catalog_release();   // PIZERO-273: the machine gets the 8 KB back
    if (closed) *closed = shut;
    return r.swallow;
}

void disk_overlay_frame(uint32_t frame) {
    if (!g_ovk.open) return;
    if (text_editor_is_open()) { text_editor_frame(frame); return; }
    if (ovk_tick(&g_ovk, frame) == OVK_MOVED) legend();
    if (!g_ovk.confirm && g_kind == OVL_INFO && frame % 60 == 0) g_dirty = true;   // PIZERO-156: uptime ticks
    if (g_dirty) draw();
}
