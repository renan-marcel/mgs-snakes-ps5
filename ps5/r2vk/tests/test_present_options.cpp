// r2vk host tests: the present options the port hands to r2vk (r2vk/control.h)
#include "r2vk/control.h"
#include "test.h"

using r2vk::sanitize;

TEST(present_options_valid_kept) {
    const R2vkPresentOptions in{3, false, 40, true};
    const R2vkPresentOptions out = sanitize(in);
    CHECK_EQ(out.frameGeneration, 3);
    CHECK_EQ(out.pacing, false);
    CHECK_EQ(out.sharpness, 40);
    CHECK_EQ(out.paused, true);
}

TEST(present_options_out_of_range) {
    CHECK_EQ(sanitize({7, true, 0, false}).frameGeneration, 1);   // (unknown mode: Auto)
    CHECK_EQ(sanitize({-1, true, 0, false}).frameGeneration, 1);
    CHECK_EQ(sanitize({0, true, 150, false}).sharpness, 100);     // (clamped)
    CHECK_EQ(sanitize({0, true, -5, false}).sharpness, 0);
    CHECK_EQ(sanitize({0, true, 37, false}).sharpness, 40);       // (to the nearest 10)
}

TEST(present_options_set_and_get) {
    const R2vkPresentOptions in{2, true, 20, false};
    r2vkSetPresentOptions(&in);
    const R2vkPresentOptions got = r2vk::presentOptions();
    CHECK_EQ(got.frameGeneration, 2);
    CHECK_EQ(got.sharpness, 20);
}

TEST(present_options_output_rate) {
    const int both[] = {60, 120};
    const int only60[] = {60};
    CHECK_EQ(r2vk::wantedHz({1, true, 0, false, 120}, both, 2), 120);    // (frame generation on, the TV has it)
    CHECK_EQ(r2vk::wantedHz({0, true, 0, false, 120}, both, 2), 60);     // (frame generation off: 60)
    CHECK_EQ(r2vk::wantedHz({2, true, 0, false, 120}, only60, 1), 60);   // (the TV lacks it: 60)
    CHECK_EQ(r2vk::wantedHz({2, true, 0, false, 0}, both, 2), 60);       // (none asked)
    CHECK_EQ(r2vk::wantedHz({2, true, 0, false, 90}, both, 2), 60);      // (a rate the TV lacks)
    CHECK_EQ(sanitize({1, true, 0, false, -3}).outputHz, 0);
}
