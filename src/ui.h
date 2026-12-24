#pragma once
// A plain screen drawn by the CPU: two framebuffers, text and bars.
#include <stdbool.h>
#include <stdint.h>

#define UI_W 960
#define UI_H 544
// ABGR
#define UI_BG 0xFF2A1A12
#define UI_FG 0xFFF0F0F0
#define UI_DIM 0xFFA09080
#define UI_ACCENT 0xFF4FC3F7
#define UI_SEL 0xFF60E0FF
#define UI_ERR 0xFF6B6BFF
#define UI_OK 0xFF70E070

bool ui_init(void);
void ui_begin(const char *title);                 // clears the hidden buffer
void ui_text(int x, int y, uint32_t color, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
void ui_rect(int x, int y, int w, int h, uint32_t color);
void ui_bar(int x, int y, int w, int h, float fraction);
void ui_end(void);                                // shows it
