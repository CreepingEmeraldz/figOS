// The paired phone (`fig_has(FIG_HW_PHONE)`: a watch whose system talks to a phone app, the CMF Watch Pro 2 and
// Nothing X): whether it's connected, the music it plays, and the weather it last sent. Its notifications already come
// as figOS's own. Nothing here needs a permission: the user chose what their phone shares.
//
//   fig_media_t m; if (fig_media_get(&m) && m.available) … m.title, m.playing …
//   tap:  fig_media_cmd(m.playing ? FIG_MEDIA_PAUSE : FIG_MEDIA_PLAY);
//   fig_weather_t w; if (fig_weather_get(&w)) … w.temp_c, w.city …
//
// Cheap to call every frame (each is read from the system at most once a second). Scenarios and the board's console
// play them: `console watch phone on|off`, `console watch media playing|paused TITLE|ARTIST`, `console watch media off`,
// `console watch weather TEMP CODE CITY`, `console watch weather off`.
#pragma once
#include <stdbool.h>
#include "fig_nav.h"
#include <time.h>

/// The phone is connected now.
bool fig_phone_linked(void);

typedef struct {
    bool available;                      // the phone plays something (or paused it) that can be controlled
    bool playing;
    char title[64], artist[64];          // UTF-8, "" when it didn't say
} fig_media_t;
typedef enum { FIG_MEDIA_PLAY = 1, FIG_MEDIA_PAUSE, FIG_MEDIA_PREVIOUS, FIG_MEDIA_NEXT, FIG_MEDIA_VOLUME_UP,
               FIG_MEDIA_VOLUME_DOWN } fig_media_cmd_t;

/// What the phone plays; false: no phone or no media.
bool fig_media_get(fig_media_t *out);
/// Sends a command to the phone's player. FIG_OK; FIG_ERR_OFFLINE (no phone, or nothing to control);
/// FIG_ERR_UNSUPPORTED (no phone on this device).
int fig_media_cmd(fig_media_cmd_t cmd);

// ----- a companion app on the phone (ui/media.c): what the stock's link doesn't carry -----
// A companion that speaks "M1" on the phone link (Watch Companion) adds the track's position, its artwork and the
// volume, and then takes the commands too. Without one these say no, and the stock's title, artist and controls remain.

/// Call each frame while music is shown (a screen or a tile): it keeps the companion sending.
void fig_media_watch(void);
/// Where the track is, in seconds; false: not known.
bool fig_media_progress(float *pos_s, int *dur_s);
/// The phone's media volume, 0…max; false: not known.
bool fig_media_volume(int *vol, int *max);
/// The track's artwork as a disc filling the glass, multiplied toward black by dim; false (nothing drawn): none.
bool fig_media_art_draw(const fig_xf_t *f, float a, float dim);

/// A message from the companion (the board's link poll).
bool fig__media_phone(const void *msg, int n);   // false: nothing on screen changes yet (a piece of artwork)
/// The console's `watch companion …` (scenarios).
void fig__media_play(const char *arg, const char *rest);
/// The companion's state over what the stock says; false: no companion now.
bool fig__media_companion(fig_media_t *out);
/// A command to the companion; false: no companion now.
bool fig__media_companion_cmd(fig_media_cmd_t cmd);

#define FIG_WEATHER_HOURS 24
#define FIG_WEATHER_DAYS 7
#define FIG_WEATHER_NONE (-999)          // a temperature not given
/// The phone's last forecast, in °C (Fahrenheit is the app's to convert, from its own setting). A condition `code` is
/// the phone app's own (1…26; 0: none): show it as an icon of your own or not at all, never as text.
typedef struct {
    char city[33];                       // UTF-8
    int temp_c, code;                    // now
    int first_hour;                      // the local hour of hour[0]
    struct { int temp_c, code; } hour[FIG_WEATHER_HOURS];             // hour[i]: (first_hour + i) % 24
    struct { int lo_c, hi_c, code; } day[FIG_WEATHER_DAYS];          // day[0]: today
    time_t sunrise, sunset;              // UTC (0: not given)
    time_t received;                     // UTC: when the phone sent it (0: unknown); it's dropped at midnight
} fig_weather_t;

/// The forecast; false: none (no phone, or none sent since midnight).
bool fig_weather_get(fig_weather_t *out);
