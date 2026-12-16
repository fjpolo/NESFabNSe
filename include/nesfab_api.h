#ifndef NESFAB_API_H
#define NESFAB_API_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Compiles a .cfg project file into a .nes ROM. Returns true on success. */
bool nesfab_compile_cfg(const char *cfg_path, char *out_nes_path, int out_sz, char *err_buf, int err_sz);

#ifdef __cplusplus
}
#endif

#endif

