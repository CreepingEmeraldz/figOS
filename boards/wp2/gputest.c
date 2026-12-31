// GPU Test: asks the watch's VG-Lite GPU to fill a square, checks every pixel and times it against the CPU. The GPU is
// touched only by the Run test button: never at start, on opening or in the background. A test that never finishes
// (the watch restarts) leaves a note, which the screen shows next time.
#include "gputest.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wp2.h"

// firmware/shell/src/gpu.rs
int wp2_gpu_clear(uint8_t *px, int width, int height, const int rect[4], uint32_t color, int *error);

#define W 160                   // the buffer's side, px
#define AT 16                   // the square's offset in it
#define SIDE 128
#define RUNS 20
#define BACK 0x40               // every byte around the square
#define COLOR 0xFF332211u       // red 0x11, green 0x22, blue 0x33

static const fig_screen_t MAIN;
static char line1[40], line2[40], line3[40];
static bool stuck;              // the GPU didn't finish: not asked again until a restart

static void say(const char *a, const char *b, const char *c)
{
    snprintf(line1, sizeof line1, "%s", a);
    snprintf(line2, sizeof line2, "%s", b);
    snprintf(line3, sizeof line3, "%s", c);
}

// pixels of the square that aren't the colour (either byte order) and bytes around it that changed
static void check(const uint8_t *px, int *wrong, int *outside)
{
    *wrong = *outside = 0;
    for (int y = 0; y < W; y++)
        for (int x = 0; x < W; x++) {
            const uint8_t *p = px + (y * W + x) * 3;
            if (x >= AT && x < AT + SIDE && y >= AT && y < AT + SIDE)
                *wrong += !(p[1] == 0x22 && ((p[0] == 0x11 && p[2] == 0x33) || (p[0] == 0x33 && p[2] == 0x11)));
            else *outside += (p[0] != BACK) + (p[1] != BACK) + (p[2] != BACK);
        }
}

static void run(void)
{
    if (stuck) { say("GPU stopped answering", "Restart the watch", ""); return; }
    uint8_t *raw = malloc(W * W * 3 + 128);
    if (!raw) { say("No memory", "", ""); return; }
    uint8_t *px = (uint8_t *)(((uintptr_t)raw + 63) & ~(uintptr_t)63);
    const int rect[4] = { AT, AT, SIDE, SIDE };
    char a[40], b[40], c[40];
    int error = 0, wrong = 0, outside = 0;

    fig_settings_set(&GPUTEST_APP, "running", "1");      // still there next time: the watch restarted in the middle
    memset(px, BACK, W * W * 3);
    int r = wp2_gpu_clear(px, W, W, rect, COLOR, &error);
    if (r) {
        snprintf(b, sizeof b, "Step %d, error %d", -r, error);
        say(r == -1 ? "GPU not started" : "GPU refused", b, "");
    } else {
        check(px, &wrong, &outside);
        const uint8_t *p = px + (AT * W + AT) * 3;
        snprintf(b, sizeof b, "Bytes %02x %02x %02x", p[0], p[1], p[2]);
        if (wrong || outside) {
            snprintf(c, sizeof c, "%d wrong, %d outside", wrong, outside);
            say("Fill is wrong", b, c);
        } else {
            uint32_t t = wp2_millis();
            for (int i = 0; i < RUNS && !r; i++) r = wp2_gpu_clear(px, W, W, rect, COLOR, &error);
            const uint32_t gpu = wp2_millis() - t;
            t = wp2_millis();
            for (int i = 0; i < RUNS; i++)
                for (int y = AT; y < AT + SIDE; y++)
                    for (uint8_t *q = px + (y * W + AT) * 3, *end = q + SIDE * 3; q < end; q += 3) {
                        q[0] = (uint8_t)i; q[1] = 0x22; q[2] = 0x33;
                    }
            const uint32_t cpu = wp2_millis() - t;
            snprintf(a, sizeof a, "GPU %.2f ms", (double)gpu / RUNS);
            snprintf(c, sizeof c, "CPU %.2f ms", (double)cpu / RUNS);
            say(r ? "Failed on a repeat" : "Fill works", a, c);
        }
    }
    stuck = r == -4;
    if (!stuck) free(raw);                               // (stuck: the GPU may still write it)
    fig_settings_set(&GPUTEST_APP, "running", NULL);
}

static void enter(void)
{
    char v[4];
    if (fig_settings_get(&GPUTEST_APP, "running", v, sizeof v)) say("Last test didn't finish", "The watch restarted", "");
    else say("Tries the graphics chip", "A crash restarts", "the watch");
}

static void draw(const fig_xf_t *f, float a)
{
    const fig_theme_t *th = fig_theme();
    fig_text_mid(&FIG_TYPE_TITLE_MEDIUM, "GPU Test", f, FIG_REF_C, 100, th->onSurfaceVariant, a);
    fig_text_mid(&FIG_TYPE_TITLE_SMALL, line1, f, FIG_REF_C, 190, th->onSurface, a);
    fig_text_mid(&FIG_TYPE_BODY_MEDIUM, line2, f, FIG_REF_C, 236, th->onSurfaceVariant, a);
    fig_text_mid(&FIG_TYPE_BODY_MEDIUM, line3, f, FIG_REF_C, 276, th->onSurfaceVariant, a);
}

static const char *edge(int *icon, bool *tonal)
{
    (void)icon;
    *tonal = false;
    return "Run test";
}
static void edge_tap(void) { run(); }

static const fig_screen_t MAIN = { .name = "gputest", .app = &GPUTEST_APP, .enter = enter, .draw = draw,
                                   .edge_action = edge, .edge_tap = edge_tap };

static void on_open(void)
{
    if (fig_nav_has(&MAIN)) fig_nav_jump(NULL);
    fig_nav_push(&MAIN, FIG_ENTER_PUSH);
}

const fig_app_t GPUTEST_APP = { .id = "gputest", .name = "GPU Test", .icon = FIG_ICON_BOLT, .seed = 0x9BC2E5, .on_open = on_open };
