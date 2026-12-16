#include "font.h"
#include "nes_wrapper.h"
#include "nesfab_api.h"
#include "mapfab_io.h"
#include <switch.h>
#include <dirent.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

/* ---- NES Master Palette (subset of 16 classic colors + 4-color active) ---- */
static const uint32_t NES_PAL[16] = {
    RGBA8(15, 15, 15, 255),   RGBA8(0, 30, 116, 255),   RGBA8(8, 16, 144, 255),   RGBA8(48, 0, 136, 255),
    RGBA8(168, 0, 32, 255),   RGBA8(168, 16, 0, 255),   RGBA8(136, 20, 0, 255),   RGBA8(0, 80, 0, 255),
    RGBA8(0, 120, 248, 255),  RGBA8(104, 68, 252, 255), RGBA8(248, 56, 0, 255),   RGBA8(228, 92, 16, 255),
    RGBA8(172, 124, 0, 255),  RGBA8(0, 184, 0, 255),    RGBA8(188, 188, 188, 255),RGBA8(248, 248, 248, 255)
};

typedef enum {
    TAB_FILES = 0,
    TAB_CODE,
    TAB_CHR,
    TAB_MAP,
    TAB_EXAMPLES,
    TAB_EMU,
    TAB_COUNT
} TabMode;

static bool g_emu_running = false;
static char g_nes_roms[128][512];
static int g_nes_count = 0;
static int g_nes_sel = 0;
static int g_nes_scroll = 0;

static void scan_nes_dir(const char *dir, int depth) {
    if (depth > 4 || g_nes_count >= 128) return;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && g_nes_count < 128) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        if (strncmp(e->d_name, "._", 2) == 0) continue;
        char full[600];
        if (strcmp(dir, "sdmc:/") == 0) snprintf(full, sizeof(full), "sdmc:/%s", e->d_name);
        else snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (strcasecmp(e->d_name, "Nintendo") != 0 && strcasecmp(e->d_name, "emuMMC") != 0 &&
                strcasecmp(e->d_name, "atmosphere") != 0 && strcasecmp(e->d_name, "ounce2nx") != 0) {
                scan_nes_dir(full, depth + 1);
            }
        } else {
            size_t l = strlen(e->d_name);
            if (l > 4 && strcasecmp(e->d_name + l - 4, ".nes") == 0) {
                snprintf(g_nes_roms[g_nes_count++], 512, "%s", full);
            }
        }
    }
    closedir(d);
}

/* ---- File Manager ---- */
#define MAX_FILES 256
typedef struct {
    char name[128];
    bool is_dir;
    size_t size;
} FileItem;

static char g_cur_dir[512] = "sdmc:/nesfab";
static char g_proj_dir[512] = "sdmc:/nesfab";
static FileItem g_files[MAX_FILES];
static int g_file_count = 0;
static int g_file_sel = 0;
static int g_file_scroll = 0;

/* ---- Code Editor ---- */
#define MAX_LINES 512
#define LINE_LEN 160
static char g_open_file[512] = "sdmc:/nesfab/main.fab";
static char g_lines[MAX_LINES][LINE_LEN];
static int g_line_count = 0;
static int g_line_sel = 0;
static int g_line_scroll = 0;
static bool g_code_dirty = false;

/* ---- CHR Tile & Sprite Editor (64 tiles, 8x8, 2bpp 0..3) ---- */
#define NUM_TILES 64
static uint8_t g_chr[NUM_TILES][8][8];
static uint8_t g_pal_idx[4] = {0, 8, 13, 15};
static int g_cur_tile = 0;
static int g_cur_color = 3;
static int g_px = 0, g_py = 0;

/* ---- MapFab Full Level Editor (8 screens, 32x30, attributes, collision, flood fill) ---- */
#define MAP_W 32
#define MAP_H 30
#define NUM_SCREENS 8
static uint8_t g_map[NUM_SCREENS][MAP_H][MAP_W];
static uint8_t g_solid[NUM_SCREENS][MAP_H][MAP_W];
static uint8_t g_attr[NUM_SCREENS][MAP_H][MAP_W];
static int g_cur_screen = 0;
static int g_cur_attr = 0;
static int g_map_tool = 0; /* 0 = Pencil, 1 = Fill, 2 = Solid */
static int g_mx = 0, g_my = 0;

/* ---- Examples Browser ---- */
static FileItem g_ex[64];
static int g_ex_count = 0;
static int g_ex_sel = 0;
static int g_ex_scroll = 0;

static char g_status[128] = "NESFabNSE Studio Ready | Touch + Gamepad";

static bool prompt_kbd(const char *hdr, const char *init, char *out, size_t sz) {
    SwkbdConfig kbd;
    if (R_FAILED(swkbdCreate(&kbd, 0))) return false;
    swkbdConfigMakePresetDefault(&kbd);
    swkbdConfigSetHeaderText(&kbd, hdr);
    if (init && init[0]) swkbdConfigSetInitialText(&kbd, init);
    swkbdConfigSetStringLenMax(&kbd, (u32)(sz - 1));
    out[0] = '\0';
    Result rc = swkbdShow(&kbd, out, sz);
    swkbdClose(&kbd);
    return R_SUCCEEDED(rc);
}

static int cmp_file(const void *a, const void *b) {
    const FileItem *fa = (const FileItem *)a;
    const FileItem *fb = (const FileItem *)b;
    if (fa->is_dir != fb->is_dir) return fa->is_dir ? -1 : 1;
    return strcasecmp(fa->name, fb->name);
}

static void refresh_dir(const char *dir, FileItem *out, int *cnt, int max_n) {
    *cnt = 0;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && *cnt < max_n) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        if (strncmp(e->d_name, "._", 2) == 0) continue;
        char full[600];
        snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        FileItem *it = &out[*cnt];
        snprintf(it->name, sizeof(it->name), "%s", e->d_name);
        it->is_dir = S_ISDIR(st.st_mode);
        it->size = (size_t)st.st_size;
        (*cnt)++;
    }
    closedir(d);
    if (*cnt > 1) qsort(out, (size_t)*cnt, sizeof(FileItem), cmp_file);
}

static void copy_file_raw(const char *src, const char *dst) {
    FILE *fi = fopen(src, "rb");
    if (!fi) return;
    FILE *fo = fopen(dst, "wb");
    if (!fo) { fclose(fi); return; }
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), fi)) > 0) fwrite(buf, 1, n, fo);
    fclose(fi);
    fclose(fo);
}

static void draw_loading_frame(Framebuffer *fb, const char *item, int tick) {
    uint32_t stride_bytes = 0;
    uint32_t *ptr = (uint32_t *)framebufferBegin(fb, &stride_bytes);
    Canvas cv = {1280, 720, (int)(stride_bytes / 4), ptr, 0};
    canvas_clear(&cv, RGBA8(16, 18, 24, 255));
    canvas_rect(&cv, 340, 250, 600, 200, RGBA8(28, 32, 44, 255));
    canvas_rect_outline(&cv, 340, 250, 600, 200, 3, RGBA8(80, 200, 255, 255));

    static const char *dots[4] = {"LOADING", "LOADING.", "LOADING..", "LOADING..."};
    font_draw(&cv, 540, 285, dots[tick & 3], 30, RGBA8(80, 200, 255, 255));
    if (item && item[0]) {
        char msg[80];
        snprintf(msg, sizeof(msg), "%.50s", item);
        font_draw(&cv, 380, 340, msg, 18, RGBA8(220, 228, 245, 255));
    }
    /* Animated progress bar */
    canvas_rect(&cv, 380, 388, 520, 24, RGBA8(18, 20, 28, 255));
    int bx = (tick * 48) % 420;
    canvas_rect(&cv, 380 + bx, 388, 100, 24, RGBA8(80, 200, 255, 255));
    framebufferEnd(fb);
}

static void copy_dir_rec(const char *src, const char *dst, Framebuffer *fb, int *tick) {
    mkdir(dst, 0777);
    DIR *d = opendir(src);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        char s[600], t[600];
        snprintf(s, sizeof(s), "%s/%s", src, e->d_name);
        snprintf(t, sizeof(t), "%s/%s", dst, e->d_name);
        struct stat st;
        if (stat(s, &st) != 0) continue;
        if (fb) draw_loading_frame(fb, e->d_name, (*tick)++);
        if (S_ISDIR(st.st_mode)) copy_dir_rec(s, t, fb, tick);
        else copy_file_raw(s, t);
    }
    closedir(d);
}

static void load_code_file(const char *path) {
    snprintf(g_open_file, sizeof(g_open_file), "%s", path);
    g_line_count = 0; g_line_sel = 0; g_line_scroll = 0; g_code_dirty = false;
    FILE *f = fopen(path, "r");
    if (!f) {
        strcpy(g_lines[0], "// New NESFab file");
        g_line_count = 1;
        return;
    }
    while (g_line_count < MAX_LINES && fgets(g_lines[g_line_count], LINE_LEN, f)) {
        size_t l = strlen(g_lines[g_line_count]);
        while (l > 0 && (g_lines[g_line_count][l - 1] == '\n' || g_lines[g_line_count][l - 1] == '\r')) {
            g_lines[g_line_count][--l] = '\0';
        }
        g_line_count++;
    }
    fclose(f);
    if (g_line_count == 0) { g_lines[0][0] = '\0'; g_line_count = 1; }
}

static void save_code_file(void) {
    FILE *f = fopen(g_open_file, "w");
    if (!f) return;
    for (int i = 0; i < g_line_count; i++) fprintf(f, "%s\n", g_lines[i]);
    fclose(f);
    g_code_dirty = false;
    snprintf(g_status, sizeof(g_status), "Saved %s", g_open_file);
}

static void export_chr_and_map(void) {
    mkdir(g_proj_dir, 0777);
    char chr_p[600], map_p[600];
    snprintf(chr_p, sizeof(chr_p), "%s/tiles.chr", g_proj_dir);
    snprintf(map_p, sizeof(map_p), "%s/level_map.fab", g_proj_dir);
    /* Export 1KB CHR (64 tiles * 16 bytes) */
    FILE *fc = fopen(chr_p, "wb");
    if (fc) {
        for (int t = 0; t < NUM_TILES; t++) {
            uint8_t plane0[8] = {0}, plane1[8] = {0};
            for (int y = 0; y < 8; y++) {
                for (int x = 0; x < 8; x++) {
                    uint8_t v = g_chr[t][y][x] & 3;
                    if (v & 1) plane0[y] |= (uint8_t)(1 << (7 - x));
                    if (v & 2) plane1[y] |= (uint8_t)(1 << (7 - x));
                }
            }
            fwrite(plane0, 1, 8, fc);
            fwrite(plane1, 1, 8, fc);
        }
        fclose(fc);
    }
    /* Save MapFab JSON format */
    char mfj_p[600];
    snprintf(mfj_p, sizeof(mfj_p), "%s/level.mapfab.json", g_proj_dir);
    MapFabProject mp;
    memset(&mp, 0, sizeof(mp));
    mp.num_levels = NUM_SCREENS;
    memcpy(mp.tiles, g_map, sizeof(g_map));
    memcpy(mp.solid, g_solid, sizeof(g_solid));
    memcpy(mp.attr, g_attr, sizeof(g_attr));
    mapfab_save_json(mfj_p, &mp, "tiles.chr");

    /* Save binary .mapfab */
    char mfb_p[600];
    snprintf(mfb_p, sizeof(mfb_p), "%s/level.mapfab", g_proj_dir);
    FILE *fbm = fopen(mfb_p, "wb");
    if (fbm) {
        fwrite(g_map, 1, sizeof(g_map), fbm);
        fwrite(g_solid, 1, sizeof(g_solid), fbm);
        fwrite(g_attr, 1, sizeof(g_attr), fbm);
        fclose(fbm);
    }
    /* Export MapFab-ready .fab tilemap + collision */
    FILE *fm = fopen(map_p, "w");
    if (fm) {
        for (int s = 0; s < NUM_SCREENS; s++) {
            fprintf(fm, "data /map\n    [] level_tiles_%d\n", s);
            for (int y = 0; y < MAP_H; y++) {
                fprintf(fm, "        (");
                for (int x = 0; x < MAP_W; x++) {
                    fprintf(fm, "%d%s", g_map[s][y][x], (x + 1 < MAP_W) ? ", " : "");
                }
                fprintf(fm, ")\n");
            }
            fprintf(fm, "data /map\n    [] level_solid_%d\n", s);
            for (int y = 0; y < MAP_H; y++) {
                fprintf(fm, "        (");
                for (int x = 0; x < MAP_W; x++) {
                    fprintf(fm, "%d%s", g_solid[s][y][x], (x + 1 < MAP_W) ? ", " : "");
                }
                fprintf(fm, ")\n");
            }
        }
        fclose(fm);
    }
    snprintf(g_status, sizeof(g_status), "Saved MapFab + .chr to %s", g_proj_dir);
}

static void map_flood_fill(int s, int sx, int sy, uint8_t target, uint8_t rep) {
    if (target == rep) return;
    static int qx[MAP_W * MAP_H], qy[MAP_W * MAP_H];
    int head = 0, tail = 0;
    qx[tail] = sx; qy[tail] = sy; tail++;
    while (head < tail) {
        int x = qx[head], y = qy[head]; head++;
        if (x < 0 || x >= MAP_W || y < 0 || y >= MAP_H) continue;
        if (g_map[s][y][x] != target) continue;
        g_map[s][y][x] = rep;
        g_attr[s][y][x] = (uint8_t)g_cur_attr;
        if (tail + 4 < MAP_W * MAP_H) {
            qx[tail] = x + 1; qy[tail++] = y;
            qx[tail] = x - 1; qy[tail++] = y;
            qx[tail] = x;     qy[tail++] = y + 1;
            qx[tail] = x;     qy[tail++] = y - 1;
        }
    }
}

static bool find_cfg_in_dir(const char *dir, char *out, size_t out_sz) {
    DIR *d = opendir(dir);
    if (!d) return false;
    struct dirent *e;
    bool found = false;
    while ((e = readdir(d)) != NULL) {
        size_t l = strlen(e->d_name);
        if (l > 4 && strcasecmp(e->d_name + l - 4, ".cfg") == 0) {
            snprintf(out, out_sz, "%s/%s", dir, e->d_name);
            found = true;
            break;
        }
    }
    closedir(d);
    return found;
}

static void compile_and_run_project(Framebuffer *fb) {
    if (g_code_dirty) save_code_file();
    char cfg[600] = {0};
    if (!find_cfg_in_dir(g_proj_dir, cfg, sizeof(cfg)) && !find_cfg_in_dir(g_cur_dir, cfg, sizeof(cfg))) {
        snprintf(g_status, sizeof(g_status), "No .cfg found in %s", g_proj_dir);
        return;
    }
    draw_loading_frame(fb, cfg, 1);
    char nes_out[512] = {0}, err[256] = {0};
    if (nesfab_compile_cfg(cfg, nes_out, sizeof(nes_out), err, sizeof(err))) {
        snprintf(g_status, sizeof(g_status), "Compiled %s!", nes_out);
        if (nes_emu_load(nes_out)) g_emu_running = true;
    } else {
        snprintf(g_status, sizeof(g_status), "Compile err: %.100s", err);
    }
}

static void create_new_project(const char *name) {
    mkdir("sdmc:/nesfab", 0777);
    char pdir[512], cfg[600], fab[600];
    snprintf(pdir, sizeof(pdir), "sdmc:/nesfab/%s", name);
    mkdir(pdir, 0777);
    snprintf(g_proj_dir, sizeof(g_proj_dir), "%s", pdir);
    snprintf(g_cur_dir, sizeof(g_cur_dir), "%s", pdir);

    snprintf(cfg, sizeof(cfg), "%s/%s.cfg", pdir, name);
    FILE *fc = fopen(cfg, "w");
    if (fc) {
        fprintf(fc, "mapper = NROM\noutput = %s.nes\ninput = main.fab\n", name);
        fclose(fc);
    }
    snprintf(fab, sizeof(fab), "%s/main.fab", pdir);
    FILE *ff = fopen(fab, "w");
    if (ff) {
        fprintf(ff,
            "fn main()\n"
            "    palette = default_palette\n"
            "    ppu_upload_palette()\n"
            "    {PPUMASK}(PPUMASK_BG_ON | PPUMASK_NO_CLIP)\n"
            "    {PPUCTRL}(PPUCTRL_NMI_ON)\n"
            "    while true\n"
            "        nmi\n");
        fclose(ff);
    }
    export_chr_and_map();
    load_code_file(fab);
    refresh_dir(g_cur_dir, g_files, &g_file_count, MAX_FILES);
    g_file_sel = 0;
    snprintf(g_status, sizeof(g_status), "Created project '%s'!", name);
}

static void init_sample_chr(void) {
    /* Tile 1: brick, Tile 2: smiley/player */
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
            g_chr[1][y][x] = (y == 0 || y == 4 || x == ((y < 4) ? 0 : 4)) ? 1 : 2;
        }
    }
    static const uint8_t sm[8][8] = {
        {0,0,3,3,3,3,0,0}, {0,3,2,2,2,2,3,0}, {3,2,1,2,2,1,2,3}, {3,2,2,2,2,2,2,3},
        {3,2,1,2,2,1,2,3}, {3,2,2,1,1,2,2,3}, {0,3,2,2,2,2,3,0}, {0,0,3,3,3,3,0,0}
    };
    memcpy(g_chr[2], sm, sizeof(sm));
}

int main(int argc, char *argv[]) {
    (void)argc; (void)argv;
    NWindow *win = nwindowGetDefault();
    Framebuffer fb;
    framebufferCreate(&fb, win, 1280, 720, PIXEL_FORMAT_RGBA_8888, 2);
    framebufferMakeLinear(&fb);
    font_init();
    romfsInit();

    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    hidInitializeTouchScreen();

    mkdir("sdmc:/nesfab", 0777);
    init_sample_chr();
    refresh_dir(g_cur_dir, g_files, &g_file_count, MAX_FILES);
    refresh_dir("romfs:/examples", g_ex, &g_ex_count, 64);
    scan_nes_dir("sdmc:/roms/nes", 0);
    scan_nes_dir("sdmc:/nesfab", 0);

    audoutInitialize();
    audoutStartAudioOut();
    #define EMU_ABUF_SZ ((4096 * 2 * 2 + 0xFFF) & ~0xFFF)
    int16_t *abuf0 = (int16_t *)memalign(0x1000, EMU_ABUF_SZ);
    int16_t *abuf1 = (int16_t *)memalign(0x1000, EMU_ABUF_SZ);
    memset(abuf0, 0, EMU_ABUF_SZ);
    memset(abuf1, 0, EMU_ABUF_SZ);
    AudioOutBuffer emu_abuf[2];
    emu_abuf[0] = (AudioOutBuffer){.next=NULL, .buffer=abuf0, .buffer_size=EMU_ABUF_SZ, .data_size=800*4, .data_offset=0};
    emu_abuf[1] = (AudioOutBuffer){.next=NULL, .buffer=abuf1, .buffer_size=EMU_ABUF_SZ, .data_size=800*4, .data_offset=0};
    int cur_abuf = 0;

    TabMode tab = TAB_FILES;
    bool touch_down = false;
    const char *tab_names[TAB_COUNT] = {"Files", "Code+Kbd", "CHR Tiles", "MapFab", "Examples", "NES Emu"};

    while (appletMainLoop()) {
        padUpdate(&pad);
        uint64_t kDown = padGetButtonsDown(&pad);
        uint64_t kHeld = padGetButtons(&pad);

        if (g_emu_running) {
            if ((kHeld & HidNpadButton_ZL) && (kHeld & HidNpadButton_ZR)) {
                g_emu_running = false;
                nes_emu_unload();
                continue;
            }
            uint32_t joy = 0;
            if (kHeld & HidNpadButton_A) joy |= (1 << 0);
            if (kHeld & HidNpadButton_B) joy |= (1 << 1);
            if (kHeld & HidNpadButton_Minus) joy |= (1 << 2);
            if (kHeld & HidNpadButton_Plus)  joy |= (1 << 3);
            if (kHeld & HidNpadButton_AnyUp)    joy |= (1 << 4);
            if (kHeld & HidNpadButton_AnyDown)  joy |= (1 << 5);
            if (kHeld & HidNpadButton_AnyLeft)  joy |= (1 << 6);
            if (kHeld & HidNpadButton_AnyRight) joy |= (1 << 7);

            uint32_t stride_bytes = 0;
            uint32_t *fb_ptr = (uint32_t *)framebufferBegin(&fb, &stride_bytes);
            int stride_px = (int)(stride_bytes / 4);
            for (int i = 0; i < 720 * stride_px; i++) fb_ptr[i] = RGBA8(0, 0, 0, 255);

            int16_t *ab = cur_abuf == 0 ? abuf0 : abuf1;
            int out_frames = 0;
            nes_emu_step(joy, fb_ptr, stride_px, ab, &out_frames, 4096);
            font_draw(&(Canvas){1280, 720, stride_px, fb_ptr, 0}, 16, 16, "ZL+ZR: Menu", 16, RGBA8(160, 170, 190, 255));
            framebufferEnd(&fb);

            if (out_frames > 0) {
                emu_abuf[cur_abuf].data_size = (u32)(out_frames * 4);
                audoutAppendAudioOutBuffer(&emu_abuf[cur_abuf]);
                AudioOutBuffer *rel = NULL; u32 cnt = 0;
                audoutGetReleasedAudioOutBuffer(&rel, &cnt);
                cur_abuf ^= 1;
            }
            continue;
        }

        if (kDown & HidNpadButton_Plus) break;

        if (kDown & HidNpadButton_L) tab = (TabMode)((tab + TAB_COUNT - 1) % TAB_COUNT);
        if (kDown & HidNpadButton_R) tab = (TabMode)((tab + 1) % TAB_COUNT);

        HidTouchScreenState ts = {0};
        bool tap = false;
        int tx = 0, ty = 0;
        bool held_touch = false;
        if (hidGetTouchScreenStates(&ts, 1) && ts.count > 0) {
            tx = (int)ts.touches[0].x;
            ty = (int)ts.touches[0].y;
            held_touch = true;
            if (!touch_down) {
                touch_down = true;
                tap = true;
                if (ty < 64) {
                    int nt = tx / (1280 / TAB_COUNT);
                    if (nt >= 0 && nt < TAB_COUNT) tab = (TabMode)nt;
                }
            }
        } else {
            touch_down = false;
        }

        if (tab == TAB_FILES) {
            if (kDown & HidNpadButton_AnyUp && g_file_count > 0) g_file_sel = (g_file_sel + g_file_count - 1) % g_file_count;
            if (kDown & HidNpadButton_AnyDown && g_file_count > 0) g_file_sel = (g_file_sel + 1) % g_file_count;
            if (kDown & HidNpadButton_B) {
                char *sl = strrchr(g_cur_dir, '/');
                if (sl && strcmp(g_cur_dir, "sdmc:/") != 0 && sl > g_cur_dir + 5) {
                    *sl = '\0';
                    refresh_dir(g_cur_dir, g_files, &g_file_count, MAX_FILES);
                    g_file_sel = 0;
                }
            }
            if ((kDown & HidNpadButton_A) && g_file_count > 0) {
                char full[600];
                snprintf(full, sizeof(full), "%s/%s", g_cur_dir, g_files[g_file_sel].name);
                if (g_files[g_file_sel].is_dir) {
                    snprintf(g_cur_dir, sizeof(g_cur_dir), "%s", full);
                    snprintf(g_proj_dir, sizeof(g_proj_dir), "%s", full);
                    refresh_dir(g_cur_dir, g_files, &g_file_count, MAX_FILES);
                    g_file_sel = 0;
                } else {
                    size_t fl = strlen(full);
                    if (fl > 4 && strcasecmp(full + fl - 4, ".nes") == 0) {
                        if (nes_emu_load(full)) g_emu_running = true;
                        else snprintf(g_status, sizeof(g_status), "Failed to load %s", full);
                    } else if (fl > 7 && strcasecmp(full + fl - 7, ".mapfab") == 0) {
                        MapFabProject mp;
                        if (mapfab_load_file(full, &mp)) {
                            memcpy(g_map, mp.tiles, sizeof(g_map));
                            memcpy(g_solid, mp.solid, sizeof(g_solid));
                            memcpy(g_attr, mp.attr, sizeof(g_attr));
                            if (mp.has_chr) memcpy(g_chr, mp.chr, sizeof(g_chr));
                            g_cur_screen = 0;
                            snprintf(g_status, sizeof(g_status), "Loaded %s (%d levels)", g_files[g_file_sel].name, mp.num_levels);
                            tab = TAB_MAP;
                        } else {
                            snprintf(g_status, sizeof(g_status), "Failed to load %s", g_files[g_file_sel].name);
                        }
                    } else if (fl > 4 && strcasecmp(full + fl - 4, ".cfg") == 0) {
                        char nes_out[512] = {0}, err[256] = {0};
                        draw_loading_frame(&fb, g_files[g_file_sel].name, 1);
                        if (nesfab_compile_cfg(full, nes_out, sizeof(nes_out), err, sizeof(err))) {
                            snprintf(g_status, sizeof(g_status), "Compiled %s!", nes_out);
                            if (nes_emu_load(nes_out)) g_emu_running = true;
                        } else {
                            snprintf(g_status, sizeof(g_status), "Compile err: %.100s", err);
                        }
                    } else {
                        load_code_file(full);
                        tab = TAB_CODE;
                    }
                }
            }
            if (kDown & HidNpadButton_X) {
                char name[64];
                if (prompt_kbd("New .fab filename", "new_game.fab", name, sizeof(name)) && name[0]) {
                    char full[600];
                    snprintf(full, sizeof(full), "%s/%s", g_cur_dir, name);
                    FILE *f = fopen(full, "w");
                    if (f) { fprintf(f, "fn main()\n    while true\n        nmi\n"); fclose(f); }
                    refresh_dir(g_cur_dir, g_files, &g_file_count, MAX_FILES);
                }
            }
            if (kDown & HidNpadButton_Y) {
                char name[64];
                if (prompt_kbd("New NESFab Project Name", "my_game", name, sizeof(name)) && name[0]) {
                    create_new_project(name);
                    tab = TAB_CODE;
                }
            }
            if (kDown & HidNpadButton_Minus && g_file_count > 0 && !g_files[g_file_sel].is_dir) {
                char full[600];
                snprintf(full, sizeof(full), "%s/%s", g_cur_dir, g_files[g_file_sel].name);
                remove(full);
                refresh_dir(g_cur_dir, g_files, &g_file_count, MAX_FILES);
                if (g_file_sel >= g_file_count && g_file_sel > 0) g_file_sel--;
            }
            if (kDown & HidNpadButton_ZR) compile_and_run_project(&fb);
            if (tap && ty >= 64 && ty < 112 && tx >= 1000) compile_and_run_project(&fb);
            if (tap && ty >= 110 && ty < 640 && g_file_count > 0) {
                int idx = g_file_scroll + (ty - 110) / 40;
                if (idx >= 0 && idx < g_file_count) g_file_sel = idx;
            }
            if (g_file_sel < g_file_scroll) g_file_scroll = g_file_sel;
            if (g_file_sel >= g_file_scroll + 13) g_file_scroll = g_file_sel - 12;
        } else if (tab == TAB_CODE) {
            if (kDown & HidNpadButton_AnyUp && g_line_sel > 0) g_line_sel--;
            if (kDown & HidNpadButton_AnyDown && g_line_sel + 1 < g_line_count) g_line_sel++;
            if (kDown & HidNpadButton_A) {
                char tmp[LINE_LEN];
                if (prompt_kbd("Edit Line", g_lines[g_line_sel], tmp, sizeof(tmp))) {
                    snprintf(g_lines[g_line_sel], LINE_LEN, "%s", tmp);
                    g_code_dirty = true;
                }
            }
            if (kDown & HidNpadButton_X && g_line_count < MAX_LINES) {
                memmove(&g_lines[g_line_sel + 1], &g_lines[g_line_sel], (size_t)(g_line_count - g_line_sel) * LINE_LEN);
                g_lines[g_line_sel + 1][0] = '\0';
                g_line_count++; g_line_sel++; g_code_dirty = true;
            }
            if (kDown & HidNpadButton_Y) save_code_file();
            if (kDown & HidNpadButton_ZR) compile_and_run_project(&fb);
            if (tap && ty >= 64 && ty < 112 && tx >= 1000) compile_and_run_project(&fb);
            if (tap && ty >= 110 && ty < 640) {
                int idx = g_line_scroll + (ty - 110) / 30;
                if (idx >= 0 && idx < g_line_count) {
                    g_line_sel = idx;
                    char tmp[LINE_LEN];
                    if (prompt_kbd("Edit Line", g_lines[g_line_sel], tmp, sizeof(tmp))) {
                        snprintf(g_lines[g_line_sel], LINE_LEN, "%s", tmp);
                        g_code_dirty = true;
                    }
                }
            }
            if (g_line_sel < g_line_scroll) g_line_scroll = g_line_sel;
            if (g_line_sel >= g_line_scroll + 17) g_line_scroll = g_line_sel - 16;
        } else if (tab == TAB_CHR) {
            if (kDown & HidNpadButton_AnyLeft)  g_px = (g_px + 7) % 8;
            if (kDown & HidNpadButton_AnyRight) g_px = (g_px + 1) % 8;
            if (kDown & HidNpadButton_AnyUp)    g_py = (g_py + 7) % 8;
            if (kDown & HidNpadButton_AnyDown)  g_py = (g_py + 1) % 8;
            if (kDown & HidNpadButton_A) g_chr[g_cur_tile][g_py][g_px] = (uint8_t)g_cur_color;
            if (kDown & HidNpadButton_B) g_chr[g_cur_tile][g_py][g_px] = 0;
            if (kDown & HidNpadButton_X) g_cur_color = (g_cur_color + 1) % 4;
            if (kDown & HidNpadButton_Y) export_chr_and_map();
            if (kDown & HidNpadButton_ZL) g_cur_tile = (g_cur_tile + NUM_TILES - 1) % NUM_TILES;
            if (kDown & HidNpadButton_ZR) g_cur_tile = (g_cur_tile + 1) % NUM_TILES;
            if (tap && ty >= 64 && ty < 112 && tx >= 1000) compile_and_run_project(&fb);
            if (held_touch) {
                /* 8x8 pixel canvas at (60, 120), 56px per pixel */
                if (tx >= 60 && tx < 60 + 8 * 56 && ty >= 120 && ty < 120 + 8 * 56) {
                    g_px = (tx - 60) / 56;
                    g_py = (ty - 120) / 56;
                    g_chr[g_cur_tile][g_py][g_px] = (uint8_t)g_cur_color;
                } else if (tap && tx >= 580 && tx < 580 + 8 * 48 && ty >= 120 && ty < 120 + 8 * 48) {
                    int gx = (tx - 580) / 48, gy = (ty - 120) / 48;
                    g_cur_tile = gy * 8 + gx;
                } else if (tap && tx >= 580 && tx < 580 + 4 * 80 && ty >= 530 && ty < 600) {
                    g_cur_color = (tx - 580) / 80;
                }
            }
        } else if (tab == TAB_MAP) {
            if (kDown & HidNpadButton_AnyLeft)  g_mx = (g_mx + MAP_W - 1) % MAP_W;
            if (kDown & HidNpadButton_AnyRight) g_mx = (g_mx + 1) % MAP_W;
            if (kDown & HidNpadButton_AnyUp)    g_my = (g_my + MAP_H - 1) % MAP_H;
            if (kDown & HidNpadButton_AnyDown)  g_my = (g_my + 1) % MAP_H;
            if (kDown & HidNpadButton_A) {
                if (g_map_tool == 1) map_flood_fill(g_cur_screen, g_mx, g_my, g_map[g_cur_screen][g_my][g_mx], (uint8_t)g_cur_tile);
                else if (g_map_tool == 2) g_solid[g_cur_screen][g_my][g_mx] ^= 1;
                else { g_map[g_cur_screen][g_my][g_mx] = (uint8_t)g_cur_tile; g_attr[g_cur_screen][g_my][g_mx] = (uint8_t)g_cur_attr; }
            }
            if (kDown & HidNpadButton_B) { g_map[g_cur_screen][g_my][g_mx] = 0; g_solid[g_cur_screen][g_my][g_mx] = 0; }
            if (kDown & HidNpadButton_X) g_map_tool = (g_map_tool + 1) % 3;
            if (kDown & HidNpadButton_ZL) g_cur_tile = (g_cur_tile + NUM_TILES - 1) % NUM_TILES;
            if (kDown & HidNpadButton_ZR) g_cur_tile = (g_cur_tile + 1) % NUM_TILES;
            if (kDown & HidNpadButton_Y) export_chr_and_map();
            if (tap && ty >= 64 && ty < 112 && tx >= 1000) compile_and_run_project(&fb);
            if (held_touch && tx >= 80 && tx < 80 + MAP_W * 18 && ty >= 96 && ty < 96 + MAP_H * 18) {
                g_mx = (tx - 80) / 18;
                g_my = (ty - 96) / 18;
                if (g_map_tool == 1 && tap) map_flood_fill(g_cur_screen, g_mx, g_my, g_map[g_cur_screen][g_my][g_mx], (uint8_t)g_cur_tile);
                else if (g_map_tool == 2 && tap) g_solid[g_cur_screen][g_my][g_mx] ^= 1;
                else if (g_map_tool == 0) { g_map[g_cur_screen][g_my][g_mx] = (uint8_t)g_cur_tile; g_attr[g_cur_screen][g_my][g_mx] = (uint8_t)g_cur_attr; }
            } else if (tap && tx >= 700 && tx < 700 + 8 * 48 && ty >= 120 && ty < 120 + 8 * 48) {
                int gx = (tx - 700) / 48, gy = (ty - 120) / 48;
                g_cur_tile = gy * 8 + gx;
            } else if (tap && ty >= 520 && ty < 570 && tx >= 700) {
                if (tx < 820) g_map_tool = 0;
                else if (tx < 940) g_map_tool = 1;
                else if (tx < 1060) g_map_tool = 2;
                else export_chr_and_map();
            } else if (tap && ty >= 580 && ty < 630 && tx >= 700) {
                if (tx < 840) g_cur_screen = (g_cur_screen + NUM_SCREENS - 1) % NUM_SCREENS;
                else if (tx < 980) g_cur_screen = (g_cur_screen + 1) % NUM_SCREENS;
                else g_cur_attr = (g_cur_attr + 1) % 4;
            }
        } else if (tab == TAB_EXAMPLES) {
            if (kDown & HidNpadButton_AnyUp && g_ex_count > 0) g_ex_sel = (g_ex_sel + g_ex_count - 1) % g_ex_count;
            if (kDown & HidNpadButton_AnyDown && g_ex_count > 0) g_ex_sel = (g_ex_sel + 1) % g_ex_count;
            if ((kDown & HidNpadButton_A) && g_ex_count > 0) {
                char s[600], d[600];
                snprintf(s, sizeof(s), "romfs:/examples/%s", g_ex[g_ex_sel].name);
                snprintf(d, sizeof(d), "sdmc:/nesfab/%s", g_ex[g_ex_sel].name);
                if (g_ex[g_ex_sel].is_dir) {
                    int tick = 0;
                    draw_loading_frame(&fb, g_ex[g_ex_sel].name, tick++);
                    copy_dir_rec(s, d, &fb, &tick);
                    snprintf(g_cur_dir, sizeof(g_cur_dir), "%s", d);
                    refresh_dir(g_cur_dir, g_files, &g_file_count, MAX_FILES);
                    g_file_sel = 0;
                    snprintf(g_status, sizeof(g_status), "Copied example '%s' to sdmc:/nesfab/", g_ex[g_ex_sel].name);
                    tab = TAB_FILES;
                }
            }
            if (tap && ty >= 110 && ty < 640 && g_ex_count > 0) {
                int idx = g_ex_scroll + (ty - 110) / 40;
                if (idx >= 0 && idx < g_ex_count) g_ex_sel = idx;
            }
            if (g_ex_sel < g_ex_scroll) g_ex_scroll = g_ex_sel;
            if (g_ex_sel >= g_ex_scroll + 13) g_ex_scroll = g_ex_sel - 12;
        } else if (tab == TAB_EMU) {
            if (kDown & HidNpadButton_AnyUp && g_nes_count > 0) g_nes_sel = (g_nes_sel + g_nes_count - 1) % g_nes_count;
            if (kDown & HidNpadButton_AnyDown && g_nes_count > 0) g_nes_sel = (g_nes_sel + 1) % g_nes_count;
            if (kDown & HidNpadButton_Y) {
                g_nes_count = 0; g_nes_sel = 0; g_nes_scroll = 0;
                scan_nes_dir("sdmc:/", 0);
            }
            if ((kDown & HidNpadButton_A) && g_nes_count > 0) {
                if (nes_emu_load(g_nes_roms[g_nes_sel])) g_emu_running = true;
                else snprintf(g_status, sizeof(g_status), "Failed to load NES ROM");
            }
            if (tap && ty >= 110 && ty < 640 && g_nes_count > 0) {
                int idx = g_nes_scroll + (ty - 110) / 40;
                if (idx >= 0 && idx < g_nes_count) {
                    g_nes_sel = idx;
                    if (nes_emu_load(g_nes_roms[g_nes_sel])) g_emu_running = true;
                }
            }
            if (g_nes_sel < g_nes_scroll) g_nes_scroll = g_nes_sel;
            if (g_nes_sel >= g_nes_scroll + 13) g_nes_scroll = g_nes_sel - 12;
        }

        /* Render */
        Canvas cv = {.width = 1280, .height = 720, .rotation = 0};
        uint32_t stride_bytes = 0;
        cv.fb = (uint32_t *)framebufferBegin(&fb, &stride_bytes);
        cv.stride_px = (int)(stride_bytes / 4);

        canvas_clear(&cv, RGBA8(16, 18, 24, 255));
        for (int i = 0; i < TAB_COUNT; i++) {
            int tw = 1280 / TAB_COUNT;
            uint32_t bg = (i == tab) ? RGBA8(46, 56, 78, 255) : RGBA8(24, 28, 38, 255);
            canvas_rect(&cv, i * tw, 0, tw - 2, 62, bg);
            font_draw(&cv, i * tw + 24, 18, tab_names[i], 20, (i == tab) ? RGBA8(80, 200, 255, 255) : RGBA8(180, 190, 210, 255));
        }

        if (tab == TAB_FILES) {
            font_draw(&cv, 28, 76, g_cur_dir, 20, RGBA8(255, 200, 80, 255));
            canvas_rect(&cv, 1020, 68, 236, 36, RGBA8(40, 150, 90, 255));
            font_draw(&cv, 1044, 76, "Compile & Run (ZR)", 18, RGBA8(255, 255, 255, 255));
            for (int i = 0; i < 13 && g_file_scroll + i < g_file_count; i++) {
                int idx = g_file_scroll + i;
                int ry = 110 + i * 40;
                if (idx == g_file_sel) canvas_rect(&cv, 24, ry, 1232, 36, RGBA8(40, 48, 66, 255));
                font_draw(&cv, 36, ry + 8, g_files[idx].is_dir ? "[DIR]" : "[FILE]", 18, g_files[idx].is_dir ? RGBA8(80, 200, 255, 255) : RGBA8(130, 230, 160, 255));
                font_draw(&cv, 120, ry + 8, g_files[idx].name, 20, RGBA8(235, 240, 250, 255));
            }
            font_draw(&cv, 28, 676, "A: Open/Compile .cfg  B: Up  X: New .fab  Y: New Project  -: Del  L/R: Tab", 18, RGBA8(140, 155, 185, 255));
        } else if (tab == TAB_CODE) {
            char hdr[160];
            snprintf(hdr, sizeof(hdr), "%s %s", g_open_file, g_code_dirty ? "[Modified]" : "");
            font_draw(&cv, 28, 76, hdr, 18, RGBA8(255, 200, 80, 255));
            canvas_rect(&cv, 1020, 68, 236, 36, RGBA8(40, 150, 90, 255));
            font_draw(&cv, 1044, 76, "Compile & Run (ZR)", 18, RGBA8(255, 255, 255, 255));
            for (int i = 0; i < 17 && g_line_scroll + i < g_line_count; i++) {
                int idx = g_line_scroll + i;
                int ry = 110 + i * 30;
                if (idx == g_line_sel) canvas_rect(&cv, 20, ry, 1240, 28, RGBA8(40, 48, 66, 255));
                char ln[16];
                snprintf(ln, sizeof(ln), "%3d", idx + 1);
                font_draw(&cv, 28, ry + 4, ln, 18, RGBA8(110, 125, 150, 255));
                font_draw(&cv, 84, ry + 4, g_lines[idx], 18, RGBA8(230, 235, 245, 255));
            }
            font_draw(&cv, 28, 676, "A/Tap: Edit Line (Keyboard)  X: Insert Line  Y: Save File  L/R: Tab", 18, RGBA8(140, 155, 185, 255));
        } else if (tab == TAB_CHR) {
            canvas_rect(&cv, 1020, 68, 236, 36, RGBA8(40, 150, 90, 255));
            font_draw(&cv, 1044, 76, "Compile & Run", 18, RGBA8(255, 255, 255, 255));
            for (int y = 0; y < 8; y++) {
                for (int x = 0; x < 8; x++) {
                    uint32_t col = NES_PAL[g_pal_idx[g_chr[g_cur_tile][y][x] & 3]];
                    canvas_rect(&cv, 60 + x * 56, 120 + y * 56, 54, 54, col);
                }
            }
            canvas_rect_outline(&cv, 60 + g_px * 56, 120 + g_py * 56, 54, 54, 3, RGBA8(255, 220, 60, 255));
            /* 64-tile bank */
            for (int t = 0; t < NUM_TILES; t++) {
                int tx0 = 580 + (t % 8) * 48, ty0 = 120 + (t / 8) * 48;
                for (int y = 0; y < 8; y++) {
                    for (int x = 0; x < 8; x++) {
                        canvas_rect(&cv, tx0 + x * 5, ty0 + y * 5, 5, 5, NES_PAL[g_pal_idx[g_chr[t][y][x] & 3]]);
                    }
                }
                if (t == g_cur_tile) canvas_rect_outline(&cv, tx0 - 2, ty0 - 2, 44, 44, 2, RGBA8(80, 200, 255, 255));
            }
            for (int i = 0; i < 4; i++) {
                canvas_rect(&cv, 580 + i * 80, 530, 68, 56, NES_PAL[g_pal_idx[i]]);
                if (i == g_cur_color) canvas_rect_outline(&cv, 580 + i * 80 - 2, 528, 72, 60, 3, RGBA8(255, 255, 255, 255));
            }
            font_draw(&cv, 28, 676, "Touch/A: Paint  X: Color  ZL/ZR: Tile  Y: Export .chr & .fab  L/R: Tab", 18, RGBA8(140, 155, 185, 255));
        } else if (tab == TAB_MAP) {
            canvas_rect(&cv, 1020, 68, 236, 36, RGBA8(40, 150, 90, 255));
            font_draw(&cv, 1044, 76, "Compile & Run", 18, RGBA8(255, 255, 255, 255));
            for (int y = 0; y < MAP_H; y++) {
                for (int x = 0; x < MAP_W; x++) {
                    uint8_t t = g_map[g_cur_screen][y][x] % NUM_TILES;
                    uint8_t a = g_attr[g_cur_screen][y][x] & 3;
                    for (int py = 0; py < 8; py++) {
                        for (int px = 0; px < 8; px++) {
                            uint8_t ci = g_chr[t][py][px] & 3;
                            uint32_t col = NES_PAL[(g_pal_idx[ci] + a) & 15];
                            canvas_rect(&cv, 80 + x * 18 + px * 2, 96 + y * 18 + py * 2, 2, 2, col);
                        }
                    }
                    if (g_solid[g_cur_screen][y][x]) {
                        canvas_rect_outline(&cv, 80 + x * 18, 96 + y * 18, 17, 17, 1, RGBA8(255, 70, 70, 255));
                    }
                }
            }
            canvas_rect_outline(&cv, 80 + g_mx * 18, 96 + g_my * 18, 18, 18, 2, RGBA8(255, 220, 60, 255));
            for (int t = 0; t < NUM_TILES; t++) {
                int tx0 = 700 + (t % 8) * 48, ty0 = 120 + (t / 8) * 48;
                for (int y = 0; y < 8; y++) {
                    for (int x = 0; x < 8; x++) {
                        canvas_rect(&cv, tx0 + x * 5, ty0 + y * 5, 5, 5, NES_PAL[g_pal_idx[g_chr[t][y][x] & 3]]);
                    }
                }
                if (t == g_cur_tile) canvas_rect_outline(&cv, tx0 - 2, ty0 - 2, 44, 44, 2, RGBA8(80, 200, 255, 255));
            }
            /* MapFab Tool Buttons */
            canvas_rect(&cv, 700, 520, 110, 44, g_map_tool == 0 ? RGBA8(50, 120, 200, 255) : RGBA8(36, 42, 58, 255));
            font_draw(&cv, 724, 532, "Pencil", 18, RGBA8(255, 255, 255, 255));
            canvas_rect(&cv, 820, 520, 110, 44, g_map_tool == 1 ? RGBA8(50, 120, 200, 255) : RGBA8(36, 42, 58, 255));
            font_draw(&cv, 854, 532, "Fill", 18, RGBA8(255, 255, 255, 255));
            canvas_rect(&cv, 940, 520, 110, 44, g_map_tool == 2 ? RGBA8(200, 65, 65, 255) : RGBA8(36, 42, 58, 255));
            font_draw(&cv, 968, 532, "Solid", 18, RGBA8(255, 255, 255, 255));
            canvas_rect(&cv, 1060, 520, 120, 44, RGBA8(40, 150, 90, 255));
            font_draw(&cv, 1086, 532, "Save", 18, RGBA8(255, 255, 255, 255));

            char scr_lbl[32], attr_lbl[32];
            snprintf(scr_lbl, sizeof(scr_lbl), "Scr %d <", g_cur_screen);
            canvas_rect(&cv, 700, 580, 130, 44, RGBA8(36, 42, 58, 255));
            font_draw(&cv, 724, 592, scr_lbl, 18, RGBA8(255, 200, 80, 255));
            canvas_rect(&cv, 840, 580, 130, 44, RGBA8(36, 42, 58, 255));
            font_draw(&cv, 868, 592, "Scr +", 18, RGBA8(255, 200, 80, 255));
            snprintf(attr_lbl, sizeof(attr_lbl), "Pal %d", g_cur_attr);
            canvas_rect(&cv, 980, 580, 120, 44, RGBA8(36, 42, 58, 255));
            font_draw(&cv, 1012, 592, attr_lbl, 18, RGBA8(80, 200, 255, 255));

            font_draw(&cv, 28, 676, "MapFab | X: Tool (Pencil/Fill/Solid)  Y: Save .mapfab/.fab  ZL/ZR: Tile", 18, RGBA8(140, 155, 185, 255));
        } else if (tab == TAB_EXAMPLES) {
            font_draw(&cv, 28, 76, "Bundled NESFab Examples (romfs:/examples) - Press A to copy to sdmc:/nesfab/", 18, RGBA8(255, 200, 80, 255));
            for (int i = 0; i < 13 && g_ex_scroll + i < g_ex_count; i++) {
                int idx = g_ex_scroll + i;
                int ry = 110 + i * 40;
                if (idx == g_ex_sel) canvas_rect(&cv, 24, ry, 1232, 36, RGBA8(40, 48, 66, 255));
                font_draw(&cv, 36, ry + 8, g_ex[idx].name, 20, RGBA8(235, 240, 250, 255));
            }
            font_draw(&cv, 28, 676, g_status, 18, RGBA8(140, 155, 185, 255));
        } else if (tab == TAB_EMU) {
            font_draw(&cv, 28, 76, "Built-in QuickNES Emulator (A/Tap: Play  Y: Scan full SD  ZL+ZR: Menu)", 18, RGBA8(255, 200, 80, 255));
            if (g_nes_count == 0) {
                font_draw(&cv, 36, 140, "No .nes ROMs found in sdmc:/roms/nes or sdmc:/nesfab.", 22, RGBA8(230, 235, 245, 255));
                font_draw(&cv, 36, 180, "Press Y to scan the entire SD card for .nes files!", 20, RGBA8(140, 155, 185, 255));
            } else {
                for (int i = 0; i < 13 && g_nes_scroll + i < g_nes_count; i++) {
                    int idx = g_nes_scroll + i;
                    int ry = 110 + i * 40;
                    if (idx == g_nes_sel) canvas_rect(&cv, 24, ry, 1232, 36, RGBA8(40, 48, 66, 255));
                    font_draw(&cv, 36, ry + 8, g_nes_roms[idx], 18, RGBA8(235, 240, 250, 255));
                }
            }
            font_draw(&cv, 28, 676, g_status, 18, RGBA8(140, 155, 185, 255));
        }

        framebufferEnd(&fb);
    }

    nes_emu_exit();
    audoutStopAudioOut();
    audoutExit();
    free(abuf0); free(abuf1);
    romfsExit();
    font_exit();
    framebufferClose(&fb);
    return 0;
}

