# PS5 port: proof of concept (design)

Approved 2026-12-01.

## Intent

Run Twin Snakes Recomp as a native PS5 title on the owner's own console. The aim is a proof of concept;
a public release is evaluated only once gameplay is stable. The architecture follows the owner's PS5
Longshot Plus fork (`ps5-port-catalog.md`, `ps5/build.py`, `ps5/tools/link.sh`,
`ps5/builder/build_kit.sh`, `host/ps5/platform.c`, `host/ps5/hos_sdl_ps5.c`), with
mihawk-99/PS5_VulkanTemplate as the minimal graphics baseline.

## Goals

- Read a locally supplied disc image, boot to the title screen and enter gameplay with DualSense input
  and audio.
- Logs that tell a game-runtime failure apart from a graphics/presentation failure.
- Desktop builds (Windows, Linux, macOS, Android) keep their current SDL3 behaviour.
- Every milestone is recorded as: compiles / links / tested on hardware.

## Non-goals (for now)

- The settings menu on the console, release packaging, a builder.
- Rebuilding the PS5 stack: it is taken at the catalog's pins from the Longshot fork's existing `.local`.

## Anti-goals

- A renderer rewrite before Dawn's surface integration has been investigated and shown to fail.
- Changing desktop behaviour to suit the console.
- Shipping anything made from the game.

## Constraints

- Stack pins: PS5_PayloadSDK `27d76d74`, PS5_Mesa `0f86253f`, PS5_Vulkan `05d9c17`. Built on WSL
  (Debian) with `prospero-clang18`; RADV linked `--whole-archive` (nothing it contains linked twice).
- Renderer: Aurora `377ed36` + `patches/aurora/*`, Dawn `encounter/dawn@1155e0ed`.
- Address space: the console grants nothing at or above 1 TiB; RADV keeps [8, 12) GiB and
  [256, 512) GiB; the platform heap 16 GiB at 128 GiB. `memory.cpp`'s guest base (2 TiB) must move.
- No memfd on the console: the MEM1 mirror needs `ps5platform/shm.h` (or another double mapping).
- No environment at launch: configuration from a file in `/app0`.

## Approaches considered

1. **Dawn with a PS5 platform patch (chosen).** The pinned Dawn fork already has a `SWITCH` platform:
   an empty Vulkan library name (no `dlopen`, entry points from the linked driver) and its own surface
   type created with `vkCreateViSurfaceNN`. A `PS5` platform modeled on it uses the statically linked
   RADV and a surface created with `vkCreateDisplayPlaneSurfaceKHR`. Aurora gets one case in
   `lib/dawn/BackendBinding.cpp`. Keeps the whole renderer and its 30 patches.
2. **Rewrite Aurora's backend on raw Vulkan.** Only if Dawn renders offscreen but cannot present after
   the surface path has been investigated.
3. **Port SDL3 itself to the console.** First rejected in favour of a shim. **Chosen instead on
   2026-12-01** (owner's decision during M3 planning): Aurora uses ~150 SDL3 functions in 30 files and
   SDL types throughout (`SDL_Event`, `SDL_Window`, `SDL_IOStream`), so a shim would be far more code and
   reach deep into Aurora. SDL3 3.4.20 (Aurora's pin) is built for the PS5 with its dummy video/audio
   drivers; the console's parts come in from outside: the display surface through Aurora's external
   surface path (`AuroraSurfaceDesc`) and Dawn's PS5 surface source, the DualSense through an SDL virtual
   joystick, sound through sceAudioOut.

## Design

- `ps5/` in this repo: a CMake toolchain file wrapping `prospero-clang18` (flags from Longshot's
  `ps5/build.py`: `-march=znver2 -fno-omit-frame-pointer -ffunction-sections -fdata-sections`), and a
  `link.sh` adapted from Longshot's (CRT, AGC stubs, `radv_link_recipe`, local version map, weak-symbol
  pass, null-import check, `ps5-native-tool link` + `self --sign`), without FFmpeg/zstd.
- Cross build: the recompiler runs on the build machine (`R2_HOST_RECOMP`, as for Android); its
  generated C++ is compiled for the PS5 target.
- Milestones:
  - **M1** PS5_VulkanTemplate triangle: Vulkan device, display surface, a presented frame.
  - **M2** Dawn PS5 platform patch; separate tests for adapter + device, offscreen render, present.
  - **M3** the same path through Aurora.
  - **M4** headless boot of the recompiled game: guest mapping, MEM1 mirror, fault handler, fiber and
    thread stacks; guest mappings, host heap and graphics allocations measured separately.
  - **M5** PS5 services behind SDL3 (DualSense as a virtual joystick, sceAudioOut, paths) → title
    screen → gameplay.
- `docs/ps5/port-notes.md` records every change needed for this project, the milestone status table,
  and any Dawn blocker as: failing dependency/API/extension + smallest reproducing test.

## Left to the builder

File layout inside `ps5/`, the shim's internal structure, the title ID for the test title, log file
locations under the title folder.
