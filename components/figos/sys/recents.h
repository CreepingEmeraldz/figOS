// (the OS's own) the recent apps screen (sys/recents.c). Frame loop only.
#pragma once

/// Each frame, after the screens stepped: notes the app in front, and pictures the screen of one just left.
void fig__recents_frame(void);
/// Shows the screen, over the face.
void fig__recents_open(void);
/// The pictures' memory back (they are taken again as apps are used).
void fig__recents_let_go(void);
