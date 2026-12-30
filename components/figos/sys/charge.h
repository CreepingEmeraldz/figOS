// (the OS's own) the charging screen (sys/charge.c). Frame loop only.
#pragma once
#include <stdbool.h>
#include "fig_nav.h"

extern const fig_screen_t FIG_SCREEN_CHARGE;
/// Each frame: notes the charger going on and off, and the screen waking on it.
void fig__charge_frame(double tn, bool locked);
/// It is on top: the screen stays on (the same ten minutes' limit as an app's).
bool fig__charge_showing(void);
