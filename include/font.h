#ifndef TATE_FONT_H
#define TATE_FONT_H

#include <stdint.h>
#include <stdbool.h>

typedef struct {
    int width;
    int height;
    int stride_px;
    uint32_t *fb;
    int rotation; /* 0 = landscape (1280x720), 1 = tate 90 CW (720x1280), 2 = tate 270 CW (720x1280) */
} Canvas;

bool font_init(void);
void font_exit(void);

/* Measure UTF-8 string width at given pixel height */
int font_measure(const char *utf8, int size_px);

/* Draw UTF-8 string onto rotated Canvas */
void font_draw(Canvas *c, int x, int y, const char *utf8, int size_px, uint32_t abgr_color);

/* UTF-8 helper: returns codepoint and advances *p */
uint32_t utf8_next(const char **p);

/* Canvas drawing helpers */
void canvas_clear(Canvas *c, uint32_t abgr);
void canvas_rect(Canvas *c, int x, int y, int w, int h, uint32_t abgr);
void canvas_rect_outline(Canvas *c, int x, int y, int w, int h, int t, uint32_t abgr);
void canvas_pixel(Canvas *c, int x, int y, uint32_t abgr);
void canvas_blend_pixel(Canvas *c, int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a);

#define RGBA8(r, g, b, a) ((uint32_t)(((a) << 24) | ((b) << 16) | ((g) << 8) | (r)))

#endif

