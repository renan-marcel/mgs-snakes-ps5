# PS5 frame generation (M2), implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** With r2vk running, the Display page's rows Frame generation (Off / Auto / 2x / 3x / 4x), Frame pacing
(On / Off) and Sharpness (0–100) work: 30 fps play shows 60 fps with Auto, frames evenly spaced.

**Architecture:** r2vk takes over presentation. The surface's "current texture" becomes an offscreen game frame;
`Present` hands it to a **display thread** that keeps the previous and current frames, makes the in-between frames
with the built-in interpolation (copy → luma at quarter size → block flow 16×16, radius 8 → median 3×3 → synth per
made frame), sharpens, and presents each frame on an even line (`step = interval / shown`). Settings reach r2vk
through a small PS5-only control call. The game thread no longer waits on the swapchain.

**Tech Stack:** C++20, Vulkan (RADV, r2vk's device), GLSL compute shaders compiled by `glslangValidator`
(`/usr/bin/glslangValidator`, present on the build machine) to SPIR-V headers checked into `ps5/r2vk/fg/`.

**Spec:** `docs/superpowers/specs/2026-12-02-ps5-vulkan-engine-design.md` (§2 goal 2, §5.4, §6 M2, §7, §10).

## Global Constraints

- PS5 only (`__PROSPERO__` / `PROSPERO`); desktop builds unchanged; the rows hidden when the running engine is Dawn
  (with the engine-choice plan: the running engine; without it: `R2_PS5_ENGINE=vulkan` builds only).
- Rows under a new Display heading "UPSCALER AND FRAME GENERATION"; settings.ini keys `frame_generation`
  (`off|auto|2x|3x|4x`), `frame_pacing` (`on|off`), `sharpness` (0–100 in 10s). PS5 defaults: Auto, On, 0.
- Frame generation pauses (shows the game frame alone) while the port's menu is open, and after a gap over 100 ms
  (loading).
- Auto: multiplier = the display's 59.94 Hz over the game's measured rate, rounded, 1–4 (30 fps play → 2x; 60 fps
  scenes → none made).
- Memory: images remade on a size/multiplier change; when direct memory runs short (the heartbeat's free value under
  256 MiB) the frame-generation images are freed and Auto acts as Off until it recovers (log line).
- Per task: console test first, then the PC host tests; handoff rewritten at the end of every task.
- Starts after M1 Task 9 (the parity check), so frame generation is built on an engine whose picture is accepted.

## Review Focus

1. Frame generation Off must cost nothing: fps and game-thread busy equal to M1's (the display thread passes frames
   through without extra copies beyond one).
2. The port's menu, toasts and HUD text: no smear (menu open → paused; HUD smear is the known risk; the owner judges).
3. Scene cuts (cutscene → play, camera cuts): the made frame between two unrelated pictures must not show a ghost; a
   cut detector (mean luma difference over a threshold) shows the new frame alone.
4. Resizing the internal resolution with frame generation on: images remade, no leak (heartbeat ±2 MiB after 10 changes).
5. The game's own 60 fps scenes with Auto: nothing made, no added latency beyond one frame.

---

### Task 1: rows, settings and the control call

**Interfaces:** Produces `ps5/r2vk/include/r2vk/control.h`:
`struct R2vkPresentOptions { int frameGeneration; /*0 off, 1 auto, 2-4*/ bool pacing; int sharpness; bool paused; };`
`void r2vkSetPresentOptions(const R2vkPresentOptions*);` `bool r2vkPresentReport(char* out, size_t size);`

**Files:** `src/runtime/settings.h/.cpp`, `src/runtime/gfx/menu.cpp` (`pageDisplay`), the port's per-frame hook that
knows the menu is open (call `r2vkSetPresentOptions` when a row or the menu state changes), `ps5/r2vk/control.cpp`
(stores the options for Task 2), test: `ps5/r2vk/tests/test_settings_fg.cpp` (parse of each key: valid values, out of
range → default).

- [ ] Failing parse test → implement → build, deploy, console: the rows show and save (settings.ini read back over FTP)
  → host tests → commit.

### Task 2: the display thread (frames passed through)

**Files:** `ps5/r2vk/display.h/.cpp` (thread, queue of finished frames, pacing), `surface.cpp` (GetCurrentTexture
returns an offscreen frame from a ring of 3; Present queues it), `queue.cpp` (one queue mutex for submit/present
from two threads).

- [ ] Host test `test_pacing.cpp`: `presentTimes(interval, shown, vsync)` gives evenly spaced lines (2x at 33.4 ms →
  16.7 ms steps; a late frame does not bunch the next).
- [ ] Implement; frame generation forced Off.
- [ ] Console: Dock 60 s: fps and busy equal to M1 (Review Focus 1); the display thread's 5 s report line (`display:
  shown, made, late, step`).
- [ ] Host tests; commit.

### Task 3: the interpolation passes

**Files:** `ps5/r2vk/fg/*.comp` (copy, luma, flow, median, synth), `ps5/r2vk/fg/build.sh` (glslangValidator →
`*.spv.h`, checked in), `ps5/r2vk/framegen.h/.cpp` (images, pipelines, recording on the display thread).

- [ ] Probe test (PPSA99204): two frames, the second a checkerboard shifted 8 px right; synth at t = 0.5 → the
  readback is the checkerboard shifted 4 px (±1 px), "framegen shift ok"; a cut (unrelated frames) → "framegen cut ok".
- [ ] Implement; build; console probe; then the game with 2x forced: the owner looks at Dock.
- [ ] Host tests; commit.

### Task 4: multiplier, Auto, pauses, memory

- [ ] Host test `test_multiplier.cpp`: `multiplier(mode, gameIntervalMs, displayHz, gapMs, menuOpen, memoryLow)`:
  Auto at 33.4 ms → 2; at 16.7 → 1; gap 120 → 1; menu open → 1; 3x fixed → 3; memory low → 1.
- [ ] Implement; console: Auto in Dock → the heartbeat shows ~60 shown fps; menu open → made 0; loading → no ghost.
- [ ] Host tests; commit.

### Task 5: sharpness

- [ ] Probe: an edge image, sharpness 0 → unchanged readback, 100 → the edge's contrast larger (number logged).
- [ ] Implement the RCAS-style pass on the display thread (after synth, before present); console; host tests; commit.

### Task 6: M2 check

- [ ] Review Focus 1–5 on the console, each recorded in `docs/ps5/port-notes.md` ("Frame generation" section).
- [ ] The owner plays with Auto and 2x–4x and decides the default; commit `PS5: frame generation (M2)`; handoff.
