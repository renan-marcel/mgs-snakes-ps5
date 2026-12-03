// PS5: the DualSense light bar shows Snake's life (settings.ini light_bar_life; CONTROLS > Light bar shows life).
// lifeColor is pure (host test: ps5/r2vk/tests/test_lightbar.cpp); lightBarTick (ps5_lightbar.cpp) sends it to the
// pad from the game's retrace (hle_game.cpp gameStateTick).
#pragma once

#include <cstdint>

namespace ps5::lightbar {

struct Color {
    uint8_t r = 0, g = 0, b = 0;
    bool operator==(const Color&) const = default;
};

Color lifeColor(int life, int most, double seconds);

}  // namespace ps5::lightbar

namespace ps5 {
// Every retrace: `show` (the setting on, in play, the status record there) with the life the LIFE bar shows and
// its most. Off: the system's own colour back.
void lightBarTick(bool show, int life, int most);
}  // namespace ps5
