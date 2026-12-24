#pragma once
// The screens, and those of a download (download.c). Each draws itself and says which comes next.
#include "job.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { MENU, HELP, WORKING, RESULT, MISSING, LANGUAGES, PLAN, READY, DOWNLOAD, DONE } Screen;

extern uint32_t g_pressed;                       // the buttons that went down since the last time
bool pressed(uint32_t buttons);
void help(const char *text);                     // the line at the bottom

extern Choice g_choice;                          // kept between runs
extern Job g_job;
void settings_load(void);
void settings_save(void);
int chosen_languages(void);
const char *languages_text(char *buf, size_t n);

Screen screen_languages(void);
Screen screen_plan(void);
Screen screen_ready(void);
Screen screen_download(bool begins);
Screen screen_done(void);
bool screen_is_off(void);                        // nothing to draw
void keep_awake(void);                           // no sleep, no dimming
