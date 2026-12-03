// PS5: the light bar's colour for Snake's life (ps5_lightbar.h). Pure: the host tests build it too.
#include "ps5_lightbar.h"

#include <algorithm>
#include <cmath>

namespace ps5::lightbar {

// White at full life, redder and darker as it drops (green and blue fall with the life, red stays): at half
// (255, 128, 128). At a quarter or less it pulses once a second between full and a fifth. 0 (the game's death):
// solid red. No maximum yet (0): shown as full.
Color lifeColor(int life, int most, double seconds) {
    if (life <= 0) return {255, 0, 0};
    const double f = most <= 0 ? 1.0 : std::clamp(double(life) / double(most), 0.0, 1.0);
    const double gb = 255.0 * f;
    double k = 1.0;
    if (f <= 0.25) k = 0.6 + 0.4 * std::cos(2.0 * 3.14159265358979 * seconds);
    auto byte = [](double v) { return uint8_t(std::lround(std::clamp(v, 0.0, 255.0))); };
    return {byte(255.0 * k), byte(gb * k), byte(gb * k)};
}

}  // namespace ps5::lightbar
