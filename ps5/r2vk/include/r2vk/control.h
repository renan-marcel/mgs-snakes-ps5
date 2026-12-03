// r2vk: what the port tells r2vk about presenting (frame generation, M2): its Display rows and whether its menu is
// open. Called every frame from the port (gfx/menu.cpp hudFrameEnd); r2vk's display thread reads the last value.
// docs/superpowers/plans/2026-12-02-ps5-frame-generation-m2.md
#pragma once

#ifndef __cplusplus
#include <stdbool.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct R2vkPresentOptions {
    int frameGeneration;  // 0 Off, 1 Auto (fill to the display's rate), 2, 3, 4 (frames shown per game frame)
    bool pacing;          // frames on even lines (On) or as soon as made
    int sharpness;        // 0-100, in 10s
    bool paused;          // the port's menu is open: the game frame alone (made frames would smear its text)
    int outputHz;         // the display's rate with frame generation on (0 or 60: 60; else a rate r2vkDisplayRates
                          // gives); frame generation off: 60 (the game's own rate stays 60 either way)
    bool hdr;             // HDR10 output wanted (Display > HDR); acted on only where r2vkHdrAvailable()
    int hdrPaperNits;     // HDR10: nits of the game's white (0: 200)
    int hdrPeakNits;      // HDR10: nits its highlights are lifted to (0 or <= hdrPaperNits: none lifted)
} R2vkPresentOptions;

void r2vkSetPresentOptions(const R2vkPresentOptions* options);
// Whether the HDR row can act: the display offers an HDR10 surface format (logged when the surface is made) and
// r2vk has its HDR10 output. False until both: the console's display driver offers sRGB only today.
bool r2vkHdrAvailable(void);
// What the display shows: 0 SDR, 1 HDR10, 2 HDR10 asked for but refused by the console (SDR; the log says why)
int r2vkHdrState(void);
// The display thread's last 5 s report ("display: ..."), for the port's log; false if none yet
bool r2vkPresentReport(char* out, unsigned long size);
// The display's rates at the surface's size, whole Hz, lowest first (up to `max`); how many there are (0: no surface)
int r2vkDisplayRates(int* hz, int max);

#ifdef __cplusplus
}

namespace r2vk {
R2vkPresentOptions sanitize(R2vkPresentOptions in);  // modes out of range: Auto; sharpness clamped to 0-100 in 10s
R2vkPresentOptions presentOptions();                // the last options set (sanitized)
// The display rate to use, Hz: outputHz when frame generation is on and the display has it, else 60
int wantedHz(const R2vkPresentOptions& options, const int* rates, int count);
// Whether surface formats (VkFormat, VkColorSpaceKHR values; count of them) hold HDR10: the ST 2084 (PQ) colour
// space with 10 bits or more (A2B10G10R10, A2R10G10B10, R16G16B16A16_SFLOAT)
bool hdr10Offered(const int* formats, const int* colorSpaces, int count);
void setHdrOffered(bool offered);  // (surface.cpp, when the surface is made)
void setHdrState(int state);       // (display.cpp, every frame: r2vkHdrState's value)
}  // namespace r2vk
#endif
