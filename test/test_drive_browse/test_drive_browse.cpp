// PIZERO-293: host tests for drive_browse.h, the drive browser's card paths.
//
//   pio test -e native -f test_drive_browse

#include <unity.h>
#include "../../src/drive_browse.h"

void setUp(void) {}
void tearDown(void) {}

static char b[BRW_PATH_MAX];

static void norm(const char *in, const char *want) {
    TEST_ASSERT_TRUE(brw_norm(in, b, sizeof b));
    TEST_ASSERT_EQUAL_STRING(want, b);
}

static void test_norm(void) {
    norm("0:/coco/dsk", "0:/coco/dsk");
    norm("/coco/", "0:/coco");              // as typed into drives.txt
    norm("coco//", "0:/coco");
    norm("0:", "0:/");
    norm("/", "0:/");
    char small[8];
    TEST_ASSERT_FALSE(brw_norm("0:/coco/dsk", small, sizeof small));
}

static void test_up_and_join(void) {
    strcpy(b, "0:/coco/dsk");
    TEST_ASSERT_TRUE(brw_up(b));  TEST_ASSERT_EQUAL_STRING("0:/coco", b);
    TEST_ASSERT_TRUE(brw_up(b));  TEST_ASSERT_EQUAL_STRING("0:/", b);
    TEST_ASSERT_FALSE(brw_up(b)); TEST_ASSERT_EQUAL_STRING("0:/", b);
    char o[BRW_PATH_MAX];
    TEST_ASSERT_TRUE(brw_join("0:/", "coco", o, sizeof o));
    TEST_ASSERT_EQUAL_STRING("0:/coco", o);
    TEST_ASSERT_TRUE(brw_join("0:/coco", "A.DSK", o, sizeof o));
    TEST_ASSERT_EQUAL_STRING("0:/coco/A.DSK", o);
    TEST_ASSERT_FALSE(brw_join("0:/coco", "A.DSK", o, 13));
    TEST_ASSERT_EQUAL_STRING("A.DSK", brw_leaf("0:/coco/A.DSK"));
}

static void test_fit_keeps_the_end(void) {
    char o[33];
    brw_fit("0:/coco/dsk", o, 19);
    TEST_ASSERT_EQUAL_STRING("/coco/dsk", o);
    brw_fit("0:/coco/games/adventure/part2", o, 19);
    TEST_ASSERT_EQUAL_INT(19, strlen(o));
    TEST_ASSERT_EQUAL_STRING("part2", o + 14);
    TEST_ASSERT_EQUAL_INT(0, strncmp(o, "...", 3));
}

static void go(const char *here, const char *arg, const char *want) {
    char out[BRW_PATH_MAX];
    TEST_ASSERT_TRUE(brw_go(here, arg, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING(want, out);
}
static void test_go(void) {                      // PIZERO-365: CD
    go("0:/coco", "GAMES", "0:/coco/GAMES");
    go("0:/coco", "GAMES/ARCADE/", "0:/coco/GAMES/ARCADE");
    go("0:/coco/dsk", "..", "0:/coco");
    go("0:/coco", "..", "0:/");
    go("0:/", "..", "0:/");
    go("0:/", "coco", "0:/coco");
    go("0:/coco/dsk", "../bin", "0:/coco/bin");
    go("0:/coco/dsk", "../../..", "0:/");
    go("0:/coco/dsk", "/", "0:/");
    go("0:/coco/dsk", "/x//./y", "0:/x/y");
    go("0:/coco/dsk/BACH.DSK", "..", "0:/coco/dsk");
    go(NULL, "coco", "0:/coco");
    go("0:/coco", ".hidden", "0:/coco/.hidden");
    char out[12];
    TEST_ASSERT_TRUE(brw_go("0:/coco", "ABC", out, sizeof out));       // 11 and its NUL
    TEST_ASSERT_FALSE(brw_go("0:/coco", "ABCD", out, sizeof out));
}

// PIZERO-383: what a locked folder covers.
static void test_inside(void) {
    TEST_ASSERT_TRUE(brw_inside("0:/coco", "0:/coco"));
    TEST_ASSERT_TRUE(brw_inside("0:/coco", "0:/COCO/bin/X.BIN"));
    TEST_ASSERT_FALSE(brw_inside("0:/coco", "0:/coconut/X.BIN"));
    TEST_ASSERT_FALSE(brw_inside("0:/coco/bin", "0:/coco"));
    TEST_ASSERT_FALSE(brw_inside("0:/coco/BACH.DSK", "0:/coco/BACH.DSK2"));
    TEST_ASSERT_TRUE(brw_inside("0:/", "0:/coco/X"));
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_norm);
    RUN_TEST(test_up_and_join);
    RUN_TEST(test_fit_keeps_the_end);
    RUN_TEST(test_go);
    RUN_TEST(test_inside);
    return UNITY_END();
}
