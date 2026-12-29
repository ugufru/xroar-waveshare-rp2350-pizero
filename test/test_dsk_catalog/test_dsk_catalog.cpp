// PIZERO-81a: host tests for the disk-image catalogue behind the F12 overlay.
//
// The list is the whole interface for choosing a disk, so a file that is
// silently missing, listed twice, or listed under a path that cannot be
// opened again is a real bug, not a cosmetic one.
//
//   pio test -e native

#include <unity.h>

#include <cstring>
#include <string>

#include "../../src/dsk_catalog.h"

void setUp(void) {}
void tearDown(void) {}

static struct dsk_catalog cat;

static void test_only_dsk_files_count(void) {
    TEST_ASSERT_TRUE(dsk_cat_is_image("GAME.DSK", false));
    TEST_ASSERT_TRUE(dsk_cat_is_image("game.dsk", false));
    TEST_ASSERT_TRUE(dsk_cat_is_image("Mixed.Dsk", false));
    TEST_ASSERT_TRUE(dsk_cat_is_image("GAME.DMK", false));   // PIZERO-320
    TEST_ASSERT_TRUE(dsk_cat_is_image("game.dmk", false));
    TEST_ASSERT_FALSE(dsk_cat_is_image("GAME.BIN", false));
    TEST_ASSERT_FALSE(dsk_cat_is_image("GAME.DSK.TXT", false));
    TEST_ASSERT_FALSE(dsk_cat_is_image("DSK", false));
    TEST_ASSERT_FALSE(dsk_cat_is_image("", false));
}

static void test_directories_and_dotfiles_are_skipped(void) {
    TEST_ASSERT_FALSE(dsk_cat_is_image("FOLDER.DSK", true));
    // macOS writes an AppleDouble "._" twin next to every file it touches,
    // and it ends in .dsk. Listing it offers a disk that is not a disk.
    TEST_ASSERT_FALSE(dsk_cat_is_image("._GAME.DSK", false));
    TEST_ASSERT_FALSE(dsk_cat_is_image(".DSK", false));
}

static void test_list_is_sorted_case_insensitively(void) {
    dsk_cat_clear(&cat, CAT_DSK);
    dsk_cat_add(&cat, "zaxxon.dsk", false, DSK_DIR_DSK);
    dsk_cat_add(&cat, "Arcade.DSK", false, DSK_DIR_DSK);
    dsk_cat_add(&cat, "MEGABUG.DSK", false, DSK_DIR_DSK);
    dsk_cat_sort(&cat);
    TEST_ASSERT_EQUAL_INT(3, cat.n);
    TEST_ASSERT_EQUAL_STRING("Arcade.DSK", cat.e[0].name);
    TEST_ASSERT_EQUAL_STRING("MEGABUG.DSK", cat.e[1].name);
    TEST_ASSERT_EQUAL_STRING("zaxxon.dsk", cat.e[2].name);
}

static void test_a_name_in_both_folders_is_listed_once_from_dsk(void) {
    dsk_cat_clear(&cat, CAT_DSK);
    dsk_cat_add(&cat, "GAME.DSK", false, DSK_DIR_DSK);
    TEST_ASSERT_FALSE(dsk_cat_add(&cat, "game.dsk", false, DSK_DIR_ROOT));
    TEST_ASSERT_EQUAL_INT(1, cat.n);
    TEST_ASSERT_EQUAL_UINT8(DSK_DIR_DSK, cat.e[0].dir);
}

static void test_long_names_are_counted_not_truncated(void) {
    dsk_cat_clear(&cat, CAT_DSK);
    std::string longname(DSK_NAME_MAX - 4, 'A');   // + ".DSK" = DSK_NAME_MAX
    longname += ".DSK";
    TEST_ASSERT_FALSE(dsk_cat_add(&cat, longname.c_str(), false, DSK_DIR_DSK));
    TEST_ASSERT_EQUAL_INT(0, cat.n);
    TEST_ASSERT_EQUAL_INT(1, cat.skipped_long);

    std::string fits(DSK_NAME_MAX - 5, 'B');       // one shorter: fits exactly
    fits += ".DSK";
    TEST_ASSERT_TRUE(dsk_cat_add(&cat, fits.c_str(), false, DSK_DIR_DSK));
    TEST_ASSERT_EQUAL_STRING(fits.c_str(), cat.e[0].name);
}

static void test_the_cap_counts_what_it_drops(void) {
    dsk_cat_clear(&cat, CAT_DSK);
    char name[16];
    for (int i = 0; i < DSK_CAT_MAX + 5; i++) {
        snprintf(name, sizeof name, "D%03d.DSK", i);
        dsk_cat_add(&cat, name, false, DSK_DIR_DSK);
    }
    TEST_ASSERT_EQUAL_INT(DSK_CAT_MAX, cat.n);
    TEST_ASSERT_EQUAL_INT(5, cat.skipped_full);
}

// PIZERO-312: a mounted disk is listed even on a card with more images than
// the list holds, because it is added before the scan.
static void test_a_mounted_disk_survives_the_cap(void) {
    dsk_cat_clear(&cat, CAT_DSK);
    TEST_ASSERT_TRUE(dsk_cat_add_path(&cat, "0:/coco/dsk/TESTTEXT.DSK"));
    TEST_ASSERT_TRUE(dsk_cat_add_path(&cat, "0:/coco/ROOTDISK.DSK"));
    TEST_ASSERT_FALSE(dsk_cat_add_path(&cat, "0:/elsewhere/X.DSK"));      // not listable
    TEST_ASSERT_FALSE(dsk_cat_add_path(&cat, "0:/coco/dsk/sub/X.DSK"));
    char name[16];
    for (int i = 0; i < DSK_CAT_MAX + 10; i++) {
        snprintf(name, sizeof name, "D%03d.DSK", i);
        dsk_cat_add(&cat, name, false, DSK_DIR_DSK);
    }
    dsk_cat_add(&cat, "TESTTEXT.DSK", false, DSK_DIR_DSK);               // the scan meets it again
    dsk_cat_sort(&cat);
    TEST_ASSERT_EQUAL_INT(DSK_CAT_MAX, cat.n);
    TEST_ASSERT_TRUE(dsk_cat_find_path(&cat, "0:/coco/dsk/testtext.dsk") >= 0);
    TEST_ASSERT_TRUE(dsk_cat_find_path(&cat, "0:/coco/ROOTDISK.DSK") >= 0);
}

static void test_paths_round_trip(void) {
    dsk_cat_clear(&cat, CAT_DSK);
    dsk_cat_add(&cat, "IN_DSK.DSK", false, DSK_DIR_DSK);
    dsk_cat_add(&cat, "IN_ROOT.DSK", false, DSK_DIR_ROOT);
    char p[96];
    TEST_ASSERT_TRUE(dsk_cat_path(&cat, 0, p, sizeof p));
    TEST_ASSERT_EQUAL_STRING("0:/coco/dsk/IN_DSK.DSK", p);
    TEST_ASSERT_TRUE(dsk_cat_path(&cat, 1, p, sizeof p));
    TEST_ASSERT_EQUAL_STRING("0:/coco/IN_ROOT.DSK", p);
    // The overlay finds the row for whatever autorun.txt mounted at boot,
    // whose path may differ in case from the directory listing.
    TEST_ASSERT_EQUAL_INT(1, dsk_cat_find_path(&cat, "0:/coco/in_root.dsk"));
    TEST_ASSERT_EQUAL_INT(-1, dsk_cat_find_path(&cat, "0:/coco/dsk/IN_ROOT.DSK"));
    TEST_ASSERT_FALSE(dsk_cat_path(&cat, 2, p, sizeof p));
    TEST_ASSERT_FALSE(dsk_cat_path(&cat, 0, p, 8));        // does not fit
}

static void test_display_name_drops_the_extension_and_clips(void) {
    char out[32];
    dsk_cat_display_name("GAMES.DSK", out, 27);
    TEST_ASSERT_EQUAL_STRING("GAMES", out);
    dsk_cat_display_name("mixed.Dsk", out, 27);
    TEST_ASSERT_EQUAL_STRING("mixed", out);
    dsk_cat_display_name("A_VERY_LONG_DISK_IMAGE_NAME_INDEED.DSK", out, 10);
    TEST_ASSERT_EQUAL_STRING("A_VERY_LON", out);
    dsk_cat_display_name("NOEXT", out, 27);
    TEST_ASSERT_EQUAL_STRING("NOEXT", out);
}

static void test_bin_and_cart_lists(void) {
    TEST_ASSERT_TRUE(cat_accepts(CAT_BIN, "GAME.BIN", false));
    TEST_ASSERT_FALSE(cat_accepts(CAT_BIN, "GAME.DSK", false));
    // Cartridges are .ccc. The .rom files beside them are the machine's own
    // ROMs (bas12, extbas11, disk11) and are never listed.
    TEST_ASSERT_TRUE(cat_accepts(CAT_CART, "POLARIS.CCC", false));
    TEST_ASSERT_TRUE(cat_accepts(CAT_CART, "pooyan.ccc", false));
    TEST_ASSERT_FALSE(cat_accepts(CAT_CART, "disk11.rom", false));
    TEST_ASSERT_FALSE(cat_accepts(CAT_CART, "bas12.rom", false));
    TEST_ASSERT_FALSE(cat_accepts(CAT_CART, "._POLARIS.CCC", false));

    char p[96];
    dsk_cat_clear(&cat, CAT_BIN);
    dsk_cat_add(&cat, "ORBIT.BIN", false, DSK_DIR_DSK);
    dsk_cat_add(&cat, "OTHER.BIN", false, DSK_DIR_ROOT);
    TEST_ASSERT_TRUE(dsk_cat_path(&cat, 0, p, sizeof p));
    TEST_ASSERT_EQUAL_STRING("0:/coco/bin/ORBIT.BIN", p);
    TEST_ASSERT_TRUE(dsk_cat_path(&cat, 1, p, sizeof p));
    TEST_ASSERT_EQUAL_STRING("0:/coco/OTHER.BIN", p);
    dsk_cat_clear(&cat, CAT_CART);
    TEST_ASSERT_FALSE(dsk_cat_add(&cat, "GAME.DSK", false, DSK_DIR_DSK));  // wrong kind
    dsk_cat_add(&cat, "POLARIS.CCC", false, DSK_DIR_DSK);
    TEST_ASSERT_TRUE(dsk_cat_path(&cat, 0, p, sizeof p));
    TEST_ASSERT_EQUAL_STRING("0:/coco/cart/POLARIS.CCC", p);
    char name[32];
    dsk_cat_display_name("POOYAN.CCC", name, 27);
    TEST_ASSERT_EQUAL_STRING("POOYAN", name);
}

static void test_cartridge_sizes(void) {
    // The window is $C000-$FEFF; 2, 4, 8 and 16 KB carts map, repeating.
    TEST_ASSERT_TRUE(cat_cart_size_ok(2048, 16384));
    TEST_ASSERT_TRUE(cat_cart_size_ok(4096, 16384));
    TEST_ASSERT_TRUE(cat_cart_size_ok(8192, 16384));
    TEST_ASSERT_TRUE(cat_cart_size_ok(16384, 16384));
    TEST_ASSERT_FALSE(cat_cart_size_ok(16384, 8192));    // the 8 KB builds
    TEST_ASSERT_FALSE(cat_cart_size_ok(32768, 32768));   // bank-switched: not mapped
    TEST_ASSERT_FALSE(cat_cart_size_ok(8000, 16384));    // not a power of two
    TEST_ASSERT_FALSE(cat_cart_size_ok(0, 16384));
}

// PIZERO-296: the FILES list.
static void test_text_list_skips_by_name(void) {
    TEST_ASSERT_TRUE(text_cat_skip("", "settings.txt"));          // listed first, always
    TEST_ASSERT_TRUE(text_cat_skip("", "AUTORUN.TXT"));
    TEST_ASSERT_TRUE(text_cat_skip("", "drives.txt"));            // the board rewrites it
    TEST_ASSERT_FALSE(text_cat_skip("dsk", "settings.txt"));      // only /coco's own
    TEST_ASSERT_TRUE(text_cat_skip("", ".gitignore"));
    TEST_ASSERT_TRUE(text_cat_skip("dsk", "ORBIT.DSK"));
    TEST_ASSERT_TRUE(text_cat_skip("", "README.md.tmp"));
    TEST_ASSERT_TRUE(text_cat_skip("bin", "game.BIN"));
    TEST_ASSERT_FALSE(text_cat_skip("", "README.md"));
    TEST_ASSERT_FALSE(text_cat_skip("", "LICENSE"));
    TEST_ASSERT_FALSE(text_cat_skip("dsk", "ORBIT.TXT"));
    TEST_ASSERT_TRUE(text_cat_skip_dir("roms"));
    TEST_ASSERT_TRUE(text_cat_skip_dir("screendumps"));
    TEST_ASSERT_TRUE(text_cat_skip_dir(".git"));
    TEST_ASSERT_FALSE(text_cat_skip_dir("dsk"));
}

static void test_text_list_paths_order_and_leaf(void) {
    dsk_cat_clear(&cat, CAT_TEXT);
    TEST_ASSERT_TRUE(text_cat_add(&cat, "dsk", "ORBIT.TXT"));
    TEST_ASSERT_TRUE(text_cat_add(&cat, "", "README.md"));
    TEST_ASSERT_TRUE(text_cat_add(&cat, "", "LICENSE"));
    TEST_ASSERT_TRUE(text_cat_add(&cat, "bin", "ARCADE.TXT"));
    TEST_ASSERT_FALSE(text_cat_add(&cat, "", "readme.md"));       // the same name twice
    dsk_cat_sort(&cat);
    TEST_ASSERT_EQUAL_INT(4, cat.n);
    TEST_ASSERT_EQUAL_STRING("LICENSE", cat.e[0].name);           // /coco's own first
    TEST_ASSERT_EQUAL_STRING("README.md", cat.e[1].name);
    TEST_ASSERT_EQUAL_STRING("bin/ARCADE.TXT", cat.e[2].name);
    TEST_ASSERT_EQUAL_STRING("dsk/ORBIT.TXT", cat.e[3].name);
    char path[DSK_NAME_MAX + 16];
    TEST_ASSERT_TRUE(dsk_cat_path(&cat, 3, path, sizeof path));
    TEST_ASSERT_EQUAL_STRING("0:/coco/dsk/ORBIT.TXT", path);
    TEST_ASSERT_EQUAL_STRING("ORBIT.TXT", text_cat_leaf(cat.e[3].name));
    TEST_ASSERT_EQUAL_STRING("LICENSE", text_cat_leaf(cat.e[0].name));
    // A path too long to store is counted, not cut short.
    char longleaf[80];
    memset(longleaf, 'x', sizeof longleaf - 1); longleaf[sizeof longleaf - 1] = '\0';
    TEST_ASSERT_FALSE(text_cat_add(&cat, "dsk", longleaf));
    TEST_ASSERT_EQUAL_INT(1, cat.skipped_long);
}

// PIZERO-293: the drive browser's list: folders, then disk images.
static void test_browse_list(void) {
    static struct dsk_catalog c;
    dsk_cat_clear(&c, CAT_DSK);
    TEST_ASSERT_TRUE(dsk_cat_add_browse(&c, "zork.dsk", false));
    TEST_ASSERT_TRUE(dsk_cat_add_browse(&c, "roms", true));
    TEST_ASSERT_TRUE(dsk_cat_add_browse(&c, "ANTS.DMK", false));
    TEST_ASSERT_TRUE(dsk_cat_add_browse(&c, "Basic", true));
    TEST_ASSERT_FALSE(dsk_cat_add_browse(&c, "settings.txt", false));
    TEST_ASSERT_FALSE(dsk_cat_add_browse(&c, ".Trashes", true));
    TEST_ASSERT_FALSE(dsk_cat_add_browse(&c, "ZORK.DSK", false));       // added already
    dsk_cat_sort(&c);
    static const char *const want[] = { "Basic", "roms", "ANTS.DMK", "zork.dsk" };
    TEST_ASSERT_EQUAL_INT(4, c.n);
    for (int i = 0; i < 4; i++) TEST_ASSERT_EQUAL_STRING(want[i], c.e[i].name);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_text_list_skips_by_name);
    RUN_TEST(test_text_list_paths_order_and_leaf);
    RUN_TEST(test_browse_list);
    RUN_TEST(test_only_dsk_files_count);
    RUN_TEST(test_directories_and_dotfiles_are_skipped);
    RUN_TEST(test_list_is_sorted_case_insensitively);
    RUN_TEST(test_a_name_in_both_folders_is_listed_once_from_dsk);
    RUN_TEST(test_long_names_are_counted_not_truncated);
    RUN_TEST(test_the_cap_counts_what_it_drops);
    RUN_TEST(test_a_mounted_disk_survives_the_cap);
    RUN_TEST(test_paths_round_trip);
    RUN_TEST(test_display_name_drops_the_extension_and_clips);
    RUN_TEST(test_bin_and_cart_lists);
    RUN_TEST(test_cartridge_sizes);
    return UNITY_END();
}
