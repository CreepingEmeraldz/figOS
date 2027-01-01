// The watch's VG-Lite GPU, as figOS uses it: the calls behind GPU drawing.
#pragma once
#include <stdbool.h>
#include <stdint.h>

// firmware/shell/src/gpu.rs: a batch is begin, draws, end
int wp2_gpu_begin(uint8_t *px, int width, int height);
int wp2_gpu_draw(uint32_t *path, const float *matrix, uint32_t color, uint32_t rule, int y0, int y1, uint32_t bytes);
int wp2_gpu_end(void);
#define WP2_EVEN_ODD 0x1900u
#define WP2_NON_ZERO 0x1901u

// the stock's vg_lite_init_path (1.0.0.73). It takes the path's box as floats in FPU registers, as the stock is built.
typedef int __attribute__((pcs("aapcs-vfp"))) wp2_init_path_fn(void *path, int format, int quality, uint32_t bytes,
                                                               void *data, float x0, float y0, float x1, float y1);
#define WP2_INIT_PATH ((wp2_init_path_fn *)0x10192BF9u)

// gpudraw.c: figOS's solid shapes drawn by the GPU, for Settings › System's switch. Off until turned on, and off again
// after a restart.
void wp2_de_again(void);              // board.c: the Display Engine's guard cleared (text, with GPU drawing on)
const char *gpudraw_set(bool on);   // NULL, or why it stayed off
