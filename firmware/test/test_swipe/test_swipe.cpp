// swipe: paging between the meters and the GitLab page.
//   pio test -d firmware -e native -f test_swipe
#include <unity.h>
#include "swipe.h"

static Swipe s;
static const int W = 480;

void setUp(void) { swipe_clear(&s); }
void tearDown(void) {}

// A straight stroke from (x0,y0) to (x1,y1) over `ms`, then the lift.
static SwipeDir stroke(int x0, int y0, int x1, int y1, uint32_t ms) {
    const int steps = 10;
    for (int i = 0; i <= steps; i++) {
        const int x = x0 + (x1 - x0) * i / steps;
        const int y = y0 + (y1 - y0) * i / steps;
        TEST_ASSERT_EQUAL(SWIPE_NONE, swipe_step(&s, true, x, y, 1000 + ms * i / steps, W));
    }
    return swipe_step(&s, false, 0, 0, 1000 + ms + 16, W);
}

static void test_right_to_left_is_left(void) {
    TEST_ASSERT_EQUAL(SWIPE_LEFT, stroke(400, 240, 150, 260, 250));
}

static void test_left_to_right_is_right(void) {
    TEST_ASSERT_EQUAL(SWIPE_RIGHT, stroke(80, 240, 360, 230, 250));
}

static void test_tap_is_nothing(void) {
    TEST_ASSERT_EQUAL(SWIPE_NONE, stroke(240, 240, 243, 241, 80));
}

static void test_short_move_is_nothing(void) {
    TEST_ASSERT_EQUAL(SWIPE_NONE, stroke(240, 240, 180, 240, 150));   // under W/5
}

static void test_vertical_stroke_is_nothing(void) {
    TEST_ASSERT_EQUAL(SWIPE_NONE, stroke(300, 60, 180, 400, 250));
}

static void test_slow_drag_is_nothing(void) {
    TEST_ASSERT_EQUAL(SWIPE_NONE, stroke(400, 240, 100, 240, 1500));
}

static void test_small_panel_uses_floor(void) {
    swipe_clear(&s);
    for (int x = 150; x >= 115; x -= 5) swipe_step(&s, true, x, 100, 1000, 172);
    TEST_ASSERT_EQUAL(SWIPE_NONE, swipe_step(&s, false, 0, 0, 1100, 172));   // 35 px < 40 px floor
    for (int x = 150; x >= 105; x -= 5) swipe_step(&s, true, x, 100, 2000, 172);
    TEST_ASSERT_EQUAL(SWIPE_LEFT, swipe_step(&s, false, 0, 0, 2100, 172));
}

static void test_lift_without_press_is_nothing(void) {
    TEST_ASSERT_EQUAL(SWIPE_NONE, swipe_step(&s, false, 0, 0, 500, W));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_right_to_left_is_left);
    RUN_TEST(test_left_to_right_is_right);
    RUN_TEST(test_tap_is_nothing);
    RUN_TEST(test_short_move_is_nothing);
    RUN_TEST(test_vertical_stroke_is_nothing);
    RUN_TEST(test_slow_drag_is_nothing);
    RUN_TEST(test_small_panel_uses_floor);
    RUN_TEST(test_lift_without_press_is_nothing);
    return UNITY_END();
}
