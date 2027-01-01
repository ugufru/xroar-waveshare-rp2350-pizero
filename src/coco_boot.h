// AMOLED-58: shared declarations for the SD boot helpers.
//
// All public coco_boot_* APIs that were previously just extern'd into
// main.cpp now live in this header, plus the typed-subdir resolver and
// autorun.txt loader. See AUTORUN.md for the file format spec.

#ifndef COCO_BOOT_H_
#define COCO_BOOT_H_

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Path resolver: try /coco/<subdir>/<name> first, then /coco/<name>.
// On success, fills `out` with the full FatFs path (prefixed "0:").
// `out_sz` must be ≥ 80. Returns true if a file was found.
bool coco_boot_resolve(const char *subdir, const char *name,
                       char *out, size_t out_sz);

// Find the first *.dsk in /coco/dsk/ then /coco/ alphabetically.
// Fills `out` with the full path on success.
bool coco_boot_find_default_dsk(char *out, size_t out_sz);

// PIZERO-81a/136: rebuild the list the F12 overlay shows, for one kind
// (enum cat_kind in dsk_catalog.h). Returns the number of entries listed.
struct dsk_catalog;
int coco_boot_rescan(int kind);
// PIZERO-293: the same list filled with one folder of the card: its folders
// and disk images (dsk_cat_add_browse). -1 if the folder cannot be read.
int coco_boot_browse(const char *dir);
bool coco_boot_drive_is_dir(unsigned drive);   // a folder in the drive (PIZERO-290)
// PIZERO-273: the list from the last coco_boot_rescan, or null when none
// is held (released, or no memory for it).
const struct dsk_catalog *coco_boot_dsk_catalog(void);
void coco_boot_catalog_release(void);

// Parsed autorun.txt. Bare-name fields (cart_name etc.) are "" if the
// corresponding directive was absent. `autotype` is a concatenation of
// non-comment non-directive lines, each terminated with '\r'.
struct coco_autorun {
    char cart_name[64];
    char direct_name[64];
    char autotype[1024];
};

// Read /coco/autorun.txt. Returns true if the file existed (whether or
// not it had valid content); false if the file is missing, caller
// should then proceed with defaults.
bool coco_boot_load_autorun(struct coco_autorun *out);

// System-ROM loader. Tries /coco/rom/{extbas11,bas12}.rom first, then
// /coco/{extbas11,bas12}.rom.
bool coco_boot_load_rom_from_sd(uint8_t *rom16k);
// PIZERO-133: the CoCo 3's 32 KB Super Extended Color BASIC, coco3.rom.
bool coco_boot_load_coco3_rom(uint8_t *rom32k);

// Cart ROM loader. `name` is a bare filename; tried under /coco/rom/
// then /coco/. Pass "disk11.rom" for default Disk BASIC.
// Cartridge loading (PIZERO-136/139/142): resolve_cart finds a name in
// /coco/cart, /coco/roms, then /coco; load_cart_path takes any 2/4/8/16 KB
// image no bigger than `max` (*len gets the size); load_file reads exactly
// len bytes, for a bank-switched image.
bool coco_boot_load_cart_path(const char *path, uint8_t *buf, uint32_t max, uint32_t *len);
bool coco_boot_resolve_cart(const char *name, char *out, size_t out_sz);   // PIZERO-142
bool coco_boot_load_file(const char *path, uint8_t *buf, uint32_t len);        // PIZERO-142

// PIZERO-145: /coco/settings.txt (format in settings.h). Bad lines are
// reported on serial and never fail the boot.
struct coco_settings;
bool coco_boot_load_settings(struct coco_settings *out);
// PIZERO-154: apply a settings-format file on top of *out (a game's NAME.TXT).
// PIZERO-242: profile, then settings.txt, then game_file (or NULL).
bool coco_boot_load_settings_for(const char *game_file, struct coco_settings *out, bool *game_found);
bool coco_boot_apply_settings_file(const char *path, struct coco_settings *out);

// PIZERO-201: the clock (the always-on timer). init seeds it at power-on
// from the card's newest file time; text gives "YYYY-MM-DD HH:MM:SS" (or
// "no clock") and, in src, where it came from: card, kept, unset, none.
void coco_boot_clock_init(void);
bool coco_boot_clock_text(char *out, size_t n, char *src, size_t src_n);

// PIZERO-146: text files for the on-screen editor. save_text writes PATH.tmp
// and swaps it in, so a power cut never leaves a half-written file;
// recover_text finishes a swap a power cut interrupted.
bool coco_boot_load_text(const char *path, char *buf, uint32_t max, uint32_t *len);
// PIZERO-296: the same, saying why it failed. A file over max is refused
// (COCO_TEXT_TOO_BIG), never cut short, so a save cannot lose its end.
enum { COCO_TEXT_OK = 0, COCO_TEXT_MISSING, COCO_TEXT_TOO_BIG, COCO_TEXT_ERROR, COCO_TEXT_CR, COCO_TEXT_BINARY };
int coco_boot_read_text(const char *path, char *buf, uint32_t max, uint32_t *len);
// PIZERO-380: write one there, new or over the old. COCO_TEXT_OK, _TOO_BIG
// (the disk is full) or _ERROR. Only with no file open on the drive.
int coco_boot_dsk_write_text(unsigned d, const char *name, const char *buf, uint32_t len);
// PIZERO-379: a file in /coco/log, even the one being written, and only its
// last lines if it is over max. For looking at, never for saving back.
bool coco_boot_is_log(const char *path);
int coco_boot_read_log(const char *path, char *buf, uint32_t max, uint32_t *len);
// PIZERO-296: whether the editor may open path (max: its whole-file limit):
// COCO_TEXT_OK, _MISSING (a new file), _BINARY (not text), _TOO_BIG, _CR (CR line ends, which the
// editor cannot keep yet, PIZERO-295) or _ERROR. *size is the file's length.
int coco_boot_text_check(const char *path, uint32_t max, uint32_t *size);
// PIZERO-309: a text file inside the disk in drive d, by the name the FILES
// list shows ("README.TXT:1"), read into buf (max bytes). COCO_TEXT_OK,
// _TOO_BIG (*len the true size), _MISSING or _ERROR.
int coco_boot_dsk_read_text(unsigned d, const char *name, char *buf, uint32_t max, uint32_t *len);
bool coco_boot_save_text(const char *path, const char *buf, uint32_t len);
// PIZERO-295: the same, writing each LF in buf as eol ("\r", "\r\n"; NULL
// for as it is), so the editor saves a file with its own line ends.
bool coco_boot_save_text_eol(const char *path, const char *buf, uint32_t len, const char *eol);
void coco_boot_recover_text(const char *path);
void coco_boot_finish_swap(void);          // PIZERO-418: the same for any file, once, at boot

// PIZERO-165: save the w x h RGB565 screen `fb` as the next
// /coco/screendumps/SCRnnnn.PNG; its path goes to `name` if given.
bool coco_boot_screenshot(const uint16_t *fb, int w, int h, char *name, size_t name_sz);
// PIZERO-134: a framebuffer of palette indices; each row is saved twice, so
// a 640x240 picture keeps its shape as 640x480.
bool coco_boot_screenshot8(const uint8_t *fb, const uint16_t *pal565, int w, int h, char *name, size_t name_sz);

// Disk attach. `path` is the full resolved FatFs path (use
// coco_boot_resolve("dsk", name, ...) to build it).
bool coco_boot_attach_dsk(const char *path);

// PIZERO-114: four drives. Mount replaces whatever is in the drive; eject
// empties it. drive_path is the mounted path, or NULL for an empty drive.
bool coco_boot_mount_drive(unsigned drive, const char *path);
void coco_boot_eject_drive(unsigned drive);
const char *coco_boot_drive_path(unsigned drive);

// PIZERO-183: the four drives are remembered across power-off in
// /coco/drives.txt, written by the board on every mount and eject (only when
// it changes). Restore mounts what it names, at boot; returns true if drive 0
// was mounted, with its path in `path0`.
bool coco_boot_restore_drives(char *path0, size_t path0_sz);

// Sector read for the WD2797 emulator (set up in coco_machine).
int coco_boot_disk_read_sector(unsigned drive, unsigned track,
                               unsigned sector, uint8_t *out256);

// PIZERO-66: sector write (coco_disk_write_sector_fn: probed with in256 ==
// NULL first), and the sync of pending writes to the card, which the FDC
// calls at motor-off and the overlay on opening.
int coco_boot_disk_write_sector(unsigned drive, unsigned track,
                                unsigned sector, const uint8_t *in256);
void coco_boot_flush_drives(void);
void coco_boot_disk_tick(void);       // once a frame: syncs a drive idle for 1.5 s

// PIZERO-66: a drive's write-protect tab. `protected` is true for the
// user's tab or a read-only file; the tab can only be set on a writable
// file (set returns false otherwise). Remembered in drives.txt.
bool coco_boot_drive_protected(unsigned drive);

// PIZERO-193: create DIR/BASE.DSK, a blank formatted disk; the file
// name goes to `name`. 0, or one of the two errors.
#define COCO_NEWDSK_EXISTS 1
#define COCO_NEWDSK_FAILED 2
int coco_boot_create_blank_dsk(const char *dir, const char *base, char *name, size_t name_sz);
// PIZERO-196: rename old_path (a full path) to BASE.DSK beside it; same errors.
int coco_boot_rename_dsk(const char *old_path, const char *base, char *name, size_t name_sz);
bool coco_boot_set_drive_protected(unsigned drive, bool on);

// LOADM .bin parser (AMOLED-26 direct-load path). `path` is full
// FatFs path.
typedef void (*coco_loadm_seg_cb)(uint16_t addr, const uint8_t *data,
                                  uint16_t len, void *ctx);
bool coco_boot_parse_loadm(const char *path,
                           coco_loadm_seg_cb cb, void *ctx,
                           uint16_t *entry_out);

// VDG blit helpers (unchanged, here for completeness so main.cpp only
// needs one header for coco_boot stuff).
void coco_boot_blit_vdg(uint16_t *fb);
void coco_boot_blit_vdg_src(const uint8_t *src, uint16_t *fb);
void coco_boot_blit_vdg_1to1(uint16_t *small_fb);

// PIZERO-07: native-RGB565, no-rotation blit centering CoCo 256x192 into a
// 320x240 framebuffer for libdvi (2x scaled to 640x480). See coco_boot.cpp.
void coco_boot_blit_vdg_pizero(uint16_t *fb);
void coco_boot_blit_vdg_pizero_src(const uint8_t *src, uint16_t *fb);
// PIZERO-135: the same into a 640-wide framebuffer of palette indices, each
// pixel twice; sets pal565[base..base + 15] to the machine's palette.
void coco_boot_blit_vdg_pizero8(uint8_t *fb, uint16_t *pal565, int base);

/* PIZERO-92: a 32x16 text card in the machine's own font and palette, for
 * diagnostics that must be readable on a TV with no serial console. Costs 512
 * bytes of character grid; renders straight into the framebuffer. */
void coco_boot_card_clear(void);
void coco_boot_card_text(int col, int row, const char *s);
void coco_boot_card_center(int row, const char *s);
void coco_boot_card_present(uint16_t *fb);
// PIZERO-134: the same into a 640-wide framebuffer of palette indices, each
// card pixel two wide; sets pal565[base] and [base + 1] to its ink and paper.
void coco_boot_card_present8(uint8_t *fb, uint16_t *pal565, int base);
void coco_boot_card_invert_row(int row);   // PIZERO-81b: selection bar
void coco_boot_card_invert_cell(int col, int row);   // PIZERO-146: editor cursor
int  coco_boot_card_wrap(int col, int row, int width, int max_rows, const char *s);

/* PIZERO-92: what the last ROM load actually found, so a diagnostic can tell a
 * MISSING file from a DAMAGED one. Valid after coco_boot_load_rom_from_sd. */
struct coco_rom_status {
    bool     bas_found;      /* bas12.rom resolved on the card */
    uint32_t bas_bytes;      /* bytes read; 8192 is correct */
    bool     ecb_found;      /* extbas11.rom resolved */
    uint32_t ecb_bytes;
    bool     c3_found;       /* PIZERO-133: coco3.rom resolved */
    uint32_t c3_bytes;       /* bytes read; 32768 is correct */
};
const struct coco_rom_status *coco_boot_rom_status(void);

// PIZERO-365: CD. The drive goes there until power-off (drives.txt keeps F12's
// choice). 0, or twice a BASIC error number with the drive left as it was.
int coco_boot_cd(unsigned drive, const char *arg);
void coco_boot_unload(unsigned drive);         // PIZERO-367: empty it, also only until power-off
// PIZERO-356: KILL in the folder `here` (NULL: name is a whole path). A file
// goes to /coco/trash, or for good if that is where it is. With only_count,
// nothing is done but the counting. Otherwise one file a call: *count is how
// many went, 0 when a pattern has no more. 0, or twice a BASIC error number.
int coco_boot_kill(const char *here, const char *name, bool *for_good, unsigned *count, bool only_count);
// PIZERO-350: the card, for Disk BASIC's file routines (decb_steps.h).
struct decbs_card;
extern const struct decbs_card coco_boot_files;
// PIZERO-408: a file from its open() that is about to be opened again. The next
// open() of that path gets it back; any other closes it, and so does a NULL f.
void coco_boot_keep(void *f, const char *path, uint32_t size);
// PIZERO-357, 358: and for COPY and RENAME (copy_command.h).
struct copy_env;
extern const struct copy_env coco_boot_copy;
// PIZERO-397, 398, 399: and for the Zero port (zero_files.h). report is main.cpp's.
struct zf_card;
extern struct zf_card coco_boot_zero;
// PIZERO-366: and for MKDIR and RMDIR (folder_command.h).
struct folder_env;
extern const struct folder_env coco_boot_folders;
// PIZERO-385: and for INFO: a file's date and size, and the card's size and
// free space in MB (0: not known, as counting it would take seconds).
struct info_stat;
bool coco_boot_stat(const char *path, struct info_stat *st);
void coco_boot_card_room(uint32_t *size_mb, uint32_t *free_mb);
// PIZERO-359: where DIR's names come from (dir_command.h), and the size of the
// memory it wants as its context.
struct dirc_src;
extern const struct dirc_src coco_boot_dir_src;
extern const size_t coco_boot_dir_ctx_size;

#ifdef __cplusplus
}
#endif

#endif