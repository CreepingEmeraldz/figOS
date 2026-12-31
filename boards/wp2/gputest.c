// GPU Test: the watch's VG-Lite GPU draws a turning smooth-edged star, thousands of times over, and every picture is
// checked. Below the pictures, GPU drawing switches
// figOS's own large shapes to the GPU (gpudraw.c). On the left are the GPU's own pixels; on the right figOS's own renderer draws the same star, for the time.
// The GPU is touched only after Run test is pressed: never at start, on opening or in the background. A test that
// never finishes (the watch restarts) leaves a note, which the screen shows next time.
#include "gputest.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "gfx.h"
#include "gpu.h"
#include "wp2.h"

#define W 160                   // the picture's side, px
#define GUARD 8                 // rows kept either side of it: the GPU must not write them
#define ROW (W * 3)
#define R 70                    // the star's outer and inner radius
#define RI 30
#define POSES 24                // angles, 3° apart (the star repeats every 72°)
#define DRAWS 3000
#define SAVE_EVERY 250          // how often the note says how far the test got
#define BUDGET_MS 12            // of drawing and checking a frame
#define GPU_X 53                // where the two pictures stand
#define CPU_X 253
#define PIC_Y 96
#define TOGGLE_Y 288            // the GPU drawing button
#define FILL 0x5A               // what the buffer holds before the GPU clears it
static const uint8_t WANT[3] = { 0xE0, 0x80, 0x20 };   // the star's colour, in the frame's order (R G B)

static const fig_screen_t MAIN;
static uint8_t *raw, *px;       // the picture, kept once made
static int16_t path_data[31];   // MOVE, 9 LINEs, END; coordinates in 1/16 px
static uint32_t path[32];       // vg_lite_path_t
static uint32_t hashes[POSES];  // each angle's first picture
static uint32_t color;          // what the GPU is asked for, 0xAABBGGRR
static bool running, swapped, stuck, shown;
static int draws, pose, frames;
static uint32_t gpu_ms, cpu_ms, cpu_draws;
static char line1[40], line2[40];
static float toggle_w = 320;    // as last drawn

static void say(const char *a, const char *b)
{
    snprintf(line1, sizeof line1, "%s", a);
    snprintf(line2, sizeof line2, "%s", b);
}

static void vertex(int i, float *x, float *y)     // the star about (0, 0), pointing up
{
    const float t = -FIG_PI / 2 + i * FIG_PI / 5, r = i & 1 ? RI : R;
    *x = r * cosf(t);
    *y = r * sinf(t);
}

static void make_path(void)
{
    int n = 0;
    for (int i = 0; i < 10; i++) {
        float x, y;
        vertex(i, &x, &y);
        path_data[n++] = i ? 4 : 2;               // LINE, MOVE
        path_data[n++] = (int16_t)lroundf(x * 16);
        path_data[n++] = (int16_t)lroundf(y * 16);
    }
    path_data[n] = 0;                             // END
    memset(path, 0, sizeof path);
    WP2_INIT_PATH(path, 1 /* S16 */, 0 /* 16× antialiasing */, sizeof path_data, path_data, -R * 16, -R * 16, R * 16, R * 16);
}

// turned by the pose's angle about (cx, cy): rows of a 3 × 3 matrix from path units to pixels
static void matrix_for(int p, float cx, float cy, float m[9])
{
    const float t = p * (2 * FIG_PI / 5) / POSES, c = cosf(t) / 16, s = sinf(t) / 16;
    const float v[9] = { c, -s, cx, s, c, cy, 0, 0, 1 };
    memcpy(m, v, sizeof v);
}

static void stop(void)
{
    if (!running) return;
    running = false;
    fig_settings_set(&GPUTEST_APP, "running", NULL);
}

static void fail(const char *what, const char *detail)
{
    char b[40];
    snprintf(b, sizeof b, "at draw %d", draws + 1);
    say(what, *detail ? detail : b);
    stop();
}

// one draw by the GPU, then every byte looked at. false: it failed, and has said why
static bool once(int p)
{
    float m[9];
    int error = 0;
    char d[40];
    matrix_for(p, W / 2, W / 2, m);
    memset(px - GUARD * ROW, FILL, (W + 2 * GUARD) * ROW);   // so a GPU that writes nothing is caught
    const uint32_t t = wp2_millis();
    const int r = wp2_gpu_path(px, W, W, GUARD, path, m, 0xFF000000u, color, &error);
    gpu_ms += wp2_millis() - t;
    if (r) {
        snprintf(d, sizeof d, "Step %d, error %d", -r, error);
        stuck = r == -4;
        fail(r == -1 ? "GPU not started" : stuck ? "GPU stopped answering" : "GPU refused", d);
        return false;
    }
    const uint8_t *centre = px + (W / 2) * ROW + (W / 2) * 3;
    if (!draws && centre[0] == WANT[2] && centre[2] == WANT[0] && !swapped) {   // red and blue the other way round:
        swapped = true;                                                         // ask for them swapped from now on
        color = 0xFF000000u | (uint32_t)WANT[0] << 16 | (uint32_t)WANT[1] << 8 | WANT[2];
        return true;
    }
    for (int i = 0; i < GUARD * ROW; i++)
        if (px[i - GUARD * ROW] != FILL || px[W * ROW + i] != FILL) { fail("Wrote outside", "Past the picture"); return false; }
    uint32_t hash = 2166136261u, red = 0, partial = 0, wrong = 0;
    const uint8_t *q = px;
    for (int y = 0; y < W; y++)
        for (int x = 0; x < W; x++, q += 3) {
            hash = (hash ^ (q[0] | (uint32_t)q[1] << 8 | (uint32_t)q[2] << 16)) * 16777619u;
            red += q[0];
            const bool full = q[0] == WANT[0] && q[1] == WANT[1] && q[2] == WANT[2];
            const bool empty = !q[0] && !q[1] && !q[2];
            partial += !full && !empty;
            const int dx = x - W / 2, dy = y - W / 2, dd = dx * dx + dy * dy;
            if (dd <= (RI - 3) * (RI - 3)) wrong += !full;             // surely inside the star
            else if (dd > (R + 3) * (R + 3)) wrong += !empty;          // surely outside it
            else wrong += q[0] > WANT[0] || q[1] > WANT[1] || q[2] > WANT[2];
        }
    // the star's area is 5·R·RI·sin 36° = 6172 px; a smooth edge's part pixels add up to it
    const uint32_t area = red / WANT[0];
    if (wrong) {
        snprintf(d, sizeof d, "%lu px, centre %02x %02x %02x", (unsigned long)wrong, centre[0], centre[1], centre[2]);
        fail("Wrong pixels", d);
    } else if (area < 5980 || area > 6360) {
        snprintf(d, sizeof d, "%lu px, not 6172", (unsigned long)area);
        fail("Wrong shape", d);
    } else if (partial < 100) {
        fail("Edges not smooth", "");
    } else if (hashes[p] && hashes[p] != hash) {
        fail("Picture changed", "Same draw, other pixels");
    } else {
        hashes[p] = hash;
        return true;
    }
    return false;
}

static void start(void)
{
    if (stuck) { say("GPU stopped answering", "Restart the watch"); return; }
    gpudraw_set(false);                               // the CPU's star must be the CPU's
    fig_settings_set(&GPUTEST_APP, "drawing", NULL);
    if (!raw) raw = heap_caps_malloc((W + 2 * GUARD) * ROW + 64, MALLOC_CAP_SPIRAM);
    if (!raw) { say("No memory", ""); return; }
    px = (uint8_t *)(((uintptr_t)raw + 63) & ~(uintptr_t)63) + GUARD * ROW;
    make_path();
    memset(hashes, 0, sizeof hashes);
    color = 0xFF000000u | (uint32_t)WANT[2] << 16 | (uint32_t)WANT[1] << 8 | WANT[0];
    swapped = false;
    draws = pose = frames = 0;
    gpu_ms = cpu_ms = cpu_draws = 0;
    running = shown = true;
    say("Testing", "0");
    fig_settings_set(&GPUTEST_APP, "running", "0");   // still there next time: the watch restarted in the middle
}

static void step(float dt)
{
    (void)dt;
    if (!running) return;
    const uint32_t t = wp2_millis();
    frames++;
    do {
        const bool last = wp2_millis() - t >= BUDGET_MS;           // the frame's last draw: the one that is shown
        pose = last ? frames % POSES : draws % POSES;
        if (!once(pose)) return;
        draws++;
        if (draws % SAVE_EVERY == 0 && draws < DRAWS) {
            char v[12];
            snprintf(v, sizeof v, "%d", draws);
            fig_settings_set(&GPUTEST_APP, "running", v);
        }
        if (last) break;
    } while (draws < DRAWS);
    snprintf(line2, sizeof line2, "%d of %d", draws, DRAWS);
    if (draws >= DRAWS) {
        char b[40];
        snprintf(b, sizeof b, "Passed %d draws", draws);
        say(b, swapped ? "Red and blue were swapped" : "Colours in order");
        stop();
    }
}

static void enter(void)
{
    char v[12] = "";
    stop();
    shown = false;
    if (fig_settings_get(&GPUTEST_APP, "running", v, sizeof v)) {
        char b[40];
        snprintf(b, sizeof b, "after %s draws or more", v);
        say("The watch restarted", b);
    } else if (gpudraw_on()) say("GPU drawing is on", "");
    else if (fig_settings_get(&GPUTEST_APP, "drawing", v, sizeof v)) {
        fig_settings_set(&GPUTEST_APP, "drawing", NULL);
        say("The watch restarted", "GPU drawing is off again");
    } else say("Draws a star 3000 times", "A crash restarts the watch");
}

static void draw(const fig_xf_t *f, float a)
{
    const fig_theme_t *th = fig_theme();
    if (running) gfx_hash_dirty();              // the GPU's pixels are written below, past the frame's hash
    fig_text_mid(&FIG_TYPE_TITLE_SMALL, line1, f, FIG_REF_C, 46, th->onSurface, a);
    char count[40];
    snprintf(count, sizeof count, "Shapes by GPU: %lu", (unsigned long)gpudraw_shapes());
    fig_text_mid(&FIG_TYPE_BODY_MEDIUM, gpudraw_on() ? count : line2, f, FIG_REF_C, 78, th->onSurfaceVariant, a);
    if (!running)
        toggle_w = fig_compact_button(f, a, FIG_REF_C - toggle_w / 2, TOGGLE_Y, FIG_ICON_NONE,
                                      gpudraw_on() ? "Drawing: GPU" : "Drawing: CPU", !gpudraw_on(), false);
    if (!shown) return;

    // the pictures only at rest (they are written as they are, not through the screen's transform)
    if (f->k != 1 || f->tx != 0 || f->ty != 0 || a < 1) return;
    float m[9], xy[20];
    matrix_for(pose, CPU_X + W / 2, PIC_Y + W / 2, m);
    for (int i = 0; i < 10; i++) {
        float x, y;
        vertex(i, &x, &y);
        xy[2 * i] = m[0] * x * 16 + m[1] * y * 16 + m[2];
        xy[2 * i + 1] = m[3] * x * 16 + m[4] * y * 16 + m[5];
    }
    const uint32_t t = wp2_millis();
    fig_gfx_fill_poly(xy, 10, fig_rgb(WANT[0] / 255.0f, WANT[1] / 255.0f, WANT[2] / 255.0f), 1);
    if (!gfx_probing() && running) { cpu_ms += wp2_millis() - t; cpu_draws++; }

    if (!gfx_probing()) {
        uint8_t *to = gfx_rgb() + (PIC_Y * FIG_W + GPU_X) * 3;
        for (int y = 0; y < W; y++) memcpy(to + y * FIG_W * 3, px + y * ROW, ROW);
        gfx_touch(GPU_X, PIC_Y, GPU_X + W, PIC_Y + W);
    }

    char s[24];
    snprintf(s, sizeof s, "GPU %.2f ms", draws ? (double)gpu_ms / draws : 0.0);
    fig_text_mid(&FIG_TYPE_BODY_MEDIUM, s, f, GPU_X + W / 2, 272, th->onSurface, a);
    snprintf(s, sizeof s, "CPU %.2f ms", cpu_draws ? (double)cpu_ms / cpu_draws : 0.0);
    fig_text_mid(&FIG_TYPE_BODY_MEDIUM, s, f, CPU_X + W / 2, 272, th->onSurface, a);
}

static const char *edge(int *icon, bool *tonal)
{
    (void)icon;
    *tonal = running;
    return running ? "Stop" : "Run test";
}

static void edge_tap(void)
{
    if (!running) { start(); return; }
    char b[40];
    snprintf(b, sizeof b, "after %d draws", draws);
    say("Stopped", b);
    stop();
}

// the GPU drawing button: figOS's large shapes on the GPU, or back on the CPU
static void tap(float x, float y)
{
    if (running || fabsf(x - FIG_REF_C) > toggle_w / 2 + 16 || y < TOGGLE_Y - 16 || y > TOGGLE_Y + 64) return;
    fig_sfx(FIG_SFX_CLICK);
    const bool on = !gpudraw_on();
    if (on) fig_settings_set(&GPUTEST_APP, "drawing", "1");   // still there next time: the watch restarted
    const char *why = gpudraw_set(on);
    if (!on || why) fig_settings_set(&GPUTEST_APP, "drawing", NULL);
    if (why) say(why, "Drawing stays on the CPU");
    else if (on) say("GPU drawing is on", "");
    else say("GPU drawing is off", "");
}

static const fig_screen_t MAIN = { .name = "gputest", .app = &GPUTEST_APP, .enter = enter, .step = step, .draw = draw,
                                   .tap = tap, .edge_action = edge, .edge_tap = edge_tap };

static void on_open(void)
{
    if (fig_nav_has(&MAIN)) fig_nav_jump(NULL);
    fig_nav_push(&MAIN, FIG_ENTER_PUSH);
}

// the test runs only in front, with the screen kept on
static void on_frame(float dt)
{
    (void)dt;
    if (running && !fig_nav_showing(&MAIN)) stop();
    fig_screen_keep_on(&GPUTEST_APP, running);
}

static void on_lock(void) { stop(); }

const fig_app_t GPUTEST_APP = { .id = "gputest", .name = "GPU Test", .icon = FIG_ICON_BOLT, .seed = 0x9BC2E5,
                                .on_open = on_open, .on_frame = on_frame, .on_lock = on_lock };
