// PIZERO-309: host tests for rsdos_file.h, reading a file out of a Disk
// BASIC disk built in memory.
//
//   pio test -e native -f test_rsdos_file

#include <unity.h>
#include <stdio.h>
#include <string.h>

#include "../../src/rsdos_file.h"

void setUp(void) {}
void tearDown(void) {}

static uint8_t disk[35 * 18 * 256];

static uint8_t *sector(unsigned t, unsigned s) { return disk + ((t * 18) + (s - 1)) * 256; }

static int rd(void *, unsigned t, unsigned s, uint8_t out[256]) {
    if (t >= 35 || s < 1 || s > 18) return 1;
    memcpy(out, sector(t, s), 256);
    return 0;
}

static void test_granule_geometry(void) {
    unsigned t, s;
    rsdos_granule_ts(0, &t, &s);  TEST_ASSERT_EQUAL_UINT(0, t);  TEST_ASSERT_EQUAL_UINT(1, s);
    rsdos_granule_ts(1, &t, &s);  TEST_ASSERT_EQUAL_UINT(0, t);  TEST_ASSERT_EQUAL_UINT(10, s);
    rsdos_granule_ts(33, &t, &s); TEST_ASSERT_EQUAL_UINT(16, t); TEST_ASSERT_EQUAL_UINT(10, s);
    rsdos_granule_ts(34, &t, &s); TEST_ASSERT_EQUAL_UINT(18, t); TEST_ASSERT_EQUAL_UINT(1, s);   // skips 17
    rsdos_granule_ts(67, &t, &s); TEST_ASSERT_EQUAL_UINT(34, t); TEST_ASSERT_EQUAL_UINT(10, s);
}

// A file of `len` bytes, all `fill`, in granules g0 then g1, the last using
// `used` sectors; its entry at directory slot 0.
static uint8_t fat[RSDOS_GRANULES];
static uint8_t entry[32];

static void make_two_granule_file(uint32_t len) {
    memset(disk, 0xFF, sizeof disk);
    memset(fat, 0xFF, sizeof fat);
    fat[5] = 40;                                    // 5 -> 40
    uint32_t in_last = len - 9 * 256;
    unsigned used = (in_last + 255) / 256;
    fat[40] = (uint8_t)(0xC0 + used);
    unsigned last = in_last - (used - 1) * 256;
    memset(entry, ' ', 11);
    memcpy(entry, "README  TXT", 11);
    entry[11] = 1; entry[12] = 0xFF; entry[13] = 5;
    entry[14] = (uint8_t)(last >> 8); entry[15] = (uint8_t)last;
    // Content: byte i is 'A' + i % 26, so order and position are checked.
    uint32_t i = 0;
    int g = 5;
    while (i < len) {
        unsigned t, s;
        rsdos_granule_ts(g, &t, &s);
        for (int k = 0; k < 9 && i < len; k++)
            for (int b = 0; b < 256 && i < len; b++, i++) sector(t, s + k)[b] = (uint8_t)('A' + i % 26);
        g = 40;
    }
}

static void test_size_and_read_follow_the_chain(void) {
    const uint32_t len = 9 * 256 + 2 * 256 + 100;   // a full granule, then 3 sectors
    make_two_granule_file(len);
    uint32_t size = 0;
    TEST_ASSERT_EQUAL_INT(RSDOS_OK, rsdos_file_size(fat, entry, &size));
    TEST_ASSERT_EQUAL_UINT32(len, size);
    static char out[8192];
    uint8_t sec[256];
    uint32_t got = 0;
    TEST_ASSERT_EQUAL_INT(RSDOS_OK, rsdos_read_file(rd, nullptr, fat, entry, sec, out, sizeof out, &got));
    TEST_ASSERT_EQUAL_UINT32(len, got);
    for (uint32_t i = 0; i < len; i++) TEST_ASSERT_EQUAL_CHAR('A' + i % 26, out[i]);
}

static void test_too_big_is_refused_with_its_size(void) {
    make_two_granule_file(9 * 256 + 300);
    static char out[1024];
    uint8_t sec[256];
    uint32_t got = 0;
    TEST_ASSERT_EQUAL_INT(RSDOS_TOO_BIG, rsdos_read_file(rd, nullptr, fat, entry, sec, out, sizeof out, &got));
    TEST_ASSERT_EQUAL_UINT32(9 * 256 + 300, got);
}

static void test_broken_chains(void) {
    make_two_granule_file(9 * 256 + 10);
    uint32_t size;
    fat[40] = 5;                                    // loops 5 -> 40 -> 5
    TEST_ASSERT_EQUAL_INT(RSDOS_BROKEN, rsdos_file_size(fat, entry, &size));
    fat[40] = 0xFF;                                 // runs onto a free granule
    TEST_ASSERT_EQUAL_INT(RSDOS_BROKEN, rsdos_file_size(fat, entry, &size));
    entry[13] = 80;                                 // starts off the disk
    TEST_ASSERT_EQUAL_INT(RSDOS_BROKEN, rsdos_file_size(fat, entry, &size));
}

static void test_entry_names_and_flags(void) {
    uint8_t e[32];
    char name[15];
    memset(e, ' ', 11); memcpy(e, "README  TXT", 11); e[12] = 0xFF;
    TEST_ASSERT_TRUE(rsdos_entry_name(e, 1, name, sizeof name));
    TEST_ASSERT_EQUAL_STRING("README.TXT:1", name);
    TEST_ASSERT_TRUE(rsdos_entry_is_ascii(e));
    memset(e, ' ', 11); memcpy(e, "LICENSE ", 8);
    TEST_ASSERT_TRUE(rsdos_entry_name(e, 0, name, sizeof name));
    TEST_ASSERT_EQUAL_STRING("LICENSE:0", name);
    e[12] = 0x00;
    TEST_ASSERT_FALSE(rsdos_entry_is_ascii(e));
    e[0] = 0x00;                                    // deleted
    TEST_ASSERT_FALSE(rsdos_entry_name(e, 0, name, sizeof name));
    e[0] = 0xFF;                                    // never used
    TEST_ASSERT_FALSE(rsdos_entry_name(e, 0, name, sizeof name));
}

// PIZERO-380: writing. Every write is counted, and can be made the last.
static int g_writes, g_stop;
static int wr(void *, unsigned t, unsigned s, const uint8_t in[256]) {
    if (t >= 35 || s < 1 || s > 18 || g_writes == g_stop) return 1;
    g_writes++;
    memcpy(sector(t, s), in, 256);
    return 0;
}
static void blank(void) { memset(disk, 0xFF, sizeof disk); memset(sector(17, 2), 0, 256); memset(sector(17, 2), 0xFF, 68); g_writes = 0; g_stop = -1; }
static int put(const char *name, const char *d, uint32_t n) {
    char n11[11]; uint8_t s[256], f[256];
    TEST_ASSERT_TRUE(rsdos_name11(name, n11));
    return rsdos_write_text(rd, wr, NULL, n11, 1, d, n, s, f);
}
static int get(const char *name, char *out, uint32_t max, uint32_t *len) {
    char n11[11]; uint8_t s[256];
    rsdos_name11(name, n11);
    for (int i = 0; i < 72; i++) {
        const uint8_t *e = sector(17, 3 + i / 8) + 32 * (i % 8);
        if (e[0] == 0xFF) break;
        if (!memcmp(e, n11, 11)) return rsdos_read_file(rd, NULL, sector(17, 2), e, s, out, max, len);
    }
    return -1;
}
static int free_granules(void) { int n = 0; for (int g = 0; g < 68; g++) n += sector(17, 2)[g] == 0xFF; return n; }
static char g_a[5000], g_b[5000], g_out[9000];
static void fill(void) { for (int i = 0; i < 5000; i++) { g_a[i] = (char)('A' + i % 26); g_b[i] = (char)('a' + i % 23); } }

static void test_write_and_read_back(void) {
    fill();
    static const uint32_t sizes[] = { 0, 1, 255, 256, 257, 2303, 2304, 2305, 4096, 4608, 5000 };
    for (uint32_t n : sizes) {
        blank();
        uint32_t len = 99;
        TEST_ASSERT_EQUAL_INT(RSDOS_OK, put("NOTES.TXT", g_a, n));
        TEST_ASSERT_EQUAL_INT(RSDOS_OK, get("notes/txt", g_out, sizeof g_out, &len));
        TEST_ASSERT_EQUAL_UINT32(n, len);
        TEST_ASSERT_EQUAL_INT(0, memcmp(g_a, g_out, n));
        TEST_ASSERT_EQUAL_INT(68 - (n > 4608 ? 3 : n > 2304 ? 2 : 1), free_granules());
        // Over it, and its space comes back.
        TEST_ASSERT_EQUAL_INT(RSDOS_OK, put("NOTES.TXT", g_b, 300));
        TEST_ASSERT_EQUAL_INT(RSDOS_OK, get("NOTES.TXT", g_out, sizeof g_out, &len));
        TEST_ASSERT_EQUAL_UINT32(300, len);
        TEST_ASSERT_EQUAL_INT(0, memcmp(g_b, g_out, 300));
        TEST_ASSERT_EQUAL_INT(67, free_granules());
        TEST_ASSERT_EQUAL_HEX8(0xFF, sector(17, 3)[32]);           // still one entry
    }
}
static void test_write_power_cut(void) {                    // cut after any write: the old or the new, whole
    fill();
    for (int stop = 0; stop < 24; stop++) {
        blank();
        put("OTHER.TXT", g_a, 700); put("NOTES.TXT", g_a, 3000);
        g_writes = 0; g_stop = stop;
        int rc = put("NOTES.TXT", g_b, 4000);
        uint32_t len = 0;
        TEST_ASSERT_EQUAL_INT(RSDOS_OK, get("NOTES.TXT", g_out, sizeof g_out, &len));
        TEST_ASSERT_TRUE(len == 3000 || len == 4000);
        TEST_ASSERT_EQUAL_INT(0, memcmp(len == 3000 ? g_a : g_b, g_out, len));
        TEST_ASSERT_EQUAL_INT(RSDOS_OK, get("OTHER.TXT", g_out, sizeof g_out, &len));
        TEST_ASSERT_EQUAL_INT(0, memcmp(g_a, g_out, 700));
        if (rc == RSDOS_OK) TEST_ASSERT_TRUE(stop >= 19);     // 16 of data, FAT, entry, FAT
    }
}
static void test_write_limits(void) {
    fill(); blank();
    char name[12];
    for (int i = 0; i < 68; i++) { snprintf(name, 12, "F%d.TXT", i); TEST_ASSERT_EQUAL_INT(RSDOS_OK, put(name, g_a, 10)); }
    TEST_ASSERT_EQUAL_INT(0, free_granules());
    int w = g_writes;
    TEST_ASSERT_EQUAL_INT(RSDOS_FULL, put("ONE.TXT", g_a, 10));
    TEST_ASSERT_EQUAL_INT(RSDOS_FULL, put("F5.TXT", g_b, 10));     // no room for both: the old stays
    TEST_ASSERT_EQUAL_INT(w, g_writes);
    uint32_t len;
    TEST_ASSERT_EQUAL_INT(RSDOS_OK, get("F67.TXT", g_out, sizeof g_out, &len));
    sector(17, 3)[0] = 0; sector(17, 2)[sector(17, 3)[13]] = 0xFF;  // F0 killed: its place is used
    TEST_ASSERT_EQUAL_INT(RSDOS_OK, put("ONE.TXT", g_a, 10));
    TEST_ASSERT_EQUAL_INT(0, memcmp(sector(17, 3), "ONE     TXT", 11));
    blank(); sector(17, 2)[3] = 0x80; w = g_writes;                // not a Disk BASIC disk
    TEST_ASSERT_EQUAL_INT(RSDOS_BROKEN, put("ONE.TXT", g_a, 10));
    TEST_ASSERT_EQUAL_INT(w, g_writes);
    blank(); memset(sector(17, 3), 'X', 9 * 256);                  // 72 names
    TEST_ASSERT_EQUAL_INT(RSDOS_FULL, put("ONE.TXT", g_a, 10));
}
static void test_name11(void) {
    char o[12] = "";
    TEST_ASSERT_TRUE(rsdos_name11("test.bas", o));  TEST_ASSERT_EQUAL_STRING("TEST    BAS", o);
    TEST_ASSERT_TRUE(rsdos_name11("LICENSE.", o));  TEST_ASSERT_EQUAL_STRING("LICENSE    ", o);
    TEST_ASSERT_TRUE(rsdos_name11("LICENSE", o));   TEST_ASSERT_EQUAL_STRING("LICENSE    ", o);
    static const char *const bad[] = { "", ".TXT", "NINECHARS", "A.TEXT", "A.B.C", "A:1", "A*", "/X" };
    for (auto b : bad) TEST_ASSERT_FALSE_MESSAGE(rsdos_name11(b, o), b);
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_granule_geometry);
    RUN_TEST(test_size_and_read_follow_the_chain);
    RUN_TEST(test_too_big_is_refused_with_its_size);
    RUN_TEST(test_broken_chains);
    RUN_TEST(test_entry_names_and_flags);
    RUN_TEST(test_write_and_read_back);
    RUN_TEST(test_write_power_cut);
    RUN_TEST(test_write_limits);
    RUN_TEST(test_name11);
    return UNITY_END();
}
