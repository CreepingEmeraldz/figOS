// The charging screen (as Wear OS's), for a board that asks for it (board_charge_screen): shown when the charger goes
// on, and again when the screen wakes on it, until the user leaves it. A bolt's outline traces itself and shrinks, a ring grows to
// the rim, the part still to fill travels round it from 12 o'clock, then the bolt goes up and the time and date rise.
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "charge.h"
#include "board.h"
#include "figos.h"
#include "fig_clock.h"
#include "fig_dialog.h"
#include "fig_menu.h"
#include "fig_nav.h"
#include "fig_text.h"
#include "fig_theme.h"
#include "fig_circular.h"
#include "nav.h"

#define C 233.0f
#define RING_R 222.0f
#define LEAD 0.6f                // the outline traces itself first: the rest of the animation starts this much later
#define END (LEAD + 2.8f)        // the animation's length, s
#define BOLT_Y 90.0f             // where the bolt ends up, and the percentage beside it

static float T;                  // s since it began
static bool fresh;               // just plugged in: from the start
static int pct = 0;

static float ramp(float a, float b) { float t = (T - LEAD - a) / (b - a); return t < 0 ? 0 : t > 1 ? 1 : t; }
static float ease(float a, float b) { float t = 1 - ramp(a, b); return 1 - t * t * t; }
static float smooth(float a, float b) { float t = ramp(a, b); return t * t * (3 - 2 * t); }
static float lerp(float a, float b, float k) { return a + (b - a) * k; }

// The bolt, in units of its height, about its middle (the same upside down): top, the notch, the right shoulder, the
// tip, the notch, the left shoulder.
static const float BOLT[6][2] = { { 0.04f, -0.5f }, { 0.04f, -0.045f }, { 0.28f, -0.045f },
                                  { -0.04f, 0.5f }, { -0.04f, 0.045f }, { -0.28f, 0.045f } };

// Half the outline, from the left shoulder over the top and down into the notch; turned half round it is the other half.
#define HALF 9
static void half_outline(float p[HALF][2])
{
    const float *from = BOLT[5], *top = BOLT[0], *to = BOLT[1], r = 0.08f;          // r: how round the top is
    const float la = hypotf(from[0] - top[0], from[1] - top[1]), lb = hypotf(to[0] - top[0], to[1] - top[1]);
    p[0][0] = from[0]; p[0][1] = from[1];
    for (int i = 0; i < 6; i++) {
        const float t = i / 5.0f, u = 1 - t;
        for (int k = 0; k < 2; k++) {
            const float in = top[k] + (from[k] - top[k]) * r / la, out = top[k] + (to[k] - top[k]) * r / lb;
            p[1 + i][k] = u * u * in + 2 * u * t * top[k] + t * t * out;
        }
    }
    p[7][0] = to[0]; p[7][1] = to[1];
    p[8][0] = BOLT[2][0]; p[8][1] = BOLT[2][1];
}

// the bolt h tall about (x, y): filled, and its outline drawn as far as `drawn` (0…1) along each half
static void bolt(const fig_xf_t *f, float a, float x, float y, float h, fig_color_t edge, fig_color_t fill, float drawn)
{
    float p[HALF][2], xy[2 * 2 * (HALF - 1)];
    half_outline(p);
    for (int s = 0; s < 2; s++)
        for (int i = 0; i < HALF - 1; i++) {
            float *o = &xy[2 * (s * (HALF - 1) + i)];
            o[0] = FIG_X(f, x + (s ? -p[i][0] : p[i][0]) * h);
            o[1] = FIG_Y(f, y + (s ? -p[i][1] : p[i][1]) * h);
        }
    fig_gfx_fill_poly(xy, 2 * (HALF - 1), fill, a);

    float len = 0;
    for (int i = 0; i < HALF - 1; i++) len += hypotf(p[i + 1][0] - p[i][0], p[i + 1][1] - p[i][1]);
    float left = drawn * len;
    for (int i = 0; i < HALF - 1 && left > 0; i++) {
        const float d = hypotf(p[i + 1][0] - p[i][0], p[i + 1][1] - p[i][1]), k = left >= d ? 1 : left / d;
        const float ex = p[i][0] + (p[i + 1][0] - p[i][0]) * k, ey = p[i][1] + (p[i + 1][1] - p[i][1]) * k;
        for (int s = -1; s <= 1; s += 2)
            fig_gfx_line(FIG_X(f, x + s * p[i][0] * h), FIG_Y(f, y + s * p[i][1] * h),
                         FIG_X(f, x + s * ex * h), FIG_Y(f, y + s * ey * h), h * 0.03f * f->k, edge, a);
        left -= d;
    }
}

// an arc by the clock's angles (degrees, 0 at 12, clockwise)
static void arc(const fig_xf_t *f, float r, float w, float from, float to, fig_color_t c, float a)
{
    fig_gfx_arc(FIG_X(f, C), FIG_Y(f, C), r * f->k, w * f->k, (from - 90) * FIG_PI / 180, (to - 90) * FIG_PI / 180, c, a);
}

// a line of the clock rising into the ring: seen only once inside it
static void rising(const fig_xf_t *f, float a, const fig_text_style_t *st, const char *s, float y, float cap, float k, fig_color_t c)
{
    float at = y + (1 - ease(1.85f, 2.55f)) * 270, in = (C + RING_R - 8 - (at + cap / 2)) / 40;
    if (in <= 0) return;
    fig_circ_text(st, s, f, C, at, k, c, a * (in > 1 ? 1 : in));
}

static void charge_draw(const fig_xf_t *f, float a)
{
    const fig_color_t green = fig_hex(0xABE5C9), deep = fig_hex(0x72E2B5), track = fig_hex(0x2E2F2E);

    const float grow = ease(0.35f, 0.95f);
    if (ramp(0.35f, 0.7f) > 0) {
        const float r = lerp(175, RING_R, grow), w = lerp(5, FIG_STROKE_INDICATOR, grow);
        const float seen = a * ramp(0.35f, 0.7f);
        const float lead = 360 * smooth(1.0f, 2.0f), gap = (100 - pct) / 100.0f * lead;
        const fig_color_t ring = fig_color_dim(green, lerp(0.6f, 1, grow));
        if (gap < 0.5f) arc(f, r, w, 0, 360, ring, seen);
        else {
            arc(f, r, w, lead - gap, lead, track, seen);
            if (360 - gap > 0.5f) arc(f, r, w, lead, lead - gap + 360, ring, seen);
        }
    }

    const float up = smooth(1.65f, 2.2f), pk = ease(2.45f, 2.8f);
    const float raw = T / 0.85f > 1 ? 1 : T / 0.85f, traced = raw * raw * (3 - 2 * raw);     // the outline being drawn
    const float h = lerp(lerp(lerp(340, 206, traced), 115, smooth(0.1f, 0.75f)), 28, up);
    char p[8];
    snprintf(p, sizeof p, "%d%%", pct);
    const fig_text_style_t small = FIG_TYPE_TITLE_LARGE;
    const float tw = fig_text_width(&small, p), bw = 0.56f * 28, group = bw + 4 + tw;
    const float x = lerp(C, C - group / 2 + bw / 2, pk), y = lerp(C, BOLT_Y, up);
    const float solid = ramp(0.55f, 0.9f);
        const fig_color_t fill = fig_color_dim(green, lerp(0.6f * ramp(0.25f, 0.55f), 1, solid));
    bolt(f, a, x, y, h, green, fill, traced);
    if (pk > 0) fig_circ_text(&small, p, f, C - group / 2 + bw + 4 + tw / 2, BOLT_Y, 1, green, a * pk);

    if (T > LEAD + 1.85f) {
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        char hh[4] = "--", mm[4] = "--", date[16] = "";
        if (fig__clock_known()) {
            static const char DAYS[7][4] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
            const int hour = fig__clock_24h() ? tm.tm_hour : tm.tm_hour % 12 ? tm.tm_hour % 12 : 12;
            snprintf(hh, sizeof hh, "%02d", hour % 100);
            snprintf(mm, sizeof mm, "%02d", tm.tm_min % 100);
            snprintf(date, sizeof date, "%s %d", DAYS[tm.tm_wday % 7], tm.tm_mday);
        }
        const fig_text_style_t *num = &FIG_TYPE_NUMERAL_DISPLAY;
        const float k = 90 / fig_text_cap_height(num);
        rising(f, a, num, hh, 176, 90, k, deep);
        rising(f, a, num, mm, 294, 90, k, green);
        rising(f, a, &FIG_TYPE_TITLE_LARGE, date, 370, 28, 1.15f, green);
    }
}

static void charge_step(float dt)
{
    bool usb = false;
    const int now = board_battery(&usb, NULL);
    if (now >= 0) pct = now > 100 ? 100 : now;
    if (fresh) { fresh = false; T = 0; return; }   // (the first frame's dt is the time before it)
    if (T < END) T += dt > 0.05f ? 0.05f : dt;
}
static void charge_tap(float x, float y) { (void)x; (void)y; fig_nav_back(); }
static bool charge_top(void) { fig_nav_back(); return true; }

const fig_screen_t FIG_SCREEN_CHARGE = { .name = "charging", .step = charge_step, .draw = charge_draw, .tap = charge_tap,
                                         .top_press = charge_top };

void fig__charge_frame(double tn, bool locked)
{
    static double next;
    static bool on, known, was_locked, dismissed, shown;
    const bool woke = was_locked && !locked;
    was_locked = locked;
    if (!board_charge_screen()) return;
    if (woke) shown = false;                        // (waking takes the stack to the face: not the user leaving it)
    if (shown && !locked && !fig_nav_on_stack(&FIG_SCREEN_CHARGE)) { shown = false; dismissed = true; }
    if (tn < next && !woke) return;
    next = tn + 0.2;
    bool usb = false;
    if (board_battery(&usb, NULL) < 0) return;
    const bool plugged = known && usb && !on;
    on = usb; known = true;
    if (!usb) {
        dismissed = false;
        if (shown && fig_nav_showing(&FIG_SCREEN_CHARGE)) fig_nav_back();
        shown = false;
        return;
    }
    if (plugged) { dismissed = false; fig_screen_wake(); was_locked = false; }
    else if (!woke || dismissed) return;
    fig_menu_close_now();
    T = plugged ? 0 : END;                          // woken on the charger: as it was left
    fresh = plugged;
    fig__nav_show_now(&FIG_SCREEN_CHARGE);
    shown = true;
}

bool fig__charge_showing(void) { return fig_nav_top() == &FIG_SCREEN_CHARGE; }
