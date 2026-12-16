#ifndef MAPFAB_IO_H
#define MAPFAB_IO_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int num_levels;
    int level_w[8];
    int level_h[8];
    uint8_t tiles[8][30][32];
    uint8_t solid[8][30][32];
    uint8_t attr[8][30][32];
    uint8_t chr[64][8][8];
    bool has_chr;
    char loaded_path[512];
} MapFabProject;

bool mapfab_load_file(const char *path, MapFabProject *out);
bool mapfab_save_json(const char *path, const MapFabProject *proj, const char *chr_rel_path);

#ifdef __cplusplus
}
#endif

#endif

