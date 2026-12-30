// PIZERO-364: which file a typed name means (src/file_names.h).
#include <unity.h>
#include <strings.h>
#include "../../src/dir_command.h"
#include "../../src/file_names.h"

void setUp(void) {}
void tearDown(void) {}

static const char *const k_card[] = { "0:/coco/ZAXXON.BAS", "0:/coco/ZAXXON.BIN", "0:/coco/Zaxxon Remix.BAS", "0:/coco/LICENSE",
    "0:/coco/V1.2.BAS", "0:/coco/GAME.BAS", "0:/coco/GAMES/ZAX.BAS", "0:/coco/GAMES/BIN", "0:/coco/NOTES", "0:/coco/NOTES.BAS",
    "0:/coco/ZOO.BIN", "0:/TOP.BIN" };
static bool is_file(const char *p) { for (auto f : k_card) if (!strcasecmp(f, p)) return true; return false; }
static bool first(const char *folder, const char *pat, const char *ext, char *name, size_t n) {
    name[0] = 0;
    char dir[96];
    for (auto f : k_card) {
        snprintf(dir, sizeof dir, "%s", f);
        brw_up(dir);
        if (strcasecmp(dir, folder) || !fnm_matches(pat, brw_leaf(f), ext)) continue;
        if (fnm_better(brw_leaf(f), name, ext)) snprintf(name, n, "%s", brw_leaf(f));
    }
    return name[0] != 0;
}
static bool is_folder(const char *p) { return !strcasecmp(p, "0:/coco") || !strcasecmp(p, "0:/coco/GAMES"); }
static const struct fnm_card k = { is_file, is_folder, first };

static void find(const char *name, const char *ext, const char *want) {
    char path[BRW_PATH_MAX] = "";
    bool ok = fnm_find(&k, "0:/coco", name, ext, path, sizeof path);
    TEST_ASSERT_EQUAL_MESSAGE(want != NULL, ok, name);
    if (want) TEST_ASSERT_EQUAL_INT_MESSAGE(0, strcasecmp(want, path), path);
}

static void test_find(void) {
    find("ZAXXON", "BAS", "0:/coco/ZAXXON.BAS");
    find("zaxxon", "BIN", "0:/coco/ZAXXON.BIN");
    find("ZAXXON.BIN", "BAS", "0:/coco/ZAXXON.BIN");
    find("ZAXXON REMIX", "BAS", "0:/coco/Zaxxon Remix.BAS");
    find("LICENSE", "DAT", "0:/coco/LICENSE");
    find("LICENSE.", "DAT", "0:/coco/LICENSE");
    find("NOTES", "BAS", "0:/coco/NOTES.BAS");
    find("NOTES.", "BAS", "0:/coco/NOTES");
    find("V1.2", "BAS", "0:/coco/V1.2.BAS");
    find("GAMES/ZAX", "BAS", "0:/coco/GAMES/ZAX.BAS");
    find("/TOP", "BIN", "0:/TOP.BIN");
    find("../TOP.BIN", "BAS", "0:/TOP.BIN");
    find("GAME/BAS", "BAS", "0:/coco/GAME.BAS");            // Disk BASIC's other dot
    find("GAMES/BIN", "BAS", "0:/coco/GAMES/BIN");          // but a path first
    find("GAME/BASIC", "BAS", NULL);
    find("NOPE", "BAS", NULL);
    find("", "BAS", NULL);
    find("GAMES/", "BAS", NULL);
    find("GAMES", "BAS", NULL);                             // a folder is not a file
    find("/", "BAS", NULL);
}
static void test_wildcards(void) {
    find("ZAX*", "BAS", "0:/coco/Zaxxon Remix.BAS");        // a space sorts before a dot
    find("ZAX*", "BIN", "0:/coco/ZAXXON.BIN");
    find("ZO*", "BAS", "0:/coco/ZOO.BIN");                  // none is .BAS: any
    find("ZAXXO?", "BAS", "0:/coco/ZAXXON.BAS");
    find("GAMES/Z*", "BAS", "0:/coco/GAMES/ZAX.BAS");
    find("Q*", "BAS", NULL);
}
static void fresh(const char *name, const char *want) {
    char path[BRW_PATH_MAX] = "";
    bool ok = fnm_new(&k, "0:/coco", name, "TXT", path, sizeof path);
    TEST_ASSERT_EQUAL_MESSAGE(want != NULL, ok, name);
    if (want) TEST_ASSERT_EQUAL_STRING(want, path);
}
static void test_new(void) {                                // PIZERO-378
    fresh("NOTES", "0:/coco/NOTES.TXT");
    fresh("My notes.md", "0:/coco/My notes.md");
    fresh("LICENSE.", "0:/coco/LICENSE");
    fresh("GAMES/HINTS", "0:/coco/GAMES/HINTS.TXT");
    fresh("/TOP", "0:/TOP.TXT");
    fresh("NOPE/HINTS", NULL);                              // no such folder
    fresh("STORY/TXT", "0:/coco/STORY.TXT");
    fresh("GAMES", "0:/coco/GAMES.TXT");
    fresh("GAMES.", NULL);                                  // that is a folder
    fresh("A*", NULL);
    fresh("A|B", NULL);
    fresh(".HID", NULL);
    fresh("", NULL);
    fresh("/", NULL);
}
static void drive(const char *in, bool ok, unsigned d, const char *out) {
    char s[32]; unsigned n = 9;
    strcpy(s, in);
    TEST_ASSERT_EQUAL_MESSAGE(ok, fnm_drive(s, &n), in);
    if (ok) { TEST_ASSERT_EQUAL_UINT(d, n); TEST_ASSERT_EQUAL_STRING(out, s); }
}
static void test_drive(void) {
    drive("GAME", true, 9, "GAME");
    drive("1:GAME", true, 1, "GAME");
    drive("GAME.BAS:3", true, 3, "GAME.BAS");
    drive("GAME:4", false, 0, "");
    drive("A:B", false, 0, "");
    drive("2:", true, 2, "");
}
static void stand(const char *name, const char *want) {
    char o[12] = "";
    fnm_stand_in(name, "BAS", o);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(want, o, name);
}
static void test_stand_in(void) {
    stand("hello", "HELLO   BAS");
    stand("GAME/BIN", "GAME    BIN");
    stand("LICENSE.", "LICENSE    ");
    stand("ZAXXON REMIX", "\1\1\1\1\1\1\1\1BAS");
    stand("GAMES/ZAXXON", "\1\1\1\1\1\1\1\1BAS");
    stand("A.B.C", "\1\1\1\1\1\1\1\1BAS");
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_find);
    RUN_TEST(test_wildcards);
    RUN_TEST(test_new);
    RUN_TEST(test_drive);
    RUN_TEST(test_stand_in);
    return UNITY_END();
}
