// The screen (see ui.h). The font: DejaVu Sans Mono.
#include "ui.h"
#include "font.h"
#include <psp2/display.h>
#include <psp2/kernel/sysmem.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define FB_SIZE (2 * 1024 * 1024)                 // 960*544*4 rounded up to 256 KB blocks

static uint32_t *g_fb[2];
static int g_back;

bool ui_init(void) {
    for (int i = 0; i < 2; i++) {
        SceUID b = sceKernelAllocMemBlock(i ? "content_fb1" : "content_fb0", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, FB_SIZE, NULL);
        if (b < 0) return false;
        sceKernelGetMemBlockBase(b, (void **)&g_fb[i]);
    }
    g_back = 1;
    return true;
}

void ui_rect(int x, int y, int w, int h, uint32_t c) {
    uint32_t *fb = g_fb[g_back];
    for (int yy = y < 0 ? 0 : y; yy < y + h && yy < UI_H; yy++)
        for (int xx = x < 0 ? 0 : x; xx < x + w && xx < UI_W; xx++) fb[yy * UI_W + xx] = c;
}

static void put_char(int x, int y, char ch, uint32_t color) {
    if (ch < FONT_FIRST || ch >= FONT_FIRST + FONT_COUNT) ch = '?';
    const unsigned char *g = g_font[ch - FONT_FIRST];
    uint32_t *fb = g_fb[g_back];
    for (int r = 0; r < FONT_H && y + r < UI_H; r++) {
        uint32_t *row = fb + (y + r) * UI_W;
        for (int c = 0; c < FONT_W && x + c < UI_W; c++) {
            unsigned a = g[r * FONT_W + c];
            if (!a) continue;
            uint32_t bg = row[x + c], out = 0xFF000000;
            for (int sh = 0; sh < 24; sh += 8) {
                unsigned fc = (color >> sh) & 255, bc = (bg >> sh) & 255;
                out |= ((fc * a + bc * (255 - a)) / 255) << sh;
            }
            row[x + c] = out;
        }
    }
}

void ui_text(int x, int y, uint32_t color, const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    for (const char *s = buf; *s && x <= UI_W - FONT_W; s++, x += FONT_W) put_char(x, y, *s, color);
}

void ui_begin(const char *title) {
    ui_rect(0, 0, UI_W, UI_H, UI_BG);
    ui_text(40, 22, UI_ACCENT, "%s", title);
    ui_rect(40, 56, UI_W - 80, 2, UI_ACCENT);
}


void ui_bar(int x, int y, int w, int h, float f) {
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    ui_rect(x, y, w, h, 0xFF3A2A22);
    ui_rect(x, y, (int)((float)w * f), h, UI_ACCENT);
}

void ui_end(void) {
    SceDisplayFrameBuf fb = { sizeof fb, g_fb[g_back], UI_W, SCE_DISPLAY_PIXELFORMAT_A8B8G8R8, UI_W, UI_H };
    sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
    sceDisplayWaitVblankStart();
    g_back ^= 1;
}
