// See arrange.h.
#include "arrange.h"
#include "index.h"
#include "log.h"
#include "zip.h"
#include <ctype.h>
#include <dirent.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

enum { DEEPEST = 6, MAX_ROOTS = 16 };

typedef struct {
    char *path;                  // where it is
    const char *name;            // the end of it: the file's name
    bool placed;                 // it was in its place already
} File;

typedef struct {
    const char *data;
    char dlc[300];
    bool move;
    char roots[MAX_ROOTS][300];
    int root_count;
    File *files;
    int count, room;
    bool no_memory;
    IndexPackage *list;
    int total;
    int *by_name;                // the packages, sorted by the name of their file
    ArrangeProgress progress;
    void *user;
    FILE *report;
    ArrangeResult *r;
} Work;

// ---- small things ---------------------------------------------------------------------------------------------
static bool goes_on(Work *w, const char *what, float fraction) {
    if (w->r->end == ARRANGE_OK && w->progress && !w->progress(what, fraction, w->user)) w->r->end = ARRANGE_STOPPED;
    return w->r->end == ARRANGE_OK;
}

static void note(Work *w, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void note(Work *w, const char *fmt, ...) {
    if (!w->report) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(w->report, fmt, ap);
    va_end(ap);
    fputc('\n', w->report);
}

static bool is_folder(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}
static bool is_there(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}
static bool is_zip_name(const char *name) {
    size_t n = strlen(name);
    return n > 4 && !strcasecmp(name + n - 4, ".zip");
}
static const char *name_of(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

// ---- finding the files ----------------------------------------------------------------------------------------
static void found(Work *w, const char *path) {
    if (w->count == w->room) {
        int room = w->room ? w->room * 2 : 2048;
        File *more = realloc(w->files, (size_t)room * sizeof *more);
        if (!more) { w->no_memory = true; return; }
        w->files = more;
        w->room = room;
    }
    char *own = strdup(path);
    if (!own) { w->no_memory = true; return; }
    w->files[w->count++] = (File){ own, name_of(own), false };
}

// The app's own folders in the data folder: no content files in there
static bool not_for_us(const Work *w, const char *folder, const char *name) {
    static const char *const own[] = { "app", "lib", "sdcard", "towns", "server", "logs", "_damaged", NULL };
    if (strcmp(folder, w->data)) return false;
    for (const char *const *o = own; *o; o++) if (!strcasecmp(name, *o)) return true;
    return false;
}

static void look_in(Work *w, const char *folder, int depth) {
    DIR *d = opendir(folder);
    if (!d) return;
    for (struct dirent *e; (e = readdir(d)); ) {
        char path[768];
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || not_for_us(w, folder, e->d_name)) continue;
        if (!goes_on(w, "Looking for content files", 0)) break;
        if (snprintf(path, sizeof path, "%s/%s", folder, e->d_name) >= (int)sizeof path) continue;
        if (is_zip_name(e->d_name)) found(w, path);
        else if (depth < DEEPEST && is_folder(path)) look_in(w, path, depth + 1);
    }
    closedir(d);
}

static bool sounds_like_content(const char *name) {
    static const char *const words[] = { "tsto", "simpsons", "tapped", "dlc", NULL };
    char low[256];
    size_t n = 0;
    for (; name[n] && n < sizeof low - 1; n++) low[n] = (char)tolower((unsigned char)name[n]);
    low[n] = 0;
    for (const char *const *word = words; *word; word++) if (strstr(low, *word)) return true;
    return false;
}

static void find_files(Work *w) {
    snprintf(w->roots[w->root_count++], sizeof w->roots[0], "%s", w->data);
    char beside[300];
    snprintf(beside, sizeof beside, "%s", w->data);
    char *slash = strrchr(beside, '/');
    if (slash) {
        *slash = 0;
        DIR *d = opendir(beside);
        for (struct dirent *e; d && (e = readdir(d)) && w->root_count < MAX_ROOTS; ) {
            char path[600];
            if (!strcasecmp(e->d_name, slash + 1) || !sounds_like_content(e->d_name)) continue;
            snprintf(path, sizeof path, "%s/%s", beside, e->d_name);
            if (strlen(path) < sizeof w->roots[0] && is_folder(path)) strcpy(w->roots[w->root_count++], path);
        }
        if (d) closedir(d);
    }
    for (int i = 0; i < w->root_count; i++) {
        note(w, "Looked in %s", w->roots[i]);
        look_in(w, w->roots[i], 0);
    }
    w->r->files = w->count;
}

// ---- moving ---------------------------------------------------------------------------------------------------
// Takes away the folders that a move left empty, but not the one the search began in
static void drop_empty_folders(const Work *w, const char *moved_from) {
    char p[768];
    snprintf(p, sizeof p, "%s", moved_from);
    for (char *slash; (slash = strrchr(p, '/')); ) {
        *slash = 0;
        for (int i = 0; i < w->root_count; i++) if (!strcasecmp(p, w->roots[i])) return;
        if (!strcasecmp(p, w->dlc) || rmdir(p)) return;
    }
}

static bool put(Work *w, File *f, const char *to) {
    if (is_there(to)) {                              // the damaged one that is in the way
        char aside[800];
        const char *rel = to + strlen(w->dlc) + 1;
        snprintf(aside, sizeof aside, "%s/_damaged/%s", w->data, rel);
        for (int k = 2; is_there(aside) && k < 100; k++) snprintf(aside, sizeof aside, "%s/_damaged/%d/%s", w->data, k, rel);
        mkdirs_for(aside);
        if (rename(to, aside)) { note(w, "NOT moved: %s", to); return false; }
        note(w, "damaged, put aside: %s -> %s", to, aside);
    }
    mkdirs_for(to);
    if (rename(f->path, to)) { note(w, "NOT moved: %s -> %s", f->path, to); LOGW("arrange", "can't move %s to %s", f->path, to); return false; }
    note(w, "moved: %s -> %s", f->path, to);
    drop_empty_folders(w, f->path);
    char *own = strdup(to);
    if (own) { free(f->path); f->path = own; f->name = name_of(own); }
    return true;
}

// ---- the two indexes ------------------------------------------------------------------------------------------
static char *text_in(const char *path) {             // of the one file in a small zip; NULL: not whole
    Zip z;
    char *text = NULL;
    size_t n = 0;
    if (zip_open(&z, path)) {
        char *d = zip_read(&z, &z.entries[0], &n);
        if (d && (text = malloc(n + 1))) { memcpy(text, d, n); text[n] = 0; }
        free(d);
    }
    zip_close(&z);
    return text;
}

// The text of the index with this file name, wherever it is; moved to dlc/ if need be
static char *index_text(Work *w, const char *name) {
    char to[600];
    snprintf(to, sizeof to, "%s/%s", w->dlc, name);
    char *text = text_in(to);
    for (int i = 0; !text && i < w->count; i++) {
        File *f = &w->files[i];
        if (strcasecmp(f->name, name) || !strcasecmp(f->path, to) || !(text = text_in(f->path))) continue;
        if (w->move) put(w, f, to);
    }
    return text;
}

// ---- which package is it? -------------------------------------------------------------------------------------
static const IndexPackage *g_sorting;                // (qsort has no room for it)
static int by_file_name(const void *a, const void *b) {
    return strcasecmp(name_of(g_sorting[*(const int *)a].rel), name_of(g_sorting[*(const int *)b].rel));
}

static int compare_name(const char *zip_name, const char *rel) {      // "NAME.zip" with "GROUP/NAME"
    const char *name = name_of(rel);
    size_t n = strlen(zip_name) - 4;
    int c = strncasecmp(zip_name, name, n);
    return c ? c : -(name[n] != 0);
}

// The first place in by_name with that file name, or -1
static int look_up(const Work *w, const char *zip_name) {
    int lo = 0, hi = w->total;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (compare_name(zip_name, w->list[w->by_name[mid]].rel) > 0) lo = mid + 1;
        else hi = mid;
    }
    return lo < w->total && !compare_name(zip_name, w->list[w->by_name[lo]].rel) ? lo : -1;
}

// Whole, and this package? Its list ("0") must have the CRC32 of the index, and its content ("1") must all be in the
// file. Only the ends of the file are read; TSTO Vita checks every byte when it unpacks it.
static bool is_package(const char *path, uint32_t crc) {
    Zip z;
    if (!zip_open(&z, path)) { zip_close(&z); return false; }
    fseek(z.f, 0, SEEK_END);
    const uint64_t size = (uint64_t)ftell(z.f);
    const ZipEntry *list = zip_find(&z, "0"), *content = zip_find(&z, "1");
    bool ok = list && content && list->crc == crc && (uint64_t)content->local_offset + content->comp_size < size &&
              (uint64_t)list->local_offset + list->comp_size < size;
    uint8_t head[4] = { 0 };
    if (ok) ok = !fseek(z.f, (long)content->local_offset, SEEK_SET) && fread(head, 1, 4, z.f) == 4 && !memcmp(head, "PK\3\4", 4);
    zip_close(&z);
    return ok;
}

static bool is_installed(const Work *w, const char *rel) {            // the game keeps a package as two files
    char p[600];
    for (char c = '0'; c <= '1'; c++) {
        struct stat st;
        snprintf(p, sizeof p, "%s/app/files/dlc/%s/%c", w->data, rel, c);
        if (stat(p, &st) || !st.st_size) return false;
    }
    return true;
}

// "Shadows-100-r146180-0D2B882C" for a "Shadows-25-r146180-0D2B882C": the same but for one part of its name
static bool same_but_size(const char *zip_name, const char *rel) {
    static const char *const sizes[] = { "25", "50", "100", "retina", "iphone", "ipad", "ipad3", NULL };
    const char *a = zip_name, *b = name_of(rel);
    while (*a && tolower((unsigned char)*a) == tolower((unsigned char)*b)) { a++; b++; }
    while (a > zip_name && a[-1] != '-') { a--; b--; }                // back to where the part begins
    if (a == zip_name) return false;
    const size_t la = strcspn(a, "-"), lb = strcspn(b, "-");
    bool size_a = false, size_b = false;
    for (const char *const *s = sizes; *s; s++) {
        size_a |= strlen(*s) == la && !strncasecmp(a, *s, la);
        size_b |= strlen(*s) == lb && !strncasecmp(b, *s, lb);
    }
    if (!size_a || !size_b || !a[la] || !b[lb]) return false;
    const char *r = strchr(a + la + 1, '-'), *q = strchr(b + lb + 1, '-');
    return r && q && r - (a + la) == q - (b + lb) && !strncasecmp(a + la, b + lb, (size_t)(r - (a + la)));
}

// ---- all of it --------------------------------------------------------------------------------------------------
typedef struct { bool there, damaged; } State;

static void take_file(Work *w, State *state, File *f) {
    const int first = look_up(w, f->name);
    if (first < 0) { w->r->not_used++; return; }
    bool whole = false, second = false;
    for (int i = first; i < w->total && !compare_name(f->name, w->list[w->by_name[i]].rel); i++) {
        const int p = w->by_name[i];
        if (!is_package(f->path, w->list[p].crc)) continue;
        whole = true;
        if (state[p].there) { second = true; continue; }
        char to[600];
        snprintf(to, sizeof to, "%s/%s.zip", w->dlc, w->list[p].rel);
        if (!strcasecmp(f->path, to)) { state[p].there = true; w->r->in_place++; }
        else if (!w->move || put(w, f, to)) { state[p].there = true; w->r->moved++; }
        else w->r->not_moved++;
        return;
    }
    if (second) { w->r->copies++; note(w, "a second copy, left there: %s", f->path); }
    if (whole) return;
    state[w->by_name[first]].damaged = true;
    note(w, "damaged, or not what its name says: %s", f->path);
}

static bool in_its_place(const Work *w, const File *f) {
    for (int i = look_up(w, f->name); i >= 0 && i < w->total && !compare_name(f->name, w->list[w->by_name[i]].rel); i++) {
        char to[600];
        snprintf(to, sizeof to, "%s/%s.zip", w->dlc, w->list[w->by_name[i]].rel);
        if (!strcasecmp(f->path, to)) return true;
    }
    return false;
}

static void say_what_is_missing(Work *w, const State *state) {
    ArrangeResult *r = w->r;
    char path[400];
    snprintf(path, sizeof path, "%s/missing-content.txt", w->data);
    r->names = calloc((size_t)w->total + 1, sizeof *r->names);
    for (int p = 0; p < w->total; p++) {
        if (state[p].there) continue;
        if (is_installed(w, w->list[p].rel)) { r->installed++; continue; }
        const char *why = "";
        if (state[p].damaged) { r->damaged++; why = "   (the file there is damaged)"; }
        else for (int i = 0; i < w->count; i++) if (same_but_size(w->files[i].name, w->list[p].rel)) {
            r->other_size++;
            why = "   (only there for another size of screen)";
            break;
        }
        if (r->names) snprintf(r->names[r->missing], sizeof *r->names, "%s.zip", w->list[p].rel);
        r->missing++;
        note(w, "missing: %s.zip%s", w->list[p].rel, why);
    }
    if (!r->missing) { remove(path); return; }
    FILE *f = fopen(path, "w");
    for (int i = 0; f && r->names && i < r->missing; i++) fprintf(f, "%s\n", r->names[i]);
    if (f) fclose(f);
}

static void read_indexes(Work *w) {
    ArrangeResult *r = w->r;
    char *master = index_text(w, "DLCIndex.zip");
    if (!master) { r->end = ARRANGE_NO_MASTER; return; }
    char name[160];
    bool named = index_pick(master, name, sizeof name);
    free(master);
    if (!named) { r->end = ARRANGE_NO_MASTER; return; }
    snprintf(r->index, sizeof r->index, "%s", name_of(name));
    char *xml = index_text(w, r->index);
    if (!xml) { r->end = ARRANGE_NO_INDEX; return; }
    r->total = w->total = index_packages(xml, &w->list);
    free(xml);
    if (!w->total) { r->end = ARRANGE_NO_INDEX; return; }
    w->by_name = malloc((size_t)w->total * sizeof *w->by_name);
    if (!w->by_name) { r->end = ARRANGE_NO_MEMORY; return; }
    for (int i = 0; i < w->total; i++) w->by_name[i] = i;
    g_sorting = w->list;
    qsort(w->by_name, (size_t)w->total, sizeof *w->by_name, by_file_name);
}

static void take_files(Work *w) {
    State *state = calloc((size_t)w->total, sizeof *state);
    if (!state) { w->r->end = ARRANGE_NO_MEMORY; return; }
    int done = 0;
    for (int i = 0; i < w->count; i++) w->files[i].placed = in_its_place(w, &w->files[i]);
    for (int round = 0; round < 2; round++)          // first those in their place, so that nothing is moved over a good one
        for (int i = 0; i < w->count; i++) {
            File *f = &w->files[i];
            if (!strncasecmp(f->name, "DLCIndex", 8) || f->placed != !round) continue;
            if (!goes_on(w, "Checking your files", (float)done++ / (float)w->count)) { free(state); return; }
            take_file(w, state, f);
        }
    if (goes_on(w, "Making the list", 1)) say_what_is_missing(w, state);
    free(state);
}

void arrange(const char *data, bool move, ArrangeProgress progress, void *user, ArrangeResult *r) {
    memset(r, 0, sizeof *r);
    Work w = { .data = data, .move = move, .progress = progress, .user = user, .r = r };
    char path[400];
    snprintf(w.dlc, sizeof w.dlc, "%s/dlc", data);
    snprintf(path, sizeof path, "%s/content-report.txt", data);
    w.report = fopen(path, "w");
    note(&w, "What TSTO Content did with your files (%s)\n", move ? "put in place" : "only looked");

    find_files(&w);
    if (w.no_memory) r->end = ARRANGE_NO_MEMORY;
    if (r->end == ARRANGE_OK) read_indexes(&w);
    if (r->end == ARRANGE_OK) take_files(&w);

    note(&w, "\n%d files; the game uses %d packages: %d in place, %d moved, %d unpacked already, %d missing (%d damaged, %d of another size)",
         r->files, r->total, r->in_place, r->moved, r->installed, r->missing, r->damaged, r->other_size);
    note(&w, "%d files that the game doesn't use, %d second copies, %d that could not be moved", r->not_used, r->copies, r->not_moved);
    if (w.report) fclose(w.report);
    LOGI("arrange", "end %d; files %d; packages %d: in place %d, moved %d, unpacked %d, missing %d (damaged %d, other size %d); not used %d, copies %d, not moved %d",
         r->end, r->files, r->total, r->in_place, r->moved, r->installed, r->missing, r->damaged, r->other_size, r->not_used, r->copies, r->not_moved);
    for (int i = 0; i < w.count; i++) free(w.files[i].path);
    free(w.files);
    free(w.list);
    free(w.by_name);
}

void arrange_free(ArrangeResult *r) {
    free(r->names);
    r->names = NULL;
}
