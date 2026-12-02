# Handoff: the PS5 Vulkan engine (r2vk)

Updated at the end of every task. Last update: 2026-12-02, M1 done; M2 Tasks 1-2 done (rows; display thread); next: r2vk CPU cost per draw (owner to confirm), then M2 Task 3.

## What this is

A PS5-only WebGPU implementation over Vulkan (RADV), "r2vk", that replaces Dawn on the console behind the CMake
switch `R2_PS5_ENGINE` (`dawn` default, `vulkan`). Aurora (the GX emulation) keeps talking `webgpu_cpp.h`; on the
PS5 with `vulkan` it links r2vk instead of Dawn. Windows and other platforms keep Dawn, unchanged. After parity
(M1) come frame generation (M2) and FSR 3.1 (M3), with their Display rows on the PS5 only.

- Design: `docs/superpowers/specs/2026-12-02-ps5-vulkan-engine-design.md`
- Plan (M1 in detail, M2/M3 outline): `docs/superpowers/plans/2026-12-02-ps5-vulkan-engine-m1.md`
- Ledger (per task results and rulings, git-ignored): `.superpowers/sdd/2026-12-02-ps5-vulkan-engine-m1/progress.md`
- Branch: `ps5-vulkan-engine`

## How to work (the owner's rules)

- Never ship anything made from the game; desktop builds unchanged; PS5 code only behind `__PROSPERO__` / `PROSPERO`.
- Build and deploy after each step. **Per task: console test first, the PC host tests only after it** (2026-12-02).
- This file is rewritten at the end of every task.

### Commands

| What | Command (from Git Bash in the repository) |
|---|---|
| Build r2vk targets | `MSYS_NO_PATHCONV=1 wsl -d Debian bash -c 'cd /mnt/c/Users/Renan/Desktop/Longshot/mgs-snakes && R2_PS5_BUILD=$HOME/ps5-r2vk bash ps5/tools/game.sh r2vk_probe'` (or `mgs_snakes`) |
| Build the Dawn game | same with `R2_PS5_BUILD=$HOME/ps5-m3 … mgs_snakes` |
| Upload a file | `MSYS_NO_PATHCONV=1 python ps5/tools/upload.py //wsl.localhost/Debian/home/renan/<build>/dist/<TITLE>/eboot.bin /data/homebrew/<TITLE>/eboot.bin` |
| Logs | `python ps5/tools/fetch-log.py 192.168.1.177 <TITLE> --list`, then the name without `.txt` |
| PC host tests | `wsl -d Debian bash /mnt/c/Users/Renan/Desktop/Longshot/mgs-snakes/ps5/r2vk/tests/run.sh` |

Titles: PPSA99203 the game (folder has `disc1.rvz`, `disc2.rvz`), PPSA99204 the r2vk probe. Crash addresses in a
log are the ELF's + 0x400000 (`llvm-symbolizer --obj=<build>/mgs_snakes.ps5link/link/llvm-pie.elf`).

## Done

| Task | Result | Commits |
|---|---|---|
| 1 Build/deploy tools | `ps5/tools/game.sh`, `ps5/tools/upload.py` (accepts SELF stored as ELF), notes | `5c3d6b0..fe71ecb` |
| 2 Switch + API surface | `R2_PS5_ENGINE`, Aurora patch 0062 (`AURORA_WEBGPU_TARGET`), `api.txt` (97 functions), stub generator (`r2vk: unimplemented X` + abort) | `fe71ecb..50cb242` |
| 3 Formats + barrier tracker | `formats.*`, `tracker.*` (synchronization2), host tests | `50cb242..f7095ff` |
| 4 Device, surface, present (M1a) | instance/adapter/device, display plane surface, swapchain, clear + present; probe: 600 frames in 9.97 s (60.21 fps) | `f7095ff..edf8df4` |
| 5 Resources, uploads, copies | upload ring (32 MiB), WriteBuffer/WriteTexture, mapping, textures, samplers, 4 copies; probe: `readback ok`, memory level over 600 frames of churn, 60.11 fps | `edf8df4..120097a` |
| 6 Shaders, bind groups, pipelines, passes | WGSL → Tint IR → SPIR-V per entry point (`wgsl.*`), bind group / pipeline layouts and bind groups from growing descriptor pools (`binding.cpp`, `pools.*`), render/compute pipelines deduplicated by hash with a `VkPipelineCache` in `$R2_USER_DIR/r2vk-pipelines.bin` (`pipeline.cpp`, `keys.*`), render and compute pass commands (`pass.cpp`); probe: `quad pixel ok`, `compute ok`, WGSL error reported with the label, 5000 bind groups ×2 in a frame, 60.03 fps | `120097a..a42aa7e` |
| 7 The game boots, the menu draws (M1b) | no stub hit; title, intro, Dock, menu draw; pipelines made outside the big lock (Aurora's pipeline workers were serialized: 6.3 s stalls → 2.5 s, as Dawn); pipelines keep their modules | `3c51bad..d8c2467` |
| 8 The game draws (M1c) | owner played the scene list: all right; logs: 0 unimplemented, 0 r2vk errors | `d8c6101..c55d8ae` |
| 9 Parity (M1d) | screenshot comparison waived by the owner; r2vk default (then both engines, r2vk default); r2vk holds 30.0 fps in Dock without MSAA | `c55d8ae..` |

Host tests: 15/15 after Task 7 (run after the console test).

### Design decisions carried forward (rulings, in the ledger)

- **Deferred recording**: encoders and passes keep command lists; `Queue::Submit` records them into one Vulkan
  command buffer in submission order with the global trackers; pending queue writes go first (Aurora writes
  textures/buffers after creating its frame encoder).
- Objects are reference counted; a submission holds references until its fence; `Destroy` defers to the last
  submission. One recursive lock around entry points.
- Futures: adapter/device ready at once; others ready when the device's completed serial reaches theirs.
- Present: acquire semaphore waited by the next submission; present records the move to PRESENT_SRC in a small
  submission of its own.
- Descriptor pools are reset only when every set taken from them was released (Aurora keeps bind groups).
- `link.sh` links with `--undefined-version` (a title without the libc shims).
- Tint options follow Dawn's Vulkan backend: uniform buffers kept, point size for point lists, no binding map (WGSL
  `@group/@binding` = Vulkan set/binding). Pipelines need an explicit layout (no `auto`). Every pipeline layout has one
  push-constant range of 256 bytes for all stages; bind groups and immediates are sent at the draw/dispatch (they may
  come before SetPipeline in WebGPU). Pass start sets WebGPU's defaults (full viewport, flipped as Dawn; scissor;
  blend constant 0; stencil reference 0).
- Descriptor pools grow and stay (about 2 MiB after 10000 sets).

## Default engine and the engine choice

- `R2_PS5_ENGINE` defaults to **both** (build folder `~/ps5-both`): Dawn and r2vk in one eboot (173 MB); settings.ini
  `gfx_engine` (`r2vk` default, or `dawn`) picks one at start; Display page, SCREEN, row "Graphics engine" (shows
  "(NEXT START)" when it differs from the running one). Plan: `docs/superpowers/plans/2026-12-02-ps5-engine-choice.md`
  (Tasks 1-3 done, commit `8436635`; Task 4: start time and 60 s Dock per engine still to measure).
- How: r2vk's `wgpu*` are renamed `r2vk_wgpu*` (`ps5/r2vk/gen/r2vk_rename.h`, forced into r2vk); Aurora/ImGui/the port
  call `r2dispatch_wgpu*` (`gen/dispatch_rename.h`, forced in through the `r2gpu` target); `gen/dispatch.cpp` sends each
  call to Dawn or r2vk (`r2dispatchEngine()`). `gen/` is checked in (git add -f: `.gitignore` has `gen/`) and checked
  against Dawn's webgpu.h at build time (`tools/gen-dispatch.py --check`). `gx_bridge.cpp` selects the engine right
  before `aurora_initialize`; r2vk only if `r2vkAvailable()`, else Dawn.
- `~/ps5-r2vk` (vulkan only) and `~/ps5-m3` (Dawn only, Task 9's comparison build) keep their cached engine.
- The options-menu abort on Dawn is **fixed** (root cause found): `patches/dawn/0002-strlen-for-wgpu-strlen.patch`
  (Dawn measured `WGPU_STRLEN` labels with `memchr(str, 0, SIZE_MAX)`, which the console's memchr mishandles). The
  temporary `Commands.cpp` line is gone. `~/ps5-m3` needs a rebuild to get the fix.

M2 plan written, waiting for the owner's go: `docs/superpowers/plans/2026-12-02-ps5-frame-generation-m2.md`.

## In progress: M2 (frame generation)

Plan `docs/superpowers/plans/2026-12-02-ps5-frame-generation-m2.md`, started 2026-12-02 (owner: "vamos para as
implementações"). Ledger: `.superpowers/sdd/2026-12-02-ps5-frame-generation-m2/progress.md`.

- Task 1 done: Display page, end, section FRAME GENERATION (only while r2vk runs): Frame generation OFF/AUTO/2x/3x/4x
  (default AUTO), Frame pacing (on), Sharpness 0-100 in 10s; settings.ini `frame_generation`, `frame_pacing`,
  `sharpness` (console: saved 4x/on/60, read back over FTP); `ps5/r2vk/include/r2vk/control.h` +
  `control.cpp`: `r2vkSetPresentOptions` called every frame from `hudFrameEnd` (paused = the port's menu open),
  `r2vk::presentOptions()` for Task 2. The rows only save for now: the picture changes from Task 3.
- Task 2 done: `ps5/r2vk/display.h/.cpp` (thread; ring of 3 offscreen frames; Present waits while one is queued,
  100 ms cap; copy into the swapchain image; 5 s report `display: N shown, 0 made, late, dropped, step`),
  `pacing.cpp` `presentTimes` (pure, host tested, for Task 3). `R2_DISPLAY_THREAD=0` in the title folder's
  `r2_env.txt` = the old direct present. Console A/B in Dock: same fps with and without (A 30.7-54, B 37-58).
- Found: Dock in play drops to 30-45 fps on r2vk because the game thread saturates (82-91 % busy at 7-10k
  draws/frame); Dawn was 61 % at ~4.9k (M1 Task 7). Proposed next: profile and cut r2vk's per-draw CPU cost
  (recording under the big lock, descriptor/bind work per draw) before M2 Task 3; frame generation does not fix
  game-logic frames lost to CPU.
- WSL now runs with 12 processors (`.wslconfig`, backup `.wslconfig.bak`); its mirrored networking fails to start
  (0x8007054f, falls back to no network): builds need no network; reboot Windows if a download is needed.

## Next

- **Task 8 (M1c)**: play the scene list (title, intro cutscene, Dock, codec, item/weapon menus, radar, first person,
  pause, the port's menu over the game); fix what draws wrong; internal resolution ×10 and menu ×10 with memory
  back within 2 MiB; no `r2vk: unimplemented` in any log.
- **Task 9 (M1d)**: `ps5/tools/compare.py`, screenshots on both engines (≥ 40 dB PSNR), 60 s Dock frame rate equal;
  with the owner's OK flip the default to `vulkan`.
- Then the final whole-branch review, and the M2 plan (frame generation, display thread, pacing; Display rows
  `frame_generation`, `frame_pacing`, `sharpness`) and M3 (FSR 3.1: jitter, motion vectors, `upscaler`,
  `render_resolution`).

## Open issues

- 4x MSAA on r2vk: game thread 80–87% busy, frames lost (Dock); Dawn at 4x not measured.
- Resize without leak (Review Focus 5 / Task 8 Step 3): internal resolution x10 not measured yet.

- `.wslconfig` processors 4 → 16 proposed, not answered (needs `wsl --shutdown`); a fresh configure takes ~20 min.
- The memory check of Task 5 reads the largest free direct-memory block; a VMA total in the log would be stronger.
- Game logs end without closing lines when the game is closed from the system (no crash report): expected.
