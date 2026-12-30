// folder_command.h: MKDIR and RMDIR (PIZERO-366). Pure logic, host-tested with
// the real ROMs in test/test_coco3_boot; the card is behind struct folder_env.
// How a command runs: src/text_command.h.
//
//   MKDIR"GAMES"      a new folder where you are; also a path
//   RMDIR"GAMES"      remove it, only if there is nothing at all in it
//
// RMDIR never removes a file. When a folder is not empty it says what is in
// there, counting what DIR does not show, such as a Mac's .DS_Store.

#ifndef FOLDER_COMMAND_H
#define FOLDER_COMMAND_H

#include "decb_steps.h"
#include "text_command.h"

struct folder_holds { unsigned files, folders, hidden; char name[32]; };    // name: of one hidden thing

struct folder_env {
    const struct decbs_card *card;
    bool (*is_disk)(unsigned drive);
    int (*make)(const char *path);                  // 0, or twice a BASIC error
    int (*remove)(const char *path);                // the same; must refuse one that is not empty
    bool (*holds)(const char *path, struct folder_holds *h);
};

// Something to say at the prompt; in a program, an error it can stop on.
static inline int folder_say(struct basic_ctx *c, int error) { return txtc_typed(c) ? 0 : error; }

static inline int folder_path(const struct folder_env *e, struct basic_ctx *c, const char *arg, char *path, size_t n, char *reply, size_t rn, bool *said) {
    char name[256];
    unsigned d = c->peek(DECB_DEFDRV) & 3;
    *said = false;
    if (!arg) return BASIC_E_SN;
    snprintf(name, sizeof name, "%s", arg);
    if (!fnm_drive(name, &d)) return BASIC_E_DN;
    size_t l = strlen(name);
    while (l > 1 && name[l - 1] == '/') name[--l] = '\0';
    if (!l || strpbrk(name, "*?<>|\"\\:")) return DECBS_E_FN;
    const char *here = e->card->folder(d);
    if (name[0] != '/') {
        if (!here && !e->is_disk(d)) return BASIC_E_IO;
        if (!here) {
            snprintf(reply, rn, "A DISK HAS NO FOLDERS IN IT.\rTO LEAVE THE DISK: CD\"..\"\r");
            *said = true;
            return folder_say(c, DECBS_E_FN);
        }
        if (e->card->locked(d)) return DECBS_E_WP;
    }
    return brw_go(here ? here : BRW_ROOT, name, path, n) ? 0 : BASIC_E_NE;
}

static inline int mkdir_run(const struct folder_env *e, struct basic_ctx *c, const char *arg, char *reply, size_t n) {
    char path[BRW_PATH_MAX], up[BRW_PATH_MAX];
    bool said;
    int r = folder_path(e, c, arg, path, sizeof path, reply, n, &said);
    if (r || said) return r;
    if (brw_is_root(path) || e->card->names.is_folder(path) || e->card->names.is_file(path)) return 0x42;   // ?AE
    const char *leaf = strrchr(path, '/') + 1;
    if (leaf[0] == '.' || leaf[strlen(leaf) - 1] == '.') return DECBS_E_FN;
    strcpy(up, path);
    brw_up(up);
    if (!brw_is_root(up) && !e->card->names.is_folder(up)) return BASIC_E_NE;
    return e->make(path);
}

static inline int rmdir_run(const struct folder_env *e, struct basic_ctx *c, const char *arg, char *reply, size_t n) {
    char path[BRW_PATH_MAX];
    bool said;
    int r = folder_path(e, c, arg, path, sizeof path, reply, n, &said);
    if (r || said) return r;
    if (brw_is_root(path)) return BASIC_E_AO;
    if (!e->card->names.is_folder(path)) return BASIC_E_NE;
    struct folder_holds h;
    memset(&h, 0, sizeof h);
    if (!e->holds(path, &h)) return BASIC_E_IO;
    if (!h.files && !h.folders && !h.hidden) return e->remove(path);
    int k = snprintf(reply, n, "NOT EMPTY:\r");
    if (h.files) k += snprintf(reply + k, n - (size_t)k, "%u FILE%s\r", h.files, h.files == 1 ? "" : "S");
    if (h.folders) k += snprintf(reply + k, n - (size_t)k, "%u FOLDER%s\r", h.folders, h.folders == 1 ? "" : "S");
    if (h.hidden) snprintf(reply + k, n - (size_t)k, "%u HIDDEN, SUCH AS\r%s\r", h.hidden, h.name);
    for (; *reply; reply++) *reply = decb_upper(*reply);
    return folder_say(c, BASIC_E_AO);
}

#endif  // FOLDER_COMMAND_H
