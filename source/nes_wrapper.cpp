#include "nes_wrapper.h"
#include "Nes_Emu.h"
#include "Data_Reader.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Nes_Emu *g_emu = NULL;
static uint8_t g_frame_buf[256 * 256];
static short g_mono_buf[4096];

bool nes_emu_init(void) {
    if (g_emu) return true;
    g_emu = new Nes_Emu();
    if (!g_emu) return false;
    g_emu->set_sample_rate(48000);
    g_emu->set_pixels(g_frame_buf, 256);
    return true;
}

void nes_emu_unload(void) {
    if (g_emu) {
        g_emu->close();
    }
}

void nes_emu_exit(void) {
    if (g_emu) {
        delete g_emu;
        g_emu = NULL;
    }
}

bool nes_emu_load(const char *path) {
    if (!nes_emu_init()) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 16) { fclose(f); return false; }
    uint8_t *rom = (uint8_t *)malloc((size_t)sz);
    if (!rom) { fclose(f); return false; }
    fread(rom, 1, (size_t)sz, f);
    fclose(f);

    Mem_File_Reader reader(rom, sz);
    const char *err = g_emu->load_ines(reader);
    free(rom);
    return (err == NULL);
}

bool nes_emu_is_loaded(void) {
    return g_emu != NULL;
}

void nes_emu_step(uint32_t joy1, uint32_t *fb_out, int stride_px, int16_t *stereo_out, int *out_frames, int max_frames) {
    if (!g_emu || !fb_out) {
        if (out_frames) *out_frames = 0;
        return;
    }
    g_emu->emulate_frame((int)joy1, 0);
    const Nes_Emu::frame_t &fr = g_emu->frame();

    /* Build 256-entry ABGR palette */
    uint32_t pal[256];
    for (int i = 0; i < 256; i++) {
        int ci = fr.palette[i];
        if (ci < 0 || ci >= Nes_Emu::color_table_size) ci = 0;
        const Nes_Emu::rgb_t &c = Nes_Emu::nes_colors[ci];
        pal[i] = ((uint32_t)255 << 24) | ((uint32_t)c.blue << 16) | ((uint32_t)c.green << 8) | (uint32_t)c.red;
    }

    /* Draw 256x240 scaled 3x -> 768x720 centered at x=256 on 1280x720 */
    const int ox = 256;
    for (int y = 0; y < 240; y++) {
        const uint8_t *src = fr.pixels + y * fr.pitch;
        int dy = y * 3;
        uint32_t *r0 = fb_out + (dy + 0) * stride_px + ox;
        uint32_t *r1 = fb_out + (dy + 1) * stride_px + ox;
        uint32_t *r2 = fb_out + (dy + 2) * stride_px + ox;
        for (int x = 0; x < 256; x++) {
            uint32_t col = pal[src[x]];
            int dx = x * 3;
            r0[dx] = r0[dx + 1] = r0[dx + 2] = col;
            r1[dx] = r1[dx + 1] = r1[dx + 2] = col;
            r2[dx] = r2[dx + 1] = r2[dx + 2] = col;
        }
    }

    long n = g_emu->read_samples(g_mono_buf, max_frames < 4096 ? max_frames : 4096);
    if (stereo_out && out_frames) {
        for (long i = 0; i < n; i++) {
            stereo_out[i * 2 + 0] = g_mono_buf[i];
            stereo_out[i * 2 + 1] = g_mono_buf[i];
        }
        *out_frames = (int)n;
    }
}

