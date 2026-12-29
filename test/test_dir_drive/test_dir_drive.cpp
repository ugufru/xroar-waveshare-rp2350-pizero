// PIZERO-290: host tests for dir_drive.h, a host directory as a Disk BASIC
// floppy. The made-up disk is read back with rsdos_file.h, the reader the
// board uses on real .DSK images, so the two must agree on the format.
//
//   pio test -e native -f test_dir_drive

#include <unity.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../src/dir_drive.h"

void setUp(void) {}
void tearDown(void) {}

static struct dirv v;
static uint8_t byte_at(int file, uint32_t off) { return (uint8_t)(file * 31 + off * 7 + (off >> 8)); }

// Sector reads as coco_boot.cpp serves them; file i's content is byte_at(i).
static int rd(void *, unsigned t, unsigned s, uint8_t out[256]) {
    if (t == 17) { dirv_track17(&v, s, out); return 0; }
    memset(out, 0xFF, 256);
    uint32_t off;
    int i = dirv_locate(&v, t, s, &off);
    if (i < 0) return 0;
    for (uint32_t k = 0; k < 256 && off + k < dirv_size(&v.f[i]); k++) out[k] = byte_at(i, off + k);
    return 0;
}

static void check_file(int i) {
    static char buf[DIRV_MAX_SIZE];
    uint8_t fat[256], dir[256], sec[256];
    rd(NULL, 17, 2, fat);
    rd(NULL, 17, 3 + i / 8, dir);
    uint32_t len = 0, size = dirv_size(&v.f[i]);
    TEST_ASSERT_EQUAL_INT(RSDOS_OK, rsdos_read_file(rd, NULL, fat, dir + (i % 8) * 32, sec, buf, sizeof buf, &len));
    TEST_ASSERT_EQUAL_UINT32(size, len);
    for (uint32_t k = 0; k < size; k++)
        if ((uint8_t)buf[k] != byte_at(i, k)) TEST_FAIL_MESSAGE("wrong byte");
}

static void test_sizes_round_trip(void) {
    static const uint32_t sizes[] = { 1, 255, 256, 257, 2303, 2304, 2305, 4608, 20000, 40000 };
    dirv_clear(&v);
    for (int i = 0; i < 10; i++) {
        char name[16];
        snprintf(name, sizeof name, "f%d.dat", i);
        TEST_ASSERT_EQUAL_INT(DIRV_ADDED, dirv_add(&v, name, sizes[i]));
    }
    for (int i = 0; i < 10; i++) check_file(i);
    // Runs cross track 17, which no file may own.
    uint32_t off;
    TEST_ASSERT_EQUAL_INT(-1, dirv_locate(&v, 17, 1, &off));
}

static void test_whole_disk_file(void) {
    dirv_clear(&v);
    TEST_ASSERT_EQUAL_INT(DIRV_TOO_BIG, dirv_add(&v, "OVER.DAT", DIRV_MAX_SIZE + 1));
    TEST_ASSERT_EQUAL_INT(DIRV_ADDED, dirv_add(&v, "ALL.DAT", DIRV_MAX_SIZE));
    TEST_ASSERT_EQUAL_INT(DIRV_NO_ROOM, dirv_add(&v, "MORE.DAT", 1));
    TEST_ASSERT_EQUAL_UINT8(1, v.skip_big);
    TEST_ASSERT_EQUAL_UINT8(1, v.skip_room);
    check_file(0);
}

static void test_a_later_small_file_still_fits(void) {
    dirv_clear(&v);
    TEST_ASSERT_EQUAL_INT(DIRV_ADDED, dirv_add(&v, "A.DAT", 60 * 2304));
    TEST_ASSERT_EQUAL_INT(DIRV_NO_ROOM, dirv_add(&v, "B.DAT", 9 * 2304));
    TEST_ASSERT_EQUAL_INT(DIRV_ADDED, dirv_add(&v, "C.DAT", 8 * 2304));
    check_file(1);
}

static void test_entry_limit_and_end_mark(void) {
    dirv_clear(&v);
    uint8_t dir[256];
    dirv_track17(&v, 3, dir);
    TEST_ASSERT_EQUAL_HEX8(0xFF, dir[0]);                 // empty: DIR stops at once
    for (int i = 0; i < 68; i++) {
        char name[16];
        snprintf(name, sizeof name, "F%d", i);
        TEST_ASSERT_EQUAL_INT(DIRV_ADDED, dirv_add(&v, name, 1));
    }
    dirv_track17(&v, 11, dir);
    TEST_ASSERT_EQUAL_HEX8('F', dir[3 * 32]);             // the 68th
    TEST_ASSERT_EQUAL_HEX8(0xFF, dir[4 * 32]);            // then the end
    // Every file takes a granule, so granules run out before entries do.
    TEST_ASSERT_EQUAL_INT(DIRV_NO_ROOM, dirv_add(&v, "F68", 1));
}

static void test_names(void) {
    dirv_clear(&v);
    TEST_ASSERT_EQUAL_INT(DIRV_NOT_83, dirv_add(&v, ".gitignore", 5));
    TEST_ASSERT_EQUAL_INT(DIRV_NOT_83, dirv_add(&v, "CHANGELOG.md", 5));
    TEST_ASSERT_EQUAL_INT(DIRV_ADDED, dirv_add(&v, "README.md", 300));
    dirv_set_type(&v.f[0], DECB_T_DATA, DECB_ASCII);
    uint8_t dir[256];
    dirv_track17(&v, 3, dir);
    static const uint8_t want[16] = { 'R','E','A','D','M','E',' ',' ','M','D',' ', 1, 0xFF, 0, 0, 44 };
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, dir, 16);
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_sizes_round_trip);
    RUN_TEST(test_whole_disk_file);
    RUN_TEST(test_a_later_small_file_still_fits);
    RUN_TEST(test_entry_limit_and_end_mark);
    RUN_TEST(test_names);
    return UNITY_END();
}
