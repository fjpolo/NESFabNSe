#include "font.h"
#include <switch.h>
#include <stdlib.h>
#include <string.h>

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

static stbtt_fontinfo g_tt;
static bool g_has_tt = false;
static bool g_pl_init = false;

/* Simple LRU/direct-mapped glyph cache for fast page rendering */
#define GLYPH_CACHE_SIZE 1024
typedef struct {
    uint32_t codepoint;
    int size_px;
    int w, h, xoff, yoff, adv;
    uint8_t *bmp;
    bool valid;
} CachedGlyph;

static CachedGlyph g_cache[GLYPH_CACHE_SIZE];

static void clear_glyph_cache(void) {
    for (int i = 0; i < GLYPH_CACHE_SIZE; i++) {
        if (g_cache[i].bmp) {
            free(g_cache[i].bmp);
            g_cache[i].bmp = NULL;
        }
        g_cache[i].valid = false;
    }
}

bool font_init(void) {
    memset(g_cache, 0, sizeof(g_cache));
    Result rc = plInitialize(PlServiceType_User);
    if (R_SUCCEEDED(rc)) {
        g_pl_init = true;
        PlFontData font;
        if (R_SUCCEEDED(plGetSharedFontByType(&font, PlSharedFontType_Standard))) {
            if (stbtt_InitFont(&g_tt, (const unsigned char *)font.address, 0)) {
                g_has_tt = true;
            }
        }
    }
    return g_has_tt;
}

void font_exit(void) {
    clear_glyph_cache();
    if (g_pl_init) {
        plExit();
        g_pl_init = false;
    }
}

uint32_t utf8_next(const char **p) {
    const uint8_t *s = (const uint8_t *)(*p);
    uint32_t c = *s;
    if (c == 0) return 0;
    if (c < 0x80) {
        (*p)++;
        return c;
    } else if ((c & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
        *p += 2;
        return ((c & 0x1F) << 6) | (s[1] & 0x3F);
    } else if ((c & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        *p += 3;
        return ((c & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F);
    } else if ((c & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
        *p += 4;
        return ((c & 0x07) << 18) | ((s[1] & 0x3F) << 12) | ((s[2] & 0x3F) << 6) | (s[3] & 0x3F);
    }
    (*p)++;
    return '?';
}

static const CachedGlyph *get_glyph(uint32_t cp, int size_px) {
    uint32_t idx = (cp * 2654435761u ^ (uint32_t)size_px * 131u) & (GLYPH_CACHE_SIZE - 1);
    CachedGlyph *g = &g_cache[idx];
    if (g->valid && g->codepoint == cp && g->size_px == size_px) {
        return g;
    }
    if (g->bmp) {
        free(g->bmp);
        g->bmp = NULL;
    }
    g->codepoint = cp;
    g->size_px = size_px;
    g->valid = true;

    float scale = stbtt_ScaleForPixelHeight(&g_tt, (float)size_px);
    int adv = 0, lsb = 0;
    stbtt_GetCodepointHMetrics(&g_tt, (int)cp, &adv, &lsb);
    g->adv = (int)(adv * scale + 0.5f);

    int x0, y0, x1, y1;
    stbtt_GetCodepointBitmapBox(&g_tt, (int)cp, scale, scale, &x0, &y0, &x1, &y1);
    g->w = x1 - x0;
    g->h = y1 - y0;
    g->xoff = x0;
    g->yoff = y0;
    if (g->w > 0 && g->h > 0) {
        g->bmp = (uint8_t *)malloc((size_t)(g->w * g->h));
        if (g->bmp) {
            stbtt_MakeCodepointBitmap(&g_tt, g->bmp, g->w, g->h, g->w, scale, scale, (int)cp);
        }
    }
    return g;
}

int font_measure(const char *utf8, int size_px) {
    if (!utf8) return 0;
    if (!g_has_tt) {
        int n = 0;
        const char *p = utf8;
        while (utf8_next(&p)) n++;
        return n * (size_px / 2 + 2);
    }
    int w = 0;
    const char *p = utf8;
    uint32_t cp;
    while ((cp = utf8_next(&p)) != 0) {
        if (cp == '\n' || cp == '\r') continue;
        const CachedGlyph *g = get_glyph(cp, size_px);
        w += g->adv;
    }
    return w;
}

void canvas_pixel(Canvas *c, int x, int y, uint32_t abgr) {
    if ((unsigned)x >= (unsigned)c->width || (unsigned)y >= (unsigned)c->height) return;
    int px, py;
    if (c->rotation == 0) {
        px = x; py = y;
    } else if (c->rotation == 1) {
        /* 90 deg CW: logical (720x1280) -> physical (1280x720) */
        px = 1279 - y;
        py = x;
    } else {
        /* 270 deg CW: logical (720x1280) -> physical (1280x720) */
        px = y;
        py = 719 - x;
    }
    c->fb[py * c->stride_px + px] = abgr;
}

void canvas_blend_pixel(Canvas *c, int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (a == 0) return;
    if ((unsigned)x >= (unsigned)c->width || (unsigned)y >= (unsigned)c->height) return;
    int px, py;
    if (c->rotation == 0) {
        px = x; py = y;
    } else if (c->rotation == 1) {
        px = 1279 - y;
        py = x;
    } else {
        px = y;
        py = 719 - x;
    }
    uint32_t *dst_p = &c->fb[py * c->stride_px + px];
    if (a >= 250) {
        *dst_p = RGBA8(r, g, b, 255);
        return;
    }
    uint32_t dst = *dst_p;
    uint32_t dr = dst & 0xFF;
    uint32_t dg = (dst >> 8) & 0xFF;
    uint32_t db = (dst >> 16) & 0xFF;
    uint32_t inv = 255 - a;
    uint32_t rr = (r * a + dr * inv) / 255;
    uint32_t gg = (g * a + dg * inv) / 255;
    uint32_t bb = (b * a + db * inv) / 255;
    *dst_p = RGBA8(rr, gg, bb, 255);
}

void canvas_clear(Canvas *c, uint32_t abgr) {
    int total = 720 * c->stride_px;
    for (int i = 0; i < total; i++) {
        c->fb[i] = abgr;
    }
}

void canvas_rect(Canvas *c, int x, int y, int w, int h, uint32_t abgr) {
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > c->width ? c->width : x + w;
    int y1 = y + h > c->height ? c->height : y + h;
    for (int yy = y0; yy < y1; yy++) {
        for (int xx = x0; xx < x1; xx++) {
            canvas_pixel(c, xx, yy, abgr);
        }
    }
}

void canvas_rect_outline(Canvas *c, int x, int y, int w, int h, int t, uint32_t abgr) {
    canvas_rect(c, x, y, w, t, abgr);
    canvas_rect(c, x, y + h - t, w, t, abgr);
    canvas_rect(c, x, y, t, h, abgr);
    canvas_rect(c, x + w - t, y, t, h, abgr);
}

void font_draw(Canvas *c, int x, int y, const char *utf8, int size_px, uint32_t abgr_color) {
    if (!utf8 || !g_has_tt) return;
    uint8_t r = abgr_color & 0xFF;
    uint8_t gcol = (abgr_color >> 8) & 0xFF;
    uint8_t b = (abgr_color >> 16) & 0xFF;

    float scale = stbtt_ScaleForPixelHeight(&g_tt, (float)size_px);
    int ascent = 0, descent = 0, linegap = 0;
    stbtt_GetFontVMetrics(&g_tt, &ascent, &descent, &linegap);
    int baseline = y + (int)(ascent * scale + 0.5f);

    int cx = x;
    const char *p = utf8;
    uint32_t cp;
    while ((cp = utf8_next(&p)) != 0) {
        if (cp == '\r') continue;
        if (cp == '\n') {
            cx = x;
            baseline += size_px + 4;
            continue;
        }
        const CachedGlyph *g = get_glyph(cp, size_px);
        if (g->bmp) {
            int gx0 = cx + g->xoff;
            int gy0 = baseline + g->yoff;
            for (int row = 0; row < g->h; row++) {
                int dy = gy0 + row;
                if (dy < 0 || dy >= c->height) continue;
                for (int col = 0; col < g->w; col++) {
                    uint8_t a = g->bmp[row * g->w + col];
                    if (a > 8) {
                        canvas_blend_pixel(c, gx0 + col, dy, r, gcol, b, a);
                    }
                }
            }
        }
        cx += g->adv;
    }
}

