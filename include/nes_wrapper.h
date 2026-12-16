#ifndef NES_WRAPPER_H
#define NES_WRAPPER_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

bool nes_emu_init(void);
void nes_emu_exit(void);
bool nes_emu_load(const char *path);
void nes_emu_unload(void);
bool nes_emu_is_loaded(void);

/* joy1 bits: 0=A, 1=B, 2=Select, 3=Start, 4=Up, 5=Down, 6=Left, 7=Right */
void nes_emu_step(uint32_t joy1, uint32_t *fb_out, int stride_px, int16_t *stereo_out, int *out_frames, int max_frames);

#ifdef __cplusplus
}
#endif

#endif

