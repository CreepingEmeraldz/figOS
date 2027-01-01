// GPU drawing: figOS's solid shapes (rectangles, circles, arcs, lines, polygons) drawn into the frame by the watch's
// VG-Lite GPU. Text and pictures stay on the CPU. Off until Settings › System turns it on, never
// remembered over a restart, and off by itself at the first call the GPU refuses. Turning it on first draws into a spare
// picture and checks the result.
#include <malloc.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "figos.h"
#include "gfx.h"
#include "gpu.h"
#include "shapes.h"
#include "wp2.h"
#include "wp2_platform.h"

#define POINTS 1024             // the most shapes.c sends
#define STRIDE (FIG_W * 3)
#define CHECK_H 64              // rows of the spare picture: two of the GPU's 32-row blocks

static int16_t *data;           // the path: 3 a point, then END
static uint32_t path[32];       // vg_lite_path_t
static bool swapped;            // the GPU's red and blue are the other way round in memory
static bool premultiply;        // it wants a see-through colour already multiplied by its alpha

// ----- the batch: shapes queue up until the processor wants the frame (gfx__gpu_sync) -----

static uint8_t *target;         // the open batch's picture (NULL: none)

static int end(void)
{
    gfx_gpu_finish = NULL;
    target = NULL;
    const int r = wp2_gpu_end();
    if (r == -4) shape_gpu = NULL;      // not asked again
    return r;
}

static void finish(void)        // gfx_gpu_finish
{
    const int64_t t = esp_timer_get_time();
    end();
    gfx_gpu_us += (uint64_t)(esp_timer_get_time() - t);
}

// the path just made, over what is in `px` (h rows). 0, or wp2_gpu_begin's or wp2_gpu_draw's answer
static int queue(uint8_t *px, int h, uint32_t color, uint32_t rule, int y0, int y1, uint32_t bytes)
{
    static const float m[9] = { 1.0f / 16, 0, 0, 0, 1.0f / 16, 0, 0, 0, 1 };
    for (int again = 0; again < 2; again++) {
        if (target && target != px && end()) return -4;
        if (!target) {
            const int r = wp2_gpu_begin(px, FIG_W, h);
            if (r) return r;
            target = px;
            gfx_gpu_finish = finish;
        }
        const int r = wp2_gpu_draw(path, m, color, rule, y0, y1, bytes);
        if (r != 1) {
            if (r && end()) return -4;
            return r;
        }
        if (end()) return -4;           // full: run it, and this one starts the next
    }
    return -3;
}

// the contours queued over what is in `frame`, h rows. 0, or queue's answer
static int fill(uint8_t *frame, int h, const float *xy, const int *ends, int nc, bool even_odd, uint8_t r, uint8_t g,
                uint8_t b, uint8_t a, int y0, int y1)
{
    int k = 0, lx = INT16_MAX, ly = INT16_MAX, hx = INT16_MIN, hy = INT16_MIN;
    for (int c = 0, i = 0; c < nc; c++)
        for (bool first = true; i < ends[c]; i++, first = false) {   // 1/16 px
            const int x = (int)lroundf(xy[2 * i] * 16), y = (int)lroundf(xy[2 * i + 1] * 16);
            data[k++] = first ? 2 : 4;                  // MOVE, LINE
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
    if (premultiply) { r = (r * a + 127) / 255; g = (g * a + 127) / 255; b = (b * a + 127) / 255; }
    const uint32_t color = (uint32_t)a << 24 | (uint32_t)(swapped ? r : b) << 16 | (uint32_t)g << 8 | (swapped ? b : r);
    return queue(frame, h, color, even_odd ? WP2_EVEN_ODD : WP2_NON_ZERO, y0, y1, k * sizeof data[0]);
}

static bool draw(uint8_t *frame, const float *xy, const int *ends, int nc, bool even_odd, uint8_t r, uint8_t g, uint8_t b,
                 uint8_t a, int x0, int y0, int x1, int y1)
{
    (void)x0; (void)x1;
    if ((uintptr_t)frame % 64 || fig_locked()) return false;
    const int64_t t = esp_timer_get_time();
    const int was = fill(frame, FIG_H, xy, ends, nc, even_odd, r, g, b, a, y0, y1);
    gfx_gpu_us += (uint64_t)(esp_timer_get_time() - t);
    if (!was) return true;
    shape_gpu = NULL;                                   // not asked again
    return was == -4;                                   // (-4: it may still be writing: don't draw over it)
}

// the watch's own heap first: figOS's has little room to spare (freed by heap_caps_free either way)
static void *room(size_t n)
{
    void *p = wp2_res_alloc(n);
    return p ? p : heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
}

// does it blend a see-through colour as the CPU does? Tries both ways a GPU may want the colour
static bool blends(uint8_t *px)
{
    enum { A = 0x80, BG = 0x33 };
    static const float xy[8] = { 100, 8, 260, 8, 260, 40, 100, 40 };
    static const int ends[1] = { 4 };
    static const uint8_t src[3] = { 0xE0, 0x80, 0x20 };
    for (int way = 0; way < 2; way++) {
        premultiply = !way;
        memset(px, BG, STRIDE * CHECK_H);
        if (fill(px, CHECK_H, xy, ends, 1, false, src[0], src[1], src[2], A, 8, 39) || end()) return false;
        const uint8_t *p = px + 24 * STRIDE + 150 * 3;
        bool ok = true;
        for (int i = 0; i < 3; i++) ok &= abs(p[i] - (src[i] * A + BG * (255 - A)) / 255) <= 4;
        if (ok) return true;
    }
    return false;
}

static const char *no_memory(void)
{
    static char why[32];
    snprintf(why, sizeof why, "No memory, %u KB free", (unsigned)((mallinfo().fordblks + wp2_heap_free()) / 1024));
    return why;
}

// the two squares of the check, each its own draw in one batch, with the path's memory used again for the second (as
// the frame's shapes are)
static int squares(uint8_t *px)
{
    static const float one[8] = { 100, 8, 260, 8, 260, 40, 100, 40 }, two[8] = { 200, 20, 360, 20, 360, 52, 200, 52 };
    static const int ends[1] = { 4 };
    int r = fill(px, CHECK_H, one, ends, 1, false, 0xE0, 0x80, 0x20, 255, 8, 39);
    if (!r) r = fill(px, CHECK_H, two, ends, 1, false, 0xE0, 0x80, 0x20, 255, 20, 51);
    if (!r) r = end();
    return r;
}

// two squares that overlap into a spare picture as wide as the frame: the colour and its order,
// their place and size, the overlap filled and nothing else touched
static const char *check(void)
{
    enum { H = CHECK_H, BG = 0x33 };
    // room to spare after it, in case the GPU reads the row length another way
    uint8_t *raw = room(FIG_W * 4 * H + 64);
    if (!raw) return no_memory();
    uint8_t *px = (uint8_t *)(((uintptr_t)raw + 63) & ~(uintptr_t)63);
    memset(px, BG, FIG_W * 4 * H);
    swapped = false;
    const char *why = NULL;
    int r = squares(px);
    const uint8_t *c = px + 24 * STRIDE + 150 * 3;
    if (!r && c[0] == 0x20 && c[2] == 0xE0) {           // the other order: once more, asking for it swapped
        swapped = true;
        memset(px, BG, FIG_W * 4 * H);
        r = squares(px);
    }
    if (r) why = r == -4 ? "GPU stopped answering" : "GPU refused";
    else {
        uint32_t wrong = 0;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < FIG_W; x++) {
                const uint8_t *p = px + y * STRIDE + x * 3;
                const bool in = (x >= 100 && x < 260 && y >= 8 && y < 40) || (x >= 200 && x < 360 && y >= 20 && y < 52);
                const uint8_t want[3] = { in ? 0xE0 : BG, in ? 0x80 : BG, in ? 0x20 : BG };
                wrong += memcmp(p, want, 3) != 0;       // edges on whole pixels: nothing in between
            }
        for (size_t i = H * STRIDE; i < FIG_W * 4 * H; i++) wrong += px[i] != BG;
        if (wrong) why = "Check picture is wrong";
        else shape_gpu_alpha = blends(px);     // (no: see-through shapes stay on the CPU)
    }
    if (r != -4) heap_caps_free(raw);
    return why;
}

const char *gpudraw_set(bool on)
{
    gfx__gpu_sync();
    shape_gpu = NULL;
    shape_gpu_alpha = false;
    if (!on) return NULL;
    if ((uintptr_t)gfx_rgb() % 64) return "Frames are not aligned";
    if (!data) data = room((POINTS * 3 + 1) * sizeof data[0]);
    if (!data) return no_memory();
    const char *why = check();
    if (why) return why;
    shape_gpu_done = shape_gpu_missed = 0;
    shape_gpu = draw;
    wp2_de_again();
    return NULL;
}
