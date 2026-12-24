// The screens of a download (job.h): languages, getting ready, the question about files that are there, the download, the end.
#include "download.h"
#include "log.h"
#include "platform.h"
#include "ui.h"
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/avconfig.h>
#include <psp2/registrymgr.h>
#include <psp2/shellutil.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Choice g_choice;
Job g_job;
#define SETTINGS "ux0:data/tsto-vita/dlc-download-settings.txt"

// ---- settings (remembered between runs) ----------------------------------------------------------------
void settings_load(void) {
    memset(&g_choice, 0, sizeof g_choice);
    g_choice.lang[0] = true;                                    // English
    FILE *f = fopen(SETTINGS, "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "mode=", 5)) g_choice.mode = !strncmp(line + 5, "full", 4) ? FULL : !strncmp(line + 5, "script", 6) ? AS_SCRIPT : LITE;
        else if (!strncmp(line, "all_languages=", 14)) g_choice.all_languages = line[14] == '1';
        else if (!strncmp(line, "extra_sizes=", 12)) {
            snprintf(g_choice.extra_tiers, sizeof g_choice.extra_tiers, "%s", line + 12);
            g_choice.extra_tiers[strcspn(g_choice.extra_tiers, "\r\n")] = 0;
        }
        else if (!strncmp(line, "languages=", 10)) {
            for (int i = 0; i < LANG_COUNT; i++) {
                char code[8];
                snprintf(code, sizeof code, ",%s,", g_lang_codes[i]);
                char list[260];
                snprintf(list, sizeof list, ",%s", line + 10);
                char *nl = strpbrk(list, "\r\n");
                if (nl) { nl[0] = ','; nl[1] = 0; }
                g_choice.lang[i] = strstr(list, code) != NULL;
            }
        }
    }
    fclose(f);
}

void settings_save(void) {
    FILE *f = fopen(SETTINGS, "w");
    if (!f) return;
    fprintf(f, "mode=%s\nall_languages=%d\nlanguages=", g_choice.mode == FULL ? "full" : g_choice.mode == LITE ? "lite" : "script", g_choice.all_languages);
    bool first = true;
    for (int i = 0; i < LANG_COUNT; i++)
        if (g_choice.lang[i]) { fprintf(f, "%s%s", first ? "" : ",", g_lang_codes[i]); first = false; }
    fprintf(f, "\nextra_sizes=%s\n", g_choice.extra_tiers);
    fclose(f);
}

int chosen_languages(void) {
    int n = 0;
    for (int i = 0; i < LANG_COUNT; i++) n += g_choice.lang[i];
    return n;
}

const char *languages_text(char *buf, size_t n) {
    if (g_choice.all_languages) { snprintf(buf, n, "all languages"); return buf; }
    buf[0] = 0;
    int shown = 0, count = chosen_languages();
    for (int i = 0; i < LANG_COUNT && shown < 3; i++)
        if (g_choice.lang[i]) {
            size_t l = strlen(buf);
            snprintf(buf + l, n - l, "%s%s", shown ? ", " : "", g_lang_names[i]);
            shown++;
        }
    if (count > 3) { size_t l = strlen(buf); snprintf(buf + l, n - l, " +%d more", count - 3); }
    if (!count) snprintf(buf, n, "none chosen");
    return buf;
}

static void gb(char *buf, size_t n, uint64_t bytes) {
    if (bytes >= (1ull << 30)) snprintf(buf, n, "%.2f GB", (double)bytes / (1 << 30));
    else snprintf(buf, n, "%.0f MB", (double)bytes / (1 << 20) + (bytes ? 0.5 : 0));
}

static int g_lang_sel;           // 0: all languages, 1..LANG_COUNT

Screen screen_languages(void) {
    const int rows = 9, items = LANG_COUNT + 1;
    if (pressed(SCE_CTRL_UP)) g_lang_sel = (g_lang_sel + items - 1) % items;
    if (pressed(SCE_CTRL_DOWN)) g_lang_sel = (g_lang_sel + 1) % items;
    if (pressed(SCE_CTRL_RIGHT) && g_lang_sel + rows < items) g_lang_sel += rows;
    if (pressed(SCE_CTRL_LEFT) && g_lang_sel - rows >= 0) g_lang_sel -= rows;
    if (pressed(SCE_CTRL_CROSS)) {
        if (g_lang_sel == 0) g_choice.all_languages = !g_choice.all_languages;
        else g_choice.lang[g_lang_sel - 1] = !g_choice.lang[g_lang_sel - 1];
        settings_save();
    }
    if (pressed(SCE_CTRL_CIRCLE)) return MENU;

    ui_begin("Languages");
    ui_text(40, 70, UI_DIM, "Files without a language (most of them) always come.");
    for (int i = 0; i < items; i++) {
        int col = i / rows, row = i % rows;
        int x = 40 + col * 450, y = 112 + row * 40;
        bool on = i == 0 ? g_choice.all_languages : g_choice.lang[i - 1];
        bool dim = i > 0 && g_choice.all_languages;
        uint32_t c = i == g_lang_sel ? UI_SEL : dim ? UI_DIM : UI_FG;
        ui_text(x, y, c, "%s [%c] %s", i == g_lang_sel ? ">" : " ", on || dim ? 'x' : ' ',
                i == 0 ? "All languages" : g_lang_names[i - 1]);
    }
    help("D-pad: choose    X: tick / untick    O: back");
    return LANGUAGES;
}

Screen screen_plan(void) {
    JobView v;
    job_view(&g_job, &v);
    if (pressed(SCE_CTRL_CIRCLE)) job_stop(&g_job);
    if (v.phase == JOB_READY) return READY;
    if (v.phase == JOB_FAILED && !job_running(&g_job)) {
        ui_begin("Could not get ready");
        ui_text(40, 90, UI_ERR, "%.76s", v.error);
        if (strlen(v.error) > 76) ui_text(40, 118, UI_ERR, "%.76s", v.error + 76);
        ui_text(40, 170, UI_FG, "The log: ux0:data/tsto-vita/content-log.txt");
        help("X or O: back to the menu");
            if (pressed(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE)) return MENU;
        return PLAN;
    }
    static int dots;
    dots = (dots + 1) % 40;
    ui_begin("Getting ready");
    ui_text(40, 100, UI_FG, "%.74s%.*s", v.status, dots / 10, "...");
    ui_text(40, 150, UI_DIM, "Reading the indexes and checking what your memory card has.");
    help("O: cancel");
    return PLAN;
}

// The question when files of the plan are already on the card: keep them or fetch everything again
static bool g_ask_replace;

static void popup(const char *title, const char *const *lines, int n) {
    int w = 760, h = 90 + n * 30, x = (UI_W - w) / 2, y = (UI_H - h) / 2;
    ui_rect(x - 3, y - 3, w + 6, h + 6, UI_SEL);
    ui_rect(x, y, w, h, UI_BG);
    ui_text(x + 24, y + 18, UI_SEL, "%s", title);
    for (int i = 0; i < n; i++) ui_text(x + 24, y + 62 + i * 30, UI_FG, "%s", lines[i]);
}

Screen screen_ready(void) {
    JobView v;
    job_view(&g_job, &v);
    char a[32], b[32], c[32];
    ui_begin(v.from_list ? "Ready: the files the game asked for" : g_choice.mode == FULL ? "Ready: Full" : g_choice.mode == LITE ? "Ready: Lite" : "Ready: as the script says");
    gb(a, sizeof a, v.want_bytes);
    if (v.from_list && v.extra_tiers[0] && strcmp(v.extra_tiers, g_choice.extra_tiers)) {
        snprintf(g_choice.extra_tiers, sizeof g_choice.extra_tiers, "%s", v.extra_tiers);   // Lite takes them from now on
        settings_save();
    }
    if (v.from_list) ui_text(40, 84, UI_FG, "The game asked for %d; with Lite: %d files (%s)", v.asked, v.packages, a);
    else ui_text(40, 84, UI_FG, "Files for this choice:      %d (%s)", v.packages, a);
    ui_text(40, 116, UI_FG, "Already on the memory card: %d", v.present);
    gb(b, sizeof b, v.todo_bytes);
    ui_text(40, 148, UI_SEL, "To download:                %d files, about %s", v.todo, b);
    gb(c, sizeof c, v.free_bytes);
    ui_text(40, 180, UI_FG, "Free on the memory card:    %s", v.free_bytes ? c : "unknown");
    int y = 230;
    if (v.used_card_index) { ui_text(40, y, UI_ERR, "The index could not be fetched: your card's copy was used."); y += 30; }
    if (v.from_list && v.learned_tiers[0]) {
        ui_text(40, y, UI_OK, "The game uses the \"%.20s\" size on the Vita: all of those files are", v.learned_tiers);
        ui_text(40, y + 26, UI_OK, "added (Lite takes them from now on too).");
        y += 60;
    }
    if (v.free_bytes && v.todo_bytes > v.free_bytes) {
        ui_text(40, y, UI_ERR, "Not enough free space for all of it. It stops when the card is");
        ui_text(40, y + 26, UI_ERR, "full; free some space and start again to go on.");
        y += 60;
    }
    ui_text(40, y, UI_DIM, "The game also makes its own copy of each package the first time it");
    ui_text(40, y + 26, UI_DIM, "uses it: keep about as much space free again.");
    if (!v.todo) ui_text(40, y + 80, UI_OK, "Everything is already there.");

    if (g_ask_replace) {
        char l0[96];
        snprintf(l0, sizeof l0, "%d of these files are already on your memory card.", v.present);
        char l2[96], l3[96];
        snprintf(l2, sizeof l2, "X       Keep them: download only the %d missing or damaged", v.todo);
        gb(a, sizeof a, v.want_bytes);
        snprintf(l3, sizeof l3, "Square  Replace everything: all %d files again (%s)", v.packages, a);
        const char *lines[] = { l0, "", v.todo ? l2 : "X       Keep them (nothing is missing)", l3, "O       Back" };
        popup("Files already there", lines, 5);
            if (pressed(SCE_CTRL_CIRCLE)) { g_ask_replace = false; return READY; }
        if (pressed(SCE_CTRL_SQUARE)) { g_ask_replace = false; job_download_all(&g_job); return DOWNLOAD; }
        if (pressed(SCE_CTRL_CROSS)) {
            g_ask_replace = false;
            if (!v.todo) return READY;
            job_download(&g_job);
            return DOWNLOAD;
        }
        return READY;
    }
    if (!v.todo && !v.present) {
        help("X or O: back to the menu");
            if (pressed(SCE_CTRL_CROSS | SCE_CTRL_CIRCLE)) return MENU;
        return READY;
    }
    help(v.present ? "X: start (asks about the files already there)    O: back" : "X: start downloading    O: back");
    if (pressed(SCE_CTRL_CIRCLE)) return MENU;
    if (pressed(SCE_CTRL_CROSS)) {
        if (v.present) { g_ask_replace = true; return READY; }
        job_download(&g_job);
        return DOWNLOAD;
    }
    return READY;
}

// Screen off while downloading: the screen is drawn black and its backlight set to 0 (the brightness the user had is read from
// the system's settings and put back), and the PS button is locked meanwhile, so that the app can't be left in the dark. Any
// button turns it on again. (The system's own "display off" is the power button's: it ends on the lock screen.)
static bool g_screen_off, g_dimmed, g_ps_locked;
static int g_brightness;
static uint64_t g_stop_asked, g_last_tick;
static uint64_t g_speed_t, g_speed_bytes;
static double g_speed;

void keep_awake(void) {
    uint64_t now = plat_ms();
    if (now - g_last_tick < 1000) return;
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_OLED_OFF);
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_OLED_DIMMING);
    g_last_tick = now;
}

static void screen_off(void) {
    g_screen_off = true;
    g_ps_locked = sceShellUtilLock(SCE_SHELL_UTIL_LOCK_TYPE_PS_BTN | SCE_SHELL_UTIL_LOCK_TYPE_QUICK_MENU) >= 0;
    int b = 0, r = sceRegMgrGetKeyInt("/CONFIG/DISPLAY", "brightness", &b);
    g_dimmed = false;
    if (r >= 0 && b > 0) {
        g_brightness = b;
        g_dimmed = sceAVConfigSetDisplayBrightness(0) >= 0;
    }
    ui_rect(0, 0, UI_W, UI_H, 0xFF000000); ui_end();
    ui_rect(0, 0, UI_W, UI_H, 0xFF000000); ui_end();
    LOGI("ui", "screen off (%s; brightness was %d, read %#x; PS button %s)", g_dimmed ? "backlight off" : "black screen only",
         b, (unsigned)r, g_ps_locked ? "locked" : "not locked");
}

void screen_on(void) {
    if (!g_screen_off) return;
    if (g_dimmed) sceAVConfigSetDisplayBrightness(g_brightness);
    if (g_ps_locked) sceShellUtilUnlock(SCE_SHELL_UTIL_LOCK_TYPE_PS_BTN | SCE_SHELL_UTIL_LOCK_TYPE_QUICK_MENU);
    g_screen_off = g_dimmed = g_ps_locked = false;
    LOGI("ui", "screen on");
}

static Screen download(void) {
    JobView v;
    job_view(&g_job, &v);
    uint64_t now = plat_ms();
    keep_awake();
    if (now - g_speed_t >= 3000) {                       // speed over the last few seconds
        if (g_speed_t && v.done_bytes >= g_speed_bytes)
            g_speed = 0.6 * g_speed + 0.4 * (double)(v.done_bytes - g_speed_bytes) * 1000.0 / (double)(now - g_speed_t);
        g_speed_t = now;
        g_speed_bytes = v.done_bytes;
    }
    if (v.phase == JOB_DONE && !job_running(&g_job)) { screen_on(); return DONE; }

    if (g_screen_off) {
        if (!g_pressed) return DOWNLOAD;               // stays black: nothing to draw
        screen_on();                                     // any button; that press does nothing else
        g_pressed = 0;
    } else if (pressed(SCE_CTRL_TRIANGLE)) {
        screen_off();
        return DOWNLOAD;
    }
    if (pressed(SCE_CTRL_CIRCLE)) {
        if (g_stop_asked && now - g_stop_asked < 3000) job_stop(&g_job);
        else g_stop_asked = now;
    }

    char a[32], b[32];
    ui_begin(v.stopped || g_job.stop ? "Stopping..." : "Downloading");
    int files = v.files_done + v.files_failed + v.files_absent;
    float f = v.todo_bytes ? (float)((double)v.done_bytes / (double)v.todo_bytes)       // sizes unknown (the game's
            : v.todo ? (float)files / (float)v.todo : 0;                               // list): by files
    ui_bar(40, 90, UI_W - 80, 22, f);
    gb(a, sizeof a, v.done_bytes);
    gb(b, sizeof b, v.todo_bytes);
    ui_text(40, 126, UI_FG, "%d of %d files    %s of about %s    %.0f%%", files, v.todo, a, b, f > 1 ? 100.0 : f * 100.0);
    if (g_speed > 1024) {
        double left = v.todo_bytes > v.done_bytes ? (double)(v.todo_bytes - v.done_bytes) / g_speed : 0;
        int mins = (int)(left / 60);
        ui_text(40, 156, UI_FG, "%.1f MB/s    about %dh %02dm left", g_speed / (1 << 20), mins / 60, mins % 60);
    } else {
        ui_text(40, 156, UI_DIM, "Measuring the speed...");
    }
    for (int i = 0; i < JOB_WORKERS; i++)
        if (v.current[i][0]) ui_text(40, 206 + i * 28, UI_DIM, "%.74s", v.current[i]);
    int y = 310;
    if (v.waiting_wifi) { ui_text(40, y, UI_ERR, "Waiting for Wi-Fi... (it goes on by itself once connected)"); y += 30; }
    if (v.files_failed) { ui_text(40, y, UI_ERR, "%d files failed (start again later to retry them)", v.files_failed); y += 30; }
    if (v.files_absent) { ui_text(40, y, UI_DIM, "%d files are not on the server", v.files_absent); y += 30; }
    ui_text(40, UI_H - 100, UI_DIM, "Don't press the PS button: the download only runs in this app.");
    if (v.replace_all) ui_text(40, 280, UI_DIM, "Replacing everything: files already there are downloaded again.");
    if (g_stop_asked && now - g_stop_asked < 3000 && !g_job.stop) ui_text(40, UI_H - 72, UI_SEL, "Press O again to stop.");
    help("Triangle: screen off (any button: on again)    O: stop");
    return DOWNLOAD;
}

Screen screen_done(void) {
    JobView v;
    job_view(&g_job, &v);
    char a[32];
    gb(a, sizeof a, v.done_bytes);
    ui_begin(v.stopped ? "Stopped" : v.files_failed ? "Finished, with some failures" : "Finished");
    ui_text(40, 90, UI_FG, "Downloaded: %d files (%s)", v.files_done, a);
    if (v.files_failed) ui_text(40, 122, UI_ERR, "Failed: %d (start again to retry them)", v.files_failed);
    if (v.files_absent) ui_text(40, 154, UI_DIM, "Not on the server: %d", v.files_absent);
    if (v.stopped) ui_text(40, 186, UI_FG, "What is downloaded stays. Start again to go on.");
    ui_text(40, 240, UI_DIM, "List: ux0:data/tsto-vita/dlc-download-report.txt");
    ui_text(40, 268, UI_DIM, "Log:  ux0:data/tsto-vita/content-log.txt");
    if (!v.stopped && !v.files_failed) ui_text(40, 320, UI_OK, "You can start TSTO Vita now.");
    if (v.from_list && v.files_absent) ui_text(40, 350, UI_DIM, "Files the server doesn't have stay in missing-content.txt.");
    help("X: back to the menu    START: exit");
    if (pressed(SCE_CTRL_START)) { log_close(); sceKernelExitProcess(0); }
    if (pressed(SCE_CTRL_CROSS)) return MENU;
    return DONE;
}


Screen screen_download(bool begins) {
    if (begins) { g_speed = 0; g_speed_t = 0; g_stop_asked = 0; }
    const Screen next = download();
    if (next != DOWNLOAD) screen_on();
    return next;
}
bool screen_is_off(void) { return g_screen_off; }
