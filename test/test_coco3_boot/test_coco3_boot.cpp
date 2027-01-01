// PIZERO-133: boot a 128 KB CoCo 3 on the host.
//
// The firmware's 6809 core and PIAs with the vendored GIME (tcc1014.c) and
// coco3_bus.h, running Super Extended Color BASIC from a real coco3.rom
// (32 KB; the repo ships no ROMs). Passes when BASIC has printed its banner
// and OK on the 32-column screen.
//
// PIZERO-213: the boot runs with the firmware's MMU fast path, and a second
// test boots with and without it and checks the two machines end up the same:
// time, CPU registers and all 128 KB of RAM.
//
//   COCO_ROM_DIR=~/Desktop/coco/roms pio test -e native -f test_coco3_boot
//
// COCO3_DUMP=<file> also writes the last frame as raw RGB565 (320x240,
// little-endian) for a look at the picture.

#include <unity.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../lib/coco_machine/src/basic_words.h"
#include "../../src/dir_command.h"
#include "../../src/text_command.h"
#include "../../src/decb_steps.h"
#include "../../src/copy_command.h"
#include "../../src/folder_command.h"
#include "../../src/info_command.h"
#include "../../src/tab_complete.h"
#include "../../src/run_command.h"
#include "../../src/drive_command.h"
#include "../../src/save_command.h"
#include "c3host.h"
#include "../../lib/coco_machine/src/coco3_bus.h"
#include "../../src/dir_drive.h"
#include "../../src/rsdos_file.h"
#include "../../src/zero_files.h"

void setUp(void) {}
void tearDown(void) {}

#define FRAME_TICKS (912 * 263)           // one 60 Hz field in 14.318 MHz ticks

static uint8_t g_rom[32768];

static bool load_rom(void) {
    const char *dir = getenv("COCO_ROM_DIR");
    if (!dir || !dir[0]) return false;
    char path[512];
    snprintf(path, sizeof path, "%s/coco3.rom", dir);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    size_t n = fread(g_rom, 1, sizeof g_rom, f);
    fclose(f);
    return n == sizeof g_rom;
}

// The 32-column screen as text. BASIC keeps it at logical $0400 in the
// 64 KB its MMU maps to the top of physical RAM ($70000, which a 128 KB
// machine sees at $10000).
static void screen_row(int row, char out[33]) {
    for (int c = 0; c < 32; c++) {
        uint8_t v = c3_phys(0x10400 + row * 32 + c) & 0x7F;
        char ch = (char)(v & 0x3F);
        if (ch < 0x20) ch += 0x40;      // the VDG's @A-Z[\]^_ block
        out[c] = ch;
    }
    out[32] = '\0';
}

static bool screen_has(const char *s) {
    char row[33];
    for (int r = 0; r < 16; r++) {
        screen_row(r, row);
        if (strstr(row, s)) return true;
    }
    return false;
}

static void dump(void) {
    const char *path = getenv("COCO3_DUMP");
    if (!path || !path[0]) return;
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fwrite(c3_fb(), 2, 320 * 240, f);
    fclose(f);
}

static void test_boots_to_ok(void) {
    if (!load_rom()) TEST_IGNORE_MESSAGE("set COCO_ROM_DIR to a folder with coco3.rom (32 KB)");
    TEST_ASSERT_TRUE(c3_init(g_rom, 1));
    for (int f = 0; f < 180; f++) c3_run_ticks(FRAME_TICKS);   // 3 s
    char row[33];
    for (int r = 0; r < 16; r++) { screen_row(r, row); printf("  |%s|\n", row); }
    printf("  pc=%04x\n", c3_pc());
    dump();
    TEST_ASSERT_TRUE_MESSAGE(screen_has("EXTENDED COLOR BASIC"), "no banner on the screen");
    TEST_ASSERT_TRUE_MESSAGE(screen_has("OK"), "no OK prompt");
}

// Boot for `frames` fields and capture the machine: time, registers, RAM.
static void boot(int fast, int frames, struct c3_state *st, uint8_t *ram) {
    TEST_ASSERT_TRUE(c3_init(g_rom, fast));
    for (int f = 0; f < frames; f++) c3_run_ticks(FRAME_TICKS);
    c3_state(st);
    for (uint32_t z = 0; z < 0x20000; z++) ram[z] = c3_phys(z);
}

static void test_fast_path_matches(void) {
    if (!load_rom()) TEST_IGNORE_MESSAGE("set COCO_ROM_DIR to a folder with coco3.rom (32 KB)");
    static uint8_t ram_slow[0x20000], ram_fast[0x20000];
    struct c3_state slow, fastst;
    // Every frame boundary is a check: the first difference names its field.
    for (int frames = 1; frames <= 180; frames = frames < 8 ? frames + 1 : frames * 2) {
        boot(0, frames, &slow, ram_slow);
        boot(1, frames, &fastst, ram_fast);
        char msg[96];
        snprintf(msg, sizeof msg, "after %d fields: slow pc=%04x fast pc=%04x", frames, slow.pc, fastst.pc);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(slow.tick, fastst.tick, msg);
        TEST_ASSERT_EQUAL_HEX16_MESSAGE(slow.pc, fastst.pc, msg);
        TEST_ASSERT_EQUAL_HEX16_MESSAGE(slow.s, fastst.s, msg);
        TEST_ASSERT_EQUAL_HEX16_MESSAGE(slow.u, fastst.u, msg);
        TEST_ASSERT_EQUAL_HEX16_MESSAGE(slow.x, fastst.x, msg);
        TEST_ASSERT_EQUAL_HEX16_MESSAGE(slow.y, fastst.y, msg);
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(slow.cc, fastst.cc, msg);
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(ram_slow, ram_fast, sizeof ram_slow, msg);
    }
}

// After BASIC is up: switch to 1.79 MHz, then keep mapping bank $30 into
// logical $4000-$5FFF, filling it, and mapping the default bank back, with
// BASIC's 60 Hz interrupt running throughout. Loaded at logical $3000
// (physical $13000 in BASIC's default map); counts its passes at $3080.
static const uint8_t k_remap[] = {
    0xB7, 0xFF, 0xD9,        // 3000 STA $FFD9      1.79 MHz
    0x86, 0x30,              // 3003 LDA #$30       loop:
    0xB7, 0xFF, 0xA2,        // 3005 STA $FFA2      bank $30 at $4000
    0x8E, 0x40, 0x00,        // 3008 LDX #$4000
    0xE7, 0x80,              // 300B STB ,X+        fill:
    0x8C, 0x60, 0x00,        // 300D CMPX #$6000
    0x26, 0xF9,              // 3010 BNE fill
    0x5C,                    // 3012 INCB
    0x86, 0x3A,              // 3013 LDA #$3A
    0xB7, 0xFF, 0xA2,        // 3015 STA $FFA2      the default bank back
    0x7C, 0x30, 0x80,        // 3018 INC $3080
    0x20, 0xE6,              // 301B BRA loop
};

static void remap_run(int fast, struct c3_state *st, uint8_t *ram) {
    boot(fast, 180, st, ram);
    for (unsigned i = 0; i < sizeof k_remap; i++) c3_poke(0x13000 + i, k_remap[i]);
    c3_poke(0x13080, 0);
    c3_set_pc(0x3000);
    for (int f = 0; f < 30; f++) c3_run_ticks(FRAME_TICKS);
    c3_state(st);
    for (uint32_t z = 0; z < 0x20000; z++) ram[z] = c3_phys(z);
}

static void test_fast_path_remap(void) {
    if (!load_rom()) TEST_IGNORE_MESSAGE("set COCO_ROM_DIR to a folder with coco3.rom (32 KB)");
    static uint8_t ram_slow[0x20000], ram_fast[0x20000];
    struct c3_state slow, fastst;
    remap_run(0, &slow, ram_slow);
    remap_run(1, &fastst, ram_fast);
    printf("  passes=%u (slow) %u (fast), bank $30 byte 0 = %02x\n",
           ram_slow[0x13080], ram_fast[0x13080], ram_fast[0x00000]);
    TEST_ASSERT_TRUE_MESSAGE(ram_slow[0x13080] > 2, "the program did not run");
    TEST_ASSERT_EQUAL_UINT32(slow.tick, fastst.tick);
    TEST_ASSERT_EQUAL_HEX16(slow.pc, fastst.pc);
    TEST_ASSERT_EQUAL_HEX16(slow.s, fastst.s);
    TEST_ASSERT_EQUAL_HEX16(slow.x, fastst.x);
    TEST_ASSERT_EQUAL_HEX8(slow.cc, fastst.cc);
    TEST_ASSERT_EQUAL_MEMORY(ram_slow, ram_fast, sizeof ram_slow);
}

// PIZERO-213: a row is only rewritten when its GIME pixels change, and
// coco3_bus_invalidate makes every row draw again.
static void test_row_skip(void) {
    static uint8_t lo[65536], hi[65536], rom[COCO3_ROM_SIZE], line[912];
    static uint16_t fb[COCO3_FB_W * COCO3_FB_H];
    static struct coco3_bus b;
    coco3_bus_init(&b, lo, hi, rom, fb);
    int first = coco3_bus_first_pixel(&b);
    int y = b.act_y;                              // lands on row (240 - 192) / 2
    int row = coco3_bus_row(&b, y);
    TEST_ASSERT_EQUAL_INT(24, row);
    uint16_t *r = fb + row * COCO3_FB_W;

    memset(line, 0x12, sizeof line);
    b.line = y; coco3_bus_render_line(&b, line, 912);
    TEST_ASSERT_EQUAL_HEX16(b.rgb[0x12], r[0]);

    r[0] = 0xBEEF;                                // drawn over (the overlay)
    b.line = y; coco3_bus_render_line(&b, line, 912);
    TEST_ASSERT_EQUAL_HEX16(0xBEEF, r[0]);        // same pixels: left alone

    coco3_bus_invalidate(&b);
    b.line = y; coco3_bus_render_line(&b, line, 912);
    TEST_ASSERT_EQUAL_HEX16(b.rgb[0x12], r[0]);   // redrawn

    line[first + 2 * 100] = 0x2D;                 // one shown pixel changes
    b.line = y; coco3_bus_render_line(&b, line, 912);
    TEST_ASSERT_EQUAL_HEX16(b.rgb[0x2D], r[100]);
}

// PIZERO-218: the GIME's port renderer must draw what upstream's renderer
// plus the halving sink drew. Boot, then optionally run a program that
// masks interrupts and makes some register writes (a video mode) over
// pseudo-random VRAM at physical 0, change part of VRAM, and compare the
// two framebuffers.
static uint16_t g_fb_ref[320 * 240];

struct reg_write { uint16_t a; uint8_t v; };

static void render_run(int port, const struct reg_write *w, int nw) {
    TEST_ASSERT_TRUE(c3_init(g_rom, 1));
    c3_set_port_render(port);
    for (int f = 0; f < 180; f++) c3_run_ticks(FRAME_TICKS);
    if (!nw) return;
    uint8_t prog[256];
    unsigned n = 0;
    prog[n++] = 0x1A; prog[n++] = 0x50;                       // ORCC #$50
    for (int i = 0; i < nw; i++) {                            // LDA #v / STA a
        prog[n++] = 0x86; prog[n++] = w[i].v;
        prog[n++] = 0xB7; prog[n++] = w[i].a >> 8; prog[n++] = w[i].a & 0xFF;
    }
    prog[n++] = 0x20; prog[n++] = 0xFE;                       // BRA *
    for (unsigned i = 0; i < n; i++) c3_poke(0x13000 + i, prog[i]);
    uint32_t x = 12345;
    for (uint32_t z = 0; z < 0x8000; z++) { x = x * 1103515245u + 12345u; c3_poke(z, (uint8_t)(x >> 16)); }
    c3_set_pc(0x3000);
    for (int f = 0; f < 6; f++) c3_run_ticks(FRAME_TICKS);
    // Change part of VRAM: the port renderer skips unchanged lines, so the
    // changed ones must still be drawn.
    for (uint32_t z = 0x800; z < 0x2000; z++) { x = x * 1103515245u + 12345u; c3_poke(z, (uint8_t)(x >> 16)); }
    for (int f = 0; f < 2; f++) c3_run_ticks(FRAME_TICKS);
}

static void check_port_render(const char *what, const struct reg_write *w, int nw) {
    render_run(0, w, nw);
    memcpy(g_fb_ref, c3_fb(), sizeof g_fb_ref);
    static uint16_t fb2[320 * 240];
    render_run(2, w, nw);                       // through fetch_vram
    memcpy(fb2, c3_fb(), sizeof fb2);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(g_fb_ref, fb2, sizeof fb2, what);
    render_run(3, w, nw);                       // PIZERO-330: as jobs
    memcpy(fb2, c3_fb(), sizeof fb2);
    {
        int nj = 0, bj = -1;
        for (int i = 0; i < 320 * 240; i++) if (fb2[i] != g_fb_ref[i]) { if (bj < 0) bj = i; nj++; }
        char m[128];
        snprintf(m, sizeof m, "%s as jobs: %d pixels differ, first at x=%d y=%d", what, nj, bj % 320, bj / 320);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, nj, m);
    }
    render_run(1, w, nw);
    const uint16_t *fb = c3_fb();
    int bad = -1, n = 0;
    for (int i = 0; i < 320 * 240; i++) if (fb[i] != g_fb_ref[i]) { if (bad < 0) bad = i; n++; }
    int ncol = 0;                               // the mode took: count its colours
    static uint16_t seen[64];
    for (int i = 0; i < 320 * 240 && ncol < 64; i++) {
        int k = 0;
        while (k < ncol && seen[k] != fb[i]) k++;
        if (k == ncol) seen[ncol++] = fb[i];
    }
    printf("  %-36s %2d colours, row 120 starts %04x %04x %04x\n", what, ncol, fb[120 * 320 + 40], fb[120 * 320 + 41], fb[120 * 320 + 42]);
    char msg[128];
    snprintf(msg, sizeof msg, "%s: %d pixels differ, first at x=%d y=%d", what, n, bad % 320, bad / 320);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, n, msg);
}

// A CoCo 3 mode: INIT0 for CoCo 3 video, VMODE, VRES, VRAM at physical 0.
#define C3MODE(vm, vr) { { 0xFF90, 0x4C }, { 0xFF98, vm }, { 0xFF99, vr }, { 0xFF9D, 0 }, { 0xFF9E, 0 } }
// A VDG-compatible mode: INIT0 with COCO set, $FF22 (the VDG mode bits),
// VRAM at physical 0 plus the SAM's $0400, and SAM V (clear bits via the
// even address, set via the odd).
#define VDGMODE(ff22, v) { { 0xFF90, 0xCC }, { 0xFF22, ff22 }, { 0xFF9D, 0 }, { 0xFF9E, 0 }, \
    { (uint16_t)(0xFFC0 + ((v) & 1)), 0 }, { (uint16_t)(0xFFC2 + (((v) >> 1) & 1)), 0 }, \
    { (uint16_t)(0xFFC4 + (((v) >> 2) & 1)), 0 } }

static void test_port_render(void) {
    if (!load_rom()) TEST_IGNORE_MESSAGE("set COCO_ROM_DIR to a folder with coco3.rom (32 KB)");
    check_port_render("BASIC's 32-column screen", NULL, 0);
    static const struct { const char *what; struct reg_write w[7]; } modes[] = {
        { "40-column text with attributes", C3MODE(0x03, 0x15) },
        { "40-column text",                 C3MODE(0x03, 0x14) },
        { "320x192, 16 colours",            C3MODE(0x80, 0x1E) },
        { "320x192, 4 colours",             C3MODE(0x80, 0x15) },
        { "256x192, 16 colours",            C3MODE(0x80, 0x0E) },
        { "256x192, 2 colours",             C3MODE(0x80, 0x08) },
        { "640x192, 2 colours (halved)",    C3MODE(0x80, 0x1C) },
        { "128x192, 2 colours",             C3MODE(0x80, 0x00) },
        // PIZERO-333: the border lines are kept from frame to frame; a new
        // border colour must still reach every one of them.
        { "320x192, 16 colours, border $12", { { 0xFF90, 0x4C }, { 0xFF98, 0x80 }, { 0xFF99, 0x1E },
                                              { 0xFF9D, 0 }, { 0xFF9E, 0 }, { 0xFF9A, 0x3F }, { 0xFF9A, 0x12 } } },
        { "VDG alpha and SG4, CSS 0",       VDGMODE(0x00, 0) },
        { "VDG alpha and SG4, CSS 1",       VDGMODE(0x08, 0) },
        { "VDG CG1",                        VDGMODE(0x80, 1) },
        { "VDG RG1",                        VDGMODE(0x90, 1) },
        { "VDG CG2",                        VDGMODE(0xA0, 2) },
        { "VDG RG3, CSS 1",                 VDGMODE(0xD8, 4) },
        { "VDG CG6",                        VDGMODE(0xE0, 6) },
        { "VDG RG6, CSS 1",                 VDGMODE(0xF8, 6) },
    };
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++)
        check_port_render(modes[i].what, modes[i].w, modes[i].w[5].a ? 7 : 5);
}

// PIZERO-214: type at BASIC through the keyboard matrix. Each character is
// held for 3 fields and released for 3, slow enough for BASIC's debounce,
// and ENTER is followed by 20.
// '\n' is ENTER, '|' too (for COCO3_TYPE on a command line), and '~' waits
// a second, as in autorun.txt.
static bool key_of(char ch, int *col, int *row, bool *shift) {
    static const char *rows[] = { "@ABCDEFG", "HIJKLMNO", "PQRSTUVW", "XYZ\x01\x02\x03\x04 ",
                                  "01234567", "89:;,-./" };
    static const char *shifted[] = { "", "", "", "", "0!\"#$%&'", "()*+<=>?" };
    *shift = false;
    if (ch == '\n' || ch == '|') { *col = 0; *row = 6; return true; }
    if (ch >= 'a' && ch <= 'z') ch -= 32;
    for (int r = 0; r < 6; r++)
        for (int c = 0; c < 8; c++) {
            if (rows[r][c] == ch) { *col = c; *row = r; return true; }
            if (shifted[r][0] && shifted[r][c] == ch && !(r == 4 && c == 0)) {
                *col = c; *row = r; *shift = true; return true;
            }
        }
    return false;
}

static void type(const char *s) {
    for (; *s; s++) {
        if (*s == '~') {                         // as autorun.txt: wait a second
            for (int f = 0; f < 60; f++) c3_run_ticks(FRAME_TICKS);
            continue;
        }
        int col, row; bool shift;
        if (!key_of(*s, &col, &row, &shift)) continue;
        if (shift) c3_key(7, 6, 1);
        c3_key(col, row, 1);
        for (int f = 0; f < 3; f++) c3_run_ticks(FRAME_TICKS);
        c3_key(col, row, 0);
        if (shift) c3_key(7, 6, 0);
        // After ENTER, BASIC stores or runs the line and misses keys meanwhile.
        static const char *gap = getenv("COCO3_KEYGAP");   // fields between keys
        int idle = (row == 6 && col == 0) ? 20 : (gap ? atoi(gap) : 3);
        for (int f = 0; f < idle; f++) c3_run_ticks(FRAME_TICKS);
    }
}

static void print_screen(void) {
    char row[33];
    for (int r = 0; r < 16; r++) { screen_row(r, row); printf("  |%s|\n", row); }
}

static void test_typing(void) {
    if (!load_rom()) TEST_IGNORE_MESSAGE("set COCO_ROM_DIR to a folder with coco3.rom (32 KB)");
    TEST_ASSERT_TRUE(c3_init(g_rom, 1));
    c3_set_port_render(1);
    for (int f = 0; f < 180; f++) c3_run_ticks(FRAME_TICKS);
    type("PRINT 6*7+(1<2)\n");
    for (int f = 0; f < 30; f++) c3_run_ticks(FRAME_TICKS);
    print_screen();
    TEST_ASSERT_TRUE_MESSAGE(screen_has(" 41 "), "PRINT 6*7+(1<2) did not show 41");
    // COCO3_TYPE: type more (| is ENTER), run COCO3_FRAMES fields (default
    // 120), then COCO3_DUMP has the picture.
    const char *more = getenv("COCO3_TYPE");
    if (more && more[0]) {
        type(more);
        const char *nf = getenv("COCO3_FRAMES");
        int frames = nf ? atoi(nf) : 120;
        for (int f = 0; f < frames; f++) c3_run_ticks(FRAME_TICKS);
        print_screen();
        printf("  gime ff90=%02x ff91=%02x ff92=%02x ff93=%02x ff94=%02x ff95=%02x ff98=%02x ff99=%02x\n",
               c3_gime_reg(0), c3_gime_reg(1), c3_gime_reg(2), c3_gime_reg(3), c3_gime_reg(4),
               c3_gime_reg(5), c3_gime_reg(8), c3_gime_reg(9));
        printf("  palette");
        for (int i = 0; i < 16; i++) printf(" %d", c3_gime_reg(16 + i));
        printf("\n");
        dump();
        const char *rp = getenv("COCO3_RAM");    // all 128 KB, physical order
        FILE *f = rp && rp[0] ? fopen(rp, "wb") : NULL;
        if (f) { for (uint32_t z = 0; z < 0x20000; z++) fputc(c3_phys(z), f); fclose(f); }
    }
}

// PIZERO-290: a directory drive (dir_drive.h) read by the real Disk BASIC
// 1.1, on the CoCo 3, whose BASIC patches it. The "host directory" is in
// memory; the sectors are made as coco_boot.cpp makes them.
struct memfile { const char *name; const uint8_t *data; uint32_t size; };
static struct memfile g_mem[120];
static int g_nmem, g_builds;
static struct dirv g_view;

static void view_build(void) {
    dirv_clear(&g_view);
    g_builds++;
    for (int i = 0; i < g_nmem; i++) {
        const struct memfile *m = &g_mem[i];
        if (dirv_add(&g_view, m->name, m->size) != DIRV_ADDED) continue;
        struct dirv_file *f = &g_view.f[g_view.n - 1];
        uint8_t type, ascii;
        decb_sniff(m->data, m->size < 512 ? (int)m->size : 512, m->size >= 10 ? m->data + m->size - 5 : NULL,
                   m->size, f->name + 8, &type, &ascii);
        dirv_set_type(f, type, ascii);
    }
}

static int view_read(unsigned drive, unsigned track, unsigned sector, uint8_t *out) {
    if (drive != 0) return 1;
    if (dirv_is_refresh(track, sector)) view_build();
    if (track == 17) { dirv_track17(&g_view, sector, out); return 0; }
    memset(out, 0xFF, 256);
    uint32_t off;
    int i = dirv_locate(&g_view, track, sector, &off);
    if (i < 0) return 0;
    char host[13];
    decb_to_host(g_view.f[i].name, g_view.f[i].name + 8, host, sizeof host);
    for (int k = 0; k < g_nmem; k++)
        if (!strcasecmp(g_mem[k].name, host) && off < g_mem[k].size)
            memcpy(out, g_mem[k].data + off, g_mem[k].size - off < 256 ? g_mem[k].size - off : 256);
    return 0;
}

static void mem_add(const char *name, const void *data, uint32_t size) {
    g_mem[g_nmem++] = { name, (const uint8_t *)data, size };
}

static void run_fields(int n) { for (int f = 0; f < n; f++) c3_run_ticks(FRAME_TICKS); }

static void test_directory_drive(void) {
    static uint8_t dos[8192];
    const char *dir = getenv("COCO_ROM_DIR");
    char path[512];
    snprintf(path, sizeof path, "%s/disk11.rom", dir ? dir : "");
    FILE *fp = fopen(path, "rb");
    size_t n = fp ? fread(dos, 1, sizeof dos, fp) : 0;
    if (fp) fclose(fp);
    if (!load_rom() || n != sizeof dos) TEST_IGNORE_MESSAGE("set COCO_ROM_DIR to a folder with coco3.rom and disk11.rom");

    // 10 PRINT"TOKENS": tokenized, as SAVE writes it: $FF, length, lines at $2601.
    static const uint8_t bas[] = { 0xFF, 0x00, 0x10, 0x26, 0x0F, 0x00, 0x0A, 0x87, '"', 'T', 'O', 'K',
                                   'E', 'N', 'S', '"', 0x00, 0x00, 0x00 };
    static const char ascii_bas[] = "10 PRINT\"FROM ASCII\"\r";
    // A LOADM file of three granules at $4000, a known byte at each end.
    static uint8_t bin[5 + 5000 + 5];
    bin[1] = 5000 >> 8; bin[2] = 5000 & 0xFF; bin[3] = 0x40;
    for (int i = 0; i < 5000; i++) bin[5 + i] = (uint8_t)(i * 7 + (i >> 8));
    bin[5] = 0x39;                                 // RTS
    bin[5005] = 0xFF; bin[5008] = 0x40;
    // Text whose length is a whole number of sectors: the last holds 256.
    static char text[512];
    for (int i = 0; i < 512; i++) text[i] = i % 32 == 31 ? '\r' : (char)('A' + i / 32);
    static uint8_t huge[157000];

    g_nmem = g_builds = 0;
    mem_add("hello.bas", bas, sizeof bas);
    mem_add(".gitignore", "x", 1);
    mem_add("ascii.bas", ascii_bas, sizeof ascii_bas - 1);
    mem_add("CHANGELOG.md", "x", 1);
    mem_add("code.bin", bin, sizeof bin);
    mem_add("LINES.TXT", text, sizeof text);
    mem_add("EMPTY.TXT", "", 0);
    mem_add("HUGE.DAT", huge, sizeof huge);
    mem_add("LICENSE", "MIT\r", 4);

    TEST_ASSERT_TRUE(c3_init(g_rom, 1));
    c3_set_disk(dos, view_read);
    run_fields(240);
    TEST_ASSERT_TRUE_MESSAGE(screen_has("DISK EXTENDED COLOR BASIC"), "Disk BASIC did not start");

    type("CLS:DIR\n");
    run_fields(120);
    print_screen();
    TEST_ASSERT_TRUE(screen_has("HELLO    BAS  0 B 1"));
    TEST_ASSERT_TRUE(screen_has("ASCII    BAS  0 A 1"));
    TEST_ASSERT_TRUE(screen_has("CODE     BIN  2 B 3"));
    TEST_ASSERT_TRUE(screen_has("LINES    TXT  1 A 1"));
    TEST_ASSERT_TRUE(screen_has("EMPTY    TXT  1 A 1"));
    TEST_ASSERT_TRUE(screen_has("LICENSE       1 A 1"));
    TEST_ASSERT_FALSE(screen_has("HUGE"));
    TEST_ASSERT_FALSE(screen_has("CHANGE"));

    type("CLS:PRINT FREE(0)\n");
    run_fields(60);
    TEST_ASSERT_TRUE_MESSAGE(screen_has(" 60 "), "FREE(0)");

    type("CLS:RUN\"HELLO\"\n");
    run_fields(120);
    TEST_ASSERT_TRUE_MESSAGE(screen_has("TOKENS"), "tokenized RUN");
    type("CLS:RUN\"ASCII\"\n");
    run_fields(120);
    TEST_ASSERT_TRUE_MESSAGE(screen_has("FROM ASCII"), "ASCII RUN");

    type("CLS:CLEAR200,&H3FFF:LOADM\"CODE\":EXEC:PRINT\"BACK\"\n");
    run_fields(180);
    print_screen();
    TEST_ASSERT_TRUE_MESSAGE(screen_has("BACK"), "LOADM and EXEC");
    for (int i = 0; i < 5000; i++) TEST_ASSERT_EQUAL_HEX8(bin[5 + i], c3_phys(0x14000 + i));

    // OPEN "I" to the end of a file that fills its last sector, and of an
    // empty one. The view must hold while the file is open.
    type("NEW\n10 OPEN\"I\",#1,\"LINES.TXT\"\n20 IF EOF(1) THEN 50\n30 LINEINPUT#1,A$:N=N+1:L=L+LEN(A$)\n"
         "40 GOTO 20\n50 PRINT N;L;LEFT$(A$,3):CLOSE\n60 OPEN\"I\",#1,\"EMPTY.TXT\":PRINT\"E\"EOF(1):CLOSE\n"
         "70 OPEN\"I\",#1,\"LICENSE.\":LINEINPUT#1,A$:PRINT A$:CLOSE\n");
    int before = g_builds;
    type("CLS:RUN\n");
    run_fields(300);
    print_screen();
    TEST_ASSERT_TRUE_MESSAGE(screen_has(" 16  496 PPP"), "reading LINES.TXT");
    TEST_ASSERT_TRUE_MESSAGE(screen_has("E-1"), "EOF of an empty file");
    TEST_ASSERT_TRUE_MESSAGE(screen_has("MIT"), "a file with no extension");
    printf("  %d view builds for 3 OPENs\n", g_builds - before);

    // A file added on the host is there at the next DIR; a SAVE is refused.
    mem_add("NEW.TXT", "HI\r", 3);
    type("CLS:DIR\n");
    run_fields(120);
    TEST_ASSERT_TRUE_MESSAGE(screen_has("NEW      TXT  1 A 1"), "an added file");
    type("CLS:SAVE\"X\"\n");
    run_fields(300);
    print_screen();
    TEST_ASSERT_TRUE_MESSAGE(screen_has("?WP ERROR"), "SAVE to a read-only drive");
}

// PIZERO-348: run Disk BASIC's file commands on a writable disk in memory,
// recording which of its routines each goes through and every sector it reads
// and writes. DECB_MAP=<file> writes the record (docs/decb-file-routines.md is
// the reading of it); without it this only checks that the commands work.
static uint8_t g_img[35 * 18 * 256];
static FILE *g_map;
struct frame { uint16_t ret, s; };
static struct frame g_fr[64];
static int g_nfr;
static uint16_t g_ppc;
static struct { uint16_t at, from; unsigned n, depth; } g_seen[400];
static int g_nseen;
static bool g_tracing;

static uint8_t lmem(uint16_t a) { return c3_phys(0x10000u + a); }
static bool in_decb(uint16_t a) { return a >= 0xC000 && a < 0xE000; }

static void route_note(uint16_t at, uint16_t from, const struct c3_regs *r) {
    for (int i = 0; i < g_nseen; i++)
        if (g_seen[i].at == at && g_seen[i].from == from) { g_seen[i].n++; return; }
    if (g_nseen >= 400) return;
    g_seen[g_nseen].at = at; g_seen[g_nseen].from = from; g_seen[g_nseen].n = 1;
    g_seen[g_nseen++].depth = (unsigned)g_nfr;
    if (g_map) fprintf(g_map, "%*s%04X from %04X  A=%02X B=%02X X=%04X U=%04X devnum=%02X\n", 2 + g_nfr * 2, "",
                       at, from, r->a, r->b, r->x, r->u, lmem(0x6F));
}

// PIZERO-349: the board checks only on jumps, calls and returns. Do they
// catch every arrival at every address we mean to use?
// Where the ROM can run on into the address the map first chose, this is the
// return from the next call it makes: open $C48D, flush $CC6C, close $CB14 and
// $CBC3, record $C2EA. $C938 is also run into, from $C935: take either.
static const uint16_t k_arrive[] = { 0xADC6, 0xC935, 0xC492, 0xC627, 0xCC7B, 0xCB04, 0xCBC6, 0xC2F1, 0xCE39, 0xCCA9, 0xC6F5, 0xCE9C };
#define N_ARRIVE (sizeof k_arrive / sizeof k_arrive[0])
static unsigned g_ran[N_ARRIVE], g_caught[N_ARRIVE];
static unsigned long g_insns, g_jumps, g_calls;
static void arrive_trace(void) {
    uint16_t pc = c3_pc();
    uint8_t op = lmem(pc);
    g_insns++;
    g_jumps += op == 0x0E || op == 0x6E || op == 0x7E || op == 0x17 || op == 0x39 || op == 0x8D || op == 0x9D || op == 0xAD || op == 0xBD
               || (op == 0x35 && (lmem((uint16_t)(pc + 1)) & 0x80));
    for (unsigned i = 0; i < N_ARRIVE; i++) g_ran[i] += pc == k_arrive[i];
}
static void arrive_trap(void) {
    uint16_t pc = c3_pc();
    g_calls++;
    for (unsigned i = 0; i < N_ARRIVE; i++) g_caught[i] += pc == k_arrive[i];
}

static void route_trace(void) {
    arrive_trace();
    struct c3_regs r;
    c3_regs(&r);
    uint16_t prev = g_ppc;
    g_ppc = r.pc;
    bool popped = false;
    while (g_nfr && r.s > g_fr[g_nfr - 1].s) { g_nfr--; popped = true; }
    if (!g_tracing) return;
    uint16_t top = (uint16_t)(lmem(r.s) << 8 | lmem(r.s + 1));
    bool call = !popped && top > prev && top <= prev + 4 && (!g_nfr || g_fr[g_nfr - 1].s != r.s);
    bool entry = in_decb(r.pc) && !in_decb(prev) && !popped;
    bool hook = r.pc >= 0x015E && r.pc < 0x01A9;
    if ((call && in_decb(r.pc)) || entry || (call && hook)) route_note(r.pc, prev, &r);
    if (call && g_nfr < 64) { g_fr[g_nfr].ret = top; g_fr[g_nfr++].s = r.s; }
}

static void sector_note(const char *op, unsigned d, unsigned t, unsigned s, const uint8_t *p) {
    if (g_map && g_tracing)
        fprintf(g_map, "%*s%s d%u t%02u s%02u  %02X %02X %02X %02X\n", 2 + g_nfr * 2, "", op, d, t, s, p[0], p[1], p[2], p[3]);
}
static int img_read(unsigned d, unsigned t, unsigned s, uint8_t *out) {
    if (d || t > 34 || s < 1 || s > 18) return 1;
    memcpy(out, g_img + (t * 18 + s - 1) * 256, 256);
    sector_note("READ ", d, t, s, out);
    return 0;
}
static int img_write(unsigned d, unsigned t, unsigned s, const uint8_t *in) {
    if (d || t > 34 || s < 1 || s > 18) return 1;
    memcpy(g_img + (t * 18 + s - 1) * 256, in, 256);
    sector_note("WRITE", d, t, s, in);
    return 0;
}

static void route_cmd(const char *cmd, const char *want) {
    type("CLS\n");
    if (g_map) fprintf(g_map, "\n### %s\n", cmd);
    g_nseen = g_nfr = 0;
    g_tracing = true;
    type(cmd);
    type("\n");
    run_fields(150);
    g_tracing = false;
    if (g_map) {
        fprintf(g_map, "  counts:");
        for (int i = 0; i < g_nseen; i++) if (g_seen[i].n > 1) fprintf(g_map, " %04X<%04X:%u", g_seen[i].at, g_seen[i].from, g_seen[i].n);
        fprintf(g_map, "\n");
        char row[33];
        for (int r = 0; r < 16; r++) {
            screen_row(r, row);
            int e = 31; while (e >= 0 && row[e] == ' ') e--;
            row[e + 1] = 0;
            if (row[0]) fprintf(g_map, "  | %s\n", row);
        }
    }
    bool bad = screen_has("ERROR") || (want && !screen_has(want));
    if (bad) { printf("  %s\n", cmd); print_screen(); }
    TEST_ASSERT_FALSE_MESSAGE(bad, cmd);
}

static void test_decb_routes(void) {
    static uint8_t dos[8192];
    const char *dir = getenv("COCO_ROM_DIR");
    char path[512];
    snprintf(path, sizeof path, "%s/disk11.rom", dir ? dir : "");
    FILE *fp = fopen(path, "rb");
    size_t n = fp ? fread(dos, 1, sizeof dos, fp) : 0;
    if (fp) fclose(fp);
    if (!load_rom() || n != sizeof dos) TEST_IGNORE_MESSAGE("set COCO_ROM_DIR to a folder with coco3.rom and disk11.rom");
    const char *mp = getenv("DECB_MAP");
    g_map = mp && mp[0] ? fopen(mp, "w") : NULL;
    memset(g_img, 0xFF, sizeof g_img);                    // as DSKINI leaves it
    TEST_ASSERT_TRUE(c3_init(g_rom, 1));
    c3_set_disk(dos, img_read);
    c3_set_disk_write(img_write);
    run_fields(240);
    c3_set_trace(route_trace);
    c3_set_traps(0xFFFFFFFF, arrive_trap);
    route_cmd("X=1", NULL);                               // the prompt's own noise
    type("10 PRINT\"HI\"+\"YA\"\n");
    route_cmd("SAVE\"A\"", NULL);
    route_cmd("SAVE\"A\"", NULL);                         // over itself
    route_cmd("SAVE\"B\",A", NULL);
    route_cmd("LOAD\"A\"", NULL);
    route_cmd("LOAD\"B\"", NULL);
    route_cmd("RUN\"A\"", "HIYA");
    route_cmd("MERGE\"B\"", NULL);
    route_cmd("SAVEM\"M\",&H3000,&H3BFF,&H3000", NULL);
    route_cmd("LOADM\"M\"", NULL);
    route_cmd("DIR", "M        BIN");
    route_cmd("PRINT FREE(0)", NULL);
    route_cmd("OPEN\"O\",#1,\"T\":PRINT#1,\"ONE,TWO\":CLOSE#1", NULL);
    type("NEW\n10 OPEN\"I\",#1,\"T\":INPUT#1,A$,B$:PRINT B$;EOF(1);LOF(1):CLOSE\n");
    route_cmd("RUN", "TWO-1");
    type("NEW\n10 OPEN\"I\",#1,\"T\":LINEINPUT#1,A$:PRINT A$:CLOSE\n");
    route_cmd("RUN", "ONE,TWO");
    type("NEW\n10 OPEN\"D\",#1,\"R\",32:FIELD#1,32 AS A$\n20 LSET A$=\"REC\":PUT#1,3:GET#1,3\n30 PRINT LEFT$(A$,3);LOF(1):CLOSE\n");
    route_cmd("RUN", "REC 3");
    route_cmd("COPY\"T.DAT\"TO\"U.DAT\"", NULL);
    route_cmd("RENAME\"U.DAT\"TO\"V.DAT\"", NULL);
    route_cmd("KILL\"V.DAT\"", NULL);
    c3_set_trace(NULL);
    c3_set_traps(0, NULL);
    printf("  jumps, calls and returns: %lu of %lu instructions, %.1f%%\n", g_jumps, g_insns, 100.0 * g_jumps / g_insns);
    for (unsigned i = 0; i < N_ARRIVE; i++) printf("  $%04X run %u times, caught %u%s\n", k_arrive[i], g_ran[i], g_caught[i], g_ran[i] == g_caught[i] ? "" : "  <-- MISSED");
    TEST_ASSERT_EQUAL_UINT(g_jumps, g_calls);
    for (unsigned i = 0; i < N_ARRIVE; i++) {
        TEST_ASSERT_TRUE(g_ran[i] > 0);
        TEST_ASSERT_EQUAL_UINT(g_ran[i], g_caught[i]);
    }
    if (g_map) {                                          // what the CoCo 3 patches in its RAM copy
        fprintf(g_map, "\n### command tables, 10 bytes each: BASIC, Extended, Disk, the user's\n");
        for (int i = 0; i < 4; i++) {
            for (int j = 0; j < 10; j++) fprintf(g_map, " %02X", lmem((uint16_t)(0x120 + i * 10 + j)));
            fprintf(g_map, "\n");
        }
        fprintf(g_map, "\n### patched\n");
        for (int i = 0; i < 8192; i++)
            if (lmem((uint16_t)(0xC000 + i)) != dos[i]) fprintf(g_map, "  %04X %02X>%02X\n", 0xC000 + i, dos[i], lmem((uint16_t)(0xC000 + i)));
    }
    if (g_map) { fclose(g_map); g_map = NULL; }
}

// PIZERO-362: commands of our own, and one of BASIC's taken over, with the ROMs
// unchanged. The reference is docs/basic-commands.md; this is its proof.
#define BC_STATEMENT BASIC_STATEMENT  // every statement: A = its first character, $A6 points at it
#define BC_RETURN    0xADC5   // an operand byte, never run: where a ROM call of ours returns to
#define BC_ERROR     0xAC46   // B = error number * 2
#define BC_STRING    0x8748   // evaluate a string: X = address, B = length
#define BC_BYTE      0xB70B   // evaluate 0-255 into B
#define BC_COMMA     0xB26D   // step over a comma, or ?SN ERROR
#define BC_PUTCHAR   0xA282   // print A

enum { BC_CD = 1, BC_MKDIR, BC_MOUNT, BC_DIR, BC_RESTART };
static const struct basic_word k_bc[] = { { "CD", BC_CD }, { "MKDIR", BC_MKDIR }, { "MOUNT", BC_MOUNT }, { "\xCE", BC_DIR }, { "RESTART", BC_RESTART } };
static struct { int id, step, num; char arg[64], out[80]; int outpos; } g_bc;
static bool g_bc_dir;                                      // take DIR over, or leave it to the ROM
static char g_bc_log[512];

static void lpoke(uint16_t a, uint8_t v) { c3_poke(0x10000u + a, v); }
static uint16_t lword(uint16_t a) { return (uint16_t)(lmem(a) << 8 | lmem((uint16_t)(a + 1))); }

static void bc_call(struct c3_regs *r, uint16_t rom) {     // JSR rom, returning to BC_RETURN
    r->s -= 2;
    lpoke(r->s, BC_RETURN >> 8); lpoke((uint16_t)(r->s + 1), BC_RETURN & 0xFF);
    r->pc = rom;
}
static void bc_rts(struct c3_regs *r) { r->pc = lword(r->s); r->s += 2; }

static int bc_match(uint16_t at, uint16_t *args) {          // the board's own matcher
    return basic_word_match(k_bc, sizeof k_bc / sizeof k_bc[0], lmem, at, args);
}

static void bc_step(struct c3_regs *r) {
    bool some = lmem(lword(0xA6)) && lmem(lword(0xA6)) != ':';
    for (;;) switch (g_bc.step++) {
    case 0:
        if (g_bc.id == BC_MOUNT) { bc_call(r, BC_BYTE); return; }
        g_bc.step = 2;
        break;
    case 1: g_bc.num = r->b; bc_call(r, BC_COMMA); return;
    case 2:
        if (!some) { g_bc.step = 4; break; }
        bc_call(r, BC_STRING);
        return;
    case 3:
        for (int i = 0; i < r->b && i < 63; i++) { g_bc.arg[i] = (char)lmem((uint16_t)(r->x + i)); g_bc.arg[i + 1] = 0; }
        break;
    case 4: {
        size_t n = strlen(g_bc_log);
        snprintf(g_bc_log + n, sizeof g_bc_log - n, "%d,%d,%s;", g_bc.id, g_bc.num, g_bc.arg);
        if (!strcmp(g_bc.arg, "NONE")) { r->b = 0x34; r->pc = BC_ERROR; g_bc.id = 0; return; }
        snprintf(g_bc.out, sizeof g_bc.out, "<%d %s>\r", g_bc.id, g_bc.arg);
        break;
    }
    default:
        if (g_bc.out[g_bc.outpos]) { r->a = (uint8_t)g_bc.out[g_bc.outpos++]; bc_call(r, BC_PUTCHAR); return; }
        g_bc.id = 0;
        bc_rts(r);
        return;
    }
}

static void bc_trace(void) {
    uint16_t pc = c3_pc();
    if (pc != BC_STATEMENT && pc != BC_RETURN) return;
    struct c3_regs r;
    c3_regs(&r);
    if (pc == BC_STATEMENT) {
        uint16_t args, at = lword(0xA6);
        int id = bc_match(at, &args);
        if (!id || (id == BC_DIR && !g_bc_dir)) return;
        memset(&g_bc, 0, sizeof g_bc);                     // drops one an error cut short
        g_bc.id = id;
        lpoke(0xA6, (uint8_t)(args >> 8)); lpoke(0xA7, (uint8_t)args);
    } else if (!g_bc.id) return;
    bc_step(&r);
    c3_set_regs(&r);
}

static void bc_check(const char *cmd, const char *log, const char *shown) {
    type("CLS\n");
    g_bc_log[0] = 0;
    type(cmd);
    type("\n");
    run_fields(60);
    if (strcmp(log, g_bc_log) || !screen_has(shown)) { printf("  %s\n  log %s\n", cmd, g_bc_log); print_screen(); }
    TEST_ASSERT_EQUAL_STRING_MESSAGE(log, g_bc_log, cmd);
    TEST_ASSERT_TRUE_MESSAGE(screen_has(shown), cmd);
}

static void test_basic_commands(void) {
    static uint8_t dos[8192];
    const char *dir = getenv("COCO_ROM_DIR");
    char path[512];
    snprintf(path, sizeof path, "%s/disk11.rom", dir ? dir : "");
    FILE *fp = fopen(path, "rb");
    size_t n = fp ? fread(dos, 1, sizeof dos, fp) : 0;
    if (fp) fclose(fp);
    if (!load_rom() || n != sizeof dos) TEST_IGNORE_MESSAGE("set COCO_ROM_DIR to a folder with coco3.rom and disk11.rom");
    memset(g_img, 0xFF, sizeof g_img);
    TEST_ASSERT_TRUE(c3_init(g_rom, 1));
    c3_set_disk(dos, img_read);
    run_fields(240);
    static const uint8_t rom_bytes[] = BASIC_STATEMENT_BYTES;
    for (unsigned i = 0; i < sizeof rom_bytes; i++) TEST_ASSERT_EQUAL_HEX8(rom_bytes[i], lmem((uint16_t)(BC_STATEMENT + i)));
    c3_set_traps(1u << (BC_STATEMENT >> 11), bc_trace);      // as the board does it
    g_bc_dir = true;
    bc_check("CD\"GAMES\"", "1,0,GAMES;", "<1 GAMES>");
    bc_check("CD", "1,0,;", "<1 >");
    bc_check("CD=5:PRINT CD*2", "", " 10");               // a variable still
    bc_check("CD$=\"V\":PRINT CD$+\"W\"", "", "VW");
    bc_check("A$=\"X\":CD A$+\"Y\":CD\"Z\"", "1,0,XY;1,0,Z;", "<1 Z>");
    bc_check("IF 1=1 THEN CD\"T\" ELSE CD\"E\"", "1,0,T;", "<1 T>");
    bc_check("IF 1=2 THEN CD\"T\" ELSE CD\"E\"", "1,0,E;", "<1 E>");
    bc_check("MOUNT 1+1,\"B\"", "3,2,B;", "<3 B>");
    bc_check("CD\"NONE\"", "1,0,NONE;", "?NE ERROR");
    bc_check("CD 5", "", "?TM ERROR");                    // the ROM's own, part way through ours
    bc_check("PRINT 6*7", "", " 42");
    bc_check("CD\"A\"X", "1,0,A;", "?SN ERROR");
    bc_check("DIR", "4,0,;", "<4 >");
    bc_check("RESTART", "5,0,;", "<5 >");                  // PIZERO-374; only recognised here
    bc_check("IF 1=1 THEN RESTART", "5,0,;", "<5 >");
    bc_check("RESTART=7:PRINT RESTART", "", " 7");
    // PIZERO-392: after graphics, and at the end of a longer line.
    bc_check("PMODE4,1:SCREEN1,1:PCLS5:FORI=1TO300:NEXT:RESTART", "5,0,;", "<5 >");
    bc_check("PMODE4,1:SCREEN1,1:PCLS5:POKE&HFF23,0:FORI=1TO300:NEXT:RESTART", "5,0,;", "<5 >");
    bc_check("PALETTE0,63:PMODE4,1:SCREEN1,1:PCLS5:FORI=1TO300:NEXT:RESTART", "5,0,;", "<5 >");
    bc_check("A=1:A=1:A=1:A=1:A=1:A=1:A=1:PMODE4,1:SCREEN1,1:PCLS5:FORI=1TO200:NEXT:RESTART", "5,0,;", "<5 >");
    bc_check("RESTORE", "", "OK");
    type("NEW\n10 RESTART\n");
    bc_check("RUN", "5,0,;", "<5 >");
    bc_check("LIST", "", "10 RESTART");
    type("NEW\n10 CD\"P\":MKDIR\"N\"\n20 PRINT\"DONE\"\n");
    bc_check("RUN", "1,0,P;2,0,N;", "DONE");
    bc_check("LIST", "", "10 CD\"P\":MKDIR\"N\"");
    {                                                      // stored as typed: no token inside a word
        uint16_t p = (uint16_t)(lword(0x19) + 4);
        static const char want[] = "CD\"P\":MKDIR\"N\"";
        for (unsigned i = 0; i < sizeof want; i++) TEST_ASSERT_EQUAL_HEX8(want[i], lmem((uint16_t)(p + i)));
    }
    bc_check("XDIR=3:PRINT XDIR*5", "", " 15");            // DIR inside a name is left alone
    bc_check("DIRX=3", "", "?TM ERROR");                   // at the front it is the command
    g_bc_dir = false;
    bc_check("DIR", "", "OK");                            // the ROM's DIR, of an empty disk
    TEST_ASSERT_FALSE(screen_has("<4"));
    c3_set_traps(0, NULL);
    bc_check("CD\"GAMES\"", "", "?SN ERROR");             // as a real CoCo
}

// PIZERO-359: our DIR, run by the same code as the board, over the real ROMs.
// Drive 0 is a made-up folder, drive 1 a disk image.
struct fake_file { const char *name; uint32_t size; uint8_t kind; };
static struct fake_file g_ff[100];
static int g_ff_n, g_ff_i, g_ff_kinds, g_ff_opens;
static struct dirc_dsk g_ff_dsk;
static bool g_ff_img;
static uint8_t g_dimg[35][18][256];

static int dimg_read(void *, unsigned t, unsigned s, uint8_t out[256]) { memcpy(out, g_dimg[t][s - 1], 256); return 0; }
static int ff_open(void *, unsigned drive, const char *arg, char *title, size_t tn, char *pat, size_t pn) {
    g_ff_i = 0;
    g_ff_img = drive == 1;
    if (drive > 1) return drive == 2 ? DIRC_EMPTY : BASIC_E_IO;
    g_ff_opens++;
    if (g_ff_img) {
        g_ff_dsk.read = dimg_read; g_ff_dsk.path = "/COCO/DSK/TEST.DSK";
        return dirc_dsk_open(&g_ff_dsk, drive, arg, title, tn, pat, pn);
    }
    snprintf(title, tn, "/coco/basic"); snprintf(pat, pn, "%s", arg);
    return 0;
}
static bool ff_rewind(void *) { g_ff_i = 0; return g_ff_img ? dirc_dsk_rewind(&g_ff_dsk) : true; }
static int ff_next(void *, struct dirc_item *it) {
    if (g_ff_img) return dirc_dsk_next(&g_ff_dsk, it);
    if (g_ff_i == g_ff_n) return 0;
    const struct fake_file *f = &g_ff[g_ff_i++];
    snprintf(it->name, sizeof it->name, "%s", f->name);
    it->size = f->size; it->kind = f->kind == DIRC_FOLDER ? DIRC_FOLDER : DIRC_UNKNOWN;
    return 1;
}
static void ff_kind(void *, struct dirc_item *it) {
    g_ff_kinds++;
    for (int i = 0; i < g_ff_n; i++) if (!strcmp(g_ff[i].name, it->name)) it->kind = g_ff[i].kind;
}
static long ff_free(void *) { return g_ff_img ? dirc_dsk_free(&g_ff_dsk) : -1; }
static void ff_close(void *) { g_ff_opens--; }
static const struct dirc_src k_ff = { ff_open, ff_rewind, ff_next, ff_kind, ff_free, ff_close };

static struct dirc g_dc;
static bool g_dc_active;
static int g_dc_cancels;
static uint8_t dc_peek(uint16_t a) { return lmem(a); }
static struct txtc g_tc;                                  // PIZERO-365: CD
static int g_dc_id;
static char g_cd_log[300];
static int cd_fake(struct basic_ctx *c, const char *arg, const char *, char *reply, size_t n) {
    unsigned d = c->peek(DECB_DEFDRV);
    if (arg && decb_files_open(c, d)) return BASIC_E_AO;
    snprintf(g_cd_log, sizeof g_cd_log, "%u:%s", d, arg ? arg : "(none)");
    if (!arg) snprintf(reply, n, "/COCO\r");
    return arg && !strcmp(arg, "NOPE") ? BASIC_E_NE : 0;
}
static int ed_fake(struct basic_ctx *, const char *arg, const char *, char *, size_t) {
    snprintf(g_cd_log, sizeof g_cd_log, "E:%s", arg ? arg : "(none)");
    return 0;
}
static int dc_start(int id, struct basic_ctx *c) {
    if (id == 3 && !txtc_edit_is_ours(c)) return BASIC_LEAVE;
    g_dc_id = id == 3 ? 2 : id;
    if (id == 3) { txtc_begin(&g_tc, ed_fake); g_tc.wait = TXTC_EDIT_WAIT; }
    else if (id == 2) txtc_begin(&g_tc, cd_fake);
    else dirc_begin(&g_dc, &k_ff, NULL, c->peek(0x095A), true);
    return BASIC_RUN;
}
static bool dc_step(struct basic_ctx *c) { return g_dc_id == 2 ? txtc_step(&g_tc, c) : dirc_step(&g_dc, c); }
static void dc_cancel(void) { dirc_close(&g_dc); g_dc_cancels++; }
static const struct basic_word k_dc_words[] = { { "\xCE", 1 }, { "CD", 2 }, { "\xB6", 3 } };
static const struct basic_commands k_dc = { k_dc_words, 3, dc_start, dc_step, dc_cancel };

static void dc_landed(void) {
    struct c3_regs r;
    c3_regs(&r);
    struct basic_ctx c;
    c.peek = dc_peek; c.poke = lpoke;
    c.pc = r.pc; c.s = r.s; c.x = r.x; c.a = r.a; c.b = r.b;
    if (basic_landed(&k_dc, true, &g_dc_active, &c) != BASIC_RUN) return;
    r.pc = c.pc; r.s = c.s; r.x = c.x; r.a = c.a; r.b = c.b;
    c3_set_regs(&r);
}
static void dc_show(const char *cmd) { type("CLS\n"); type(cmd); type("\n"); run_fields(150); printf("  %s\n", cmd); print_screen(); }
static void dc_ff(const char *name, uint32_t size, uint8_t kind) { g_ff[g_ff_n++] = { name, size, kind }; }
#define SEES(s) TEST_ASSERT_TRUE_MESSAGE(screen_has(s), s)
#define SEES_NOT(s) TEST_ASSERT_FALSE_MESSAGE(screen_has(s), s)

static void test_dir_command(void) {
    static uint8_t dos[8192];
    const char *dir = getenv("COCO_ROM_DIR");
    char path[512];
    snprintf(path, sizeof path, "%s/disk11.rom", dir ? dir : "");
    FILE *fp = fopen(path, "rb");
    size_t n = fp ? fread(dos, 1, sizeof dos, fp) : 0;
    if (fp) fclose(fp);
    if (!load_rom() || n != sizeof dos) TEST_IGNORE_MESSAGE("set COCO_ROM_DIR to a folder with coco3.rom and disk11.rom");
    memset(g_img, 0xFF, sizeof g_img);
    TEST_ASSERT_TRUE(c3_init(g_rom, 1));
    c3_set_disk(dos, img_read);
    run_fields(240);
    g_dc_active = false; g_ff_n = g_ff_opens = g_dc_cancels = 0;
    c3_set_traps(1u << (BASIC_STATEMENT >> 11), dc_landed);

    dc_ff("zaxxon.bin", 24000, DIRC_PROGRAM);
    dc_ff("notes.txt", 1025, DIRC_TEXT);
    dc_ff("Games", 0, DIRC_FOLDER);
    dc_ff("adventure.bas", 12288, DIRC_BASIC);
    dc_ff("bach.dsk", 161280, DIRC_DISK);
    dc_ff("empty", 0, DIRC_DATA);
    dc_ff("my favourite recipes for soup.txt", 5000, DIRC_TEXT);
    dc_show("DIR");
    char row[33];
    static const char *const want[] = { "/COCO/BASIC", "GAMES             FOLDER", "ADVENTURE.BAS     BASIC     12K",
        "BACH.DSK          DISK     158K", "EMPTY             DATA       0K", "MY FAVOURITE RECIPES FOR SOUP.T",
        "XT                TEXT       5K", "NOTES.TXT         TEXT       2K", "ZAXXON.BIN        PROGRAM   24K", "6 FILES, 1 FOLDER", "OK" };
    for (unsigned i = 0; i < sizeof want / sizeof want[0]; i++) {
        screen_row((int)i + 2, row);
        for (int k = 31; k >= 0 && row[k] == ' '; k--) row[k] = 0;
        TEST_ASSERT_EQUAL_STRING(want[i], row);
    }
    TEST_ASSERT_EQUAL_INT(0, g_ff_opens);
    dc_show("DIR\"*.TXT\"");      SEES("NOTES.TXT"); SEES("2 FILES"); SEES_NOT("ZAXXON");
    dc_show("A$=\"Z\":DIR A$+\"*\":PRINT\"NEXT\""); SEES("1 FILE"); SEES_NOT("1 FILES"); SEES("ZAXXON"); SEES("NEXT");
    dc_show("DIR\"NOPE\"");        SEES("?NE ERROR");
    dc_show("DIR 0");              SEES("ADVENTURE");
    dc_show("DIR 2:PRINT\"NEXT\""); SEES("DRIVE 2 IS EMPTY"); SEES("NEXT");
    dc_show("DIR 3");              SEES("?IO ERROR");
    dc_show("DIR 7");              SEES("?DN ERROR");
    dc_show("DIR\"*\"X");          SEES("?SN ERROR"); SEES_NOT("ZAXXON");
    dc_show("IF 1=1 THEN DIR ELSE PRINT\"NO\""); SEES("6 FILES"); SEES_NOT("NO ");
    TEST_ASSERT_EQUAL_INT(0, g_ff_opens);

    // A disk image: 20 files, one deleted, 20 granules used.
    memset(g_dimg, 0xFF, sizeof g_dimg);
    memset(g_dimg[17][1], 0, 256); memset(g_dimg[17][1], 0xFF, 68);
    for (int i = 0; i < 20; i++) {
        uint8_t *e = g_dimg[17][2 + i / 8] + 32 * (i % 8);
        memset(e, 0, 32); snprintf((char *)e, 12, "FILE%-4dBAS", 20 - i);
        e[11] = 0; e[13] = (uint8_t)i; e[14] = 1; e[15] = 0;
        g_dimg[17][1][i] = 0xC4;                           // four sectors: 1K
    }
    g_dimg[17][2][0] = 0;
    dc_show("DIR 1");
    SEES("DRIVE 1  /COCO/DSK/TEST.DSK"); SEES("19 FILES  ANY KEY FOR MORE"); SEES("FILE1.BAS         BASIC      1K");
    type(" "); run_fields(100); print_screen();
    SEES("19 FILES, 108K FREE"); SEES_NOT("ANY KEY"); SEES("FILE9.BAS  ");

    // Every one of 90 names, once, in order, however long the list is.
    static char many[90][12];
    g_ff_n = 0;
    for (int i = 0; i < 90; i++) { snprintf(many[i], 12, "N%02d.TXT", i * 37 % 90); dc_ff(many[i], 1, DIRC_TEXT); }
    g_ff_kinds = 0;
    type("CLS\nDIR\n"); run_fields(150);
    SEES("90 FILES  ANY KEY FOR MORE"); SEES("/COCO/BASIC"); SEES("N13.TXT"); SEES_NOT("N14.TXT");
    TEST_ASSERT_TRUE(g_ff_kinds <= 15);                    // only what is shown is opened
    type(" "); run_fields(150); SEES("N14.TXT"); SEES("N28.TXT"); SEES_NOT("N29.TXT"); SEES("90 FILES  ANY KEY");
    type(" "); run_fields(150); SEES("N43.TXT"); TEST_ASSERT_EQUAL_INT(1, g_ff_opens);
    print_screen();
    c3_key(2, 6, 1); run_fields(5); c3_key(2, 6, 0); run_fields(60);                  // BREAK
    type("CLS\nPRINT 6*7\n"); SEES(" 42");
    TEST_ASSERT_EQUAL_INT(0, g_ff_opens);
    // In a program it does not stop, and its 90 lines all pass.
    type("NEW\n10 DIR\n20 PRINT\"DONE\"\n");
    g_ff_kinds = 0;
    type("RUN\n"); run_fields(700); print_screen();
    SEES("DONE"); SEES("90 FILES"); SEES("N89.TXT");
    TEST_ASSERT_EQUAL_INT(90, g_ff_kinds);
    // BREAK part way leaves nothing behind.
    type("RUN\n"); run_fields(30);
    c3_key(2, 6, 1); run_fields(20); c3_key(2, 6, 0); run_fields(30); print_screen();
    SEES("BREAK IN 10");
    type("CLS\nPRINT 6*7\n"); SEES(" 42");
    TEST_ASSERT_EQUAL_INT(0, g_ff_opens);
    // 80 columns: as wide as it can be, and it says so in the width used.
    type("WIDTH 80\nDIR\n"); run_fields(150);
    TEST_ASSERT_EQUAL_UINT8(80, g_dc.cols); TEST_ASSERT_EQUAL_UINT8(24, g_dc.rows);
    TEST_ASSERT_EQUAL_UINT8(DC_KEY, g_dc.step);
    c3_set_traps(0, NULL);
}

static void cd_check(const char *cmd, const char *log, const char *shown) {
    g_cd_log[0] = 0;
    type("CLS\n"); type(cmd); type("\n"); run_fields(60);
    if (strcmp(log, g_cd_log) || !screen_has(shown)) { printf("  %s: %s\n", cmd, g_cd_log); print_screen(); }
    TEST_ASSERT_EQUAL_STRING_MESSAGE(log, g_cd_log, cmd);
    TEST_ASSERT_TRUE_MESSAGE(screen_has(shown), cmd);
}
// PIZERO-365: CD's own steps, and the open-file check against Disk BASIC's.
static void test_cd_command(void) {
    static uint8_t dos[8192];
    const char *dir = getenv("COCO_ROM_DIR");
    char path[512];
    snprintf(path, sizeof path, "%s/disk11.rom", dir ? dir : "");
    FILE *fp = fopen(path, "rb");
    size_t n = fp ? fread(dos, 1, sizeof dos, fp) : 0;
    if (fp) fclose(fp);
    if (!load_rom() || n != sizeof dos) TEST_IGNORE_MESSAGE("set COCO_ROM_DIR to a folder with coco3.rom and disk11.rom");
    memset(g_img, 0xFF, sizeof g_img);
    TEST_ASSERT_TRUE(c3_init(g_rom, 1));
    c3_set_disk(dos, img_read);
    c3_set_disk_write(img_write);
    run_fields(240);
    g_dc_active = false;
    c3_set_traps(1u << (BASIC_STATEMENT >> 11), dc_landed);
    cd_check("CD", "0:(none)", "/COCO");
    cd_check("CD\"GAMES\":PRINT\"NEXT\"", "0:GAMES", "NEXT");
    cd_check("A$=\"..\":CD A$+\"/BIN\"", "0:../BIN", "OK");
    cd_check("CD\"NOPE\"", "0:NOPE", "?NE ERROR");
    cd_check("CD 5", "", "?TM ERROR");
    cd_check("CD\"A\"X", "", "?SN ERROR");
    cd_check("CD=5:PRINT CD*2", "", " 10");
    cd_check("DRIVE 1:CD\"X\":DRIVE 0", "1:X", "OK");
    cd_check("IF 1=1 THEN CD ELSE CD\"Y\"", "0:(none)", "/COCO");
    // PIZERO-378: EDIT with a name is ours, and holds BASIC for over a frame.
    cd_check("EDIT\"NOTES.TXT\"", "E:NOTES.TXT", "OK");
    cd_check("A$=\"N\":EDIT A$+\"/TXT\":PRINT\"AFTER\"", "E:N/TXT", "AFTER");
    cd_check("EDIT\"A\"X", "", "?SN ERROR");
    cd_check("EDIT CHR$(65)", "E:A", "OK");
    type("NEW\n5 FOR I=1 TO 999:NEXT\n10 EDIT\"Q\":PRINT\"AFT\"+\"ER\"\n20 PRINT\"HI\"\nPOKE 65497,0\nCLS\n");
    g_cd_log[0] = 0;
    type("RUN\n");
    TEST_ASSERT_EQUAL_STRING("", g_cd_log);                // still in the loop
    for (int i = 0; i < 200 && !g_cd_log[0]; i++) run_fields(1);
    TEST_ASSERT_EQUAL_STRING("E:Q", g_cd_log);
    SEES_NOT("AFTER");
    run_fields(30); SEES("AFTER"); SEES("HI");
    type("POKE 65496,0\n");
    g_cd_log[0] = 0;                                       // and a line number is the ROM's
    type("CLS\nEDIT 20\n"); run_fields(30); print_screen();
    SEES("20 PRINT\"HI\""); TEST_ASSERT_EQUAL_STRING("", g_cd_log);
    type("\n"); run_fields(30); type("CLS\nPRINT 6*7\n"); run_fields(30); SEES(" 42");
    type("OPEN\"O\",#1,\"F\"\n"); run_fields(400);                  // a file open on this drive
    TEST_ASSERT_EQUAL_UINT8(1, lmem(0x0800));
    g_cd_log[0] = 0;
    type("CLS\nCD\"X\"\n"); run_fields(500);                      // an error closes the files first
    SEES("?AO ERROR"); TEST_ASSERT_EQUAL_STRING("", g_cd_log);
    TEST_ASSERT_EQUAL_UINT8(0, lmem(0x0800));
    cd_check("CD\"X\"", "0:X", "OK");
    TEST_ASSERT_FALSE(g_dc_active);
    c3_set_traps(0, NULL);
}

// PIZERO-350, 351, 364: files in a folder, read by Disk BASIC's own LOAD,
// LOADM and OPEN with decb_steps.h under them. g_mem is the card; names in it
// are whole paths. The disk in the drive is g_img, which nothing may write to.
static const char *g_ld_here;                              // NULL: drive 0 is a disk
static int g_ld_opens, g_ld_writes;
static struct decbs g_ld;
static bool g_ld_active;
static const struct memfile *ld_at(const char *p) {
    for (int i = 0; i < g_nmem; i++) if (!strcasecmp(g_mem[i].name, p)) return &g_mem[i];
    return NULL;
}
static const char *ld_folder(unsigned d) { return d ? NULL : g_ld_here; }
static int g_looks;                                    // PIZERO-408: at the card, each about 5 ms on the board
static bool ld_is_file(const char *p) { g_looks++; return ld_at(p) != NULL; }
static bool ld_is_folder(const char *p) { return !strcasecmp(p, "0:/coco") || !strcasecmp(p, "0:/coco/games"); }
static bool ld_first(const char *folder, const char *pat, const char *ext, char *name, size_t n) {
    name[0] = 0; g_looks++;
    for (int i = 0; i < g_nmem; i++) {
        char dir[96];
        const char *leaf = brw_leaf(g_mem[i].name);
        snprintf(dir, sizeof dir, "%s", g_mem[i].name); brw_up(dir);
        if (!strcasecmp(dir, folder) && fnm_matches(pat, leaf, ext) && fnm_better(leaf, name, ext)) snprintf(name, n, "%s", leaf);
    }
    return name[0] != 0;
}
static void *ld_open(const char *p, uint32_t *size) {
    const struct memfile *m = ld_at(p);
    g_looks++;
    if (!m) return NULL;
    *size = m->size; g_ld_opens++;
    return (void *)m;
}
static int ld_read(void *f, uint32_t off, uint8_t *out, int n) {
    const struct memfile *m = (const struct memfile *)f;
    if (off >= m->size) return 0;
    if ((uint32_t)n > m->size - off) n = (int)(m->size - off);
    memcpy(out, m->data + off, (size_t)n);
    return n;
}
static void ld_close(void *) { g_ld_opens--; }
// Writing: a finished file joins g_mem, over one of the same name.
struct ld_out { char path[96]; uint8_t *data; int n; bool add; };
static bool g_ld_lock;
static int g_ld_room, g_ld_replaced, g_ld_dropped;
static bool ld_locked(const char *p) { return g_ld_lock && brw_inside("0:/coco", p); }
static void *ld_create(const char *p, uint8_t *) {
    struct ld_out *o = (struct ld_out *)calloc(1, sizeof *o);
    snprintf(o->path, sizeof o->path, "%s", p);
    o->data = (uint8_t *)malloc(260000); g_ld_opens++;
    return o;
}
static void *ld_append(const char *p, uint32_t *size, uint8_t *) {
    const struct memfile *m = ld_at(p);
    struct ld_out *o = (struct ld_out *)ld_create(p, NULL);
    memcpy(o->data, m->data, m->size);
    *size = m->size; o->n = (int)m->size; o->add = true;
    return o;
}
static bool ld_write(void *f, const uint8_t *in, int n) {
    struct ld_out *o = (struct ld_out *)f;
    if (o->n + n > g_ld_room) return false;
    memcpy(o->data + o->n, in, (size_t)n); o->n += n;
    return true;
}
static bool ld_finish(void *f, bool keep) {
    struct ld_out *o = (struct ld_out *)f;             // leaked when kept: g_mem points into it
    g_ld_opens--;
    if (!keep) { g_ld_dropped++; free(o->data); free(o); return true; }
    struct memfile *m = (struct memfile *)ld_at(o->path);
    if (m) { g_ld_replaced += !o->add; m->data = o->data; m->size = (uint32_t)o->n; }
    else mem_add(o->path, o->data, (uint32_t)o->n);
    return true;
}
static bool ld_writing(void *f, const char *p) { return !strcasecmp(((struct ld_out *)f)->path, p); }
static const char *in_path(unsigned d);
static const struct decbs_card k_ld = { ld_folder, { ld_is_file, ld_is_folder, ld_first }, ld_open, ld_read, ld_close,
    ld_locked, ld_create, ld_write, ld_finish, ld_writing, in_path, ld_append };
static bool ld_routine(struct basic_ctx *c) { return decbs_routine(&g_ld, c); }
// PIZERO-356: KILL's steps. Names in g_kf are what a folder holds.
static char g_kf[12][16];
static int g_kn, g_kdone, g_kwas;
static bool g_kdisk, g_krom, g_kbegan;
static int k_kill(struct basic_ctx *c, const char *arg, char *reply, size_t n, bool yes) {
    if (g_kdisk || !arg || !arg[0]) return TXTC_ROM;
    bool wild = strpbrk(arg, "*?") != NULL;
    int hits = 0, one = -1;
    for (int i = 0; i < g_kn; i++) if (dirc_match(arg, g_kf[i])) { hits++; one = i; }
    if (!yes && !hits) return BASIC_E_NE;
    if (!yes && wild && txtc_typed(c)) { snprintf(reply, n, "KILL %d FILES? ", hits); return TXTC_ASK; }
    if (one < 0) return 0;
    memmove(g_kf[one], g_kf[one + 1], (size_t)(11 - one) * 16);
    g_kn--; g_kdone++;
    return wild ? TXTC_MORE : 0;
}
static int k_first(struct basic_ctx *c, const char *a, const char *, char *r, size_t n) { bool y = g_kbegan; g_kbegan = true; return k_kill(c, a, r, n, y); }
static int k_yes(struct basic_ctx *c, const char *a, const char *, char *r, size_t n) { return k_kill(c, a, r, n, true); }
// PIZERO-357, 358: the real COPY and RENAME, over g_mem and g_img.
static bool ld_next(const char *folder, const char *pat, const char *after, char *name, size_t n) {
    name[0] = 0;
    for (int i = 0; i < g_nmem; i++) {
        char dir[96];
        const char *leaf = brw_leaf(g_mem[i].name);
        snprintf(dir, sizeof dir, "%s", g_mem[i].name); brw_up(dir);
        if (!strcasecmp(dir, folder) && dirc_match(pat, leaf) && strcasecmp(leaf, after) > 0
            && (!name[0] || strcasecmp(leaf, name) < 0)) snprintf(name, n, "%s", leaf);
    }
    return name[0] != 0;
}
static int ld_rename(const char *a, const char *b) {
    struct memfile *m = (struct memfile *)ld_at(a);
    if (!m) return BASIC_E_IO;
    m->name = strdup(b);
    return 0;
}
static bool ld_is_disk(unsigned d) { return d == 0 && !g_ld_here; }
static bool ld_dlock(unsigned) { return g_ld_lock; }
static int ld_rd(void *d, unsigned t, unsigned s, uint8_t *o) { return img_read(*(unsigned *)d, t, s, o); }
static int ld_wr(void *d, unsigned t, unsigned s, const uint8_t *i) { return img_write(*(unsigned *)d, t, s, i); }
static const struct copy_env k_env = { &k_ld, ld_is_disk, ld_dlock, ld_rd, ld_wr, ld_next, ld_rename };
static struct copy g_cp;
static int k_copy(struct basic_ctx *c, const char *a, const char *to, char *r, size_t n) { return copy_run(&g_cp, c, a, to, r, n); }
static int k_rename(struct basic_ctx *c, const char *a, const char *to, char *, size_t) { return rename_run(&k_env, c, a, to); }

// PIZERO-366: the real MKDIR and RMDIR. One made folder is enough.
static char g_made[96];
static struct folder_holds g_holds;
static bool fo_is_folder(const char *p) { return (g_made[0] && !strcasecmp(p, g_made)) || ld_is_folder(p); }
static int fo_make(const char *p) { snprintf(g_made, sizeof g_made, "%s", p); return 0; }
static int fo_remove(const char *p) { if (strcasecmp(p, g_made)) return BASIC_E_AO; g_made[0] = 0; return 0; }
static bool fo_holds(const char *p, struct folder_holds *h) {
    if (!strcasecmp(p, g_made)) *h = g_holds; else h->files = 2;
    return true;
}
static struct decbs_card g_fo_card;
static const struct folder_env k_fo = { &g_fo_card, ld_is_disk, fo_make, fo_remove, fo_holds };
static int k_mkdir(struct basic_ctx *c, const char *a, const char *, char *r, size_t n) { return mkdir_run(&k_fo, c, a, r, n); }
static int k_rmdir(struct basic_ctx *c, const char *a, const char *, char *r, size_t n) { return rmdir_run(&k_fo, c, a, r, n); }

// PIZERO-369: the real RUN. Any .DSK is g_img.
static char g_cd[96];
static int k_cd(struct basic_ctx *, unsigned d, const char *p) { snprintf(g_cd, sizeof g_cd, "%u %s", d, p); g_ld_here = NULL; return 0; }
static char g_cart[96];
static bool k_cart(const char *p, char *why, size_t n) { if (strstr(p, "BAD")) { snprintf(why, n, "NOT A CARTRIDGE IMAGE"); return false; } snprintf(g_cart, sizeof g_cart, "%s", p); return true; }
// Two calls a frame, so that the second has to wait. No frame may have two looks.
static int g_runs, g_run_most;
static uint32_t k_frame(void) { return (uint32_t)g_runs / 2; }
static void k_keep(void *f, const char *, uint32_t) { ld_close(f); }
static const struct run_env k_run = { &k_env, k_cd, k_cart, k_frame, k_keep };
static struct run g_rn;

static int k_runit(struct basic_ctx *c, const char *a, const char *, char *r, size_t n) {
    static int frame_looks;
    int was = g_looks;
    if (!(++g_runs & 1)) frame_looks = 0;
    int v = run_run(&g_rn, c, a, r, n);
    frame_looks += g_looks - was;
    if (frame_looks > g_run_most) g_run_most = frame_looks;
    // The ROM opens the file next: not in a frame that has had its look.
    if (v == TXTC_ROM || v == TXTC_LOADM) TEST_ASSERT_EQUAL_INT(0, frame_looks);
    return v;
}

// PIZERO-385: the real INFO.
static bool in_stat(const char *p, struct info_stat *st) {
    const struct memfile *m = ld_at(p);
    if (!m && !ld_is_folder(p) && !strstr(p, ".DSK")) return false;
    st->size = m ? m->size : 161280; st->date = (46 << 9) | (12 << 5) | 30; st->time = (14 << 11) | (5 << 5);
    return true;
}
static const char *in_path(unsigned d) { return d ? NULL : g_ld_here ? g_ld_here : "0:/coco/WORK.DSK"; }
static void in_machine(char *out, size_t n) {
    static const uint8_t cid[16] = { 3, 'S', 'D', 'S', 'D', '3', '2', 'G', 0x80, 0x7A, 0x3F, 0x21, 0xC4, 0x01, 0x83, 0 };
    info_card_id(cid, out, n);
    for (int i = 3; i < 20; i++) snprintf(out + strlen(out), n - strlen(out), "row %d\r", i);
}
static const struct info_env k_ienv = { &k_env, in_stat, fo_holds, in_path, in_machine };
static struct info g_in;
static int k_info(struct basic_ctx *c, const char *a, const char *, char *r, size_t n) { return info_run(&g_in, c, true, a, r, n); }

static struct txtc g_kt;
// PIZERO-367: the real DRIVE. What it puts in drives 1 to 3 is only noted.
static char g_dv[4][96];
static unsigned g_dvn;
static const char *dv_path(unsigned d) { return d ? (g_dv[d][0] ? g_dv[d] : NULL) : in_path(0); }
static bool dv_locked(unsigned d) { return d == 2; }
static int dv_put(struct basic_ctx *, unsigned d, const char *p) { snprintf(g_dv[d], sizeof g_dv[d], "%s", p ? p : ""); return 0; }
static const struct drive_env k_denv = { &k_ld, dv_path, dv_locked, dv_put };
static int k_drive(struct basic_ctx *c, const char *a, const char *, char *r, size_t n) { return drive_run(&k_denv, c, &g_kt, a, &g_dvn, r, n); }
static bool g_svs;
static int k_save(struct basic_ctx *c, const char *, const char *, char *r, size_t n) { return save_run(&g_ld, c, &g_svs, r, n); }
static int k_start(int id, struct basic_ctx *c) {
    if (g_krom) { g_krom = false; g_kwas++; return BASIC_LEAVE; }
    if (id == 6 && !run_is_ours(c)) return BASIC_LEAVE;
    if (id == 8 && !drive_is_ours(c)) return BASIC_LEAVE;
    if (id >= 10) { save_forget(&g_ld, c, id == 11); return BASIC_LEAVE; }
    if (id == 9 && !save_is_ours(c)) return BASIC_LEAVE;
    g_svs = false;
    if (id == 6) { run_end(&g_rn); memset(&g_rn, 0, sizeof g_rn); g_rn.env = &k_run; }
    txtc_begin(&g_kt, id == 9 ? k_save : id == 8 ? k_drive : id == 1 ? k_first : id == 2 ? k_rename : id == 3 ? k_copy : id == 4 ? k_mkdir : id == 5 ? k_rmdir : id == 7 ? k_info : k_runit); g_kt.yes = id == 3 ? k_copy : k_yes;
    g_kt.two = id == 2 || id == 3; g_kt.tail = id == 6; g_kt.drive = id == 8; g_dvn = 0;
    g_fo_card = k_ld; g_fo_card.names.is_folder = fo_is_folder;
    memset(&g_cp, 0, sizeof g_cp); g_cp.env = &k_env;
    memset(&g_in, 0, sizeof g_in); g_in.env = &k_ienv;
    g_kt.at = c->at; g_kbegan = false;
    return BASIC_RUN;
}
static bool k_step(struct basic_ctx *c) { bool on = txtc_step(&g_kt, c); if (!on) g_krom = g_kt.rom; return on; }
static void k_cancel(void) { copy_abort(&g_cp); info_end(&g_in); }
static const struct basic_word k_kwords[] = { { "\xD2", 1 }, { "\xD6", 2 }, { "\xDE", 3 }, { "MKDIR", 4 }, { "RMDIR", 5 }, { "\x8E", 6 }, { "INFO", 7 }, { "\xCF", 8 }, { "\xD8", 9 }, { "\x96", 10 }, { "\x97", 11 } };
static struct tabc g_tb;                                  // PIZERO-370: Tab
static bool tb_poll(struct basic_ctx *c) { return tabc_poll(&g_tb, c, c->peek(DECB_DEFDRV) & 3); }
static const struct basic_commands k_ldc = { k_kwords, 11, k_start, k_step, k_cancel, DECBS_BLOCKS, ld_routine, NULL, tb_poll };
static void ld_landed(void) {
    struct c3_regs r;
    c3_regs(&r);
    struct basic_ctx c;
    c.peek = dc_peek; c.poke = lpoke;
    c.pc = r.pc; c.s = r.s; c.x = r.x; c.a = r.a; c.b = r.b; c.cc = r.cc;
    if (r.pc == BASIC_R_POLL) { if (!k_ldc.poll(&c)) return; }          // as guest_landed does
    else if (basic_landed(&k_ldc, true, &g_ld_active, &c) != BASIC_RUN) return;
    r.pc = c.pc; r.s = c.s; r.x = c.x; r.a = c.a; r.b = c.b; r.cc = c.cc;
    c3_set_regs(&r);
}
static int ld_img_read(unsigned d, unsigned t, unsigned s, uint8_t *o) { return g_ld_here ? 1 : img_read(d, t, s, o); }
static int ld_img_write(unsigned d, unsigned t, unsigned s, const uint8_t *in) {
    if (g_ld_here) return 1;
    g_ld_writes++;
    return img_write(d, t, s, in);
}
static void ld_do(const char *cmd, const char *want, int fields) {
    type("CLS\n"); type(cmd); type("\n");
    run_fields(fields);
    if (!screen_has(want)) { printf("  %s: wanted %s\n", cmd, want); print_screen(); }
    TEST_ASSERT_TRUE_MESSAGE(screen_has(want), cmd);
}
// PIZERO-370: Tab. g_mem is the card, and the folders are those its names are in.
static int g_ts_i, g_ts_open;
static char g_ts_dir[96];
static struct dirc_dsk g_ts_dsk;
static bool g_ts_img;
static int ts_read(void *, unsigned t, unsigned s, uint8_t o[256]) { return img_read(0, t, s, o); }
static int ts_open(void *, unsigned d, const char *arg, char *title, size_t tn, char *pat, size_t pn) {
    g_ts_i = 0; pat[0] = 0;
    if (d) return DIRC_EMPTY;
    g_ts_img = !g_ld_here && arg[0] != '/';
    if (g_ts_img) { g_ts_dsk.read = ts_read; g_ts_dsk.path = "/X.DSK"; int e = dirc_dsk_open(&g_ts_dsk, d, arg, title, tn, pat, pn); g_ts_open += !e; return e; }
    if (!brw_go(g_ld_here, arg, g_ts_dir, sizeof g_ts_dir)) return BASIC_E_NE;
    bool any = false;
    for (int i = 0; i < g_nmem; i++) any |= brw_inside(g_ts_dir, g_mem[i].name);
    if (!any) return BASIC_E_NE;
    g_ts_open++;
    return 0;
}
static int ts_next(void *, struct dirc_item *it) {
    if (g_ts_img) return dirc_dsk_next(&g_ts_dsk, it);
    size_t l = brw_is_root(g_ts_dir) ? 3 : strlen(g_ts_dir) + 1;
    for (; g_ts_i < g_nmem; g_ts_i++) {
        const char *p = g_mem[g_ts_i].name;
        if (!brw_inside(g_ts_dir, p) || strlen(p) <= l) continue;
        size_t k = strcspn(p + l, "/");
        bool seen = false;                                 // a folder once, whatever is in it
        for (int j = 0; p[l + k] && j < g_ts_i; j++) seen |= !strncasecmp(g_mem[j].name, p, l + k + 1);
        if (seen) continue;
        snprintf(it->name, sizeof it->name, "%.*s", (int)k, p + l);
        it->kind = p[l + k] ? DIRC_FOLDER : DIRC_UNKNOWN; it->size = 1;
        g_ts_i++;
        return 1;
    }
    return 0;
}
static void ts_close(void *) { g_ts_open--; }
static const struct dirc_src k_ts = { ts_open, NULL, ts_next, NULL, NULL, ts_close };
static uint32_t ld_blocks(void) { return (1u << (BASIC_STATEMENT >> 11)) | DECBS_BLOCKS | (tabc_listens(&g_tb) ? 1u << (BASIC_R_POLL >> 11) : 0); }
static int g_tab_fields;
static void tab_key(void) {
    tabc_press(&g_tb);
    for (g_tab_fields = 0; g_tb.state != TABC_IDLE && g_tab_fields < 300; g_tab_fields++) {
        c3_set_traps(ld_blocks(), ld_landed);
        c3_run_ticks(FRAME_TICKS);
        tabc_tick(&g_tb, &k_ts, NULL, [] { return false; });   // one name a frame
    }
    c3_set_traps(ld_blocks(), ld_landed);
    TEST_ASSERT_EQUAL_INT(0, g_ts_open);
    run_fields(8);
}
static const char *tab_line(void) {                        // what BASIC has: up to the end Tab left
    static char b[256];
    int i = 0;
    for (; i < 250 && lmem((uint16_t)(TABC_LINE + i)) >= 0x20; i++) b[i] = (char)lmem((uint16_t)(TABC_LINE + i));
    b[i] = 0;
    return b;
}
// Type it, press Tab n times, see the line; then BREAK.
static void tab_is(const char *typed, int n, const char *want) {
    for (int i = 0; i < 250; i++) lpoke((uint16_t)(TABC_LINE + i), 0);
    type(typed);
    while (n--) tab_key();
    if (strncmp(tab_line(), want, strlen(want)) || strlen(tab_line()) < strlen(want)) { printf("  %s: %s\n", typed, tab_line()); print_screen(); }
    TEST_ASSERT_EQUAL_STRING_LEN(want, tab_line(), strlen(want));
    // What is past the end stays in memory after a backspace: the length is what counts.
    if (g_tb.done[0]) TEST_ASSERT_EQUAL_STRING(want, g_tb.done);
    else TEST_ASSERT_EQUAL_STRING(want, tab_line());
    c3_key(2, 6, 1); run_fields(4); c3_key(2, 6, 0); run_fields(20);
    memset(g_tb.done, 0, sizeof g_tb.done);
}
static void test_tab(void) {
    static uint8_t dos[8192];
    const char *dir = getenv("COCO_ROM_DIR");
    char path[512];
    snprintf(path, sizeof path, "%s/disk11.rom", dir ? dir : "");
    FILE *fp = fopen(path, "rb");
    size_t n = fp ? fread(dos, 1, sizeof dos, fp) : 0;
    if (fp) fclose(fp);
    if (!load_rom() || n != sizeof dos) TEST_IGNORE_MESSAGE("set COCO_ROM_DIR to a folder with coco3.rom and disk11.rom");
    static const char prog[] = "10 PRINT\"BY TAB\"\r";
    g_nmem = 0;
    static const char *const names[] = { "0:/coco/Zebra.txt", "0:/coco/zaxxon.bin", "0:/coco/Zap.bas", "0:/coco/Zoo/lion.bas", "0:/coco/zone.bas",
        "0:/coco/Games/My Long Name.bas", "0:/coco/Games/Pong.ccc", "0:/coco/hello.bas", "0:/coco/only.txt", "0:/coco/disks/work.dsk", "0:/coco/bad\"q.bas" };
    for (const char *s : names) mem_add(s, prog, sizeof prog - 1);
    g_ld_here = "0:/coco"; g_ld_opens = g_ld_writes = 0; g_ld_active = false; g_ts_open = 0;
    memset(&g_ld, 0, sizeof g_ld); g_ld.card = &k_ld; memset(&g_tb, 0, sizeof g_tb);
    memset(g_img, 0xFF, sizeof g_img);
    memset(g_img + 17 * 18 * 256 + 256, 0, 256); memset(g_img + 17 * 18 * 256 + 256, 0xFF, 68);
    TEST_ASSERT_TRUE(c3_init(g_rom, 1));
    c3_set_disk(dos, ld_img_read);
    c3_set_disk_write(ld_img_write);
    run_fields(240);
    static const uint8_t rom_bytes[] = BASIC_R_POLL_BYTES;
    for (unsigned i = 0; i < sizeof rom_bytes; i++) TEST_ASSERT_EQUAL_HEX8(rom_bytes[i], lmem((uint16_t)(BASIC_R_POLL + i)));
    c3_set_traps(ld_blocks(), ld_landed);

    tab_is("LOADM\"Z", 1, "LOADM\"ZAXXON.BIN");
    printf("  one Tab: %d fields\n", g_tab_fields);
    tab_is("LOADM\"Z", 2, "LOADM\"ZOO/");                   // its own kind, then folders, then round
    tab_is("LOADM\"Z", 3, "LOADM\"ZAXXON.BIN");
    tab_is("LOAD\"Z", 1, "LOAD\"ZAP.BAS");
    tab_is("LOAD\"Z", 2, "LOAD\"ZONE.BAS");
    tab_is("LOAD\"Z", 4, "LOAD\"ZAP.BAS");
    tab_is("LOAD\"ONL", 1, "LOAD\"ONLY.TXT");               // nothing of its kind: any file
    tab_is("RUN\"GA", 1, "RUN\"GAMES/");
    tab_is("RUN\"GA", 2, "RUN\"GAMES/MY LONG NAME.BAS");     // the only match: Tab goes in
    tab_is("RUN\"GA", 3, "RUN\"GAMES/PONG.CCC");
    tab_is("RUN\"/COCO/GAMES/P", 1, "RUN\"/COCO/GAMES/PONG.CCC");
    tab_is("CD\"", 1, "CD\"DISKS/");
    tab_is("CD\"DISKS/", 1, "CD\"DISKS/WORK.DSK");
    tab_is("CD\"HEL", 1, "CD\"HEL");                        // not a folder
    tab_is("COPY\"HELLO.BAS\" TO \"GAM", 1, "COPY\"HELLO.BAS\" TO \"GAMES/");
    tab_is("EDIT\"Z", 1, "EDIT\"ZEBRA.TXT");
    tab_is("DRIVE 1,\"DI", 2, "DRIVE 1,\"DISKS/WORK.DSK");
    tab_is("OPEN\"I\",#1,\"ONL", 1, "OPEN\"I\",#1,\"ONLY.TXT");
    tab_is("10 A=1:LOADM\"0:ZAX", 1, "10 A=1:LOADM\"0:ZAXXON.BIN");
    tab_is("LOADM\"NOPE", 1, "LOADM\"NOPE");   tab_is("LOADM\"NO/Z", 1, "LOADM\"NO/Z");
    tab_is("PRINT\"Z", 1, "PRINT\"Z");          tab_is("CLOADM\"Z", 1, "CLOADM\"Z");
    tab_is("LOADM\"ZAX\"", 1, "LOADM\"ZAX\"");  tab_is("LOADM", 1, "LOADM");    tab_is("LOADM\"1:Z", 1, "LOADM\"1:Z");
    tab_is("LOAD\"BAD", 1, "LOAD\"BAD");                     // a quote in the name

    type("CLS\nRUN\"HEL"); tab_key(); type("\n"); run_fields(60); SEES("RUN\"HELLO.BAS"); SEES("BY TAB");
    type("CLS\nRUN\"GAMES/MY"); tab_key(); type("\n"); run_fields(60); SEES("BY TAB");
    // A key typed while the folder is read wins.
    type("CLS\nLOAD\"ZA");
    tabc_press(&g_tb); c3_set_traps(ld_blocks(), ld_landed); run_fields(3);
    TEST_ASSERT_EQUAL_INT(TABC_SCAN, g_tb.state);
    type("X"); tab_key(); SEES("LOAD\"ZAX"); SEES_NOT("ZAP");
    c3_key(2, 6, 1); run_fields(4); c3_key(2, 6, 0); run_fields(20);
    // Not at the prompt: INPUT in a program, and a program running.
    type("NEW\n10 INPUT A$\n20 GOTO 20\nCLS\nRUN\nLOAD\"HEL"); tab_key(); SEES("LOAD\"HEL"); SEES_NOT("HELLO");
    TEST_ASSERT_TRUE(g_tab_fields < 40);
    type("\n"); tab_key(); TEST_ASSERT_EQUAL_INT(TABC_IDLE, g_tb.state); SEES_NOT("HELLO");
    c3_key(2, 6, 1); run_fields(6); c3_key(2, 6, 0); run_fields(30);
    // The CoCo 3's wide screens.
    type("WIDTH 40\n"); run_fields(30); tab_is("LOADM\"ZA", 1, "LOADM\"ZAXXON.BIN");
    type("WIDTH 80\n"); run_fields(30); tab_is("RUN\"GA", 2, "RUN\"GAMES/MY LONG NAME.BAS");
    type("WIDTH 32\n"); run_fields(30);
    // Inside a disk, whose directory says what a file is.
    g_ld_here = NULL;
    static const uint8_t ml[] = { 0, 0, 1, 0x40, 0, 0x39, 0xFF, 0, 0, 0x40, 0 };
    uint8_t es[256], ef[256];
    auto erd = [](void *, unsigned t, unsigned s, uint8_t o[256]) { return img_read(0, t, s, o); };
    auto ewr = [](void *, unsigned t, unsigned s, const uint8_t i[256]) { return img_write(0, t, s, i); };
    TEST_ASSERT_EQUAL_INT(0, rsdos_write_text(erd, ewr, NULL, "ZED     GAM", 2, (const char *)ml, sizeof ml, es, ef));
    TEST_ASSERT_EQUAL_INT(0, rsdos_write_text(erd, ewr, NULL, "ZIP     BAS", 0, prog, sizeof prog - 1, es, ef));
    tab_is("LOADM\"Z", 1, "LOADM\"ZED.GAM"); tab_is("LOAD\"Z", 1, "LOAD\"ZIP.BAS");
    tab_is("LOAD\"/COCO/ZA", 1, "LOAD\"/COCO/ZAP.BAS");
    type("CLS\nRUN\"Z"); tab_key(); tab_key(); type("\n"); run_fields(200); SEES("BY TAB");
    c3_set_traps(0, NULL);
}

static void test_folder_files(void) {
    static uint8_t dos[8192];
    const char *dir = getenv("COCO_ROM_DIR");
    char path[512];
    snprintf(path, sizeof path, "%s/disk11.rom", dir ? dir : "");
    FILE *fp = fopen(path, "rb");
    size_t n = fp ? fread(dos, 1, sizeof dos, fp) : 0;
    if (fp) fclose(fp);
    if (!load_rom() || n != sizeof dos) TEST_IGNORE_MESSAGE("set COCO_ROM_DIR to a folder with coco3.rom and disk11.rom");
    // 10 PRINT"TOKENS", tokenized
    static const uint8_t bas[] = { 0xFF, 0x00, 0x10, 0x26, 0x0F, 0x00, 0x0A, 0x87, '"', 'T', 'O', 'K',
                                   'E', 'N', 'S', '"', 0x00, 0x00, 0x00 };
    static const char remix[] = "10 PRINT\"REMIX\"\r", more[] = "20 PRINT\"MERGED\"\r", game[] = "10 PRINT\"SLASH\"\r";
    static uint8_t bin[5 + 5000 + 5];
    memset(bin, 0, sizeof bin);
    bin[1] = 5000 >> 8; bin[2] = 5000 & 0xFF; bin[3] = 0x40;
    for (int i = 0; i < 5000; i++) bin[5 + i] = (uint8_t)(i * 7 + (i >> 8));
    bin[5] = 0x39;
    bin[5005] = 0xFF; bin[5008] = 0x40;
    static char big[200000], text[512];                    // past any floppy: 1000 lines
    for (int i = 0; i < 200000; i++) big[i] = i % 200 == 199 ? '\r' : (char)('0' + i / 200 % 10);
    for (int i = 0; i < 512; i++) text[i] = i % 32 == 31 ? '\r' : (char)('A' + i / 32);
    g_nmem = 0;
    mem_add("0:/coco/hello.bas", bas, sizeof bas);
    mem_add("0:/coco/Games/Zaxxon Remix.bas", remix, sizeof remix - 1);
    mem_add("0:/coco/more lines.bas", more, sizeof more - 1);
    mem_add("0:/coco/game.bas", game, sizeof game - 1);
    mem_add("0:/coco/bin/a long program name.bin", bin, sizeof bin);
    mem_add("0:/coco/big.dat", big, sizeof big);
    mem_add("0:/coco/lines.txt", text, sizeof text);
    mem_add("0:/coco/empty.txt", "", 0);
    g_ld_here = "0:/coco"; g_ld_opens = g_ld_writes = 0; g_ld_active = false;
    memset(&g_ld, 0, sizeof g_ld); g_ld.card = &k_ld;
    memset(g_img, 0xFF, sizeof g_img);
    memset(g_img + 17 * 18 * 256 + 256, 0, 256); memset(g_img + 17 * 18 * 256 + 256, 0xFF, 68);
    TEST_ASSERT_TRUE(c3_init(g_rom, 1));
    c3_set_disk(dos, ld_img_read);
    c3_set_disk_write(ld_img_write);
    run_fields(240);
    c3_set_traps((1u << (BASIC_STATEMENT >> 11)) | DECBS_BLOCKS, ld_landed);

    ld_do("RUN\"HELLO\"", "TOKENS", 60);
    ld_do("LOAD\"GAMES/ZAXXON REMIX\"", "OK", 60);         ld_do("RUN", "REMIX", 30);
    ld_do("MERGE\"MORE LINES\"", "OK", 60);                ld_do("RUN", "MERGED", 30); SEES("REMIX");
    ld_do("RUN\"GAME/BAS\"", "SLASH", 60);
    ld_do("LOAD\"MOR*\"", "OK", 60);                       ld_do("LIST", "MERGED", 30); SEES_NOT("SLASH");
    ld_do("LOAD\"HELLO.BAS:0\",R", "TOKENS", 60);
    ld_do("LOAD\"NOPE\"", "?NE ERROR", 60);
    ld_do("LOAD\"GAMES\"", "?NE ERROR", 60);
    ld_do("LOAD\"HELLO:7\"", "?FN ERROR", 60);
    ld_do("LOAD\"BIN/A*\"", "?FM ERROR", 60);
    ld_do("LOADM\"HELLO.BAS\"", "?FM ERROR", 60);
    TEST_ASSERT_EQUAL_INT(0, g_ld_opens);                  // errors close too
    ld_do("CLEAR200,&H3FFF:LOADM\"BIN/A LONG PROGRAM NAME\":EXEC:PRINT\"BACK\"", "BACK", 90);
    for (int i = 0; i < 5000; i++) TEST_ASSERT_EQUAL_HEX8(bin[5 + i], c3_phys(0x14000 + i));
    ld_do("LOADM\"/COCO/BIN/A*\",&H1000:PRINT\"MOVED\"", "MOVED", 90);
    for (int i = 0; i < 5000; i++) TEST_ASSERT_EQUAL_HEX8(bin[5 + i], c3_phys(0x15000 + i));
    TEST_ASSERT_EQUAL_INT(0, g_ld_opens);

    // Two files at once, to their ends; one is bigger than a disk.
    type("NEW\n5 CLEAR 2000\n10 OPEN\"I\",#1,\"BIG\":OPEN\"I\",#2,\"LINES.TXT\":PRINT LOF(1);LOF(2)\n"
         "20 IF EOF(1) THEN 40\n30 LINEINPUT#1,A$:N=N+1:L=L+LEN(A$):IF EOF(2)=0 THEN LINEINPUT#2,B$:M=M+1\n35 GOTO 20\n"
         "40 PRINT N;L;LEFT$(A$,2);M;LEFT$(B$,2):CLOSE\n"
         "50 OPEN\"I\",#1,\"EMPTY.TXT\":PRINT\"E\"EOF(1):CLOSE:PRINT\"END\"\n");
    type("POKE 65497,0\nCLS\nRUN\n");
    int waited = 0;
    while (!screen_has("END") && !screen_has("ERROR") && waited < 9000) { run_fields(60); waited += 60; }
    printf("  read 200000 bytes in %d fields\n", waited);
    print_screen();
    type("POKE 65496,0\n");
    SEES(" 782  2"); SEES(" 1000  199000 99 16 PP"); SEES("E-1");
    TEST_ASSERT_EQUAL_INT(0, g_ld_opens);
    ld_do("OPEN\"I\",#1,\"LINES.TXT\":OPEN\"I\",#1,\"BIG\"", "?AO ERROR", 60);
    TEST_ASSERT_EQUAL_INT(0, g_ld_opens);

    // PIZERO-352 to 354: and writing. The made-up floppy takes no writes at all,
    // so whatever is saved went through the steps.
    g_ld_room = 60000; g_ld_lock = false; g_ld_replaced = g_ld_dropped = 0;
    type("NEW\n10 PRINT\"SAVED ONE\"\n");
    ld_do("SAVE\"MY FIRST PROGRAM\"", "OK", 60);
    const struct memfile *m = ld_at("0:/coco/MY FIRST PROGRAM.BAS");
    TEST_ASSERT_NOT_NULL(m);
    TEST_ASSERT_EQUAL_HEX8(0xFF, m->data[0]);
    TEST_ASSERT_EQUAL_UINT32(3 + (m->data[1] << 8 | m->data[2]), m->size);
    ld_do("NEW:PRINT\"X\"", "OK", 20);
    ld_do("RUN\"MY FIRST PROGRAM\"", "SAVED ONE", 60);
    ld_do("SAVE\"GAMES/TEXT\",A", "OK", 60);
    m = ld_at("0:/coco/games/TEXT.BAS");
    TEST_ASSERT_NOT_NULL(m);
    TEST_ASSERT_EQUAL_UINT32(sizeof "\r10 PRINT\"SAVED ONE\"\r" - 1, m->size);
    TEST_ASSERT_EQUAL_INT(0, memcmp(m->data, "\r10 PRINT\"SAVED ONE\"\r", m->size));
    ld_do("RUN\"GAMES/TEXT\"", "SAVED ONE", 60);
    ld_do("SAVE\"my first program\"", "OK", 60);
    TEST_ASSERT_EQUAL_INT(1, g_ld_replaced);
    // Machine code: 5000 bytes is many buffers; and lengths about one buffer.
    for (int i = 0; i < 5000; i++) c3_poke(0x14000 + i, bin[5 + i]);
    ld_do("SAVEM\"CODE COPY\",&H4000,&H5387,&H4000", "OK", 120);
    m = ld_at("0:/coco/CODE COPY.BIN");
    TEST_ASSERT_NOT_NULL(m);
    TEST_ASSERT_EQUAL_UINT32(5010, m->size);
    TEST_ASSERT_EQUAL_INT(0, memcmp(m->data + 5, bin + 5, 5000));
    TEST_ASSERT_EQUAL_HEX8(0x40, m->data[5008]);
    static const int around[] = { 245, 246, 247, 501, 502, 503 };
    for (int len : around) {
        char cmd[60];
        snprintf(cmd, sizeof cmd, "SAVEM\"EDGE\",&H4000,%d,0", 0x4000 + len - 1);
        ld_do(cmd, "OK", 60);
        m = ld_at("0:/coco/EDGE.BIN");
        TEST_ASSERT_NOT_NULL(m);
        TEST_ASSERT_EQUAL_UINT32(len + 10, m->size);
        TEST_ASSERT_EQUAL_INT(0, memcmp(m->data + 5, bin + 5, (size_t)len));
    }
    // Data files: two at once, read back, LOF on the way, and the ROM's checks.
    type("NEW\n10 OPEN\"O\",#1,\"SCORES\":OPEN\"O\",#2,\"OTHER.TXT\"\n20 FOR I=1 TO 100:PRINT#1,I;\"POINTS\":WRITE#2,\"A\",I:NEXT\n"
         "30 PRINT\"L\"LOF(1):CLOSE\n40 OPEN\"I\",#1,\"SCORES\"\n50 IF EOF(1) THEN 70\n60 LINEINPUT#1,A$:N=N+1:GOTO 50\n"
         "70 CLOSE:PRINT\"N\"N;A$:PRINT\"END\"\n");
    ld_do("RUN", "END", 300);
    SEES("N 100  100 POINTS"); SEES("L 5");
    m = ld_at("0:/coco/OTHER.TXT");
    TEST_ASSERT_NOT_NULL(m);
    printf("  WRITE#: %.10s\n", (const char *)m->data);
    TEST_ASSERT_EQUAL_INT(0, memcmp(m->data, "\"A\", 1", 6));
    TEST_ASSERT_NOT_NULL(ld_at("0:/coco/SCORES.DAT"));
    // PIZERO-354: add to the end. 1600 bytes, past the 256 byte buffer and back.
    uint32_t was = ld_at("0:/coco/SCORES.DAT")->size;
    int replaced = g_ld_replaced;
    type("NEW\n10 OPEN\"A\",#1,\"SCORES\":PRINT\"B\"LOF(1)\n20 FOR I=101 TO 200:PRINT#1,I;\"POINTS\":NEXT:CLOSE\n30 N=0:OPEN\"I\",#1,\"SCORES\"\n"
         "40 IF EOF(1) THEN 60\n50 LINEINPUT#1,A$:N=N+1:GOTO 40\n60 CLOSE:PRINT\"N\"N;A$:PRINT\"END\"\n");
    ld_do("RUN", "END", 600);
    SEES("N 200  200 POINTS"); SEES("B 5");
    m = ld_at("0:/coco/SCORES.DAT");
    TEST_ASSERT_EQUAL_UINT32(was + 1200, m->size);             // " 101 POINTS" and CR: 12 each
    TEST_ASSERT_EQUAL_INT(replaced, g_ld_replaced);
    ld_do("OPEN\"A\",#1,\"BRANDNEW\":PRINT#1,\"HI\":CLOSE", "OK", 60);
    m = ld_at("0:/coco/BRANDNEW.DAT");
    TEST_ASSERT_NOT_NULL(m); TEST_ASSERT_EQUAL_UINT32(3, m->size);
    ld_do("OPEN\"A\",#1,\"BRANDNEW\":CLOSE", "OK", 60); TEST_ASSERT_EQUAL_UINT32(3, ld_at("0:/coco/BRANDNEW.DAT")->size);
    ld_do("OPEN\"A\",#1,\"/COCO/BRANDNEW\":PRINT#1,\"YO\":CLOSE", "OK", 60);
    TEST_ASSERT_EQUAL_INT(0, memcmp(ld_at("0:/coco/BRANDNEW.DAT")->data, "HI\rYO\r", 6));
    ld_do("OPEN\"A\",#1,\"SCORES\":OPEN\"A\",#2,\"SCORES\"", "?AO ERROR", 60);
    ld_do("OPEN\"A\",#1,\"SCO*\"", "?FN ERROR", 60);
    g_ld_lock = true;  ld_do("OPEN\"A\",#1,\"SCORES\"", "?WP ERROR", 60);  g_ld_lock = false;
    g_ld_room = (int)was + 1300;                           // the card fills: as it was
    ld_do("OPEN\"A\",#1,\"SCORES\":FOR I=1 TO 99:PRINT#1,I:NEXT:CLOSE", "?DF ERROR", 90);
    TEST_ASSERT_EQUAL_UINT32(was + 1200, ld_at("0:/coco/SCORES.DAT")->size);
    g_ld_room = 60000;
    g_ld_here = NULL;                                      // in a disk the ROM has no such mode
    ld_do("OPEN\"A\",#1,\"SCORES\"", "?FM ERROR", 60);
    g_ld_here = "0:/coco";
    // All that Disk BASIC allows, at once.
    type("NEW\n5 CLEAR 500:DIM N$(15)\n10 FOR I=1 TO 15:N$=\"MANY\"+CHR$(64+I):OPEN\"O\",#I,N$:NEXT\n20 FOR I=1 TO 15:PRINT#I,I*I:NEXT:CLOSE\n"
         "30 FOR I=1 TO 15:N$=\"MANY\"+CHR$(64+I):OPEN\"I\",#I,N$:NEXT\n40 S=0:FOR I=1 TO 15:INPUT#I,A:S=S+A:NEXT:CLOSE:PRINT\"SUM\"S\n");
    ld_do("FILES 15", "OK", 60);
    ld_do("RUN", "SUM 1240", 400);
    TEST_ASSERT_EQUAL_INT(0, g_ld_opens);
    int files = g_nmem, dropped = g_ld_dropped;
    ld_do("OPEN\"O\",#1,\"SCORES\":OPEN\"I\",#2,\"SCORES\"", "?AO ERROR", 60);
    ld_do("SAVE\"NOPE/LONG NAME\"", "?NE ERROR", 60);
    ld_do("SAVE\"A*\"", "?FN ERROR", 60);
    TEST_ASSERT_EQUAL_INT(0, g_ld_opens);
    g_ld_lock = true;  ld_do("SAVE\"LOCKED\"", "?WP ERROR", 60);
    ld_do("SAVE\"/coco/games/LOCKED\"", "?WP ERROR", 60);  g_ld_lock = false;
    g_ld_room = 1000;                                      // the card fills, part way and at the end
    ld_do("SAVEM\"FULL\",&H4000,&H5000,0", "?DF ERROR", 90);
    ld_do("SAVEM\"FULL\",&H4000,&H43E0,0", "?DF ERROR", 90);
    TEST_ASSERT_NULL(ld_at("0:/coco/FULL.BIN"));
    TEST_ASSERT_EQUAL_INT(files, g_nmem);
    TEST_ASSERT_EQUAL_INT(dropped + 2, g_ld_dropped);
    TEST_ASSERT_EQUAL_INT(0, g_ld_opens);
    g_ld_room = 60000;
    ld_do("PRINT 6*7", " 42", 20);

    static const char *const kf[] = { "A.BAS", "B.BAK", "C.BAK", "D.BAK", "E.BAK", "F.TXT" };
    g_kn = 6; g_kdone = g_kwas = 0; g_kdisk = g_krom = false;
    for (int i = 0; i < 6; i++) strcpy(g_kf[i], kf[i]);
    ld_do("KILL\"A.BAS\":PRINT\"NEXT\"", "NEXT", 60);  TEST_ASSERT_EQUAL_INT(5, g_kn);
    ld_do("KILL\"A.BAS\"", "?NE ERROR", 60);
    ld_do("KILL\"F.TXT\"X", "?SN ERROR", 60);          TEST_ASSERT_EQUAL_INT(5, g_kn);
    ld_do("KILL 5", "?TM ERROR", 60);
    ld_do("KILL\"*.BAK\":PRINT\"NEXT\"", "KILL 4 FILES? ", 60);
    SEES_NOT("\nNEXT"); TEST_ASSERT_EQUAL_INT(5, g_kn);
    type("N"); run_fields(30); SEES("KILL 4 FILES? N"); SEES("OK"); TEST_ASSERT_EQUAL_INT(5, g_kn);
    ld_do("KILL\"*.BAK\"", "KILL 4 FILES? ", 60);
    c3_key(2, 6, 1); run_fields(5); c3_key(2, 6, 0); run_fields(30); TEST_ASSERT_EQUAL_INT(5, g_kn);   // BREAK
    ld_do("KILL\"*.BAK\"", "KILL 4 FILES? ", 60);
    type("Y"); run_fields(30); SEES("KILL 4 FILES? Y"); TEST_ASSERT_EQUAL_INT(1, g_kn);
    strcpy(g_kf[1], "G.BAK"); strcpy(g_kf[2], "H.BAK"); g_kn = 3;
    type("NEW\n10 A$=\"*.BAK\":KILL A$:PRINT\"DONE\"\n");
    ld_do("RUN", "DONE", 60); SEES_NOT("FILES?"); TEST_ASSERT_EQUAL_INT(1, g_kn);

    // PIZERO-357, 358: between folders.
    #define SAME(p, d, n) do { const struct memfile *q = ld_at(p); TEST_ASSERT_NOT_NULL_MESSAGE(q, p); \
        TEST_ASSERT_EQUAL_UINT32(n, q->size); TEST_ASSERT_EQUAL_INT(0, memcmp(q->data, d, n)); } while (0)
    g_ld_room = 250000;
    ld_do("COPY\"BIN/A LONG PROGRAM NAME.BIN\" TO \"SECOND ONE.BIN\":PRINT\"NEXT\"", "NEXT", 90);
    SAME("0:/coco/SECOND ONE.BIN", bin, 5010);
    ld_do("COPY\"BIG.DAT\" TO \"GAMES\":PRINT\"NEXT\"", "NEXT", 400);
    SAME("0:/coco/Games/big.dat", big, 200000);
    ld_do("COPY\"BIG.DAT\" TO \"GAMES\"", "?AE ERROR", 60);
    ld_do("COPY\"NOPE.DAT\" TO \"GAMES\"", "?NE ERROR", 60);
    ld_do("COPY\"BIG.DAT\"", "?SN ERROR", 60);
    ld_do("COPY\"BIG.DAT\" TO 9", "?DN ERROR", 60);
    ld_do("COPY\"*.TXT\" TO \"X.TXT\"", "?FN ERROR", 60);
    ld_do("COPY\"*.TXT\" TO \"GAMES\"", "COPY 3 FILES? ", 60);
    type("N"); run_fields(30); TEST_ASSERT_NULL(ld_at("0:/coco/Games/lines.txt"));
    ld_do("COPY\"*.TXT\" TO \"GAMES\"", "COPY 3 FILES? ", 60);
    type("Y"); run_fields(90);
    SAME("0:/coco/Games/lines.txt", text, 512); SAME("0:/coco/Games/empty.txt", "", 0);
    ld_do("RENAME\"SECOND ONE.BIN\" TO \"THIRD.BIN\":PRINT\"NEXT\"", "NEXT", 60);
    SAME("0:/coco/THIRD.BIN", bin, 5010); TEST_ASSERT_NULL(ld_at("0:/coco/SECOND ONE.BIN"));
    ld_do("RENAME\"GAMES/LINES.TXT\" TO \"MOVED.TXT\"", "OK", 60);   SAME("0:/coco/MOVED.TXT", text, 512);
    ld_do("RENAME\"MOVED.TXT\" TO \"GAMES\"", "OK", 60);            SAME("0:/coco/Games/MOVED.TXT", text, 512);
    ld_do("RENAME\"THIRD.BIN\" TO \"BIG.DAT\"", "?AE ERROR", 60);
    ld_do("RENAME\"THIRD.BIN\" TO \"Third.bin\"", "OK", 60);        SAME("0:/coco/Third.bin", bin, 5010);
    ld_do("RENAME\"GAMES\" TO \"GAMES/X\"", "?FN ERROR", 60);
    ld_do("RENAME\"NOPE\" TO \"X\"", "?NE ERROR", 60);
    ld_do("RENAME\"THIRD.BIN\"", "?SN ERROR", 60);
    // PIZERO-366
    ld_do("MKDIR\"NEW ONE/\":PRINT\"NEXT\"", "NEXT", 60);    TEST_ASSERT_EQUAL_STRING("0:/coco/NEW ONE", g_made);
    ld_do("MKDIR\"new one\"", "?AE ERROR", 60);
    ld_do("MKDIR\"BIG.DAT\"", "?AE ERROR", 60);
    ld_do("MKDIR\"NOPE/X\"", "?NE ERROR", 60);
    ld_do("MKDIR\"A*\"", "?FN ERROR", 60);
    ld_do("MKDIR", "?SN ERROR", 60);
    ld_do("MKDIR 5", "?TM ERROR", 60);
    g_holds = { 12, 1, 1, ".DS_Store" };
    ld_do("RMDIR\"NEW ONE\"", "NOT EMPTY:", 60);
    SEES("12 FILES"); SEES("1 FOLDER"); SEES("1 HIDDEN, SUCH AS"); SEES(".DS"); TEST_ASSERT_TRUE(g_made[0]);
    type("NEW\n10 RMDIR\"NEW ONE\"\n20 PRINT\"WENT ON\"\n");
    ld_do("RUN", "?AO ERROR IN 10", 60); SEES_NOT("WENT ON"); TEST_ASSERT_TRUE(g_made[0]);
    memset(&g_holds, 0, sizeof g_holds);
    ld_do("RMDIR\"BIG.DAT\"", "?NE ERROR", 60);
    ld_do("RMDIR\"GAMES\"", "2 FILES", 60);
    ld_do("RMDIR\"/\"", "?AO ERROR", 60);
    ld_do("RMDIR\"NEW ONE\":PRINT\"NEXT\"", "NEXT", 60);      TEST_ASSERT_FALSE(g_made[0]);
    g_ld_lock = true;
    ld_do("MKDIR\"X\"", "?WP ERROR", 60);
    ld_do("RMDIR\"GAMES\"", "?WP ERROR", 60);
    // PIZERO-383: by a whole path as well; but the rest of the card is open.
    ld_do("MKDIR\"/COCO/X\"", "?WP ERROR", 60);  ld_do("RMDIR\"/COCO/GAMES\"", "?WP ERROR", 60);
    TEST_ASSERT_FALSE(g_made[0]);
    ld_do("MKDIR\"/OUT\":PRINT\"NEXT\"", "NEXT", 60);  TEST_ASSERT_EQUAL_STRING("0:/OUT", g_made);  g_made[0] = 0;
    ld_do("COPY\"THIRD.BIN\" TO \"/COCO/GAMES\"", "?WP ERROR", 60);
    ld_do("COPY\"THIRD.BIN\" TO \"/OUT.BIN\":PRINT\"NEXT\"", "NEXT", 60);  SAME("0:/OUT.BIN", bin, 5010);
    ld_do("RENAME\"/OUT.BIN\" TO \"/COCO/OUT2.BIN\"", "?WP ERROR", 60);
    ld_do("RENAME\"/COCO/THIRD.BIN\" TO \"/X.BIN\"", "?WP ERROR", 60);
    ld_do("RENAME\"/OUT.BIN\" TO \"/OUT3.BIN\"", "OK", 60);  SAME("0:/OUT3.BIN", bin, 5010);
    ld_do("RENAME\"THIRD.BIN\" TO \"X\"", "?WP ERROR", 60);
    ld_do("COPY\"THIRD.BIN\" TO \"X\"", "?WP ERROR", 60);
    ld_do("INFO\"THIRD\"", "LOCKED", 60);
    g_ld_lock = false;
    // PIZERO-385: INFO.
    ld_do("INFO\"THIRD\":PRINT\"NEXT\"", "NEXT", 60);
    SEES("/COCO/THIRD.BIN"); SEES("PROGRAM  5,010 BYTES"); SEES("CHANGED  2026-12-30 14:05");
    SEES("LOADS    $4000-$5387"); SEES("STARTS   $4000"); SEES_NOT("LOCKED");
    ld_do("INFO\"HELLO\"", "BASIC    19 BYTES", 60);         SEES_NOT("SAVED AS TEXT");
    ld_do("INFO\"GAME\"", "SAVED AS TEXT", 60);
    ld_do("INFO\"BIG.DAT\"", "TEXT     200,000 BYTES", 60);
    ld_do("INFO\"EMPTY\"", "0 BYTES", 60);
    static uint8_t dsk[161280];                            // one file, two granules used
    memset(dsk, 0xFF, sizeof dsk);
    dsk[17 * 18 * 256 + 256] = 1; dsk[17 * 18 * 256 + 257] = 0xC1;
    memcpy(dsk + 17 * 18 * 256 + 512, "ONE     BAS", 11);
    mem_add("0:/coco/games.old.dsk", dsk, sizeof dsk);
    ld_do("INFO\"GAMES.OLD\"", "DISK     161,280 BYTES", 60);  SEES("1 FILE, 148K FREE");
    g_nmem--;
    ld_do("INFO\"GAMES\"", "FOLDER   2 FILES, 0 FOLDERS", 60);
    ld_do("INFO\"\"", "FOLDER   2 FILES", 60);
    ld_do("INFO\":2\"", "DRIVE 2 IS EMPTY", 60);
    // PIZERO-367: DRIVE.
    int nm = g_nmem;
    mem_add("0:/coco/dsk/Bach0.dsk", dsk, sizeof dsk);
    mem_add("0:/coco/disk2.dsk", dsk, sizeof dsk);
    ld_do("DRIVE 1,\"BACH0\":PRINT\"NEXT\"", "NEXT", 60);      TEST_ASSERT_EQUAL_STRING("0:/coco/dsk/BACH0.DSK", g_dv[1]);
    ld_do("DRIVE 1+1, \"DISK2.DSK\"", "OK", 60);              TEST_ASSERT_EQUAL_STRING("0:/coco/DISK2.DSK", g_dv[2]);
    ld_do("A$=\"/COCO/GAMES\":DRIVE 3,A$", "OK", 60);          TEST_ASSERT_EQUAL_STRING("0:/COCO/GAMES", g_dv[3]);
    ld_do("DRIVE", "3: /COCO/GAMES", 60);
    SEES("0: /COCO"); SEES("1: /COCO/DSK/BACH0.DSK"); SEES("2: /COCO/DISK2.DSK (LOCKED)"); SEES_NOT("YOU ARE");
    ld_do("DRIVE 3 , UNLOAD:PRINT\"NEXT\"", "NEXT", 60);       TEST_ASSERT_EQUAL_STRING("", g_dv[3]);
    ld_do("DRIVE 1:PRINT PEEK(&H95A)", " 1", 60);              // the ROM's
    ld_do("DRIVE", "YOU ARE IN DRIVE 1", 60);                 SEES("3: EMPTY");
    ld_do("DRIVE 0:PRINT PEEK(&H95A),2", " 0", 60);
    ld_do("DRIVE 1,\"B*\"", "OK", 60);                        TEST_ASSERT_EQUAL_STRING("0:/coco/dsk/Bach0.dsk", g_dv[1]);
    ld_do("DRIVE 1,\"NOPE\"", "?NE ERROR", 60);               ld_do("DRIVE 1,\"HELLO\"", "?NE ERROR", 60);
    ld_do("DRIVE 1,\"\"", "?FN ERROR", 60);                   ld_do("DRIVE 4,\"DISK2\"", "?DN ERROR", 60);
    ld_do("DRIVE 4", "?DN ERROR", 60);                        ld_do("DRIVE 1,5", "?TM ERROR", 60);
    ld_do("DRIVE \"A\",\"B\"", "?TM ERROR", 60);              ld_do("DRIVE 1,UNLOAD X", "?SN ERROR", 60);
    // PIZERO-387: cartridges, and which of several a pattern means.
    mem_add("0:/coco/cart/Daggorath.ccc", dsk, 8192);
    mem_add("0:/coco/cart/hello.ccc", dsk, 8192);
    mem_add("0:/coco/pong.ccc", dsk, 4096);
    mem_add("0:/coco/BAD.ccc", dsk, 5);
    mem_add("0:/coco/qa.ccc", dsk, 4096); mem_add("0:/coco/qb.bas", bas, sizeof bas);
    ld_do("RUN\"DAGGORATH\"", "OK", 60);                     TEST_ASSERT_EQUAL_STRING("0:/coco/cart/DAGGORATH.CCC", g_cart);
    ld_do("RUN\"PONG\"", "OK", 60);                          TEST_ASSERT_EQUAL_STRING("0:/coco/PONG.CCC", g_cart);
    ld_do("RUN\"DAG*\"", "OK", 60);                          TEST_ASSERT_EQUAL_STRING("0:/coco/cart/Daggorath.ccc", g_cart);
    ld_do("RUN\"/COCO/PONG.CCC\"", "OK", 60);               TEST_ASSERT_EQUAL_STRING("0:/COCO/PONG.CCC", g_cart);
    ld_do("RUN\"HELLO.CCC\"", "OK", 60);                       TEST_ASSERT_EQUAL_STRING("0:/coco/cart/HELLO.CCC", g_cart);
    g_cart[0] = 0;
    ld_do("RUN\"HELLO\"", "TOKENS", 60);                     ld_do("RUN\"Q*\"", "TOKENS", 60);
    TEST_ASSERT_EQUAL_STRING("", g_cart);
    ld_do("RUN\"BAD\"", "NOT A CARTRIDGE IMAGE", 60);
    g_nmem = nm;
    ld_do("INFO\"NOPE\"", "?NE ERROR", 60);
    ld_do("INFO 5", "?TM ERROR", 60);
    ld_do("INFO\"HELLO\"X", "?SN ERROR", 60);
    ld_do("INFO=5:PRINT INFO*2", " 10", 60);
    ld_do("INFO", "ANY KEY FOR MORE", 60);
    SEES("CARD     SANDISK SD32G"); SEES("SERIAL   7A3F21C4, MADE 2024-03"); SEES("ROW 14"); SEES_NOT("ROW 15");
    type("X"); run_fields(60); SEES("ROW 15"); SEES("ROW 19"); SEES("OK"); SEES_NOT("ANY KEY");
    ld_do("INFO", "ANY KEY FOR MORE", 60);
    c3_key(2, 6, 1); run_fields(5); c3_key(2, 6, 0); run_fields(30); SEES("OK"); SEES_NOT("ROW 15");
    type("NEW\n10 INFO\n20 PRINT\"WENT ON\"\n");
    ld_do("RUN", "WENT ON", 90); SEES("ROW 19");             // a program does not stop
    TEST_ASSERT_EQUAL_INT(0, g_ld_opens);

    // A real disk in the drive: its own files are the ROM's, a path is ours,
    // and a path never writes to it.
    g_ld_here = NULL;
    type("NEW\n10 PRINT\"ONDISK\"\n"); type("SAVE\"D\"\n"); run_fields(300);
    type("NEW\n");
    ld_do("RUN\"D\"", "ONDISK", 200);
    ld_do("RUN\"/COCO/GAMES/ZAX*\"", "REMIX", 100);
    // PIZERO-380: a file the editor writes into the disk between commands is
    // one Disk BASIC reads, saves beside and kills.
    static uint8_t es[256], ef[256];
    static const char prog[] = "10 PRINT\"EDITED\"\r";
    auto erd = [](void *, unsigned t, unsigned s, uint8_t o[256]) { return img_read(0, t, s, o); };
    auto ewr = [](void *, unsigned t, unsigned s, const uint8_t i[256]) { return img_write(0, t, s, i); };
    TEST_ASSERT_EQUAL_INT(0, rsdos_write_text(erd, ewr, NULL, "TEST    BAS", 0, prog, sizeof prog - 1, es, ef));
    ld_do("RUN\"TEST\"", "EDITED", 200);
    ld_do("SAVE\"MORE\":PRINT\"SAVED\"", "SAVED", 300);
    ld_do("RUN\"D\"", "ONDISK", 200);
    ld_do("RUN\"MORE\"", "EDITED", 200);
    ld_do("PRINT FREE(0)", " 65", 100);
    g_kwas = 0;
    g_kdisk = true;                                        // KILL there goes back to the ROM whole
    ld_do("KILL\"TEST.BAS\":PRINT FREE(0)", " 66", 200);
    TEST_ASSERT_EQUAL_INT(1, g_kwas);
    ld_do("KILL", "ERROR", 60);
    type("NEW\n10 SAVE\"T2\":IF 1=1 THEN KILL\"T2.BAS\":PRINT\"GONE\"FREE(0)\n");
    ld_do("RUN", "GONE 66", 400);
    type("NEW\n10 PRINT\"ONDISK\"\n");
    ld_do("INFO\"D\"", "ON DISK  WORK.DSK", 60);           SEES("D.BAS"); SEES("BASIC"); SEES_NOT("CHANGED");
    ld_do("INFO\"\"", "IN DRIVE 0", 60);                    SEES("/COCO/WORK.DSK"); SEES("DISK     161,280 BYTES"); SEES("K FREE");
    ld_do("INFO\"NOPE\"", "?NE ERROR", 60);
    ld_do("INFO\"/COCO/THIRD\"", "STARTS   $4000", 60);
    // In and out of the disk, and the ROM's own when both are in it.
    ld_do("COPY\"/COCO/THIRD.BIN\" TO 0:PRINT\"NEXT\"", "NEXT", 200);
    ld_do("CLEAR200,&H3FFF:LOADM\"THIRD\",&H1000:PRINT\"BACK\"", "BACK", 300);
    for (int i = 0; i < 5000; i++) TEST_ASSERT_EQUAL_HEX8(bin[5 + i], c3_phys(0x15000 + i));
    ld_do("COPY\"THIRD.BIN\" TO \"/COCO/OUT.BIN\":PRINT\"NEXT\"", "NEXT", 200);
    SAME("0:/coco/OUT.BIN", bin, 5010);
    ld_do("COPY\"/COCO/THIRD.BIN\" TO \"0\"", "?AE ERROR", 200);
    ld_do("COPY\"/COCO/BIG.DAT\" TO 0", "?DF ERROR", 200);
    ld_do("COPY\"/COCO/BIN/A LONG PROGRAM NAME.BIN\" TO 0", "?FN ERROR", 200);
    ld_do("COPY\"/COCO/LINES.TXT\" TO \"L.TXT\":PRINT\"NEXT\"", "NEXT", 200);
    ld_do("COPY\"/COCO/EMPTY.TXT\" TO 0:PRINT\"NEXT\"", "NEXT", 200);
    ld_do("OPEN\"I\",#1,\"EMPTY.TXT\":PRINT\"E\"EOF(1):CLOSE", "E-1", 200);
    ld_do("COPY\"*.TXT\" TO \"/COCO\"", "COPY 2 FILES? ", 200);      // L.TXT goes, EMPTY.TXT is there
    type("Y"); run_fields(200); SEES("?AE ERROR"); SAME("0:/coco/L.TXT", text, 512);
    TEST_ASSERT_EQUAL_INT(0, g_ld_opens);
    g_kwas = 0;
    ld_do("COPY\"L.TXT\" TO \"L2.TXT\":PRINT\"NEXT\"", "NEXT", 400);  TEST_ASSERT_EQUAL_INT(1, g_kwas);
    ld_do("RENAME\"L2.TXT\" TO \"L3.TXT\":PRINT\"NEXT\"", "NEXT", 400); TEST_ASSERT_EQUAL_INT(2, g_kwas);
    ld_do("COPY\"L3.TXT\" TO \"/COCO/L3.TXT\":PRINT\"NEXT\"", "NEXT", 200); SAME("0:/coco/L3.TXT", text, 512);
    ld_do("RENAME\"L3.TXT\" TO \"/COCO/L4.TXT\"", "?FN ERROR", 200);
    type("NEW\n10 PRINT\"ONDISK\"\n");
    g_ld_lock = true;                                      // from a disk, into a folder another drive locks
    ld_do("SAVE\"/COCO/X\"", "?WP ERROR", 200);  ld_do("MKDIR\"/COCO/X\"", "?WP ERROR", 60);
    g_ld_lock = false;
    ld_do("MKDIR\"X\"", "A DISK HAS NO FOLDERS IN IT.", 60); TEST_ASSERT_FALSE(g_made[0]);
    ld_do("MKDIR\"/COCO/X\":PRINT\"NEXT\"", "NEXT", 60);      TEST_ASSERT_EQUAL_STRING("0:/COCO/X", g_made);
    g_made[0] = 0;
    int w = g_ld_writes;
    ld_do("SAVE\"/COCO/X\"", "OK", 200);                      // to the card, not the disk
    TEST_ASSERT_NOT_NULL(ld_at("0:/coco/X.BAS"));
    ld_do("KILL\"/COCO/X.BAS\"", "?FN ERROR", 200);
    ld_do("RENAME\"D.BAS\"TO\"/COCO/X.BAS\"", "?FN ERROR", 200);
    ld_do("COPY\"D.BAS\"TO\"/COCO/X.BAS\"", "?AE ERROR", 200);
    TEST_ASSERT_EQUAL_INT(w, g_ld_writes);

    // PIZERO-369: RUN anything. The machine code adds one to $4100.
    static const uint8_t ml[] = { 0, 0, 4, 0x40, 0x00, 0x7C, 0x41, 0x00, 0x39, 0xFF, 0, 0, 0x40, 0x00 };
    static const char both[] = "10 PRINT\"FROM BASIC\"\r";
    mem_add("0:/coco/ML.BIN", ml, sizeof ml); mem_add("0:/coco/BOTH.BIN", ml, sizeof ml);
    mem_add("0:/coco/BOTH.BAS", both, sizeof both - 1); mem_add("0:/coco/ODD", ml, sizeof ml);
    mem_add("0:/coco/DISK.DSK", both, sizeof both - 1);
    g_ld_here = "0:/coco";
    type("NEW\nCLEAR200,&H3FFF:POKE&H4100,0\n"); run_fields(20);
    ld_do("RUN\"ML\":PRINT\"BACK\"PEEK(&H4100)", "BACK 1", 60);
    ld_do("RUN\"ML.BIN\":PRINT\"BACK\"PEEK(&H4100)", "BACK 2", 60);
    ld_do("RUN\"BOTH.BIN\":PRINT\"BACK\"PEEK(&H4100)", "BACK 3", 60);
    ld_do("RUN\"ODD\":PRINT\"BACK\"PEEK(&H4100)", "BACK 4", 60);
    ld_do("RUN\"ML*\":PRINT\"BACK\"PEEK(&H4100)", "BACK 5", 60);
    ld_do("RUN\"ML.BIN\",&H1000:PRINT\"BACK\"PEEK(&H5000)PEEK(&H4100)", "BACK 124  6", 60);
    ld_do("RUN\"BOTH\"", "FROM BASIC", 60);
    type("NEW\n10 A$=\"KEPT\":RUN\"ML\":PRINT A$PEEK(&H4100)\n");
    ld_do("RUN", "KEPT 7", 60);                                // plain RUN is the ROM's
    ld_do("RUN 10", "KEPT 8", 60);
    ld_do("RUN\"NOPE\"", "?NE ERROR", 60); ld_do("RUNM\"ML\"", "?UL ERROR", 60);
    ld_do("RUN\"BIG.DAT\"", "ERROR", 60);
    ld_do("RUN\"DISK\"", "ONDISK", 300);                       // X.DSK, and D.BAS is first in it
    TEST_ASSERT_EQUAL_STRING("0 /coco/DISK.DSK", g_cd); TEST_ASSERT_NULL(g_ld_here);
    type("CLEAR200,&H3FFF\n");
    TEST_ASSERT_EQUAL_INT(0, rsdos_write_text(erd, ewr, NULL, "GO      BIN", 2, (const char *)ml, sizeof ml, es, ef));
    { uint8_t *e0 = g_img + (17 * 18 + 2) * 256; for (int i = 0; i < 72; i++) if (!memcmp(e0 + 32 * i, "GO      BIN", 11)) e0[32 * i + 12] = 0; }
    ld_do("RUN\"GO\":PRINT\"BACK\"PEEK(&H4100)", "BACK 9", 200);
    ld_do("RUN\"GO.BIN\":PRINT\"BACK\"PEEK(&H4100)", "BACK 10", 200);
    ld_do("RUN\"D\"", "ONDISK", 200);
    ld_do("RUN\"NOPE\"", "?NE ERROR", 200);
    ld_do("RUN\"D*\"", "ONDISK", 200);                       // PIZERO-387: patterns in a disk
    ld_do("RUN\"G?\"", "OK", 200);  ld_do("PRINT\"BACK\"PEEK(&H4100)", "BACK 11", 60);
    ld_do("RUN\"NO*\"", "ERROR", 200);
    mem_add("0:/coco/cart/zap.ccc", bin, 8192 < sizeof bin ? 8192 : 4096);
    ld_do("RUN\"ZAP\"", "OK", 200);                          TEST_ASSERT_EQUAL_STRING("0:/coco/cart/ZAP.CCC", g_cart);
    g_nmem--;
    g_ld_here = "0:/coco";
    type("NEW\n10 PRINT\"CHAIN\":RUN\"/COCO/DISK.DSK\"\n");
    ld_do("RUN", "ONDISK", 300); SEES("CHAIN");
    memset(g_img + (17 * 18 + 2) * 256, 0xFF, 9 * 256);         // an empty disk
    g_ld_here = "0:/coco";
    ld_do("RUN\"DISK\"", "NO PROGRAM TO RUN", 200);
    TEST_ASSERT_EQUAL_INT(1, g_run_most);                    // PIZERO-408: never two looks at the card in a frame
    // PIZERO-389: SAVE by itself. In a folder:
    g_ld_here = "0:/coco";
    mem_add("0:/coco/Mine.bas", game, sizeof game - 1);
    mem_add("0:/coco/BROKEN.BAS", "10 PRINT\"A\"\r\rNONSENSE)(\r20 END\r", 31);
    type("NEW\n");
    ld_do("SAVE", "NO NAME YET", 60);  ld_do("SAVE:PRINT\"NEXT\"", "NEXT", 60);
    type("10 PRINT\"ONE\"\n");
    ld_do("SAVE\"SV\"", "OK", 100);   type("10 PRINT\"TWO\"\n");
    g_ld_here = "0:/coco/bin";                                  // from somewhere else
    ld_do("SAVE:PRINT\"NEXT\"", "NEXT", 100); SEES("SAVING /COCO/SV.BAS");
    ld_do("RUN\"/COCO/SV\"", "TWO", 100);
    g_ld_here = "0:/coco";
    type("NEW\n10 PRINT\"ONE\"\n");  ld_do("SAVE\"ZZQ\"", "OK", 100);
    type("20 PRINT\"A LONGER PROGRAM\"\n"); ld_do("SAVE", "OK", 100);  TEST_ASSERT_EQUAL_UINT32(40, ld_at("0:/coco/ZZQ.BAS")->size);
    ld_do("LOAD\"/COCO/ZZQ\"", "OK", 100); type("30 PRINT\"THREE\"\n");
    ld_do("SAVE", "OK", 100);                                   TEST_ASSERT_EQUAL_UINT32(53, ld_at("0:/coco/ZZQ.BAS")->size);
    ld_do("LOAD\"MINE\"", "OK", 100); type("10 PRINT\"CHANGED\"\n");       // text stays text
    ld_do("LOAD\"NOPE\"", "?NE ERROR", 60);                      // which changes nothing
    ld_do("LOAD\"ML.BIN\"", "?FM ERROR", 60);
    ld_do("LOADM\"BOTH\"", "OK", 60);  ld_do("OPEN\"O\",#1,\"DATA9\":PRINT#1,1:CLOSE", "OK", 60);
    ld_do("MERGE\"BOTH\"", "OK", 100); type("10 PRINT\"CHANGED\"\n");
    ld_do("SAVE", "SAVING /COCO/MINE.BAS", 100);
    { const struct memfile *m = ld_at("0:/coco/Mine.bas"); TEST_ASSERT_NOT_NULL(m); TEST_ASSERT_NOT_EQUAL(0xFF, m->data[0]); }
    ld_do("RUN\"MINE\"", "CHANGED", 100);
    ld_do("NEW", "OK", 60);            type("10 PRINT\"OTHER\"\n");
    ld_do("SAVE", "NO NAME YET", 60);
    type("20 SAVE:PRINT\"ON\"\n");     ld_do("RUN", "?FN ERROR IN 20", 60);
    ld_do("SAVE\"SV\"", "OK", 100);    ld_do("RUN", "ON", 200); SEES_NOT("SAVING");
    ld_do("LOAD\"BROKEN\"", "ERROR", 100); ld_do("SAVE", "NO NAME YET", 60);
    g_ld_lock = true;  ld_do("SAVE\"SV\"", "?WP ERROR", 100); g_ld_lock = false;
    ld_do("SAVE", "NO NAME YET", 60);                          // it never opened
    // and in a disk
    g_ld_here = NULL;
    type("NEW\n10 PRINT\"THREE\"\n");
    ld_do("SAVE\"DD\"", "OK", 300);    type("10 PRINT\"FOUR\"\n");
    ld_do("SAVE:PRINT\"NEXT\"", "NEXT", 300); SEES("SAVING DD.BAS IN /COCO/WORK.DSK");
    ld_do("RUN\"DD\"", "FOUR", 300);   type("10 PRINT\"FIVE\"\n");
    ld_do("LOAD\"NOPE\"", "?NE ERROR", 200);
    g_ld_here = "0:/coco";
    ld_do("SAVE", "WORK.DSK IS NOT IN A DRIVE", 60);
    g_ld_here = NULL;
    ld_do("SAVE", "SAVING DD.BAS", 300); ld_do("RUN\"DD\"", "FIVE", 300);
    ld_do("SAVE\"TX\",A", "OK", 300);  type("10 PRINT\"SIX\"\n");
    ld_do("SAVE", "SAVING TX.BAS IN /COCO/WORK.DSK", 300); ld_do("LOAD\"TX\"", "OK", 300); ld_do("PRINT PEEK(&H958)", " 255", 60); ld_do("RUN", "SIX", 60);
    TEST_ASSERT_EQUAL_INT(0, g_ld_opens);
    c3_set_traps(0, NULL);
}

// PIZERO-400: the library for the Zero port, lib/zero.asm in a coco checkout
// beside this one, run by the 6809 through docs/zero-lib/zcheck.asm. Needs lwasm.
static struct zero_port g_zp;
static struct zf g_zfs;
static char g_zl[2000];
static uint8_t g_song[55730];
static const char *const k_zsongs[] = { "BRAND1A.MID", "BRAND1B.MID", "BRAND1C.MID", "BRAND1D.MID", "BRAND2A.MID", "BRAND3C.MID", "ZED.MID" };
static uint8_t zl_rd(uint16_t a) { return zp_read(&g_zp, a); }
static void zl_wr(uint16_t a, uint8_t v) { zp_write(&g_zp, a, v); }
static void zl_map(struct zp_map *m) {
    memset(m, 0, sizeof *m);
    for (unsigned p = 0; p < 8; p++) m->rd[p] = m->wr[p] = c3_page(p);
    m->top = 0xFE00; m->lo = c3_ram(0x60000); m->hi = c3_ram(0x70000);
}
static bool zl_time(uint8_t o[7]) { static const uint8_t t[7] = { 7, 234, 12, 31, 9, 8, 7 }; memcpy(o, t, 7); return true; }
static void zl_log(const char *t) { strcat(strcat(g_zl, t), "\n"); }
static const struct zp_host k_zl_host = { zl_map, [](uint8_t c) { return (uint8_t)(c == ZP_RAM ? 8 : c); }, zl_time, zl_log };
static int g_zdir;
static bool zl_stat(const char *p, struct dirc_item *it, uint32_t *when) {
    const struct memfile *m = ld_at(p);
    if (!m) return false;
    snprintf(it->name, sizeof it->name, "%s", strrchr(p, '/') + 1); it->size = m->size; it->kind = DIRC_UNKNOWN; *when = 0;
    return true;
}
static const struct zf_card k_zl = { &k_ld, [](const char *) { g_zdir = 0; return (void *)&g_zdir; },
    [](void *, struct dirc_item *it, uint32_t *when) {
        if (g_zdir == 7) return 0;
        strcpy(it->name, k_zsongs[g_zdir++]); it->size = 1000; it->kind = DIRC_UNKNOWN; *when = 0;
        return 1; },
    [](void *) {}, zl_stat, NULL, NULL, NULL, [](char *o, size_t n) { snprintf(o, n, "COCO ZERO"); } };
static bool g_zsame;
static void zl_same(void) {
    unsigned bad = 0, first = 0, last = 0;
    for (unsigned i = 0; i < sizeof g_song; i++) if (*c3_ram(0x60000 + i) != g_song[i]) { if (!bad++) first = i; last = i; }
    char m[90];
    snprintf(m, sizeof m, "%u bytes of the song differ, from $%05X to $%05X", bad, 0x60000 + first, 0x60000 + last);
    if (bad) TEST_FAIL_MESSAGE(m);
}
// Assemble or compile with cmd in docs/zero-lib, load what it makes into a
// started CoCo 3, and EXEC it. False if cmd made nothing.
static bool zl_run(const char *cmd, int fields) {
    char full[600];
    snprintf(full, sizeof full, "cd docs/zero-lib && %s 2>/dev/null", cmd);
    FILE *f = popen(full, "r");
    static uint8_t code[32768];
    size_t n = f ? fread(code, 1, sizeof code, f) : 0;
    if (f) pclose(f);
    if (n < 500) return false;
    for (unsigned i = 0; i < sizeof g_song; i++) g_song[i] = (uint8_t)(i * 7 + i / 256);
    g_nmem = 0; mem_add("0:/COCO/BACH/BRAND3C.MID", g_song, sizeof g_song);
    TEST_ASSERT_TRUE(c3_init(g_rom, 1));
    run_fields(240);
    memset(&g_zp, 0, sizeof g_zp); g_zp.host = &k_zl_host;
    memset(&g_zfs, 0, sizeof g_zfs); g_zfs.card = &k_zl; g_zl[0] = 0;
    c3_set_port(zl_rd, zl_wr);
    unsigned start = 0;
    for (size_t i = 0; i + 5 <= n;) {
        unsigned len = (unsigned)code[i + 1] << 8 | code[i + 2], at = (unsigned)code[i + 3] << 8 | code[i + 4];
        if (code[i]) { start = at; break; }
        for (unsigned k = 0; k < len; k++) c3_page((at + k) >> 13)[(at + k) & 0x1FFF] = code[i + 5 + k];
        i += 5 + len;
    }
    char go[60];
    snprintf(go, sizeof go, "EXEC&H%X:PRINT\"BACK\"\n", start);
    type(go);
    g_zsame = false;
    for (int i = 0; i < fields; i++) {
        bool was = g_zp.active;
        zf_step(&g_zfs, &g_zp, 16000);
        // The moment the big load ends: BASIC's own use of $68000 comes later.
        if (was && !g_zp.active && g_zp.job.phys) { zl_same(); g_zsame = true; }
        run_fields(1);
    }
    printf("$68000: %02X%02X, file %02X%02X\n", *c3_ram(0x68000), *c3_ram(0x68001), g_song[0x8000], g_song[0x8001]);
    c3_set_port(NULL, NULL);
    printf("%s", g_zl);
    return true;
}
static void test_zero_lib(void) {
    if (!load_rom()) TEST_IGNORE_MESSAGE("set COCO_ROM_DIR to a folder with coco3.rom (32 KB)");
    if (!zl_run("O=$(mktemp) && lwasm --decb -o $O zcheck.asm && cat $O; rm -f $O", 400)) TEST_IGNORE_MESSAGE("needs lwasm and the coco checkout");
    SEES("BACK");
    unsigned a = 0, b = 0;
    for (int i = 0; i < 0x2000; i++) { a = (a + g_song[i]) & 0xFFFF; b = (b + a) & 0xFFFF; }
    char want[1200], chart[65];
    uint8_t bits[32] = { 0 };
    for (const auto &c : k_zp_commands) bits[c.cmd >> 3] |= (uint8_t)(1u << (c.cmd & 7));
    for (int i = 0; i < 32; i++) snprintf(chart + 2 * i, 3, "%02X", bits[i]);
    snprintf(want, sizeof want, "01=01\n10=10\n11=08\n20=20\n21=21\n22=22\n23=23\n31=31\n32=32\n01\n00 %s\n"
        "00 00010000000000000000000000000000100800000000000000000000000000002021222300000000000000000000000000313200\n"
        "00 07EA0C1F090807\n00 00000A\n00 000016\nBRAND3C.MID\n"
        "08 000059\nBRAND1A.MID\nBRAND1B.MID\nBRAND1C.MID\nBRAND1D.MID\n00 00003F\nBRAND2A.MID\nBRAND3C.MID\nZED.MID\n"
        "07 %04X%04X\n05 000000\n03 000000\n0409\n00 00D9B2\n", chart, a, b);
    TEST_ASSERT_EQUAL_STRING(want, g_zl);
    TEST_ASSERT_TRUE(g_zsame);
}
// And zero.fs, with the Forth compiler of a coco checkout beside this one.
static void test_zero_forth(void) {
    if (!load_rom()) TEST_IGNORE_MESSAGE("set COCO_ROM_DIR to a folder with coco3.rom (32 KB)");
    if (!zl_run("K=../../../coco && O=$(mktemp) && python3 $K/tools/fc.py zcheck.fs --kernel $K/kernel/build/kernel.map "
                "--kernel-bin $K/kernel/build/kernel.bin --output $O >/dev/null && cat $O; rm -f $O", 400))
        TEST_IGNORE_MESSAGE("needs the coco checkout");
    TEST_ASSERT_EQUAL_STRING("00080000\n0000000C\n00000016\nBRAND3C.MID\n"
        "00080059\nBRAND1A.MID\nBRAND1B.MID\nBRAND1C.MID\nBRAND1D.MID\n0000003F\nBRAND2A.MID\nBRAND3C.MID\nZED.MID\n"
        "00050000\n00800004\n0000D9B2\nEND\n", g_zl);
    TEST_ASSERT_TRUE(g_zsame);
}

int main(int, char **) {
    UNITY_BEGIN();
    if (getenv("ONLY_TAB")) { RUN_TEST(test_tab); return UNITY_END(); }
    if (getenv("ONLY_FILES")) { RUN_TEST(test_folder_files); return UNITY_END(); }
    if (getenv("ONLY_ZERO")) { RUN_TEST(test_zero_lib); RUN_TEST(test_zero_forth); return UNITY_END(); }
    RUN_TEST(test_row_skip);
    RUN_TEST(test_boots_to_ok);
    RUN_TEST(test_fast_path_matches);
    RUN_TEST(test_fast_path_remap);
    RUN_TEST(test_port_render);
    RUN_TEST(test_typing);
    RUN_TEST(test_directory_drive);
    RUN_TEST(test_decb_routes);
    RUN_TEST(test_basic_commands);
    RUN_TEST(test_dir_command);
    RUN_TEST(test_cd_command);
    RUN_TEST(test_folder_files);
    RUN_TEST(test_tab);
    RUN_TEST(test_zero_lib);
    RUN_TEST(test_zero_forth);
    return UNITY_END();
}
