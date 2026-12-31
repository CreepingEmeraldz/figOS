// GPU drawing: figOS's large filled polygons (the top bar's blind, the dials, the charging screen) drawn into the frame
// by the watch's VG-Lite GPU. Off until the GPU Test app turns it on, never remembered over a restart, and off by itself
// at the first call the GPU refuses. Turning it on first draws into a spare picture and checks the result.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "figos.h"
#include "gpu.h"
#include "shapes.h"

#define POINTS 128              // the most a shape may have
#define MIN_PX 8000             // of the shape's box: below this the CPU is as quick
#define ALIGN_ROWS 32           // 32 rows of the frame are a multiple of 64 bytes, as the GPU's target must start
#define STRIDE (FIG_W * 3)

static int16_t data[POINTS * 3 + 1];
static uint32_t path[32];       // vg_lite_path_t
static bool swapped;            // the GPU's red and blue are the other way round in memory
static uint32_t shapes;

// the polygon over what is in `frame`; back 0, or a colour to clear the rows to first. 0, or wp2_gpu_path's answer
static int fill(uint8_t *frame, const float *xy, int n, uint8_t r, uint8_t g, uint8_t b, int y0, int y1, int *error)
{
    const int top = y0 - y0 % ALIGN_ROWS;
    int k = 0, lx = INT16_MAX, ly = INT16_MAX, hx = INT16_MIN, hy = INT16_MIN;
    for (int i = 0; i < n; i++) {                       // 1/16 px
        const int x = (int)lroundf(xy[2 * i] * 16), y = (int)lroundf((xy[2 * i + 1] - top) * 16);
        data[k++] = i ? 4 : 2;                          // LINE, MOVE
        data[k++] = (int16_t)x;
        data[k++] = (int16_t)y;
        if (x < lx) lx = x;
        if (x > hx) hx = x;
        if (y < ly) ly = y;
        if (y > hy) hy = y;
    }
    data[k++] = 0;                                      // END
    memset(path, 0, sizeof path);
    WP2_INIT_PATH(path, 1 /* S16 */, 0 /* 16× antialiasing */, k * sizeof data[0], data, lx, ly, hx, hy);
    static const float m[9] = { 1.0f / 16, 0, 0, 0, 1.0f / 16, 0, 0, 0, 1 };
    const uint32_t color = 0xFF000000u | (uint32_t)(swapped ? r : b) << 16 | (uint32_t)g << 8 | (swapped ? b : r);
    return wp2_gpu_path(frame + top * STRIDE, FIG_W, y1 + 1 - top, 0, path, m, 0, color, error);
}

static bool poly(uint8_t *frame, const float *xy, int n, uint8_t r, uint8_t g, uint8_t b, int x0, int y0, int x1, int y1)
{
    if (n > POINTS || (x1 - x0 + 1) * (y1 - y0 + 1) < MIN_PX || (uintptr_t)frame % 64 || fig_locked()) return false;
    int error = 0;
    const int was = fill(frame, xy, n, r, g, b, y0, y1, &error);
    if (was) {
        shape_gpu_poly = NULL;                          // not asked again
        return was == -4;                               // (-4: it may still be writing: don't draw over it)
    }
    shapes++;
    return true;
}

// a diamond in a spare picture as wide as the frame: the colour, its order, its place and size, and nothing else touched
static const char *check(void)
{
    enum { H = 192, BG = 0x33 };
    static const float diamond[8] = { 233, 40, 333, 100, 233, 160, 133, 100 };   // 100 × 60 half diagonals: 12,000 px
    // room to spare after it, in case the GPU reads the row length another way
    uint8_t *raw = heap_caps_malloc(FIG_W * 4 * H + 64, MALLOC_CAP_SPIRAM);
    if (!raw) return "No memory";
    uint8_t *px = (uint8_t *)(((uintptr_t)raw + 63) & ~(uintptr_t)63);
    memset(px, BG, FIG_W * 4 * H);
    int error = 0;
    swapped = false;
    const char *why = NULL;
    int r = fill(px, diamond, 4, 0xE0, 0x80, 0x20, 40, 160, &error);
    const uint8_t *c = px + 100 * STRIDE + 233 * 3;
    if (!r && c[0] == 0x20 && c[2] == 0xE0) {           // the other order: once more, asking for it swapped
        swapped = true;
        memset(px, BG, FIG_W * 4 * H);
        r = fill(px, diamond, 4, 0xE0, 0x80, 0x20, 40, 160, &error);
    }
    if (r) why = r == -4 ? "GPU stopped answering" : "GPU refused";
    else {
        uint32_t full = 0, wrong = 0;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < FIG_W; x++) {
                const uint8_t *p = px + y * STRIDE + x * 3;
                const float d = fabsf(x + 0.5f - 233) / 100 + fabsf(y + 0.5f - 100) / 60;   // 1 on the edge
                const bool is = p[0] == 0xE0 && p[1] == 0x80 && p[2] == 0x20, was = p[0] == BG && p[1] == BG && p[2] == BG;
                full += is;
                if (d < 0.95f) wrong += !is;
                else if (d > 1.05f) wrong += !was;
            }
        for (size_t i = H * STRIDE; i < FIG_W * 4 * H; i++) wrong += px[i] != BG;
        if (wrong || full < 11000) why = "Check picture is wrong";
    }
    if (r != -4) heap_caps_free(raw);
    return why;
}

const char *gpudraw_set(bool on)
{
    shape_gpu_poly = NULL;
    if (!on) return NULL;
    const char *why = check();
    if (why) return why;
    shapes = 0;
    shape_gpu_poly = poly;
    return NULL;
}
bool gpudraw_on(void) { return shape_gpu_poly == poly; }
uint32_t gpudraw_shapes(void) { return shapes; }
