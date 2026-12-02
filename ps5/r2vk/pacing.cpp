// r2vk: the display thread's pacing (display.h presentTimes). Pure: host tested (tests/test_pacing.cpp).
#include <algorithm>
#include <cmath>

#include "display.h"

namespace r2vk {

std::vector<double> presentTimes(double arrival, double interval, int shown, double vsync, double lastShown) {
    std::vector<double> out;
    if (shown < 1 || vsync <= 0) return out;
    constexpr double kEps = 1e-6;
    // in display lines: the step in whole lines, the first at or after arrival and a step after the last shown
    const long step = std::max(1L, std::lround(interval / vsync / shown));
    long first = long(std::ceil(arrival / vsync - kEps));
    if (std::isfinite(lastShown)) first = std::max(first, std::lround(lastShown / vsync) + 1);
    for (int i = 0; i < shown; i++) out.push_back(double(first + i * step) * vsync);
    return out;
}

}  // namespace r2vk
