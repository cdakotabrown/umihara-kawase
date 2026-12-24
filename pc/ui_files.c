/* Files of the player: where they live, the "open file" dialog, screenshots. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#include <commdlg.h>
#define getcwd _getcwd
#else
#include <dirent.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#include "ui.h"
#include "assets_files.h"

char program_folder[1024], player_folder[1024];

/* ---- single files; the rest is in assets_files.c ---- */
char *player_read(const char *path, size_t limit, size_t *size) {
    char why[1400];
    Bytes b;
    *size = 0;
    if (!file_read(path, limit, &b, why, sizeof why)) return NULL;
    *size = b.size;
    bytes_u8(&b, 0);
    return (char *)b.data;
}
bool player_write(const char *path, const void *data, size_t size) {
    char why[1400];
    Bytes b = { 0 };
    bytes_add(&b, data, size);
    bool ok = file_write(path, &b, why, sizeof why);
    if (!ok) fprintf(stderr, "%s\n", why);
    bytes_free(&b);
    return ok;
}
typedef struct { int64_t size, time; } About;
#ifdef _WIN32                                         /* the plain functions would take UTF-8 only from Windows 10 on */
static const wchar_t *wide(const char *path, int which) {
    static wchar_t text[2][1400];
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, text[which], 1400)) *text[which] = 0;
    return text[which];
}
bool file_rename(const char *from, const char *to) { return MoveFileExW(wide(from, 0), wide(to, 1), MOVEFILE_REPLACE_EXISTING); }
void file_remove(const char *path) { _wremove(wide(path, 0)); }
static About about(const char *path) { struct _stat64 s; return _wstat64(wide(path, 0), &s) ? (About){ 0, 0 } : (About){ s.st_size, s.st_mtime }; }
#else
bool file_rename(const char *from, const char *to) { return !rename(from, to); }
void file_remove(const char *path) { remove(path); }
static About about(const char *path) { struct stat s; return stat(path, &s) ? (About){ 0, 0 } : (About){ s.st_size, s.st_mtime }; }
#endif
int64_t file_time(const char *path) { return about(path).time; }

/* ---- the folders ---- */
char *player_path(const char *name) {
    static char paths[4][1200];
    static int n;
    char *p = paths[n = (n + 1) % 4];
    snprintf(p, sizeof paths[0], "%s%s", player_folder, name);
    return p;
}
static bool writable(const char *folder) {
    char path[1200];
    snprintf(path, sizeof path, "%sumihara.test~", folder);
    FILE *f = assets_fopen(path, "wb");
    if (!f) return false;
    bool ok = fputc('x', f) != EOF;
    ok = !fclose(f) && ok;
    file_remove(path);
    return ok;
}
bool files_choose_folder(const char *forced) {
    char *base = SDL_GetBasePath();
    if (base) snprintf(program_folder, sizeof program_folder, "%s", base);
    SDL_free(base);
    if (forced) {
        size_t n = strlen(forced);
        folder_create(forced);
        char here[512] = "";
        bool whole = *forced == '/' || *forced == '\\' || (n > 1 && forced[1] == ':');
        if (!whole && !getcwd(here, sizeof here - 1)) *here = 0;
        if (*here) strcat(here, "/");
        snprintf(player_folder, sizeof player_folder, "%s%s%s", here, forced, n && forced[n - 1] != '/' && forced[n - 1] != '\\' ? "/" : "");
        return writable(player_folder);
    }
    if (writable(program_folder)) { strcpy(player_folder, program_folder); return true; }
    char *own = SDL_GetPrefPath("", "umihara");       /* makes it */
    snprintf(player_folder, sizeof player_folder, "%s", own ? own : program_folder);      /* (at least for the message) */
    bool made = own;
    SDL_free(own);
    return made && writable(player_folder);
}
static bool maybe_rom(const char *folder, const char *name, void (*each)(const char *path)) {
    const char *dot = strrchr(name, '.');
    char path[1400];
    if (!dot || (SDL_strcasecmp(dot, ".sfc") && SDL_strcasecmp(dot, ".smc"))) return false;
    snprintf(path, sizeof path, "%s%s", folder, name);
    int64_t size = about(path).size;
    if (size != 0x100000 && size != 0x100200) return false;
    each(path);
    return true;
}
bool files_find_roms(const char *folder, void (*each)(const char *path)) {
    bool any = false;
#ifdef _WIN32
    char pattern[1200], name[MAX_PATH * 3];
    WIN32_FIND_DATAW e;
    snprintf(pattern, sizeof pattern, "%s*", folder);
    HANDLE d = FindFirstFileW(wide(pattern, 0), &e);
    if (d == INVALID_HANDLE_VALUE) return false;
    do if (WideCharToMultiByte(CP_UTF8, 0, e.cFileName, -1, name, sizeof name, NULL, NULL)) any |= maybe_rom(folder, name, each);
    while (FindNextFileW(d, &e));
    FindClose(d);
#else
    DIR *d = opendir(*folder ? folder : ".");
    for (struct dirent *e; d && (e = readdir(d)); ) any |= maybe_rom(folder, e->d_name, each);
    if (d) closedir(d);
#endif
    return any;
}

static int by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
bool files_folders(const char *folder, void (*each)(const char *name)) {
    char *names[256];
    int count = 0;
#ifdef _WIN32
    char pattern[1200], name[MAX_PATH * 3];
    WIN32_FIND_DATAW e;
    snprintf(pattern, sizeof pattern, "%s*", folder);
    HANDLE d = FindFirstFileW(wide(pattern, 0), &e);
    if (d == INVALID_HANDLE_VALUE) return false;
    do if (e.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY && WideCharToMultiByte(CP_UTF8, 0, e.cFileName, -1, name, sizeof name, NULL, NULL) && *name != '.' && count < 256)
        names[count++] = SDL_strdup(name);
    while (FindNextFileW(d, &e));
    FindClose(d);
#else
    char path[1400];
    struct stat s;
    DIR *d = opendir(folder);
    if (!d) return false;
    for (struct dirent *e; (e = readdir(d)) && count < 256; ) {
        snprintf(path, sizeof path, "%s%s", folder, e->d_name);
        if (*e->d_name != '.' && !stat(path, &s) && S_ISDIR(s.st_mode)) names[count++] = SDL_strdup(e->d_name);
    }
    closedir(d);
#endif
    qsort(names, count, sizeof *names, by_name);
    for (int i = 0; i < count; i++) { each(names[i]); SDL_free(names[i]); }
    return true;
}

/* ---- "open file", in a thread of its own so that the window stays alive ---- */
static SDL_atomic_t dialog_state;
static char dialog_path[1024];
static int dialog_run(void *unused) {
    int state = DIALOG_MISSING;
    (void)unused;
    *dialog_path = 0;
#ifdef _WIN32
    static wchar_t file[1024];
    OPENFILENAMEW o = { .lStructSize = sizeof o, .lpstrFile = file, .nMaxFile = 1024, .lpstrTitle = L"Your Umihara Kawase ROM",
                        .lpstrFilter = L"SNES ROM (*.sfc, *.smc)\0*.sfc;*.smc\0All files\0*.*\0", .Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY };
    *file = 0;
    state = DIALOG_CANCELLED;
    if (GetOpenFileNameW(&o) && WideCharToMultiByte(CP_UTF8, 0, file, -1, dialog_path, sizeof dialog_path, NULL, NULL)) state = DIALOG_CHOSEN;
#else
    static const char *const commands[] = {
#ifdef __APPLE__
        "osascript -e 'POSIX path of (choose file with prompt \"Your Umihara Kawase ROM\")' 2>/dev/null",
#endif
        "zenity --file-selection --title='Your Umihara Kawase ROM' --file-filter='SNES ROM | *.sfc *.smc *.SFC *.SMC' --file-filter='All files | *' 2>/dev/null",
        "kdialog --title 'Your Umihara Kawase ROM' --getopenfilename . 'SNES ROM (*.sfc *.smc *.SFC *.SMC)' 2>/dev/null",
    };
    for (size_t i = 0; i < sizeof commands / sizeof *commands && state == DIALOG_MISSING; i++) {
        FILE *p = popen(commands[i], "r");
        if (!p) continue;
        if (!fgets(dialog_path, sizeof dialog_path, p)) *dialog_path = 0;
        int status = pclose(p);
        dialog_path[strcspn(dialog_path, "\n")] = 0;
        if (*dialog_path) state = DIALOG_CHOSEN;
        else if (WIFEXITED(status) && WEXITSTATUS(status) == 1) state = DIALOG_CANCELLED;      /* 127: there is no such program */
    }
#endif
    SDL_AtomicSet(&dialog_state, state);
    return 0;
}
void dialog_start(void) {
    if (SDL_AtomicGet(&dialog_state) == DIALOG_OPEN) return;
    SDL_AtomicSet(&dialog_state, DIALOG_OPEN);
    SDL_Thread *t = SDL_CreateThread(dialog_run, "open file", NULL);
    if (t) SDL_DetachThread(t); else SDL_AtomicSet(&dialog_state, DIALOG_MISSING);
}
int dialog_result(char *path, size_t n) {             /* an answer is given once */
    int state = SDL_AtomicGet(&dialog_state);
    if (state == DIALOG_CHOSEN) snprintf(path, n, "%s", dialog_path);
    if (state != DIALOG_OPEN) SDL_AtomicSet(&dialog_state, DIALOG_NONE);
    return state;
}

/* ---- pictures ---- */
bool screenshot_write(const char *path, const uint32_t *xrgb, int w, int h) {
    static Picture p;                                 /* it has a large palette, which is not needed here */
    char why[1400];
    p.width = w; p.height = h;
    p.rgb = SDL_malloc((size_t)w * h * sizeof *p.rgb);
    for (int i = 0; i < w * h; i++) p.rgb[i] = xrgb[i] & 0xFFFFFF;
    bool ok = png_write(path, &p, why, sizeof why);
    if (!ok) fprintf(stderr, "%s\n", why);
    SDL_free(p.rgb);
    p.rgb = NULL;
    return ok;
}
