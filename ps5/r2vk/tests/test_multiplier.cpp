// r2vk host tests: how many frames the display thread shows per game frame (display.h multiplier)
#include "display.h"
#include "test.h"

using r2vk::multiplier;

namespace {
constexpr double k30 = 33.4, k60 = 16.7;
}  // namespace

TEST(multiplier_auto_fills_the_display) {
    CHECK_EQ(multiplier(1, k30, 60, k30, false, false), 2);    // 30 fps game on 60 Hz
    CHECK_EQ(multiplier(1, k60, 60, k60, false, false), 1);    // 60 on 60: nothing to make
    CHECK_EQ(multiplier(1, k60, 120, k60, false, false), 2);   // 60 on 120
    CHECK_EQ(multiplier(1, k30, 120, k30, false, false), 4);   // 30 on 120
    CHECK_EQ(multiplier(1, 50.0, 120, 50.0, false, false), 4); // 20 on 120: 6 lines, at most 4
}

TEST(multiplier_stops) {
    CHECK_EQ(multiplier(1, k30, 60, 120.0, false, false), 1);  // a gap (loading, a hitch): the frame alone
    CHECK_EQ(multiplier(1, k30, 60, k30, true, false), 1);     // the port's menu open
    CHECK_EQ(multiplier(2, k30, 60, k30, false, true), 1);     // memory low
    CHECK_EQ(multiplier(0, k30, 60, k30, false, false), 1);    // off
    CHECK_EQ(multiplier(1, 0.0, 60, k30, false, false), 1);    // no interval measured yet
}

TEST(multiplier_fixed) {
    CHECK_EQ(multiplier(3, k30, 120, k30, false, false), 3);   // 3x with 4 lines free
    CHECK_EQ(multiplier(4, k30, 60, k30, false, false), 2);    // 4x but 2 lines: no backlog
    CHECK_EQ(multiplier(2, k60, 60, k60, false, false), 1);
}
