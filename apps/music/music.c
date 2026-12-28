// Music: controls what the phone plays. The track's artwork behind, dimmed, its progress round the glass, a scalloped
// play/pause between previous and next, and volume below. The tile is the same screen. In the device's accent.
// Artwork, progress and the volume's level come from a companion app on the phone (fig_phone.h); without one, the title,
// artist and controls.
#include "music.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define CY 240.0f
#define PLAY_R 80.0f
#define SIDE_R 50.0f
#define SIDE_X 148.0f
#define VOL_Y 380.0f
#define VOL_R 44.0f
#define RING_R 227.0f
#define BUMPS 9
#define GAP 24.0f                                // degrees each side of 12 o'clock left to the time

enum { PREV, PLAY, NEXT, VOL, DOWN, UP, NB };
static const struct { float x, y, r; } BTN[NB] = {
    [PREV] = { FIG_REF_C - SIDE_X, CY, SIDE_R }, [PLAY] = { FIG_REF_C, CY, PLAY_R }, [NEXT] = { FIG_REF_C + SIDE_X, CY, SIDE_R },
    [VOL] = { FIG_REF_C, VOL_Y, VOL_R }, [DOWN] = { 118, 270, 58 }, [UP] = { FIG_REF_W - 118, 270, 58 },
};

static const fig_screen_t MAIN, VOLUME;
extern const fig_app_icon_t MUSIC_ICON;
static fig_spring_t size[NB], wave, turn;
static int held = -1;
static double tileSeen;
static double titleFor;                          // how long this title has shown (a long one scrolls)
static char titleWas[sizeof((fig_media_t){0}).title];
static bool ready;

static void springs(void)
{
    if (ready) return;
    ready = true;
    for (int i = 0; i < NB; i++) fig_spring_init(&size[i], 1, FIG_SPRING_WEAR_EXPRESSIVE_FAST_SPATIAL, 0.002f);
    fig_spring_init(&wave, 0, FIG_SPRING_WEAR_EXPRESSIVE_DEFAULT_SPATIAL, 0.01f);
    fig_spring_init(&turn, 0, FIG_SPRING_WEAR_EXPRESSIVE_DEFAULT_SPATIAL, 0.002f);
}

static bool get(fig_media_t *m)
{
    if (fig_media_get(m) && m->available) return true;
    memset(m, 0, sizeof *m);
    return false;
}

// ----- drawing -----

static void button(const fig_xf_t *f, float a, int i, int icon, float isize, fig_color_t back, fig_color_t ink)
{
    const float s = size[i].value, x = BTN[i].x, y = BTN[i].y, r = BTN[i].r * s;
    if (i == PLAY) {
        float xy[2 * 96];
        for (int k = 0; k < 96; k++) {
            float t = 2 * FIG_PI * k / 96, rr = r * (1 + 0.055f * wave.value * cosf(BUMPS * (t - turn.value * 2 * FIG_PI / BUMPS)));
            xy[2 * k] = FIG_X(f, x + rr * cosf(t));
            xy[2 * k + 1] = FIG_Y(f, y + rr * sinf(t));
        }
        fig_gfx_fill_poly(xy, 96, back, a);
    } else fig_circle(f, x, y, r, back, a);
    if (held == i) fig_circle(f, x, y, r * 0.92f, ink, a * FIG_STATE_PRESSED);
    fig_icon(f, icon, x, y, isize * s, ink, a);
}

static void line(const fig_xf_t *f, float a, const fig_text_style_t *st, const char *s, float y, fig_color_t c)
{
    const fig_text_layer_t *t = fig_text_layer(st, s, 320, 1, FIG_TEXT_CENTER);
    if (t) fig_layer(t, f, FIG_REF_C - 160, y - t->box_h / 2, c, a);
}

static void draw_player(const fig_xf_t *f, float a)
{
    springs();
    const fig_theme_t *th = fig_theme();
    fig_media_t m;
    const bool on = get(&m), phone = fig_phone_linked();
    fig_media_art_draw(f, a, 0.38f);

    float pos; int dur;
    if (on && fig_media_progress(&pos, &dur)) {
        const float a0 = (GAP - 90) * FIG_PI / 180, sweep = (360 - 2 * GAP) * FIG_PI / 180;
        const float done = floorf(pos / dur * 360) / 360;                      // whole degrees: a still track stays still
        fig_gfx_arc(FIG_X(f, FIG_REF_C), FIG_Y(f, FIG_REF_C), RING_R * f->k, FIG_STROKE_TRACK * f->k, a0, a0 + sweep, th->surfaceContainerHigh, a);
        if (done > 0.001f) fig_gfx_arc(FIG_X(f, FIG_REF_C), FIG_Y(f, FIG_REF_C), RING_R * f->k, FIG_STROKE_TRACK * f->k, a0, a0 + sweep * done, th->primary, a);
    }

    const char *title = on ? (m.title[0] ? m.title : "Unknown track") : phone ? "Nothing playing" : "No phone";
    const char *artist = on ? m.artist : phone ? "Play on your phone" : "Connect your phone";
    fig_marquee(f, a, &FIG_TYPE_TITLE_MEDIUM, title, FIG_REF_C, 86, 300, th->onSurface, titleFor);
    line(f, a, &FIG_TYPE_BODY_MEDIUM, artist, 124, th->onSurfaceVariant);

    const float able = on ? a : a * FIG_STATE_DISABLED;
    button(f, able, PREV, FIG_ICON_SKIP_PREVIOUS, FIG_ICON_SIZE_L, th->primary, th->onPrimary);
    button(f, able, PLAY, m.playing ? FIG_ICON_PAUSE : FIG_ICON_PLAY, FIG_ICON_SIZE_XL, th->primary, th->onPrimary);
    button(f, able, NEXT, FIG_ICON_SKIP_NEXT, FIG_ICON_SIZE_L, th->primary, th->onPrimary);
    button(f, able, VOL, FIG_ICON_VOLUME, FIG_ICON_SIZE_M, th->surfaceContainerHigh, th->onSurface);
}

static void draw_volume(const fig_xf_t *f, float a)
{
    springs();
    const fig_theme_t *th = fig_theme();
    int v, max;
    if (fig_media_volume(&v, &max)) {
        const float a0 = (GAP - 90) * FIG_PI / 180, sweep = (360 - 2 * GAP) * FIG_PI / 180;
        fig_gfx_arc(FIG_X(f, FIG_REF_C), FIG_Y(f, FIG_REF_C), RING_R * f->k, FIG_STROKE_TRACK * f->k, a0, a0 + sweep, th->surfaceContainerHigh, a);
        if (v) fig_gfx_arc(FIG_X(f, FIG_REF_C), FIG_Y(f, FIG_REF_C), RING_R * f->k, FIG_STROKE_TRACK * f->k, a0, a0 + sweep * v / max, th->primary, a);
        char s[8];
        snprintf(s, sizeof s, "%d", v);
        fig_text_c(&FIG_TYPE_NUMERAL_LARGE, s, f, FIG_REF_C, 130, th->onSurface, a);
    } else fig_icon(f, FIG_ICON_VOLUME, FIG_REF_C, 160, FIG_ICON_SIZE_XL, th->onSurface, a);
    line(f, a, &FIG_TYPE_TITLE_MEDIUM, "Volume", 92, th->onSurfaceVariant);
    button(f, a, DOWN, FIG_ICON_REMOVE, FIG_ICON_SIZE_XL, th->surfaceContainerHigh, th->onSurface);
    button(f, a, UP, FIG_ICON_ADD, FIG_ICON_SIZE_XL, th->primary, th->onPrimary);
}

// ----- input -----

static int hit(float x, float y, int from, int to)
{
    for (int i = from; i <= to; i++) {
        float dx = x - BTN[i].x, dy = y - BTN[i].y, r = fmaxf(BTN[i].r, FIG_TARGET_MIN / 2);
        if (dx * dx + dy * dy <= r * r) return i;
    }
    return -1;
}

static void pop(int i)
{
    size[i].value = 0.84f;                       // a tap too quick to see held: dip and spring back all the same
    fig_spring_to(&size[i], 1);
}

static void command(int cmd)
{
    if (fig_media_cmd((fig_media_cmd_t)cmd) == FIG_OK) fig_sfx(FIG_SFX_CLICK);
}

static bool act(int i)
{
    fig_media_t m;
    if (i < 0 || !get(&m)) return false;
    pop(i);
    if (i == PLAY) command(m.playing ? FIG_MEDIA_PAUSE : FIG_MEDIA_PLAY);
    if (i == PREV) command(FIG_MEDIA_PREVIOUS);
    if (i == NEXT) command(FIG_MEDIA_NEXT);
    if (i == PREV) fig_spring_to(&turn, turn.target - 1);
    if (i == NEXT) fig_spring_to(&turn, turn.target + 1);
    if (i == DOWN) command(FIG_MEDIA_VOLUME_DOWN);
    if (i == UP) command(FIG_MEDIA_VOLUME_UP);
    if (i == VOL) { fig_sfx(FIG_SFX_CLICK); fig_nav_open_from(BTN[VOL].x, BTN[VOL].y, VOL_R); fig_nav_push(&VOLUME, FIG_ENTER_PUSH); }
    return true;
}

static void press_in(float x, float y, bool down, int from, int to)
{
    springs();
    fig_media_t m;
    const int i = down && get(&m) ? hit(x, y, from, to) : -1;
    if (i >= 0) fig_spring_to(&size[i], 0.88f);
    else if (held >= 0) fig_spring_to(&size[held], 1);
    held = i;
}

static void press(float x, float y, bool down) { press_in(x, y, down, PREV, VOL); }
static void press_volume(float x, float y, bool down) { press_in(x, y, down, DOWN, UP); }
static void tap(float x, float y) { act(hit(x, y, PREV, VOL)); }
static void tap_volume(float x, float y) { act(hit(x, y, DOWN, UP)); }

static bool rotary(int n)
{
    fig_media_t m;
    if (!get(&m)) return false;
    for (int i = 0; i < (n < 0 ? -n : n) && i < 5; i++) command(n > 0 ? FIG_MEDIA_VOLUME_UP : FIG_MEDIA_VOLUME_DOWN);
    return true;
}

// ----- the app -----

// The springs run here, not in a screen's step: the tile has none
static void on_frame(float dt)
{
    springs();
    const bool tile = fig_now() - tileSeen < 0.3;
    if (fig_locked() || (!tile && !fig_nav_showing(&MAIN) && !fig_nav_showing(&VOLUME))) { titleFor = 0; return; }
    fig_media_watch();
    fig_media_t m;
    const bool playing = get(&m) && m.playing;
    if (strcmp(titleWas, m.title)) { snprintf(titleWas, sizeof titleWas, "%s", m.title); titleFor = 0; }
    else titleFor += dt;
    if (wave.target != (playing ? 1 : 0)) {
        fig_spring_to(&wave, playing ? 1 : 0);
        fig_spring_to(&turn, turn.target + 1);
    }
    for (int i = 0; i < NB; i++) fig_spring_step(&size[i], dt);
    fig_spring_step(&wave, dt);
    fig_spring_step(&turn, dt);
}

static void tile_draw(const fig_xf_t *f, float a)
{
    tileSeen = fig_now();
    draw_player(f, a);
}

static void tile_tap(float x, float y)
{
    if (act(hit(x, y, PREV, VOL))) return;
    fig_sfx(FIG_SFX_CLICK);
    fig_nav_open_from(x, y, 40);
    fig_nav_push(&MAIN, FIG_ENTER_PUSH);
}

static void on_open(void) { fig_nav_push(&MAIN, FIG_ENTER_PUSH); }

static const fig_screen_t MAIN = { .name = "music", .app = &MUSIC_APP, .time = true, .draw = draw_player, .press = press,
                                   .tap = tap, .rotary = rotary };
static const fig_screen_t VOLUME = { .name = "music volume", .app = &MUSIC_APP, .draw = draw_volume, .press = press_volume,
                                     .tap = tap_volume, .rotary = rotary };

static const fig_tile_t TILE = { .draw = tile_draw, .tap = tile_tap, .press = press, .full = true };

const fig_app_t MUSIC_APP = { .id = "music", .name = "Music", .icon = FIG_ICON_MUSIC_NOTE, .icon_image = &MUSIC_ICON, .seed = 0x8AD7A7,
                              .seed_now = fig_system_seed, .on_open = on_open, .on_frame = on_frame, .tile = &TILE };
