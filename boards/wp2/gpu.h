// The watch's VG-Lite GPU, as figOS uses it: the two calls behind the GPU Test app and GPU drawing.
#pragma once
#include <stdbool.h>
#include <stdint.h>

// firmware/shell/src/gpu.rs
int wp2_gpu_path(uint8_t *px, int width, int height, int guard, uint32_t *path, const float *matrix, uint32_t back,
                 uint32_t color, int *error);

// the stock's vg_lite_init_path (1.0.0.73). It takes the path's box as floats in FPU registers, as the stock is built.
typedef int __attribute__((pcs("aapcs-vfp"))) wp2_init_path_fn(void *path, int format, int quality, uint32_t bytes,
                                                               void *data, float x0, float y0, float x1, float y1);
#define WP2_INIT_PATH ((wp2_init_path_fn *)0x10192BF9u)

// gpudraw.c: figOS's large filled shapes drawn by the GPU. Off until turned on, and off again after a restart.
const char *gpudraw_set(bool on);   // NULL, or why it stayed off
bool gpudraw_on(void);
uint32_t gpudraw_shapes(void);      // drawn by the GPU since it was turned on
