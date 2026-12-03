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

TEST(present_options_hdr10_offered) {
    // VkFormat / VkColorSpaceKHR values: 44 B8G8R8A8_UNORM, 64 A2B10G10R10, 58 A2R10G10B10, 97 R16G16B16A16_SFLOAT;
    // 0 SRGB_NONLINEAR, 1000104008 HDR10_ST2084
    const int sdrF[] = {44}, sdrC[] = {0};
    CHECK_EQ(r2vk::hdr10Offered(sdrF, sdrC, 1), false);              // (the console's driver today)
    const int hdrF[] = {44, 64}, hdrC[] = {0, 1000104008};
    CHECK_EQ(r2vk::hdr10Offered(hdrF, hdrC, 2), true);
    const int a2rF[] = {58}, fpF[] = {97}, pqC[] = {1000104008};
    CHECK_EQ(r2vk::hdr10Offered(a2rF, pqC, 1), true);
    CHECK_EQ(r2vk::hdr10Offered(fpF, pqC, 1), true);
    const int eightF[] = {44};
    CHECK_EQ(r2vk::hdr10Offered(eightF, pqC, 1), false);             // (PQ in 8 bits: not HDR10)
    CHECK_EQ(r2vk::hdr10Offered(nullptr, nullptr, 0), false);
}

TEST(present_options_hdr_available_where_offered) {
    R2vkPresentOptions in{1, true, 0, false, 0, true};
    CHECK_EQ(sanitize(in).hdr, true);                                // (the choice passes through)
    r2vk::setHdrOffered(false);
    CHECK_EQ(r2vkHdrAvailable(), false);                             // (the shared RADV: sRGB only)
    r2vk::setHdrOffered(true);
    CHECK_EQ(r2vkHdrAvailable(), true);                              // (the HDR10 RADV; r2vk has the output)
    r2vk::setHdrOffered(false);
}

TEST(present_options_hdr_state) {
    CHECK_EQ(r2vkHdrState(), 0);  // (SDR until the display thread says)
    r2vk::setHdrState(1);
    CHECK_EQ(r2vkHdrState(), 1);
    r2vk::setHdrState(2);
    CHECK_EQ(r2vkHdrState(), 2);  // (refused: the HDR row says so)
    r2vk::setHdrState(0);
}

TEST(present_options_hdr_nits) {
    CHECK_EQ(sanitize({1, true, 0, false, 0, true, 0, 0}).hdrPaperNits, 200);       // (none: 200)
    CHECK_EQ(sanitize({1, true, 0, false, 0, true, 0, 0}).hdrPeakNits, 200);        // (none lifted)
    CHECK_EQ(sanitize({1, true, 0, false, 0, true, 50, 0}).hdrPaperNits, 80);       // (clamped)
    CHECK_EQ(sanitize({1, true, 0, false, 0, true, 900, 0}).hdrPaperNits, 500);
    CHECK_EQ(sanitize({1, true, 0, false, 0, true, 200, 600}).hdrPeakNits, 600);
    CHECK_EQ(sanitize({1, true, 0, false, 0, true, 300, 100}).hdrPeakNits, 300);    // (below white: none lifted)
    CHECK_EQ(sanitize({1, true, 0, false, 0, true, 200, 9000}).hdrPeakNits, 4000);  // (clamped)
}
