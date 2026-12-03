#pragma once
// Horizontal swipe recognition for paging between the meters and the GitLab
// page. Fed from the touch read callback (main.cpp my_touch_cb), one sample
// per read; a swipe is decided when the finger lifts.
//
// Pure (no Arduino / LVGL) so the native tests cover it:
//   pio test -d firmware -e native -f test_swipe
#include <stdint.h>

#define SWIPE_MAX_MS        900UL   // slower than this is a drag, not a swipe
#define SWIPE_MIN_PX        40      // floor for small panels
#define SWIPE_MIN_FRACTION  5       // or a fifth of the panel's width, if wider

enum SwipeDir { SWIPE_NONE, SWIPE_LEFT, SWIPE_RIGHT };

struct Swipe {
    bool     down;
    int16_t  x0, y0, x, y;
    uint32_t t0;
};

void swipe_clear(Swipe* s);

// One touch sample. Returns the swipe that ended with this sample (on the
// lift), else SWIPE_NONE. `panel_w` sets the distance threshold.
SwipeDir swipe_step(Swipe* s, bool pressed, int x, int y, uint32_t now_ms, int panel_w);
