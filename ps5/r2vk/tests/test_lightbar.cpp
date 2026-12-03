// PS5 host tests (in the r2vk runner, the port's only host test harness): the DualSense light bar's colour for
// Snake's life (ps5/game/ps5_lightbar.h lifeColor)
#include "../../game/ps5_lightbar.h"
#include "test.h"

using ps5::lightbar::Color;
using ps5::lightbar::lifeColor;

namespace {
int sum(Color c) { return c.r + c.g + c.b; }
}  // namespace

TEST(lightbar_full_life_is_bright_white) {
    const Color c = lifeColor(1200, 1200, 0.0);
    CHECK_EQ(int(c.r), 255);
    CHECK_EQ(int(c.g), 255);
    CHECK_EQ(int(c.b), 255);
}

TEST(lightbar_reddens_as_life_drops) {
    const Color three = lifeColor(900, 1200, 0.0), half = lifeColor(600, 1200, 0.0), third = lifeColor(400, 1200, 0.0);
    CHECK_EQ(int(half.r), 255);  // red stays full
    CHECK(three.g > half.g && half.g > third.g);  // less green and blue: redder
    CHECK_EQ(int(half.g), int(half.b));
    CHECK(sum(three) > sum(half));  // and darker overall: brighter when full
}

TEST(lightbar_low_life_pulses_red) {
    const Color a = lifeColor(200, 1200, 0.0), b = lifeColor(200, 1200, 0.5);  // a peak and a trough of the pulse
    CHECK(a.r > b.r);
    CHECK(b.r > 0);                       // never black
    CHECK(a.g < 64 && a.b < 64);          // red
    const Color steady1 = lifeColor(900, 1200, 0.0), steady2 = lifeColor(900, 1200, 0.5);
    CHECK_EQ(int(steady1.r), int(steady2.r));  // no pulse above a quarter
    CHECK_EQ(int(steady1.g), int(steady2.g));
}

TEST(lightbar_odd_values) {
    const Color dead = lifeColor(0, 1200, 0.0);
    CHECK_EQ(int(dead.r), 255);  // the game's death: solid red
    CHECK_EQ(int(dead.g), 0);
    CHECK_EQ(int(dead.b), 0);
    const Color over = lifeColor(1500, 1200, 0.0), full = lifeColor(1200, 1200, 0.0);
    CHECK_EQ(int(over.g), int(full.g));  // more than the most: full
    const Color none = lifeColor(500, 0, 0.0);  // no maximum (not in play yet): full, not a division by zero
    CHECK_EQ(int(none.g), 255);
    const Color negative = lifeColor(-5, 1200, 0.0);
    CHECK_EQ(int(negative.g), 0);
}
