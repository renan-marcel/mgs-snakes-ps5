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
} R2vkPresentOptions;

void r2vkSetPresentOptions(const R2vkPresentOptions* options);
// The display thread's last 5 s report ("display: ..."), for the port's log; false if none yet
bool r2vkPresentReport(char* out, unsigned long size);

#ifdef __cplusplus
}

namespace r2vk {
R2vkPresentOptions sanitize(R2vkPresentOptions in);  // modes out of range: Auto; sharpness clamped to 0-100 in 10s
R2vkPresentOptions presentOptions();                // the last options set (sanitized)
}  // namespace r2vk
#endif
