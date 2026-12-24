/* The game's files as ordinary files: assets/ (made once from the player's ROM) and mods/NAME/, folders with changed ones, which are laid
 * over it in the order of umihara.mods. All of it is read at every start; there is nothing to pack. docs/assets.md */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"
#include "assets.h"
#include "assets_files.h"

Mod mods[MODS_MOST];
int mod_count;

static void found(const char *name) {
    for (int i = 0; i < mod_count; i++) if (!strcmp(mods[i].name, name)) { mods[i].there = true; return; }
    if (mod_count == MODS_MOST || strlen(name) >= sizeof mods[0].name || *name == '.') return;
    snprintf(mods[mod_count].name, sizeof mods[0].name, "%s", name);
    mods[mod_count].there = mods[mod_count].on = true;            /* put there to be used */
    mod_count++;
}
void mods_look(void) {
    size_t size;
    mod_count = 0;
    char *text = player_read(player_path("umihara.mods"), 1 << 16, &size);
    for (char *at = text; at && *at && mod_count < MODS_MOST; ) {
        size_t n = strcspn(at, "\r\n");
        Mod *m = &mods[mod_count];
        if (n > 2 && n - 2 < sizeof m->name && (*at == '+' || *at == '-') && at[1] == ' ') {
            snprintf(m->name, sizeof m->name, "%.*s", (int)n - 2, at + 2);
            m->on = *at == '+';
            m->there = false;
            mod_count++;
        }
        at += n;
        at += strspn(at, "\r\n");
    }
    free(text);
    files_folders(player_path("mods/"), found);
    int kept = 0;
    for (int i = 0; i < mod_count; i++) if (mods[i].there) mods[kept++] = mods[i];
    mod_count = kept;
}
void mods_write(void) {
    static char text[MODS_MOST * 130];
    size_t n = 0;
    *text = 0;
    for (int i = 0; i < mod_count; i++) n += snprintf(text + n, sizeof text - n, "%c %s\n", mods[i].on ? '+' : '-', mods[i].name);
    if (mod_count || file_exists(player_path("umihara.mods"))) player_write(player_path("umihara.mods"), text, n);
}

static const char *assets_folder(void) {              /* NULL: none. Beside the program is enough, for a copy that cannot be written to */
    static char path[1200];
    const char *const base[2] = { player_folder, program_folder };
    for (int i = 0; i < 2; i++) {
        snprintf(path, sizeof path, "%sassets/fixed.json", base[i]);
        if (!file_exists(path)) continue;
        path[strlen(path) - strlen("/fixed.json")] = 0;
        return path;
    }
    return NULL;
}
bool assets_there(void) { return assets_folder(); }

static bool read_with(const char *folder, int wanted, char *err, size_t n) {     /* the first `wanted` of the mods, those that are on */
    static char path[MODS_MOST][1200];
    const char *list[MODS_MOST];
    int count = 0;
    for (int i = 0; i < wanted; i++)
        if (mods[i].on) { snprintf(path[count], sizeof path[0], "%.1023smods/%.119s", player_folder, mods[i].name); list[count] = path[count]; count++; }
    return assets_load_folder(folder, list, count, err, n);
}
bool assets_read(char *err, size_t n) {
    char why[1200] = "";
    const char *folder = assets_folder();
    if (!folder) return fail(err, n, "The folder \"assets\" is not there.");
    mods_look();
    if (read_with(folder, mod_count, why, sizeof why)) return true;
    if (!read_with(folder, 0, err, n)) return false;  /* not the mods' fault */
    for (int i = 0; i < mod_count; i++) {             /* a mod with a mistake is switched off, the others stay */
        if (!mods[i].on || read_with(folder, i + 1, why, sizeof why)) continue;
        mods[i].on = false;
        say_next("");
        say("The mod \"%s\" is switched off: %s", mods[i].name, why);
        mods_write();
    }
    return read_with(folder, mod_count, err, n);
}

/* What is in rom[] as ordinary files. They appear all at once: an interrupted attempt leaves only assets.new. */
bool assets_unpack(char *err, size_t n) {
    char to[1200], fresh[1200], old[1200];
    snprintf(to, sizeof to, "%s", player_path("assets"));
    snprintf(fresh, sizeof fresh, "%s", player_path("assets.new"));
    if (!assets_export(fresh, err, n)) return false;
    for (int i = 1; file_time(to); i++) {             /* one that did not work is put aside: there may be work in it */
        snprintf(old, sizeof old, "%.1150s.old%d", to, i);
        if (!file_time(old)) file_rename(to, old);
        if (i > 99) return fail(err, n, "The folder %s cannot be replaced.", to);
    }
    folder_create(player_path("mods"));
    return file_rename(fresh, to) || fail(err, n, "The folder %s cannot be made.", to);
}
