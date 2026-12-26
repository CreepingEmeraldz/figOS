// (the OS's own) the recent apps screen (sys/recents.c). Frame loop only.
#pragma once

/// Each frame: notes the app in front.
void fig__recents_frame(void);
/// Shows the screen, over the face.
void fig__recents_open(void);
