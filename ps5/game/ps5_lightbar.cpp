// PS5: the light bar's colour to the DualSense (ps5_lightbar.h). Called every retrace (60 a second); the pad is
// written at most every third one (20 a second, enough for the low-life pulse), only when the colour changed or
// every two seconds (a pad connected again starts in the system's colour). Off: scePadResetLightBar, once.
#include "ps5_lightbar.h"

#include "platform.h"

namespace ps5 {

void lightBarTick(bool show, int life, int most) {
    static bool shown = false;
    static lightbar::Color last;
    static unsigned ticks = 0, sinceSent = 0;
    ticks++;
    if (!show) {
        if (shown) pad_light_bar_reset();
        shown = false;
        return;
    }
    if (ticks % 3) return;
    sinceSent += 3;
    const lightbar::Color c = lightbar::lifeColor(life, most, ticks / 60.0);
    if (shown && c == last && sinceSent < 120) return;
    pad_light_bar(c.r, c.g, c.b);
    last = c;
    shown = true;
    sinceSent = 0;
}

}  // namespace ps5
