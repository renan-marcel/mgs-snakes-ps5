// r2vk host tests: when the display thread shows each frame (display.h presentTimes)
#include <cmath>
#include <limits>

#include "display.h"
#include "test.h"

using r2vk::presentTimes;

namespace {
constexpr double kVsync = 1000.0 / 60.0;
constexpr double kNone = -std::numeric_limits<double>::infinity();
bool near(double a, double b) { return std::fabs(a - b) < 0.01; }
}  // namespace

TEST(pacing_two_per_game_frame_evenly) {
    const auto t = presentTimes(0.0, 2 * kVsync, 2, kVsync, kNone);  // 30 fps game, 2x
    CHECK_EQ(t.size(), size_t(2));
    CHECK(near(t[0], 0.0));
    CHECK(near(t[1] - t[0], kVsync));
}

TEST(pacing_one_shown_on_the_next_line) {
    const auto t = presentTimes(5.0, 2 * kVsync, 1, kVsync, kNone);  // pass-through: the line at or after arrival
    CHECK_EQ(t.size(), size_t(1));
    CHECK(near(t[0], kVsync));
}

TEST(pacing_late_frame_does_not_bunch) {
    // the last frame went on line 1; this one arrives late (40 ms, line 2.4): its two go on lines 3 and 4
    const auto late = presentTimes(40.0, 2 * kVsync, 2, kVsync, kVsync);
    CHECK_EQ(late.size(), size_t(2));
    CHECK(near(late[0], 3 * kVsync));
    CHECK(near(late[1], 4 * kVsync));
    // the next arrives on time (line 4): never on a line already used, still one line apart
    const auto next = presentTimes(4 * kVsync, 2 * kVsync, 2, kVsync, late[1]);
    CHECK(near(next[0], 5 * kVsync));
    CHECK(near(next[1], 6 * kVsync));
}

TEST(pacing_three_per_game_frame_at_20_fps) {
    const auto t = presentTimes(0.0, 3 * kVsync, 3, kVsync, kNone);
    CHECK_EQ(t.size(), size_t(3));
    CHECK(near(t[2] - t[0], 2 * kVsync));
}

TEST(pacing_more_shown_than_lines_keeps_one_line_apart) {
    const auto t = presentTimes(0.0, 2 * kVsync, 4, kVsync, kNone);  // 4x of a 30 fps game on a 60 Hz display
    CHECK_EQ(t.size(), size_t(4));
    CHECK(near(t[1] - t[0], kVsync));
    CHECK(near(t[3] - t[0], 3 * kVsync));
}
