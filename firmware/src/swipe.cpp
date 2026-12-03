#include "swipe.h"

static int iabs(int v) { return v < 0 ? -v : v; }

void swipe_clear(Swipe* s) { *s = {}; }

static SwipeDir classify(const Swipe* s, uint32_t now_ms, int panel_w) {
    const int dx = s->x - s->x0;
    const int dy = s->y - s->y0;
    const int min_px = panel_w / SWIPE_MIN_FRACTION > SWIPE_MIN_PX ? panel_w / SWIPE_MIN_FRACTION : SWIPE_MIN_PX;
    if (now_ms - s->t0 > SWIPE_MAX_MS) return SWIPE_NONE;
    if (iabs(dx) < min_px || iabs(dx) < 2 * iabs(dy)) return SWIPE_NONE;
    return dx < 0 ? SWIPE_LEFT : SWIPE_RIGHT;
}

SwipeDir swipe_step(Swipe* s, bool pressed, int x, int y, uint32_t now_ms, int panel_w) {
    if (pressed) {
        if (!s->down) {
            s->down = true;
            s->x0 = (int16_t)x;
            s->y0 = (int16_t)y;
            s->t0 = now_ms;
        }
        s->x = (int16_t)x;
        s->y = (int16_t)y;
        return SWIPE_NONE;
    }
    if (!s->down) return SWIPE_NONE;
    s->down = false;
    return classify(s, now_ms, panel_w);
}
