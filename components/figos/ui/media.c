// The music a companion app on the phone sends (fig_phone.h): state, position, volume and artwork, over the phone link's
// messages (at most 128 bytes, binary, little endian). The stock's link has title, artist and commands only.
//
//   phone → watch   "M1S" flags(1 available, 2 playing) pos_s u16, dur_s u16, art u16, vol u8, vol_max u8, title \0 artist
//                   "M1A" art u16, offset u16, up to 121 bytes of the art: 256 RGB colours, then 112 × 112 indices
//   watch → phone   "M1H" art u16 (the one held, 0 none), every 5 s while music is shown
//                   "M1C" cmd u8 (fig_media_cmd_t)
#include "fig_os.h"
#include "fig_phone.h"
#include "figos.h"
#include "widgets.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#define ART_ALLOC(n) heap_caps_malloc(n, MALLOC_CAP_SPIRAM)
#else
#define ART_ALLOC(n) malloc(n)
#endif

#define SIDE 112
#define ART_PAL 768
#define ART_BYTES (ART_PAL + SIDE * SIDE)
#define CHUNK 121
#define CHUNKS ((ART_BYTES + CHUNK - 1) / CHUNK)
#define HELLO_S 5.0
#define STALE_S 12.0                 // no word this long (two hellos unanswered): the stock's again

static struct {
    double at, helloAt, watchAt, posAt;
    float pos;
    int dur, vol, volMax;
    uint16_t art, wantArt, gotArt;       // the state's artwork; the one coming in; the one held whole
    uint32_t have[(CHUNKS + 31) / 32];
    int nhave;
    uint8_t *in, *show, *half;           // PSRAM: coming in, shown, and that as drawn
    uint16_t baked;
    int bakedD;
    fig_media_t m;
} S;

static bool fresh(void) { return S.at > 0 && fig_now() - S.at < STALE_S; }

static void say(const void *m, int n) { board_phone_rpc(m, n); }

static void hello(void)
{
    uint8_t h[5] = { 'M', '1', 'H', (uint8_t)S.gotArt, (uint8_t)(S.gotArt >> 8) };
    say(h, sizeof h);
    S.helloAt = fig_now();
}

void fig_media_watch(void)
{
    double now = fig_now();
    bool back = now - S.watchAt > 1;                 // just shown: ask at once
    S.watchAt = now;
    if ((back && now - S.helloAt > 0.5) || now - S.helloAt >= HELLO_S) hello();
}

// cut at a whole UTF-8 character
static void text_copy(char *out, int cap, const uint8_t *s, int n)
{
    if (n > cap - 1) { n = cap - 1; while (n > 0 && (s[n] & 0xC0) == 0x80) n--; }
    memcpy(out, s, (size_t)n);
    out[n] = 0;
}

bool fig__media_phone(const void *msg, int n)
{
    const uint8_t *m = msg;
    if (n < 3 || m[0] != 'M' || m[1] != '1') return false;
    if (m[2] == 'S' && n >= 13) {
        S.at = fig_now() + 0.001;             // (never 0, which says "none yet")
        S.m.available = m[3] & 1;
        S.m.playing = (m[3] & 2) != 0;
        S.pos = (float)(m[4] | m[5] << 8);
        S.posAt = S.at;
        S.dur = m[6] | m[7] << 8;
        S.art = (uint16_t)(m[8] | m[9] << 8);
        S.vol = m[10];
        S.volMax = m[11];
        const uint8_t *t = m + 12, *end = m + n, *z = memchr(t, 0, (size_t)(end - t));
        text_copy(S.m.title, sizeof S.m.title, t, (int)((z ? z : end) - t));
        text_copy(S.m.artist, sizeof S.m.artist, z ? z + 1 : end, z ? (int)(end - z - 1) : 0);
    } else if (m[2] == 'A' && n > 7) {
        uint16_t id = (uint16_t)(m[3] | m[4] << 8);
        int off = m[5] | m[6] << 8, len = n - 7;
        if (!id || off % CHUNK || off + len > ART_BYTES || (len != CHUNK && off + len != ART_BYTES)) return false;
        if (!S.in && !(S.in = ART_ALLOC(ART_BYTES))) return false;
        if (!S.show && !(S.show = ART_ALLOC(ART_BYTES))) return false;
        if (id != S.wantArt) { S.wantArt = id; S.nhave = 0; memset(S.have, 0, sizeof S.have); }
        int k = off / CHUNK;
        if (!(S.have[k / 32] & 1u << (k % 32))) { S.have[k / 32] |= 1u << (k % 32); S.nhave++; }
        memcpy(S.in + off, m + 7, (size_t)len);
        if (S.nhave == CHUNKS) {
            uint8_t *t = S.show; S.show = S.in; S.in = t;
            S.gotArt = id;
            S.wantArt = 0;
            return true;
        }
        return false;
    }
    return true;
}

bool fig__media_companion(fig_media_t *out)
{
    if (!fresh()) return false;
    *out = S.m;
    return true;
}

bool fig__media_companion_cmd(fig_media_cmd_t cmd)
{
    if (!fresh() || !S.m.available) return false;
    uint8_t c[4] = { 'M', '1', 'C', (uint8_t)cmd };
    say(c, sizeof c);
    // what it will do, until the phone says
    if (cmd == FIG_MEDIA_PLAY || cmd == FIG_MEDIA_PAUSE) {
        float p; int d;
        if (fig_media_progress(&p, &d)) S.pos = p;
        S.posAt = fig_now();
        S.m.playing = cmd == FIG_MEDIA_PLAY;
    }
    if (cmd == FIG_MEDIA_VOLUME_UP && S.vol < S.volMax) S.vol++;
    if (cmd == FIG_MEDIA_VOLUME_DOWN && S.vol > 0) S.vol--;
    return true;
}

bool fig_media_progress(float *pos_s, int *dur_s)
{
    if (!fresh() || !S.m.available || S.dur <= 0) return false;
    float p = S.pos + (S.m.playing ? (float)(fig_now() - S.posAt) : 0);
    *pos_s = p > S.dur ? (float)S.dur : p;
    *dur_s = S.dur;
    return true;
}

bool fig_media_volume(int *vol, int *max)
{
    if (!fresh() || !S.volMax) return false;
    *vol = S.vol;
    *max = S.volMax;
    return true;
}

// The artwork smoothed up to half the glass and dimmed, once a track: a frame then only copies pixels out of it
// (the glass doubled, or scaled with a transition), which is what keeps the buttons' motion smooth over it.
#define HALF (FIG_W / 2)
static void bake(int D)
{
    for (int y = 0; y < HALF; y++) {
        int32_t v = (int32_t)(((y + 0.5f) * SIDE / HALF - 0.5f) * 65536);
        v = v < 0 ? 0 : v > (SIDE - 1) << 16 ? (SIDE - 1) << 16 : v;
        const int sy = v >> 16, wy = (v >> 8) & 255;
        const uint8_t *r0 = S.show + ART_PAL + sy * SIDE, *r1 = r0 + (sy + 1 < SIDE ? SIDE : 0);
        for (int x = 0; x < HALF; x++) {
            int32_t u = (int32_t)(((x + 0.5f) * SIDE / HALF - 0.5f) * 65536);
            u = u < 0 ? 0 : u > (SIDE - 1) << 16 ? (SIDE - 1) << 16 : u;
            const int sx = u >> 16, wx = (u >> 8) & 255, sx1 = sx + 1 < SIDE ? sx + 1 : sx;
            const uint8_t *p00 = S.show + 3 * r0[sx], *p01 = S.show + 3 * r0[sx1], *p10 = S.show + 3 * r1[sx], *p11 = S.show + 3 * r1[sx1];
            uint8_t *o = S.half + (y * HALF + x) * 3;
            for (int c = 0; c < 3; c++) {
                int top = p00[c] * (256 - wx) + p01[c] * wx, bot = p10[c] * (256 - wx) + p11[c] * wx;
                o[c] = (uint8_t)((((top * (256 - wy) + bot * wy) >> 16) * D) >> 8);
            }
        }
    }
    S.baked = S.gotArt;
    S.bakedD = D;
}

bool fig_media_art_draw(const fig_xf_t *f, float a, float dim)
{
    if (!fresh() || !S.show || !S.art || S.gotArt != S.art) return false;
    const float cx = gfx_px(FIG_X(f, FIG_REF_C)), cy = gfx_px(FIG_Y(f, FIG_REF_C)), r = gfx_px(FIG_REF_C * f->k);
    const int A = (int)(fminf(a, 1) * 256 + 0.5f), D = (int)(fminf(fmaxf(dim, 0), 1) * 256 + 0.5f);
    if (A <= 1 || r < 2) return true;
    int y0 = (int)floorf(cy - r), y1 = (int)ceilf(cy + r), x0 = (int)floorf(cx - r), x1 = (int)ceilf(cx + r);
    const float v[6] = { cx, cy, r, (float)A, (float)D, (float)S.gotArt };
    gfx_op(x0, y0, x1, y1);
    gfx_hash_f(170, v, 6);
    if (gfx_op_skip()) return true;
    if (!S.half && !(S.half = ART_ALLOC(HALF * HALF * 3))) return false;
    if (S.baked != S.gotArt || S.bakedD != D) bake(D);
    int bx0 = 0, by0 = 0, bx1 = FIG_W, by1 = FIG_H, c0, c1, c2, c3;
    if (gfx__frame_clip_px(&c0, &c1, &c2, &c3)) { bx0 = c0 > 0 ? c0 : 0; by0 = c1 > 0 ? c1 : 0; bx1 = c2 < FIG_W ? c2 : FIG_W; by1 = c3 < FIG_H ? c3 : FIG_H; }
    if (y0 < by0) y0 = by0;
    if (y1 > by1) y1 = by1;
    const float k = HALF / (2 * r);                     // cached px per panel px
    const int32_t step = (int32_t)(k * 65536), last = (HALF - 1) << 16;
    uint8_t *fb = gfx_rgb();
    for (int y = y0; y < y1; y++) {
        float dy = y + 0.5f - cy, h2 = r * r - dy * dy;
        if (h2 <= 0) continue;
        float h = sqrtf(h2);
        int i0 = (int)ceilf(cx - h - 0.5f), i1 = (int)floorf(cx + h - 0.5f) + 1;
        if (i0 < bx0) i0 = bx0;
        if (i1 > bx1) i1 = bx1;
        if (i0 >= i1) continue;
        gfx_touch(i0, y, i1, y + 1);
        int sy = (int)((y + 0.5f - (cy - r)) * k);
        const uint8_t *row = S.half + (sy < 0 ? 0 : sy > HALF - 1 ? HALF - 1 : sy) * HALF * 3;
        int32_t u = (int32_t)((i0 + 0.5f - (cx - r)) * k * 65536);
        uint8_t *q = fb + (y * FIG_W + i0) * 3;
        for (int x = i0; x < i1; x++, q += 3, u += step) {
            const uint8_t *p = row + 3 * ((u < 0 ? 0 : u > last ? last : u) >> 16);
            if (A >= 256) { q[0] = p[0]; q[1] = p[1]; q[2] = p[2]; continue; }
            for (int c = 0; c < 3; c++) q[c] = (uint8_t)(q[c] + (((p[c] - q[c]) * A) >> 8));
        }
    }
    return true;
}

// ----- `watch companion playing|paused POS DUR TITLE|ARTIST`, `watch companion art`, `watch companion off` -----
void fig__media_play(const char *arg, const char *rest)
{
    static uint8_t art = 0;
    static int n;
    uint8_t m[128] = { 'M', '1', 'S' };
    if (!strcmp(arg, "off")) { S.at = 0; return; }
    if (!strcmp(arg, "art")) {                          // a test picture: a sunset in bands, through the real chunks
        uint8_t *blob = ART_ALLOC(ART_BYTES);
        if (!blob) return;
        for (int i = 0; i < 256; i++) { blob[3 * i] = (uint8_t)(255 - i / 2); blob[3 * i + 1] = (uint8_t)(40 + i * 3 / 4); blob[3 * i + 2] = (uint8_t)(90 + i * 5 / 8); }
        for (int y = 0; y < SIDE; y++)
            for (int x = 0; x < SIDE; x++) {
                int dx = x - 56, dy = y - 46;
                blob[ART_PAL + y * SIDE + x] = (uint8_t)(dx * dx + dy * dy < 24 * 24 ? 230 : y > 72 ? (y * 3 + x) % 40 : 60 + y);
            }
        art = 7;
        for (int off = 0; off < ART_BYTES; off += CHUNK) {
            int len = ART_BYTES - off < CHUNK ? ART_BYTES - off : CHUNK;
            uint8_t a[128] = { 'M', '1', 'A', art, 0, (uint8_t)off, (uint8_t)(off >> 8) };
            memcpy(a + 7, blob + off, (size_t)len);
            fig__media_phone(a, 7 + len);
        }
        free(blob);
        if (S.at > 0) { S.art = art; S.at = fig_now(); }
        return;
    }
    int pos = 0, dur = 0, used = 0;
    sscanf(rest, "%d %d %n", &pos, &dur, &used);
    const char *t = rest + used, *bar = strchr(t, '|');
    m[3] = (uint8_t)(1 | (!strcmp(arg, "playing") ? 2 : 0));
    m[4] = (uint8_t)pos; m[5] = (uint8_t)(pos >> 8); m[6] = (uint8_t)dur; m[7] = (uint8_t)(dur >> 8);
    m[8] = art; m[10] = 7; m[11] = 15;
    int tn = bar ? (int)(bar - t) : (int)strlen(t);
    if (tn > 56) tn = 56;
    memcpy(m + 12, t, (size_t)tn);
    n = 12 + tn;
    m[n++] = 0;
    if (bar) { int an = (int)strlen(bar + 1); if (an > 56) an = 56; memcpy(m + n, bar + 1, (size_t)an); n += an; }
    fig__media_phone(m, n);
}
