// TSTO Content: the content files for The Simpsons: Tapped Out, for TSTO Vita. It downloads them as the script says that the
// user brings (script.h, job.h; the app has no address of its own), puts files the user copied to the card where TSTO Vita
// looks for them, and says which are missing (arrange.h).
#include "arrange.h"
#include "download.h"
#include "http.h"
#include "log.h"
#include "script.h"
#include "ui.h"
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/shellutil.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define APP_VERSION "2.1"
#define DATA "ux0:data/tsto-vita"
enum { X0 = 40, LINE = 28, ROWS = 11 };

int _newlib_heap_size_user = 128 * 1024 * 1024;

uint32_t g_pressed;
bool pressed(uint32_t buttons) { return (g_pressed & buttons) != 0; }
static void read_buttons(void) {
    static uint32_t before;
    SceCtrlData pad;
    sceCtrlPeekBufferPositive(0, &pad, 1);
    g_pressed = pad.buttons & ~before;
    before = pad.buttons;
}

void help(const char *text) { ui_text(X0, UI_H - 44, UI_DIM, "%s", text); }
static void lines(int y, uint32_t colour, const char *const *text) {
    for (; *text; text++, y += LINE) ui_text(X0, y, colour, "%s", *text);
}

// ---- the work, on a thread of its own ---------------------------------------------------------------------------
static struct {
    pthread_mutex_t lock;
    pthread_t thread;
    char what[64];
    float fraction;
    bool move, stop, done;
    ArrangeResult result;
} g_work = { .lock = PTHREAD_MUTEX_INITIALIZER };

static bool progress(const char *what, float fraction, void *user) {
    (void)user;
    pthread_mutex_lock(&g_work.lock);
    snprintf(g_work.what, sizeof g_work.what, "%s", what);
    g_work.fraction = fraction;
    const bool go_on = !g_work.stop;
    pthread_mutex_unlock(&g_work.lock);
    return go_on;
}

static void *work(void *user) {
    (void)user;
    ArrangeResult r;
    arrange(DATA, g_work.move, progress, NULL, &r);
    pthread_mutex_lock(&g_work.lock);
    g_work.result = r;
    g_work.done = true;
    pthread_mutex_unlock(&g_work.lock);
    return NULL;
}

static Screen begin_work(bool move) {
    arrange_free(&g_work.result);
    g_work.move = move;
    g_work.stop = g_work.done = false;
    g_work.fraction = 0;
    g_work.what[0] = 0;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 512 * 1024);
    const bool runs = !pthread_create(&g_work.thread, &a, work, NULL);
    pthread_attr_destroy(&a);
    if (!runs) LOGE("app", "no thread for the work");
    return runs ? WORKING : MENU;
}

static Screen working(void) {
    pthread_mutex_lock(&g_work.lock);
    char what[64];
    snprintf(what, sizeof what, "%s", g_work.what);
    const float fraction = g_work.fraction;
    const bool done = g_work.done, stops = g_work.stop;
    if (pressed(SCE_CTRL_CIRCLE)) g_work.stop = true;
    pthread_mutex_unlock(&g_work.lock);
    if (done) { pthread_join(g_work.thread, NULL); return RESULT; }
    keep_awake();

    ui_begin(g_work.move ? "Putting your files in place" : "Checking your files");
    ui_text(X0, 100, UI_FG, "%s...", stops ? "Stopping" : what);
    ui_bar(X0, 140, UI_W - 2 * X0, 22, fraction);
    ui_text(X0, 190, UI_DIM, "With a big memory card this takes a minute or two.");
    help("O: stop");
    return WORKING;
}

// ---- the other screens ----------------------------------------------------------------------------------------------
static Script g_script;
static bool g_has_script;
static char g_script_says[200];
static int g_missing;                            // lines in missing-content.txt

static void look_at_script(void) {
    g_has_script = script_find(DATA, &g_script, g_script_says, sizeof g_script_says);
    g_missing = job_missing_count();
}

static Screen begin_download(bool missing_only) {
    look_at_script();                            // the user may have put a new one there
    if (!g_has_script) return MENU;
    http_set_server(g_script.host, g_script.port, g_script.base);
    snprintf(g_choice.script_languages, sizeof g_choice.script_languages, "%s", g_script.all_languages ? "" : g_script.languages);
    snprintf(g_choice.script_tiers, sizeof g_choice.script_tiers, "%s", g_script.all_tiers ? "" : g_script.tiers);
    if (missing_only) job_plan_missing(&g_job, &g_choice);
    else job_plan(&g_job, &g_choice);
    return PLAN;
}

static Screen menu(void) {
    enum { WHAT, LANGS, START, GET_MISSING, PLACE, CHECK, NEEDED, EXIT, COUNT };
    static const struct { const char *name, *text[4]; } rows[COUNT] = {
        [WHAT] = { "Download", { NULL } },
        [LANGS] = { "Languages", { "Files without a language, most of them, always come.", NULL } },
        [START] = { "Start the download", { "Looks at what is on the card first, and downloads what is missing or", "damaged. Stopped halfway, it goes on from there the next time.", NULL } },
        [GET_MISSING] = { "Get the missing files", { "Downloads what TSTO Vita, or the check below, found to be missing.", NULL } },
        [PLACE] = { "Put my files in place", { "For files you copied to the card yourself: moves each one to where", "TSTO Vita looks for it, and says what is missing. Nothing is deleted.", NULL } },
        [CHECK] = { "Only check them", { "The same, but nothing is moved.", NULL } },
        [NEEDED] = { "Which files do I need?", { "The script, and the files the game wants.", NULL } },
        [EXIT] = { "Exit", { NULL } } };
    static const char *const modes[] = { [LITE] = "Lite", [AS_SCRIPT] = "As the script says", [FULL] = "Full" };
    static const char *const about[][3] = { [LITE] = { "What the game needs on the Vita: version 4.69, menus of the size", "\"iphone\" and pictures of the size \"25\". About 800 MB.", NULL },
        [AS_SCRIPT] = { "Every version, in the languages and sizes that your script lists.", "Up to 30 GB; the game only uses what Lite downloads.", NULL },
        [FULL] = { "Every version in every size, in the languages you choose.", "Up to 30 GB; the game only uses what Lite downloads.", NULL } };
    static int at;
    const bool no_language = g_choice.mode != AS_SCRIPT && !g_choice.all_languages && !chosen_languages();
    if (pressed(SCE_CTRL_UP)) at = (at + COUNT - 1) % COUNT;
    if (pressed(SCE_CTRL_DOWN)) at = (at + 1) % COUNT;
    if (at == WHAT && pressed(SCE_CTRL_LEFT | SCE_CTRL_RIGHT | SCE_CTRL_CROSS)) {
        g_choice.mode = (g_choice.mode + (pressed(SCE_CTRL_LEFT) ? 2 : 1)) % 3;
        settings_save();
    } else if (pressed(SCE_CTRL_CROSS)) switch (at) {
        case LANGS: if (g_choice.mode != AS_SCRIPT) return LANGUAGES; break;
        case START: if (!no_language) return begin_download(false); break;
        case GET_MISSING: if (g_missing) return begin_download(true); break;
        case PLACE: return begin_work(true);
        case CHECK: return begin_work(false);
        case NEEDED: return HELP;
        case EXIT: log_close(); sceKernelExitProcess(0);
    }
    ui_begin("TSTO Content " APP_VERSION);
    if (g_has_script) ui_text(X0, 70, UI_DIM, "Script: %.20s (%.44s)", g_script.file, g_script.host);
    else ui_text(X0, 70, UI_ERR, "%.73s", g_script_says);
    for (int i = 0; i < COUNT; i++) {
        const int y = 106 + i * 34;
        const bool off = (i == LANGS && g_choice.mode == AS_SCRIPT) || (i == GET_MISSING && !g_missing) || ((i == START || i == GET_MISSING) && !g_has_script);
        const uint32_t colour = i == at ? UI_SEL : off ? UI_DIM : UI_FG;
        char text[160];
        ui_text(X0, y, colour, "%c %s", i == at ? '>' : ' ', rows[i].name);
        if (i == WHAT) ui_text(X0 + 320, y, colour, "< %s >", modes[g_choice.mode]);
        if (i == LANGS) ui_text(X0 + 320, y, colour, "%.45s", g_choice.mode == AS_SCRIPT ? "(the script's)" : languages_text(text, sizeof text));
        if (i == GET_MISSING) ui_text(X0 + 320, y, colour, g_missing ? "(%d)" : "(none)", g_missing);
    }
    const int y = 396;
    if (!g_has_script && (at <= GET_MISSING)) {
        ui_text(X0, y, UI_ERR, "Copy your downloader script (downloadDlcs.py) to " DATA ".");
        ui_text(X0, y + LINE, UI_FG, "The app reads the address from it. A newer one: just copy it over the old.");
    } else if (no_language && at <= START) ui_text(X0, y, UI_ERR, "Choose at least one language.");
    else lines(y, UI_FG, at == WHAT ? about[g_choice.mode] : rows[at].text);
    help(at == WHAT ? "Up/Down: choose    Left/Right: change" : "Up/Down: choose    X: OK");
    return MENU;
}

static Screen what_is_needed(void) {
    static const char *const text[] = {
        "To download: your script (downloadDlcs.py) in " DATA ".",
        "With files of your own, for The Simpsons: Tapped Out 4.69:",
        "",
        "  DLCIndex.zip            the list of all versions",
        "  DLCIndex-v4_69_....zip  the list of version 4.69",
        "  1048 packages           one .zip each, for example",
        "                          Shadows-25-r146180-0D2B882C.zip",
        "For the Vita's screen the game takes menus of the size \"iphone\" and",
        "pictures of the size \"25\". Files of other sizes can't take their place.",
        "",
        "Copy them to any folder in " DATA " with VitaShell",
        "(USB or FTP), as .zip files, not unpacked. With their folders or without:",
        "this app knows where each one belongs.", NULL };
    ui_begin("Which files do I need?");
    lines(76, UI_FG, text);
    help("O: back");
    return pressed(SCE_CTRL_CIRCLE | SCE_CTRL_CROSS) ? MENU : HELP;
}

static Screen no_result(const ArrangeResult *r) {
    static const char *const title[] = { [ARRANGE_STOPPED] = "Stopped", [ARRANGE_NO_MASTER] = "DLCIndex.zip is missing",
        [ARRANGE_NO_INDEX] = "The index of version 4.69 is missing", [ARRANGE_NO_MEMORY] = "Not enough memory" };
    ui_begin(title[r->end]);
    ui_text(X0, 90, UI_FG, "%d .zip files found on the memory card.", r->files);
    if (r->end == ARRANGE_STOPPED) ui_text(X0, 130, UI_FG, "Files that were moved already stay where they are now.");
    if (r->end == ARRANGE_NO_MASTER || r->end == ARRANGE_NO_INDEX) {
        ui_text(X0, 130, UI_ERR, "Not found, or damaged:");
        ui_text(X0, 130 + LINE, UI_SEL, "%.72s", r->index[0] ? r->index : "DLCIndex.zip");
        ui_text(X0, 130 + 3 * LINE, UI_FG, "It says which files the game needs, so nothing can be checked without it.");
        ui_text(X0, 130 + 4 * LINE, UI_FG, "Copy it to " DATA " and try again.");
    }
    help("X: back to the menu");
    return pressed(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE) ? MENU : RESULT;
}

static Screen result(void) {
    const ArrangeResult *r = &g_work.result;
    if (r->end != ARRANGE_OK) return no_result(r);
    const int ready = r->in_place + r->installed + (g_work.move ? r->moved : 0);
    ui_begin(r->missing ? "Some files are missing" : ready == r->total ? "Everything is there" : "Everything is on the card");
    ui_text(X0, 80, UI_FG, "The game needs %d files.", r->total);
    int y = 80 + LINE + 10;
    const struct { int n; uint32_t colour; const char *text; } rows[] = {
        { r->in_place, UI_OK, "in the right place" },
        { r->moved, g_work.move ? UI_OK : UI_SEL, g_work.move ? "moved to the right place" : "in the wrong place (\"Put my files in place\" moves them)" },
        { r->installed, UI_OK, "unpacked by the game already" },
        { r->missing, UI_ERR, "missing" },
        { r->damaged, UI_ERR, "  of them: the file is there, but damaged" },
        { r->other_size, UI_ERR, "  of them: only there for another size of screen" },
        { r->not_moved, UI_ERR, "could not be moved" },
        { r->copies, UI_DIM, "second copies, left where they are" },
        { r->not_used, UI_DIM, "other files that the game doesn't use on the Vita" } };
    for (size_t i = 0; i < sizeof rows / sizeof *rows; i++)
        if (rows[i].n) { ui_text(X0, y, rows[i].colour, "%5d  %s", rows[i].n, rows[i].text); y += LINE; }
    y += LINE / 2;
    if (!r->missing && ready == r->total) ui_text(X0, y, UI_OK, "You can start TSTO Vita now.");
    if (r->missing) ui_text(X0, y, UI_FG, "\"Get the missing files\" in the menu downloads them, or copy them there.");
    ui_text(X0, UI_H - 76, UI_DIM, "In " DATA ": content-report.txt%s", r->missing ? ", missing-content.txt" : "");
    help(r->missing ? "Triangle: which are missing    X: back to the menu" : "X: back to the menu");
    if (r->missing && r->names && pressed(SCE_CTRL_TRIANGLE)) return MISSING;
    return pressed(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE) ? MENU : RESULT;
}

static Screen missing(void) {
    static int top;
    const ArrangeResult *r = &g_work.result;
    if (pressed(SCE_CTRL_CIRCLE | SCE_CTRL_CROSS)) { top = 0; return RESULT; }
    if (pressed(SCE_CTRL_DOWN | SCE_CTRL_RIGHT) && top + ROWS < r->missing) top += ROWS;
    if (pressed(SCE_CTRL_UP | SCE_CTRL_LEFT)) top = top > ROWS ? top - ROWS : 0;
    ui_begin("Missing files");
    const int last = top + ROWS < r->missing ? top + ROWS : r->missing;
    ui_text(X0, 72, UI_DIM, "%d to %d of %d", top + 1, last, r->missing);
    for (int i = top; i < last; i++) {               // the file's name is what counts; the folder in front of it is long
        const char *name = strrchr(r->names[i], '/');
        ui_text(X0, 112 + (i - top) * 32, UI_FG, "%.72s", name ? name + 1 : r->names[i]);
    }
    help("Up/Down: more    O: back");
    return MISSING;
}

int main(void) {
    mkdir(DATA, 0777);
    log_open(DATA "/content-log.txt");
    LOGI("app", "TSTO Content " APP_VERSION);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_DIGITAL);
    scePowerSetArmClockFrequency(444);
    sceShellUtilInitEvents(0);
    settings_load();
    job_init(&g_job);
    look_at_script();
    if (!ui_init()) { LOGE("app", "no picture"); log_close(); sceKernelExitProcess(1); }
    for (Screen s = MENU, before = MENU;;) {
        read_buttons();
        const Screen now = s;
        switch (now) {
        case MENU:
            if (before != MENU) look_at_script();
            s = menu();
            break;
        case HELP: s = what_is_needed(); break;
        case WORKING: s = working(); break;
        case RESULT: s = result(); break;
        case MISSING: s = missing(); break;
        case LANGUAGES: s = screen_languages(); break;
        case PLAN: keep_awake(); s = screen_plan(); break;
        case READY: s = screen_ready(); break;
        case DOWNLOAD: s = screen_download(before != DOWNLOAD); break;
        case DONE: s = screen_done(); break;
        }
        before = now;
        if (screen_is_off()) sceKernelDelayThread(200 * 1000);
        else { ui_end(); sceKernelDelayThread(30 * 1000); }
    }
}
