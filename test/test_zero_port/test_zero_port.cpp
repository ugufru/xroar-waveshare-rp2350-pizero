// PIZERO-396 to 399: the Zero port's registers, requests and file steps.
#include <unity.h>
#include <stdio.h>
#include <strings.h>
#include "../../src/zero_files.h"

static uint8_t mem[65536], hi[65536], rom[8192];
static bool c3;
static char logged[128];
static void map(struct zp_map *m) {
    memset(m, 0, sizeof *m);
    for (int p = 0; p < 8; p++) { m->rd[p] = mem + p * 0x2000; m->wr[p] = p == 5 ? NULL : mem + p * 0x2000; }
    m->rd[5] = rom;                                         // $A000-$BFFF is ROM
    m->top = 0xFE00;
    if (c3) { m->lo = mem; m->hi = hi; }
}
static uint8_t ask(uint8_t c) { return (uint8_t)(c + 1); }
static bool clock_set;
static bool tm7(uint8_t o[7]) { static const uint8_t t[7] = { 7, 234, 12, 30, 9, 8, 7 }; memcpy(o, t, 7); return clock_set; }
static void logit(const char *t) { snprintf(logged, sizeof logged, "%s", t); }
static const struct zp_host host = { map, ask, tm7, logit };
static struct zero_port z;
static struct zf f;

// ---- the card ----
struct cf { const char *path; uint32_t size; };
static const struct cf k_card[] = { { "0:/coco/BACH/b2.mid", 57000 }, { "0:/coco/BACH/A1.MID", 300 }, { "0:/coco/BACH/notes.txt", 5 },
    { "0:/coco/BACH/Brandenburg Concerto No. 3.mid", 4096 }, { "0:/coco/SONGS.DSK", 161280 }, { "0:/coco/EMPTY.MID", 0 } };
static uint8_t img[161280];
static int g_open, g_dirs, g_imgs, g_many;
static uint8_t byte_of(uint32_t size, uint32_t at) { return (uint8_t)(at * 7 + at / 256 + size); }
static const struct cf *cfind(const char *p) { for (auto &c : k_card) if (!strcasecmp(c.path, p)) return &c; return NULL; }
static bool c_file(const char *p) { return cfind(p) != NULL; }
static bool c_folder(const char *p) { return !strcasecmp(p, "0:/coco") || !strcasecmp(p, "0:/coco/BACH") || !strcasecmp(p, "0:/coco/MANY"); }
static bool c_first(const char *dir, const char *pat, const char *ext, char *name, size_t n) {
    name[0] = 0;
    for (auto &c : k_card) {
        char d[96]; snprintf(d, sizeof d, "%s", c.path); brw_up(d);
        if (!strcasecmp(d, dir) && fnm_matches(pat, brw_leaf(c.path), ext) && fnm_better(brw_leaf(c.path), name, ext)) snprintf(name, n, "%s", brw_leaf(c.path));
    }
    return name[0] != 0;
}
static const char *place = "0:/coco/BACH";
static const char *c_holds(unsigned d) { return d == 0 ? place : d == 1 ? "0:/coco/SONGS.DSK" : NULL; }
static void *c_open(const char *p, uint32_t *size) { const struct cf *c = cfind(p); if (c) { *size = c->size; g_open++; } return (void *)c; }
static int c_read(void *h, uint32_t off, uint8_t *out, int n) {
    const struct cf *c = (const struct cf *)h;
    for (int i = 0; i < n; i++) out[i] = byte_of(c->size, off + (uint32_t)i);
    return n;
}
static void c_close(void *) { g_open--; }
// Writing: one file kept at a time, k_wrote, with what it was called.
struct co { char path[96]; uint8_t *d; uint32_t n; };
static char k_wrote[96]; static uint8_t k_data[70000]; static uint32_t k_n, k_room;
static int g_finished, g_forgot, g_writes, g_odd; static bool g_lock;
static bool c_locked(const char *) { return g_lock; }
static void *c_create(const char *p, uint8_t *) { co *o = new co; snprintf(o->path, 96, "%s", p); o->d = new uint8_t[70000]; o->n = 0; g_open++; return o; }
static void *c_append(const char *p, uint32_t *size, uint8_t *err) {
    co *o = (co *)c_create(p, err); const struct cf *c = cfind(p);
    for (; o->n < c->size; o->n++) o->d[o->n] = byte_of(c->size, o->n);
    *size = o->n; return o; }
static bool c_write(void *h, const uint8_t *in, int n) {
    co *o = (co *)h; g_writes++; if (n < 1 || o->n + (uint32_t)n > k_room) return false;
    if ((o->n + (uint32_t)n) % 512) g_odd++;
    memcpy(o->d + o->n, in, (size_t)n); o->n += (uint32_t)n; return true; }
static bool c_finish(void *h, bool keep) {
    co *o = (co *)h; g_open--;
    if (keep) { strcpy(k_wrote, o->path); memcpy(k_data, o->d, o->n); k_n = o->n; g_finished++; } else g_forgot++;
    delete[] o->d; delete o; return true; }
static bool c_writing(void *h, const char *p) { return !strcasecmp(((co *)h)->path, p); }
static struct decbs_card files;
struct cd { char path[96]; int i; };
static void *d_open(const char *p) { if (!c_folder(p)) return NULL; cd *d = new cd; snprintf(d->path, 96, "%s", p); d->i = 0; g_dirs++; return d; }
static int d_next(void *h, struct dirc_item *it, uint32_t *when) {
    cd *d = (cd *)h;
    if (!strcasecmp(d->path, "0:/coco/MANY")) {
        if (d->i == g_many) return 0;
        snprintf(it->name, sizeof it->name, "S%03d.MID", (d->i * 37) % g_many); d->i++;
        it->size = 1; it->kind = DIRC_UNKNOWN; return 1;
    }
    while (d->i < (int)(sizeof k_card / sizeof *k_card)) {
        const struct cf *c = &k_card[d->i++];
        char u[96]; snprintf(u, sizeof u, "%s", c->path); brw_up(u);
        if (strcasecmp(u, d->path)) continue;
        snprintf(it->name, sizeof it->name, "%s", brw_leaf(c->path)); it->size = c->size; it->kind = DIRC_UNKNOWN; *when = 0x5B9E4000; return 1;
    }
    if (!strcasecmp(d->path, "0:/coco") && d->i++ == (int)(sizeof k_card / sizeof *k_card)) { strcpy(it->name, "BACH"); it->size = 0; it->kind = DIRC_FOLDER; return 1; }
    return 0;
}
static void d_close(void *h) { delete (cd *)h; g_dirs--; }
static bool c_stat(const char *p, struct dirc_item *it, uint32_t *when) {
    const struct cf *c = cfind(p); if (!c && !c_folder(p)) return false;
    snprintf(it->name, sizeof it->name, "%s", brw_leaf(p)); it->size = c ? c->size : 0; it->kind = c ? DIRC_UNKNOWN : DIRC_FOLDER; *when = 0x5B9E4000; return true;
}
static void *i_open(const char *p) { if (strcasecmp(p, "0:/coco/SONGS.DSK")) return NULL; g_imgs++; return img; }
static int g_trips;                                         // card reads: a pair of sectors each, or a run of whole pairs
static int i_read(void *, unsigned t, unsigned s, uint8_t *o, int n) {
    TEST_ASSERT_TRUE(s >= 1 && s + (unsigned)n <= 19 && n <= 8);
    unsigned a = t * 18 + s - 1; g_trips += 1 + ((a & 1) && n > 1);
    memcpy(o, img + a * 256, (size_t)n * 256); return 0;
}
static void i_close(void *) { g_imgs--; }
static void rep(char *o, size_t n) { snprintf(o, n, "COCO ZERO\rFREE"); }
static struct zf_card card = { &files, d_open, d_next, d_close, c_stat, i_open, i_read, i_close, rep };

static void dsk_file(int slot, const char *n11, uint32_t size, int g0) {      // granules g0, g0+2, ...
    uint8_t *fat = img + (17 * 18 + 1) * 256, *e = img + (17 * 18 + 2 + slot / 8) * 256 + 32 * (slot % 8);
    memset(e, 0, 32); memcpy(e, n11, 11); e[11] = 1; e[13] = (uint8_t)g0;
    uint32_t left = size, at = 0; int g = g0;
    for (;;) {
        unsigned t, s; rsdos_granule_ts(g, &t, &s);
        uint32_t n = left < 2304 ? left : 2304;
        for (uint32_t i = 0; i < n; i++) img[(t * 18 + s - 1) * 256 + i] = byte_of(size, at + i);
        at += n; left -= n;
        if (!left) { uint32_t last = n % 256 ? n % 256 : 256; fat[g] = (uint8_t)(0xC0 + (n + 255) / 256); e[14] = (uint8_t)(last >> 8); e[15] = (uint8_t)last; return; }
        fat[g] = (uint8_t)(g + 2); g += 2;
    }
}

#define REQ 0x3000
#define NAME 0x3100
#define BUF 0x4000
static void poke_name(const char *s) { strcpy((char *)mem + NAME, s); }
static void request(const char *name, uint32_t buf, uint32_t n, uint32_t pos = 0, bool phys = false) {
    uint8_t *r = mem + REQ;
    memset(r, 0, 24);
    poke_name(name);
    r[0] = 24; r[1] = phys; r[2] = NAME >> 8; r[3] = NAME & 255;
    r[6] = (uint8_t)(buf >> 16); r[7] = (uint8_t)(buf >> 8); r[8] = (uint8_t)buf;
    r[9] = (uint8_t)(n >> 16); r[10] = (uint8_t)(n >> 8); r[11] = (uint8_t)n;
    r[12] = (uint8_t)(pos >> 24); r[13] = (uint8_t)(pos >> 16); r[14] = (uint8_t)(pos >> 8); r[15] = (uint8_t)pos;
    zp_write(&z, 0xFF66, REQ >> 8); zp_write(&z, 0xFF67, REQ & 255);
}
static uint8_t give(uint8_t cmd) { zp_write(&z, 0xFF64, cmd); return zp_read(&z, 0xFF64); }
static uint32_t moved(void) { return (uint32_t)mem[REQ + 16] << 16 | (uint32_t)mem[REQ + 17] << 8 | mem[REQ + 18]; }
static int steps;
static uint8_t finish(void) { steps = 0; while (z.active && steps < 5000) { zf_step(&f, &z, 16000); steps++; } return mem[REQ + 19]; }
static uint8_t run(uint8_t cmd) { uint8_t e = give(cmd); if (!(e & 0x80)) return e; TEST_ASSERT_EQUAL_HEX8(0x80, mem[REQ + 19]); return finish(); }

void setUp(void) {
    memset(mem, 0xEE, sizeof mem); memset(hi, 0xEE, sizeof hi); memset(rom, 0x39, sizeof rom);
    c3 = true; clock_set = true; place = "0:/coco/BACH"; logged[0] = 0;
    memset(&z, 0, sizeof z); z.host = &host;
    memset(&f, 0, sizeof f); f.card = &card;
    files.names = { c_file, c_folder, c_first }; files.open = c_open; files.read = c_read; files.close = c_close; files.holds = c_holds;
    files.locked = c_locked; files.create = c_create; files.append = c_append; files.write = c_write; files.finish = c_finish; files.writing = c_writing;
    k_wrote[0] = 0; k_n = 0; k_room = 65536; g_finished = g_forgot = g_writes = g_odd = 0; g_lock = false;
    memset(img, 0xFF, sizeof img);
    dsk_file(0, "ZED     MID", 57344 + 5, 0); dsk_file(1, "AIR     MID", 700, 1); dsk_file(9, "LAST    BIN", 256, 3);
    for (int s = 2; s < 9; s++) memset(img + (17 * 18 + 2) * 256 + 32 * s, 0, 32);     // deleted ones between
}
void tearDown(void) { zp_reset(&z); zf_step(&f, &z, 16000); TEST_ASSERT_EQUAL_INT(0, g_open + g_dirs + g_imgs); TEST_ASSERT_NULL(f.w); }

static void test_signature_and_questions(void) {
    TEST_ASSERT_TRUE(zp_owns(0xFF64)); TEST_ASSERT_TRUE(zp_owns(0xFF67)); TEST_ASSERT_FALSE(zp_owns(0xFF63)); TEST_ASSERT_FALSE(zp_owns(0xFF68));
    zp_write(&z, 0xFF66, 1); zp_write(&z, 0xFF67, 2);
    TEST_ASSERT_EQUAL_HEX8('Z', zp_read(&z, 0xFF66)); TEST_ASSERT_EQUAL_HEX8('R', zp_read(&z, 0xFF67));
    TEST_ASSERT_EQUAL_HEX16(0x0102, z.request);
    TEST_ASSERT_EQUAL_HEX8(0, give(ZP_VERSION_Q)); TEST_ASSERT_EQUAL_HEX8(ZP_VERSION, zp_read(&z, 0xFF65));
    TEST_ASSERT_EQUAL_HEX8(0, give(ZP_RAM)); TEST_ASSERT_EQUAL_HEX8(0x12, zp_read(&z, 0xFF65));
    TEST_ASSERT_EQUAL_HEX16(0x0102, z.request);             // never looked at, never changed
    TEST_ASSERT_EQUAL_HEX8(ZPE_UNKNOWN, give(0x05)); TEST_ASSERT_EQUAL_HEX8(ZPE_UNKNOWN, give(0x00)); TEST_ASSERT_EQUAL_HEX8(ZPE_UNKNOWN, give(0xFF));
    TEST_ASSERT_EQUAL_HEX8(0, give(ZP_STOP));               // with nothing to stop
}
static void test_blocks(void) {
    request("x", BUF, 32); TEST_ASSERT_EQUAL_HEX8(0, give(ZP_CHART)); TEST_ASSERT_EQUAL_INT(32, moved()); TEST_ASSERT_EQUAL_HEX8(0, mem[REQ + 19]);
    for (int c = 0; c < 256; c++) TEST_ASSERT_EQUAL(zp_find((uint8_t)c) != NULL, (mem[BUF + c / 8] >> (c & 7)) & 1);
    request("x", BUF, 64); TEST_ASSERT_EQUAL_HEX8(0, give(ZP_PROFILE));
    TEST_ASSERT_EQUAL_HEX8(ZP_VERSION, mem[BUF + 1]); TEST_ASSERT_EQUAL_HEX8(0x11, mem[BUF + 0x10]); TEST_ASSERT_EQUAL_HEX8(0, mem[BUF + 2]);
    request("x", BUF, 7); TEST_ASSERT_EQUAL_HEX8(0, give(ZP_TIME)); TEST_ASSERT_EQUAL_HEX8(12, mem[BUF + 2]);
    clock_set = false; TEST_ASSERT_EQUAL_HEX8(ZPE_NOT_FOUND, give(ZP_TIME));
    request("x", BUF, 10); mem[BUF + 10] = 0x77; TEST_ASSERT_EQUAL_HEX8(ZPE_TOO_BIG, give(ZP_CHART)); TEST_ASSERT_EQUAL_HEX8(0x77, mem[BUF + 10]);
    request("HELLO", 0, 0); TEST_ASSERT_EQUAL_HEX8(0, give(ZP_LOG)); TEST_ASSERT_EQUAL_STRING("HELLO", logged);
    request("x", BUF, 100); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_REPORT)); TEST_ASSERT_EQUAL_STRING("COCO ZERO\rFREE", (char *)mem + BUF);
}
// A refused request leaves everything alone, its own status byte included.
static void refused(uint8_t want, uint8_t cmd = ZP_LOAD) {
    static uint8_t was[65536]; memcpy(was, mem, sizeof was);
    TEST_ASSERT_EQUAL_HEX8(want, give(cmd)); TEST_ASSERT_FALSE(z.active); TEST_ASSERT_EQUAL_INT(0, memcmp(was, mem, sizeof was));
}
static void test_refusals(void) {
    refused(ZPE_NO_REQUEST);
    request("A1.MID", BUF, 1000); mem[REQ] = 23; refused(ZPE_BAD_REQUEST);
    request("A1.MID", BUF, 1000); mem[REQ + 1] = 2; refused(ZPE_BAD_REQUEST);
    request("A1.MID", BUF, 1000); mem[REQ + 22] = 1; refused(ZPE_BAD_REQUEST);
    request("", BUF, 1000); refused(ZPE_BAD_REQUEST);
    request("A1.MID", BUF, 0); refused(ZPE_BAD_REQUEST);
    request("A1.MID", 0x9FFF, 2); refused(ZPE_BAD_REQUEST);         // one byte into ROM
    request("A1.MID", 0xFDFF, 2); refused(ZPE_BAD_REQUEST);         // and into the top
    request("A1.MID", 0x14000, 2); refused(ZPE_BAD_REQUEST);        // not a CPU address
    request("A1.MID", 0x7FFFF, 2, 0, true); refused(ZPE_BAD_REQUEST);
    c3 = false; request("A1.MID", 0x60000, 2, 0, true); refused(ZPE_BAD_REQUEST); c3 = true;
    request("A1.MID", BUF, 9); mem[REQ + 2] = 0xFF; mem[REQ + 3] = 0; refused(ZPE_BAD_REQUEST);
    request("A1.MID", BUF, 9); memset(mem + NAME, 'A', 300); refused(ZPE_BAD_REQUEST);
    request("A1.MID", BUF, 9); zp_write(&z, 0xFF66, 0xA0); refused(ZPE_BAD_REQUEST);
}
static void loaded(uint32_t size, const uint8_t *at, uint32_t n, uint32_t from = 0) {
    for (uint32_t i = 0; i < n; i++) if (at[i] != byte_of(size, from + i)) { char m[60]; snprintf(m, sizeof m, "byte %u of %u", (unsigned)i, (unsigned)size); TEST_FAIL_MESSAGE(m); }
}
static void test_load(void) {
    request("A1.MID", BUF, 1000); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_LOAD)); TEST_ASSERT_EQUAL_INT(300, moved()); loaded(300, mem + BUF, 300); TEST_ASSERT_EQUAL_HEX8(0xEE, mem[BUF + 300]);
    TEST_ASSERT_EQUAL_HEX8(0, zp_read(&z, 0xFF64));
    request("B2.MID", 0x60000, 0x10000, 0, true); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_LOAD)); TEST_ASSERT_EQUAL_INT(57000, moved()); loaded(57000, mem, 1);   // see below
    setUp();                                                // $60000 is `lo`, which holds the request here: use the other half
    request("B2.MID", 0x70000, 0x10000, 0, true); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_LOAD)); loaded(57000, hi, 57000); TEST_ASSERT_EQUAL_HEX8(0xEE, hi[57000]);
    request("A1.MID", BUF, 300); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_LOAD));                       // exactly fits
    request("A1.MID", BUF, 299); TEST_ASSERT_EQUAL_HEX8(ZPE_TOO_BIG, run(ZP_LOAD)); TEST_ASSERT_EQUAL_INT(299, moved());
    request("A1.MID", BUF, 1000, 100); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_LOAD)); TEST_ASSERT_EQUAL_INT(200, moved()); loaded(300, mem + BUF, 200, 100);
    request("A1.MID", BUF, 1000, 301); TEST_ASSERT_EQUAL_HEX8(ZPE_BAD_REQUEST, run(ZP_LOAD));
    request("/COCO/EMPTY.MID", BUF, 10); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_LOAD)); TEST_ASSERT_EQUAL_INT(0, moved());
    request("bra*", BUF, 5000); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_LOAD)); TEST_ASSERT_EQUAL_INT(4096, moved());
    request("NOPE", BUF, 10); TEST_ASSERT_EQUAL_HEX8(ZPE_NOT_FOUND, run(ZP_LOAD));
    request("/COCO/BACH", BUF, 10); TEST_ASSERT_EQUAL_HEX8(ZPE_NOT_FOUND, run(ZP_LOAD));         // a folder
    request("3:A1.MID", BUF, 10); TEST_ASSERT_EQUAL_HEX8(ZPE_NOT_FOUND, run(ZP_LOAD));           // an empty drive
}
static void test_image(void) {
    static const char *const k[] = { "/COCO/SONGS.DSK/ZED.MID", "1:ZED.MID", "../songs.dsk/zed.mid", "1:Z*" };
    for (auto n : k) {
        memset(hi, 0xEE, sizeof hi); request(n, 0x70000, 0x10000, 0, true);
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(0, run(ZP_LOAD), n); TEST_ASSERT_EQUAL_INT(57349, moved()); loaded(57349, hi, 57349);
    }
    g_trips = 0; request("1:ZED.MID", 0x70000, 0x10000, 0, true); run(ZP_LOAD); TEST_ASSERT_LESS_THAN(90, g_trips);      // it was 225 sectors, one by one
    request("1:*.MID", BUF, 1000); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_LOAD)); TEST_ASSERT_EQUAL_INT(700, moved()); loaded(700, mem + BUF, 700);   // AIR, by name
    request("1:LAST.BIN", BUF, 256); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_LOAD)); loaded(256, mem + BUF, 256);                                      // second sector
    request("1:AIR.MID", BUF, 1000, 250); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_LOAD)); TEST_ASSERT_EQUAL_INT(450, moved()); loaded(700, mem + BUF, 450, 250);
    request("1:NOPE", BUF, 10); TEST_ASSERT_EQUAL_HEX8(ZPE_NOT_FOUND, run(ZP_LOAD));
    request("/COCO/SONGS.DSK", BUF, 100); TEST_ASSERT_EQUAL_HEX8(ZPE_TOO_BIG, run(ZP_LOAD));     // the image itself is a file
    place = "0:/coco/SONGS.DSK"; request("AIR.MID", BUF, 1000); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_LOAD));
}
static char names[4000];
static int entries(void) {
    int n = 0; const uint8_t *p = mem + BUF; names[0] = 0;
    for (; *p; p += *p, n++) { TEST_ASSERT_EQUAL_INT(p[0], 11 + strlen((const char *)p + 10)); strcat(names, p[1] ? "<" : ""); strcat(names, (const char *)p + 10); strcat(names, p[1] ? "> " : " "); }
    TEST_ASSERT_EQUAL_INT(p - (mem + BUF) + 1, moved()); return n;
}
static void test_list(void) {
    request("*.MID", BUF, 1000); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_LIST)); entries(); TEST_ASSERT_EQUAL_STRING("A1.MID b2.mid Brandenburg Concerto No. 3.mid ", names);
    static const uint8_t want[] = { 17, 0, 0, 0, 1, 0x2C, 0x5B, 0x9E, 0x40, 0, 'A' }; TEST_ASSERT_EQUAL_HEX8_ARRAY(want, mem + BUF, 11);
    request("/COCO/*", BUF, 1000); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_LIST)); entries(); TEST_ASSERT_EQUAL_STRING("<BACH> EMPTY.MID SONGS.DSK ", names);
    request("1:*", BUF, 1000); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_LIST)); entries(); TEST_ASSERT_EQUAL_STRING("AIR.MID LAST.BIN ZED.MID ", names);
    request("*.XYZ", BUF, 1000); TEST_ASSERT_EQUAL_HEX8(ZPE_NOT_FOUND, run(ZP_LIST));
    request("*", BUF, 5); TEST_ASSERT_EQUAL_HEX8(ZPE_TOO_BIG, run(ZP_LIST));
    request("*", BUF, 1000, 7); TEST_ASSERT_EQUAL_HEX8(ZPE_BAD_REQUEST, run(ZP_LIST));
    request("/COCO/NOPE/*", BUF, 1000); TEST_ASSERT_EQUAL_HEX8(ZPE_NOT_FOUND, run(ZP_LIST));
    g_many = 128;                                           // in order whatever the folder's order is, over several calls
    int got = 0; uint32_t pos = 0; uint8_t e;
    do {
        request("/COCO/MANY/*", BUF, 500, pos); e = run(ZP_LIST); TEST_ASSERT_TRUE(e == 0 || e == ZPE_MORE);
        entries();
        for (const uint8_t *p = mem + BUF; *p; p += *p) { char w[16]; snprintf(w, sizeof w, "S%03d.MID", got++); TEST_ASSERT_EQUAL_STRING(w, (const char *)p + 10); }
        pos = ZP_ON;
    } while (e == ZPE_MORE);
    TEST_ASSERT_EQUAL_INT(128, got);
}
static void test_stat(void) {
    request("A1.MID", BUF, 100); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_STAT)); TEST_ASSERT_EQUAL_INT(17, moved()); TEST_ASSERT_EQUAL_STRING("A1.MID", (char *)mem + BUF + 10);
    request("/COCO/BACH", BUF, 100); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_STAT)); TEST_ASSERT_EQUAL_HEX8(1, mem[BUF + 1]);
    request("1:AIR.MID", BUF, 100); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_STAT)); TEST_ASSERT_EQUAL_HEX8(700 >> 8, mem[BUF + 4]);
}
static void test_one_at_a_time_and_stop(void) {
    request("B2.MID", 0x70000, 0x10000, 0, true); TEST_ASSERT_EQUAL_HEX8(0x80, give(ZP_LOAD));
    for (int i = 0; i < 6; i++) zf_step(&f, &z, 16000);
    TEST_ASSERT_EQUAL_HEX8(0x80, give(ZP_RAM));             // questions go on working
    TEST_ASSERT_EQUAL_HEX8(0x80 | ZPE_BUSY, give(ZP_LIST)); TEST_ASSERT_EQUAL_HEX8(0x80, mem[REQ + 19]);
    TEST_ASSERT_EQUAL_HEX8(0, give(ZP_STOP)); TEST_ASSERT_EQUAL_HEX8(ZPE_STOPPED, mem[REQ + 19]); TEST_ASSERT_TRUE(moved() > 0);
    uint8_t next = hi[moved()];
    request("A1.MID", BUF, 1000); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_LOAD)); loaded(300, mem + BUF, 300);   // straight after
    request("B2.MID", 0x70000, 0x10000, 0, true); give(ZP_LOAD); zf_step(&f, &z, 16000);
    zp_reset(&z);
    memset(mem, 0x55, sizeof mem);                          // the memory is someone else's now
    for (int i = 0; i < 50; i++) zf_step(&f, &z, 16000);
    for (unsigned i = 0; i < sizeof mem; i++) TEST_ASSERT_EQUAL_HEX8(0x55, mem[i]);
    (void)next;
}
static uint32_t t_us;
static uint32_t now(void) { return t_us; }
static void test_time(void) {
    request("B2.MID", 0x70000, 0x10000, 0, true); give(ZP_LOAD);
    TEST_ASSERT_FALSE(zf_step(&f, &z, 3000));               // not enough to open a file
    t_us = 0; for (int i = 0; i < 29; i++) zf_frame(&f, &z, 1000, now);
    TEST_ASSERT_FALSE(f.begun);
    zf_frame(&f, &z, 1000, now); zf_frame(&f, &z, 1000, now); TEST_ASSERT_TRUE(f.begun);         // but it is not put off for ever
    while (f.step != ZF_READ) zf_step(&f, &z, 5000);
    zf_step(&f, &z, 2400); TEST_ASSERT_EQUAL_INT(ZF_SMALL, z.job.moved);
    zf_step(&f, &z, 2600); TEST_ASSERT_EQUAL_INT(ZF_SMALL + ZF_BIG, z.job.moved);
    TEST_ASSERT_FALSE(zf_step(&f, &z, 1200));
}
// A slow image: after one read that ran over, no more do, and a busy program
// still gets its file.
static uint32_t slow_us;
static int slow_read(void *h, unsigned t, unsigned s, uint8_t *o, int n) { t_us += n > 2 ? slow_us : slow_us / 2; return i_read(h, t, s, o, n); }
static int slow_frames(uint32_t spare, unsigned *over) {
    *over = 0; int n = 0;
    request("1:ZED.MID", 0x70000, 0x10000, 0, true); give(ZP_LOAD);
    for (; z.active && n < 5000; n++) { uint32_t due = t_us + spare; zf_frame(&f, &z, due, now); if ((int32_t)(due - t_us) < 0) t_us = due; }
    *over = f.over;
    TEST_ASSERT_EQUAL_HEX8(0, mem[REQ + 19]); loaded(57349, hi, 57349);
    return n;
}
static void test_slow_image(void) {
    card.img_read = slow_read; slow_us = 5200; t_us = 0;
    unsigned over; int n = slow_frames(8400, &over);
    TEST_ASSERT_LESS_OR_EQUAL(2, over); TEST_ASSERT_LESS_THAN(40, n);
    setUp(); n = slow_frames(2000, &over); TEST_ASSERT_LESS_THAN(1500, n);
    card.img_read = i_read;
}
static void test_save(void) {
    for (int i = 0; i < 20000; i++) mem[BUF + i] = (uint8_t)(i * 11 + i / 256);
    request("New Song.mid", BUF, 20000); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_SAVE)); TEST_ASSERT_EQUAL_INT(20000, moved());
    TEST_ASSERT_EQUAL_STRING("0:/coco/BACH/New Song.mid", k_wrote); TEST_ASSERT_EQUAL_INT(20000, k_n);
    TEST_ASSERT_EQUAL_INT(0, memcmp(k_data, mem + BUF, 20000)); TEST_ASSERT_LESS_THAN(20, g_writes); TEST_ASSERT_EQUAL_INT(1, g_odd);
    request("/COCO/ROM.BIN", 0xA000, 8192); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_SAVE)); TEST_ASSERT_EQUAL_HEX8(0x39, k_data[8191]);      // ROM can be saved
    request("BIG", 0x70000, 0x10000, 0, true); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_SAVE)); TEST_ASSERT_EQUAL_INT(0x10000, k_n);
    g_finished = 0;
    request("B2.MID", BUF, 10); g_lock = true; TEST_ASSERT_EQUAL_HEX8(ZPE_PROTECTED, run(ZP_SAVE)); g_lock = false;
    request("1:AIR.MID", BUF, 10); TEST_ASSERT_EQUAL_HEX8(ZPE_PROTECTED, run(ZP_SAVE));                  // in a disk image
    request("B*.MID", BUF, 10); TEST_ASSERT_EQUAL_HEX8(ZPE_BAD_REQUEST, run(ZP_SAVE));
    request("B2.MID", BUF, 10, 5); TEST_ASSERT_EQUAL_HEX8(ZPE_BAD_REQUEST, run(ZP_SAVE));
    request("/COCO/NOPE/X", BUF, 10); TEST_ASSERT_EQUAL_HEX8(ZPE_NOT_FOUND, run(ZP_SAVE));
    request("/COCO/BACH", BUF, 10); TEST_ASSERT_EQUAL_HEX8(ZPE_NOT_FOUND, run(ZP_SAVE));                 // a folder
    request("B2.MID", BUF, 0); TEST_ASSERT_EQUAL_HEX8(ZPE_BAD_REQUEST, run(ZP_SAVE));
    request("B2.MID", 0xFDFF, 2); TEST_ASSERT_EQUAL_HEX8(ZPE_BAD_REQUEST, run(ZP_SAVE));                 // not from the I/O page
    TEST_ASSERT_EQUAL_INT(0, g_forgot);
    k_room = 5000; request("B2.MID", BUF, 20000); TEST_ASSERT_EQUAL_HEX8(ZPE_FULL, run(ZP_SAVE)); TEST_ASSERT_EQUAL_INT(1, g_forgot); k_room = 65536;
    request("B2.MID", BUF, 20000); give(ZP_SAVE); for (int i = 0; i < 5; i++) zf_step(&f, &z, 16000);
    give(ZP_STOP); zf_step(&f, &z, 16000); TEST_ASSERT_EQUAL_HEX8(ZPE_STOPPED, mem[REQ + 19]); TEST_ASSERT_EQUAL_INT(2, g_forgot);
    TEST_ASSERT_EQUAL_INT(0, g_finished);
}
static uint8_t opened(const char *name, int mode) { request(name, 0, 0); mem[REQ + 1] = (uint8_t)(mode << 1); uint8_t e = run(ZP_OPEN); return e ? (uint8_t)(0x80 | e) : mem[REQ + 20]; }
static uint8_t with(uint8_t cmd, uint8_t h, uint32_t n, uint32_t pos = ZP_ON) { request("", BUF, n, pos); mem[REQ + 20] = h; return run(cmd); }
static void test_open_files(void) {
    uint8_t a = opened("B2.MID", 0), b = opened("1:AIR.MID", 0);
    TEST_ASSERT_EQUAL_HEX8(1, a); TEST_ASSERT_EQUAL_HEX8(2, b);
    TEST_ASSERT_EQUAL_HEX8(0, with(ZP_READ, a, 1000)); loaded(57000, mem + BUF, 1000);
    TEST_ASSERT_EQUAL_HEX8(0, with(ZP_READ, b, 300)); loaded(700, mem + BUF, 300);                       // each has its own place
    TEST_ASSERT_EQUAL_HEX8(0, with(ZP_READ, a, 1000)); TEST_ASSERT_EQUAL_INT(1000, moved()); loaded(57000, mem + BUF, 1000, 1000);
    request("A1.MID", BUF, 1000); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_LOAD));                               // with files open
    TEST_ASSERT_EQUAL_HEX8(0, with(ZP_READ, b, 1000)); TEST_ASSERT_EQUAL_INT(400, moved()); loaded(700, mem + BUF, 400, 300);
    TEST_ASSERT_EQUAL_HEX8(0, with(ZP_READ, b, 1000)); TEST_ASSERT_EQUAL_INT(0, moved());                // the end
    TEST_ASSERT_EQUAL_HEX8(0, with(ZP_READ, a, 10, 56995)); TEST_ASSERT_EQUAL_INT(5, moved()); loaded(57000, mem + BUF, 5, 56995);
    TEST_ASSERT_EQUAL_HEX8(ZPE_BAD_REQUEST, with(ZP_READ, a, 10, 57001)); TEST_ASSERT_EQUAL_HEX8(ZPE_BAD_REQUEST, with(ZP_WRITE, a, 10));
    TEST_ASSERT_EQUAL_HEX8(ZPE_BAD_REQUEST, with(ZP_READ, 0, 10)); TEST_ASSERT_EQUAL_HEX8(ZPE_BAD_REQUEST, with(ZP_READ, 3, 10)); TEST_ASSERT_EQUAL_HEX8(ZPE_BAD_REQUEST, with(ZP_READ, 200, 10));
    TEST_ASSERT_EQUAL_HEX8(0, with(ZP_CLOSE, a, 0)); TEST_ASSERT_EQUAL_HEX8(ZPE_BAD_REQUEST, with(ZP_CLOSE, a, 0)); TEST_ASSERT_EQUAL_HEX8(ZPE_BAD_REQUEST, with(ZP_READ, a, 10));
    a = opened("OUT.DAT", 1); TEST_ASSERT_EQUAL_HEX8(1, a);
    memset(mem + BUF, 1, 700); TEST_ASSERT_EQUAL_HEX8(0, with(ZP_WRITE, a, 700)); memset(mem + BUF, 2, 3000); TEST_ASSERT_EQUAL_HEX8(0, with(ZP_WRITE, a, 3000, 700));
    TEST_ASSERT_EQUAL_HEX8(ZPE_BAD_REQUEST, with(ZP_WRITE, a, 10, 0)); TEST_ASSERT_EQUAL_HEX8(ZPE_BAD_REQUEST, with(ZP_READ, a, 10));
    TEST_ASSERT_EQUAL_HEX8(0x80 | ZPE_IN_USE, opened("OUT.DAT", 1)); TEST_ASSERT_EQUAL_STRING("", k_wrote);   // no name yet
    TEST_ASSERT_EQUAL_HEX8(0, with(ZP_CLOSE, a, 0)); TEST_ASSERT_EQUAL_INT(3700, k_n); TEST_ASSERT_EQUAL_HEX8(1, k_data[699]); TEST_ASSERT_EQUAL_HEX8(2, k_data[700]);
    a = opened("A1.MID", 2); TEST_ASSERT_EQUAL_HEX8(0x80 | ZPE_IN_USE, opened("A1.MID", 0));
    memset(mem + BUF, 9, 5); TEST_ASSERT_EQUAL_HEX8(0, with(ZP_WRITE, a, 5)); TEST_ASSERT_EQUAL_HEX8(0, with(ZP_CLOSE, a, 0));
    TEST_ASSERT_EQUAL_INT(305, k_n); TEST_ASSERT_EQUAL_HEX8(byte_of(300, 299), k_data[299]); TEST_ASSERT_EQUAL_HEX8(9, k_data[304]);
    a = opened("NEW.LOG", 2); TEST_ASSERT_EQUAL_HEX8(0, with(ZP_CLOSE, a, 0)); TEST_ASSERT_EQUAL_INT(0, k_n);   // not there: a new one, and empty
    a = opened("FULL", 1); k_room = 1000; TEST_ASSERT_EQUAL_HEX8(ZPE_FULL, with(ZP_WRITE, a, 2000)); k_room = 65536;
    TEST_ASSERT_EQUAL_HEX8(ZPE_BAD_REQUEST, with(ZP_CLOSE, a, 0)); TEST_ASSERT_EQUAL_INT(1, g_forgot);
    request("A1.MID", 0, 0); mem[REQ + 1] = 6; refused(ZPE_BAD_REQUEST, ZP_OPEN);
    request("A1.MID", BUF, 9); mem[REQ + 1] = 2; refused(ZPE_BAD_REQUEST, ZP_LOAD);                       // OPEN's bits only for OPEN
    TEST_ASSERT_EQUAL_HEX8(0x80 | ZPE_NOT_FOUND, opened("NOPE", 0));
    opened("A1.MID", 0); opened("A1.MID", 0); opened("X", 1);                                            // b is still open: four
    TEST_ASSERT_EQUAL_HEX8(0x80 | ZPE_NO_MEMORY, opened("A1.MID", 0)); TEST_ASSERT_EQUAL_HEX8(0x80 | ZPE_NO_MEMORY, opened("Y", 1));
    k_wrote[0] = 0; give(ZP_CLOSEALL); request("A1.MID", 0, 0); TEST_ASSERT_EQUAL_HEX8(0, run(ZP_OPEN)); TEST_ASSERT_EQUAL_HEX8(1, mem[REQ + 20]);   // straight after
    TEST_ASSERT_EQUAL_STRING("", k_wrote); TEST_ASSERT_EQUAL_INT(1, g_open);
    opened("X", 1); request("", BUF, 9000, ZP_ON); mem[REQ + 20] = 2; give(ZP_WRITE); zf_step(&f, &z, 16000); zf_step(&f, &z, 16000); give(ZP_STOP);   // stopped, and carried on
    uint32_t n = moved(); TEST_ASSERT_TRUE(n > 0 && n < 9000); TEST_ASSERT_EQUAL_HEX8(0, with(ZP_WRITE, 2, 10, n)); TEST_ASSERT_EQUAL_HEX8(0, with(ZP_CLOSE, 2, 0)); TEST_ASSERT_EQUAL_INT(n + 10, k_n);
}                                                           // tearDown: a reset closes the rest
int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_signature_and_questions); RUN_TEST(test_blocks); RUN_TEST(test_refusals); RUN_TEST(test_load); RUN_TEST(test_image);
    RUN_TEST(test_list); RUN_TEST(test_stat); RUN_TEST(test_one_at_a_time_and_stop); RUN_TEST(test_time); RUN_TEST(test_slow_image); RUN_TEST(test_save); RUN_TEST(test_open_files);
    return UNITY_END();
}
