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
- Task 3 done (5a876fe): own MIT compute passes `ps5/r2vk/fg/` (copy, quarter luma, 16 px block flow, 3x3 vector
  median, synth with still/agreement tests, nearer-frame fallback, scene cut > 0.10), `framegen.h/.cpp`
  (`R2_FG_SELFTEST=1`: shift 4 px error 0.0025, cut ok). The GPL-3.0 reference shaders in PS5_Longshot_Plus are NOT
  used. Made frames are skipped when a newer game frame waits (the game never waits for them).
- r2vk CPU cost (owner: "busque formas de optimizar estas pequenas alocações"; ledger
  `.superpowers/sdd/2026-12-02-r2vk-performance/progress.md`): `R2_VK_PROFILE=1` in r2_env.txt = per-call profile
  (gen-dispatch.py, 1 call in 16 timed) + big lock waits. The port's heap (ps5platform/heap.h, dlmalloc mspaces,
  locked) serves every malloc, so per-draw allocations were removed instead of adding an allocator: render passes
  record plain `RenderCmd` entries + an `extra` word array, pass uses gathered once per pass, keep list without
  repeats; the display thread polls the GPU instead of waiting under the big lock. Dock: r2vk 59.6 fps (was 30-45),
  owner: both engines locked at 60.
- 120 Hz output (owner: "com Frame generation ligado permitir selecionar FPS acima de 60"): PERFORMANCE > Frame
  rate offers the display's rates (r2vkDisplayRates) only on r2vk with frame generation on; saved in `fps`; the game
  stays at 60 (appliedFps untouched). The display thread switches the TV mode live (`WGPUSurfaceImpl::changeRate`,
  old mode back on failure). Console: 1920x1080 at 119.88 Hz, 600 shown / 300 made per 5 s, 0 late; owner:
  "Ficou perfeito". At 120 Hz 3x/4x act as 2x (one line between game frames). Host tests 27/27.

- Task 4 done (1c721c3): `multiplier()` in pacing.cpp (pure, `tests/test_multiplier.cpp`): Auto = the display lines
  between game frames (60 fps game: x1 at 60 Hz, x2 at 120 Hz; 30 fps: x2 / x4), fixed modes capped by the lines,
  1 with the menu open, a gap > 100 ms, memory low (VMA device-local heap > 90 % of budget, "display: device memory
  low" in the log); FrameGen freed when off or memory low. Console: menu open 0 made, resumes after; owner:
  "Continuou fluida". Host tests 30/30.

- Task 5 done (fec8d59): Sharpness works: `fg/fg_sharpen.comp` (ours, MIT, contrast-adaptive after the CAS idea),
  `FrameGen::sharpen` on made, newest and pass-through frames (also with frame generation off and the menu open).
  Self-test (`R2_FG_SELFTEST=1`): edge 0.200 -> 0.263 at 100, unchanged at 0 (0.0020). 120 Hz, 100: 0 late. Owner: ok.

- PR opened: https://github.com/renan-marcel/mgs-snakes-ps5/pull/3 (branch pushed to origin; 27 commits over main;
  `extern/aurora` local changes not included). Merged into main by the owner's call (merge commit a293f89) with
  M2 Task 6 still pending: Task 6 goes in a follow-up PR from this branch.

## Done after PR #3: console audio (branch `ps5-audio`)

- Owner: "o Audio que está com muito ruido ... ficar stereo com qualidade". Cause: SDL's dummy audio driver paced
  its mix with whole-ms sleeps (21 ms for a 21.33 ms period, plus oversleep), so it made sound at its own rate; the
  ring between it and sceAudioOut ran dry or overflowed every few hundred ms, each time a click.
- Fix (`__PROSPERO__` only; desktop unchanged, Windows build checked): on the console `audio.cpp` makes an SDL
  audio stream with no device (game 32/48 kHz -> 48 kHz stereo S16, SDL's resampler, volume as gain); the
  sceAudioOut thread (`ps5_audio.cpp`) pulls exactly 256 frames per grain from it, so the console is the only clock.
  The cushion and drift correction stay (pause/resume = `ps5::audioPlay`). Stereo forced on the console (the game's
  own mix). The perf line adds `N short grains` (output found too little).
- Console (R2_AUDIO_LOG=1, 2.5 min): 0 gaps, 0 dropped, 0 short grains in every perf line, queue steady 38-48 ms
  (avg 50), ratio 1.0000. Owner: "Ficou muito boa a implementação". Host tests 30/30.
- PR #4 (https://github.com/renan-marcel/mgs-snakes-ps5/pull/4) merged into main by the owner's call (merge commit
  e9ee59a). r2_env.txt on the console back to a comment only.

## HD texture pack on the console (no code change)

- The owner's pack (Dolphin format, `mods/GGS`, 6991 DDS, all BC7, up to 4096², 2.84 GiB; kept out of git through
  `.git/info/exclude`, never committed) uploaded to `/data/homebrew/PPSA99203/textures/GGS`: the runtime's
  automatic root on the PS5 (`mods::texturesDir()` = title folder + `textures/`), so `textures_folder` stays unset;
  `custom_textures=1`, `prefetch_textures=0` (prefetch would claim half the RAM). BC7: r2vk maps it and enables
  textureCompressionBC; Aurora's replacement cache is LRU-capped at 4 GB. Uploaded with a resumable one-connection
  FTP script (scratchpad `upload_tree.py`, 492 s, 5.9 MiB/s, sizes checked).
- To check on the console: the log line `texture pack .../textures/GGS: 6991 textures`, memory over a long session
  (perf lines; frame generation turns itself off when memory is low), loading hitches.
- PR #5 (handoff only) merged (cde7f7c).

## Light bar shows life (branch `ps5-lightbar`, merged in PR #6)

- Owner asked whether the DualSense light bar could follow Snake's life (bright when full, reddening with damage),
  then: implement it, without generating the eboot at the end.
- `ps5/game/ps5_lightbar_color.cpp` `lifeColor(life, most, seconds)` (pure): white at full, green and blue fall
  with the life (half = 255,128,128), at a quarter or less a 1 Hz pulse (100% to 20%), 0 = solid red, no maximum =
  full. Host test `ps5/r2vk/tests/test_lightbar.cpp` (4 tests; run.sh builds the pure file): 34/34.
- `ps5/game/ps5_lightbar.cpp` `lightBarTick(show, life, most)`: from `hle_game.cpp gameStateTick` every retrace
  (`__PROSPERO__`), life from the status record (+0x11E / +0x120, what the LIFE bar shows) while in play; pad written
  at most 20/s, only on change or every 2 s (a reconnected pad); off/outside play: `pad_light_bar_reset`
  (new, `scePadResetLightBar`, in the system's export list) once.
- Setting `light_bar_life` (default on, PS5 only), CONTROLS > "Light bar shows life".
- Checked: the changed PS5 objects compile (ninja on the objects only, no link), Windows build passes.
- To do on the console (next eboot): colour at full life, after hits, the low-life pulse, the system colour back in
  menus/cutscenes and with the setting off.

## Title art, music and name (same branch, after the light bar)

- Owner: use `ps5/menu`'s icon, picture and soundtrack for the game's sce_sys, named "Metal Gear Solid: The Twin
  Snakes". The art, the music and the name are the game's, so they stay local: `ps5/menu/` is git-ignored
  (`.gitignore`), and the name is in `ps5/menu/title.txt`, not in the public `param.json`.
- `ps5/tools/title-assets.py` (Pillow, LLVM clang++ for our own BC7 mode-6 encoder `ps5/tools/bc7enc.cpp`) writes
  `ps5/menu/sce_sys/`: icon0.png 512², pic0/pic1.dds 3840x2160 BC7 (PSNR 53.1 dB; header byte-identical to
  PS5_Longshot_Plus's console-validated pic0.dds), snd0.at9 if a ready one is there, title.txt. `link.sh` lays it
  over the game's sce_sys only (probes untouched) and sets every titleName; checked by running that step alone.
  The template's bc7enc_rdo (download + build) was refused by the permission check; the template is GPL-3.0, so
  nothing was copied from it.
- Music not done: the console takes only ATRAC9 and no encoder is available (none here, FFmpeg cannot encode it);
  the MP3 in ps5/menu is unused until a snd0.at9 exists. `icon1.png` and the JPG (same picture as pic0) unused.
- The laid-out sce_sys (param.json with the new name, icon0, pic0, pic1) was uploaded to
  /data/homebrew/PPSA99203/sce_sys/ without a new eboot; the owner checks the tile and backgrounds.

## Trophies from RetroAchievements (local mode; unlock side built, console test pending)

- Owner: the console is in development mode; make the trophy files from RetroAchievements game 3535 and extract the
  badges for an agent to upscale; later the game's RA triggers unlock them.
- SDK (owner's, C:\Users\Renan\Desktop\PS5_SDK_11.000, "SIE CONFIDENTIAL": nothing copied into the repo):
  `host_tools/bin/np-universal-data-system-local-tool.exe generate INPUT -o SCE_SYS` (its local-mode sample:
  target/samples/sample_code/playstation_network/api_np_trophy2_local_mode). Needs param.json in SCE_SYS. Makes
  `trophy2/trophy00_local.ucp`, `trophy2/npbind_local.json` (npCommunicationId XXXX00000_00), `uds/uds00_local.ucp`,
  `uds/npbind_local.json`, `uds_local.json`. Local mode = the console's UDS development mode set to local.
- `ps5/tools/ra-trophies.py` (`fetch`: RA Web API GetGameExtended + badges; `build`: 512² images, platinum 0000 +
  one trophy per achievement, grade by points >=50 gold, >=10 silver, else bronze, trophy_map.json RA ID -> trophy
  ID, runs the tool). Work folder `ps5/trophies/` git-ignored. Dry run with a fake 2-achievement set: 0 errors.
- Fetched with the owner's key (in git-ignored `ps5/trophies/ra_key.txt`; the site's pages answer 403 to scripts):
  123 achievements, 1200 points (MemAddr = trigger hashes only, see below); 123 badges 64x64 in `ps5/trophies/badges/`
  for the owner's upscale agent. Build with the originals: 0 errors, trophy00_local.ucp 19.9 MB, 68 bronze /
  52 silver / 3 gold + platinum (owner may want 25-point ones gold).
- Upscaled badges (owner's agent, `ps5/trophies/upscaled/badges/`) built: 0 errors, trophy00_local.ucp 38.9 MB;
  link.sh copies trophy2/, uds/, uds_local.json (and trophies.txt) into the game's title folder.
- Correction: the Web API's `MemAddr` is only an MD5 of the trigger, not the trigger. The real triggers come from
  rcheevos' own patch request (`dorequest.php?r=patch`), which needs a RetroAchievements login (user + token).
  `ra-trophies.py fetch` now asks for it: `ps5/trophies/ra_login.txt` ("user token"), RA_USER/RA_TOKEN, or the
  desktop port's settings.ini (ra_user/ra_token). **Waiting on the owner's login**: until then trophies.txt has
  no triggers and nothing unlocks (build warns "123 achievements have no trigger").
- Unlock side, done (2026-12-02):
  - Public (`__PROSPERO__`): `ps5/game/ps5_trophy_list.{h,cpp}` (pure: trophies.txt "ra_id<TAB>trophy_id<TAB>trigger",
    trophies_unlocked.txt; host test `test_trophy_list.cpp`, 36/36), `ps5/game/ps5_trophies.{h,cpp}`: rcheevos
    `rc_runtime` with the triggers, `rc_runtime_do_frame` every retrace from hw.cpp onVi after `ra::frame()`, peek =
    MEM1 little-endian like rc_client's; a trigger logs `[trophy]`, appends to trophies_unlocked.txt, deactivates,
    and calls `ps5::trophySystemUnlock(id)`. Ruling: triggers paused while any options-menu cheat is on (reset when
    they go off) — cost if wrong: cheaters get no trophies. Weak no-op `trophySystemStart/Unlock` when no local file.
  - Local, git-ignored `ps5/local/ps5_trophy_system.cpp` (CMake adds it when it exists): the payload SDK has no
    UDS stubs, so it loads `/system/common/lib/libSceNpUniversalDataSystem.sprx` (sysmodule 0x0105 +
    sceKernelLoadStartModule) and `sceKernelDlsym`s Initialize/CreateContext/RegisterContext/CreateHandle/
    CreateEvent/EventPropertyObjectSetInt32/PostEvent/DestroyEvent; init with pool 16 KiB, context for
    sceUserServiceGetInitialUser; unlock = event "_UnlockTrophy" + "_trophy_id" posted on a worker thread.
  - Eboot built and uploaded (with trophies.txt). **Console test pending**: launch, then the log's `[trophy]` lines
    must say "trophy system ready" (init) — then, with triggers, an unlock.
  - nptitle.dat: owner asked for it. The SDK has no generator (DevNet issues it per title); the local-mode trophy
    sample's (NPXS45254_00, a credential) is copied to git-ignored `ps5/trophies/sce_sys/nptitle.dat`, link.sh lays
    it out (commit eadb64c), uploaded to the console. Never committed (public repo, SIE confidential). Its ID is not
    PPSA99203: if the log shows 0x80550017 / 0x8055001B (inconsistent NP title ID), delete it and re-test;
    0x80550016 = needed.
  - Open: whether the console's UDS dev setting is on "local".
- RetroAchievements login on the console, in the system browser (owner's pick, 2026-12-03):
  - `ps5/game/ps5_http.cpp`: `rt::http::fetch` for the PS5 with libSceHttp + libSceSsl (loaded with
    sceKernelLoadStartModule, functions by sceKernelDlsym; signatures from public knowledge, none from the SDK);
    http.cpp's libcurl branch is now `#elif !defined(__PROSPERO__)`. So rc_client works on the PS5 (online
    RetroAchievements, softcore) and `ps5::openBrowser` (sceSystemServiceLaunchWebBrowser) backs menu.cpp `openUrl`.
  - ACHIEVEMENTS > "Log in in your browser" then serves ra_web_login.cpp's page on 127.0.0.1 and opens it in the
    PS5 browser; the token lands in settings (ra_user / ra_token).
  - ps5_trophies.cpp: with no triggers, once a login is there it fetches the set (rc_api game data request, game
    3535) on a worker thread, writes `trophies_triggers.txt` in the title folder and activates them (a new token
    tries again). Pure parts tested: `parseMap`, `ps5::http::splitHeader` (host tests 38/38).
  - Eboot built and uploaded. **Console test pending**: log `[http] libSceHttp: ...` (init), `[http] web browser
    for ...` (0 = opened), then `[trophy] triggers from RetroAchievements: 123`. Risks: the browser may not open
    for a homebrew title, or the game may be suspended while the browser is in front (then the page cannot answer).
- Console log 2026-12-02 23:46 (still the eboot before the browser login, so no login): `libSceNpUniversalDataSystem
  not loaded (0x80020002)`: a title is sandboxed, system libraries are at `/<sceKernelGetFsSandboxRandomWord()>/common/
  lib/`, not /system/common/lib. Fix: `ps5/game/ps5_modules.{h,cpp}` `ps5::loadSystemModule(name)` (sandbox path,
  then /system/common/lib), used by ps5_http.cpp and the local trophy file.
- Test trophy: `R2_TROPHY_TEST=<id>` in the console's r2_env.txt unlocks that trophy once at the start (not written to
  trophies_unlocked.txt). Set to 1 on the console now: **remove the line after the test**. Eboot rebuilt + uploaded.
- Console logs 2026-12-03 00:07 / 00:15: the browser opens (0x0), the page works, the game gets the login
  ("browser sign-in: logging in") but "Login failed" at once: no HTTP. With the sandbox path the libraries load
  (`/cBXzJ6Ymgp/common/lib/`), but **sceKernelDlsym finds no function by name in a title** (sceNetInit,
  sceNpUniversalDataSystemInitialize "not found"). Fix: import directly instead. ps5_http.cpp calls libSceNet/Ssl/Http
  through the payload SDK's stubs; the local trophy file imports UDS through a local stub library
  (`ps5/local/stubs/libSceNpUniversalDataSystem.c`, names only; link.sh builds every `ps5/local/stubs/*.c` like the AGC
  stubs, adds them to the link, the export list and the native tool's --stub). ps5_modules.* removed (unused).
  Eboot uploaded; **console test pending** (risk: the game does not start if a library is not loaded at start).
- Official SDK stubs imported (owner, 2026-12-03): its `target/lib/<lib>_stub_weak.a` are ELF files naming the
  library's functions (not the payload SDK's .so format). `ps5/tools/sdk-stubs.sh` (public, no SDK content) writes
  git-ignored `ps5/local/stubs/<lib>.c` from those names, only for the libraries the payload SDK lacks:
  libSceNpUniversalDataSystem (41), libSceNpTrophy2 (18), libSceNpManager (28). The payload SDK covers more of
  Net/Ssl/Http/SystemService/UserService/Sysmodule than the official stubs. link.sh: local stubs now under
  --as-needed (only a used library becomes NEEDED: UDS today) and named `<lib>.sprx` (was .prx: the console's file
  is .sprx). Declarations checked locally against the official headers: the HTTP/SSL ones match (HTTP/1.1 = 2,
  GET 0, POST 1, header overwrite 0); `sceNetInit` is not in the PS5 SDK at all, so its call is gone.
  Note: a change to link.sh alone does not relink (touch a source). Eboot uploaded; console test pending.

- **Console logs 2026-12-03 00:38-00:53: HTTPS and the login work.** `libSceHttp: net pool 0xbb9, ssl 0x2, http
  0x102`; the browser sign-in logged in; `triggers from RetroAchievements: 123`, then `123 triggers active` on every
  launch (trophies_triggers.txt 96 KB in the title folder; settings.ini has ra_user + ra_token). The trophy system
  stops at `CreateContext 0x8055001b` = SCE_NP_ERROR_TITLE_ID_IN_PARAM_SFO_NOT_MATCHED_TO_NP_TITLE_ID: the sample's
  nptitle.dat (NPXS45254_00) does not match PPSA99203 (Initialize passes). Next: try without nptitle.dat, else a
  title ID matching it.
- pic0/pic1 regenerated from the owner's new ps5/menu/pic0.png (1672x941 -> 3840x2160 BC7, PSNR 48.8 dB) and uploaded.
- Full title folder (fresh build) copied to `C:\Users\Renan\Desktop\Metal Gear\PPSA99203` (eboot, sce_module, sce_sys
  with art + local trophy set + the sample nptitle.dat, trophies.txt); no discs, textures or saves (the owner's).
- Owner: title ID NPXS45254 to match the sample's nptitle.dat. Local only: git-ignored `ps5/trophies/title_id.txt`;
  link.sh rewrites the laid-out param.json's titleId and contentId (UP9000-NPXS45254_00-TWINSNAKESRECOMP), and
  ra-trophies.py build makes the trophy set with it (localConfigurationId NPXS45254_00-...). The data folder stays
  /data/homebrew/PPSA99203 (ps5_startup.cpp kTitleId). Uploaded (param, trophy set, eboot) and copied to the Metal
  Gear folder. The console must register the title again (a new title ID). Console test pending: CreateContext.
- The new project on the console: the full title folder uploaded to `/data/homebrew/NPXS45254/` (eboot, sce_module,
  sce_sys with param titleId NPXS45254, trophy set, nptitle.dat; trophies.txt). The game's data stays in
  /data/homebrew/PPSA99203/ (discs, textures, saves, settings, login, triggers: kTitleId in ps5_startup.cpp), so
  nothing big was copied. The owner registers NPXS45254 with the loader. (upload_tree.py takes the eboot's SELF->ELF
  size change for a failure; upload.py does not create folders.)
- The data folder follows the local title ID now: ps5/CMakeLists.txt reads ps5/trophies/title_id.txt and compiles
  ps5_startup.cpp with R2_PS5_TITLE_ID (set_source_files_properties ... TARGET_DIRECTORY mgs_snakes: the target is
  the top directory's), so this build reads /data/homebrew/NPXS45254/ (repository default PPSA99203).
- Full package (owner: "with the roms, mods, etc."): `C:\Users\Renan\Desktop\Metal Gear\NPXS45254` = the build +
  disc1.rvz / disc2.rvz (from roms/) + textures/GGS (mods/GGS, 6991 files, 2.84 GiB) + the console's settings.ini
  (login, PS5 layout), r2_env.txt (button preview path moved to NPXS45254), trophies_triggers.txt,
  r2vk-pipelines.bin, saves/, states/, cache/, an empty buttons/.
- Uploaded whole to `/data/homebrew/NPXS45254/` (textures 6991 files in 640 s; the rest 2.34 GiB in 159 s; the new
  eboot). Checked against the package: 7014 files local, 7014 on the console, none missing, no size difference
  (eboot.bin / libc.prx only by presence: the FTP server stores them as ELF). PPSA99203 left as it was (a backup).
  Next: the owner registers NPXS45254 with the loader and launches it; read `[trophy] system:` in
  /data/homebrew/NPXS45254/logs (CreateContext with the matching nptitle.dat, then the test trophy 1).
- REVERTED (owner: with NPXS45254 the game stopped being identified). Back to PPSA99203: link.sh, ra-trophies.py,
  ps5/CMakeLists.txt and ps5_startup.cpp restored as before 0140d11 (no title ID override, data folder fixed to
  PPSA99203); ps5/trophies/title_id.txt removed (a copy in the session scratchpad); trophy set rebuilt
  (PPSA99203_00-...); eboot and sce_sys uploaded to /data/homebrew/PPSA99203 and checked there (param titleId
  PPSA99203). The PC package renamed back to Metal Gear/PPSA99203 (r2_env preview path back too). Left as they are:
  the console's /data/homebrew/NPXS45254 (5.4 GB, the owner deletes it when they like) and the owner's own
  NPXS45254 .exfat image in the Metal Gear folder. The trophy system is back to CreateContext 0x8055001b (the
  sample nptitle.dat is NPXS45254_00): the system trophy needs an NP title file made for PPSA99203.

- 2026-12-03, paused by the owner ("vamos nos dedicar apenas ao HDR"): the owner set nptitle.dat's ID to
  PPSA99203_00 (git-ignored; the sample's original kept as `ps5/trophies/sce_sys/nptitle.dat.NPXS45254.orig`):
  0x8055001B is gone; RegisterContext now 0x80553123 = npbind.dat not found, i.e. the console's Universal Data
  System is not in local mode (the local files npbind_local.json / *_local.ucp are on the console). Next, when
  resumed: the console's UDS development mode set to local.

## PS5 controller layout and DualSense prompts (2026-12-03)

- Owner's picks: a "PS5 (MGS1)" preset in Controller layout, as Metal Gear Solid on the PlayStation: GameCube A
  (action) circle, B (weapon) square, X (crouch) cross, Y (first person) triangle (ps5_controls: PresetPs5 after
  Nintendo; presets are not saved, only pad_<button>, so the enum may move). Menus then confirm with circle and go
  back with square (A's / B's buttons).
- Prompt textures (gfx/button_icons.cpp, `__PROSPERO__` only): the PlayStation faces drawn as on the DualSense,
  light grey symbols with no color on dark buttons (128x128, as before); automatic prompts are always PlayStation
  on the console. Desktop unchanged.
- Eboot uploaded; r2_env.txt also has `R2_BUTTON_PREVIEW=/data/homebrew/PPSA99203/buttons` (the drawn icons as
  PNGs, to check the look): **remove it and R2_TROPHY_TEST after the test**. Console test pending.
- Owner: PS5 (MGS1) is the default on the PS5 (settings.h padBind {1, 2, 0, 3, ...}, ps5_controls defaults(),
  the menu's Reset text, port-notes table). The console had XBOX / PC saved: its settings.ini pad_a/b/x/y set to
  1/2/0/3 (a copy of the old file kept in the session scratchpad).

## HDR (2026-12-03): HDR10 works on the console

- Owner asked for HDR and dynamic shadows; HDR first. Finding: the console's display driver (PS5_Vulkan,
  `driver/ps5vk_wsi.c`, the owner's repo) is SDR only: surface formats B8G8R8A8_UNORM / SRGB_NONLINEAR only (:382),
  other colour spaces refused (:794), VideoOut buffers registered with the SDR pixel format (:633). The PS5 does HDR
  through a 10-bit BT.2100 PQ (or FP16) VideoOut pixel format; the value is in the official SDK only, so it may not
  go into a public repository (proposal: a local, git-ignored value). Not decided yet by the owner.
- Done (owner: "Adicione no menu de configuration Display a opcao de ativar e desativar"): Display > SCREEN > "HDR"
  (r2vk only), settings.ini `hdr` (PS5, default 0). Shows "ON (NOT AVAILABLE)" until `r2vkHdrAvailable()`: the
  display offers HDR10 (`hdr10Offered`, from the surface's formats) AND r2vk's HDR10 output exists (`kHdrOutput`
  false in control.cpp: the PQ pass and the HDR swapchain are not written). The instance enables
  VK_EXT_swapchain_colorspace when offered; the log shows `instance: VK_EXT_swapchain_colorspace on|not offered` and
  `surface: formats (VkFormat/VkColorSpaceKHR) ...: HDR10 offered | no HDR10 (sRGB only)`. Host tests added
  (present_options_hdr10_offered, present_options_hdr_kept_but_unavailable): run after the console test.
- Console test (launch_2026-12-03_03-10-53, owner: "Funcionou a opcao mas nao vi muitas mudancas": as expected,
  the row changes nothing yet): `instance: VK_EXT_swapchain_colorspace on`; `surface: formats 44/0, 50/0: no HDR10
  (sRGB only)` (B8G8R8A8_UNORM / _SRGB, SRGB_NONLINEAR): confirms the driver is SDR only; settings.ini saves `hdr`.
  Host tests after it: 40/40.
- Real HDR10, done and console-tested (owner: "Sim o PS5 esta com o HDR ativado"):
  - Driver: the WSI the game links is Mesa's `src/vulkan/wsi/wsi_common_videoout.c` (PS5_Mesa fork; not
    ps5vk_wsi.c). Worktree `PS5_Longshot_Plus/.local/projects/PS5_Mesa-hdr10`, branch `mgs-hdr10`, commit
    1c38fdd3df4 (in renan-marcel/PS5_Mesa, see below): `PUBLIC int wsi_videoout_set_hdr10(VkFormat, uint64_t pixel_format)` (the caller
    gives the VideoOut value), the surface formats gain (A2B10G10R10, HDR10_ST2084), create_swapchain uses an HDR10
    buffer set registered with that pixel format (sets matched by size + pixel format). Built by git-ignored
    `ps5/local/build-radv-hdr10.sh` into `PS5_Vulkan/.deps/native/radv-release-hdr10` (~4 min); the shared
    radv-release is untouched.
  - Local, git-ignored values (from the official SDK: never committed): `ps5/local/radv_archive.txt` (link.sh links
    that RADV; RADV_ARCHIVE wins), `ps5/local/hdr10_pixel_format.txt` (r2vk/CMakeLists.txt defines
    `R2_HDR10_PIXEL_FORMAT` for surface.cpp only), `ps5/local/param_overrides.json` (link.sh merges its top-level keys
    into the game's laid-out param.json: the `attribute` bit that declares HDR; without it the console refuses the PQ
    buffers with 0x80290003 invalid pixel format; found by comparing the param.json of the SDK's HDR samples).
    Without these files the game builds and runs as before (weak `wsi_videoout_set_hdr10`, row NOT AVAILABLE).
  - r2vk: `WGPUSurfaceImpl::hdr` + `setHdr(bool)` (swapchain remade in A2B10G10R10 / HDR10_ST2084, its textures
    RGB10A2Unorm; a refused HDR10 swapchain is logged and SDR comes back, never through the game's fatal error
    callback). `fg/fg_hdr.comp`: sRGB to linear, BT.709 to BT.2020, x paper white, the brightest parts (above 0.6 of
    white) lifted smoothly towards the peak, PQ; `FrameGen::hdr` writes an rgba16f image that blitInto puts into the
    swapchain image. Every output path goes through it (made, newest, the ring passthrough), sharpening first. The
    display thread switches HDR between frames (`applyHdr`, big lock), keeps FrameGen while HDR is on, lifts no
    highlights while the menu is open. `r2vkHdrState()`: 0 SDR, 1 HDR10, 2 refused. `kHdrOutput = true`.
  - Menu: HDR row "ON" / "ON (REFUSED: SDR)" / "ON (NOT AVAILABLE)" / "OFF"; when on and available, "HDR brightness"
    (100-400 nits, default 200, settings.ini `hdr_brightness`) and "HDR highlights" (OFF, 400-2000 nits, default 600,
    `hdr_highlights`).
  - Console: launch_2026-12-03_10-14-41: the HDR10 set refused (0x80290003), back to SDR while the row said ON (hence
    state 2 / REFUSED). With the param attribute, launch_2026-12-03_10-51-34: `1920x1080 HDR10 framebuffers registered
    as set 1, buffers 5-9`, `surface: HDR10 (A2B10G10R10, BT.2100 PQ) output`; 73 min in HDR10 at 120 Hz with frame
    generation x2/x4, 0 late, 0 dropped; ON/OFF switched ~10 times, fine both ways. Host tests after it: 42/42
    (present_options_hdr_kept_but_unavailable replaced: no longer true; + hdr_available_where_offered, hdr_state,
    hdr_nits).
  - Owner: "Deu uma melhorada, porem ... no menu de configuration ... ficou um pouco mais verde". Cause: the pass
    decoded the SDR picture with the piecewise sRGB curve, whose linear toe lifts the darkest tones (~1.65x for the
    menu's dark green panels, RGB 10,26,17) above how an SDR TV shows them (~gamma 2.2-2.4): the near-black green
    panels became visible green and shadows lighter. Fix: fg_hdr.comp decodes with a 2.2 power (`sdrToLinear`).
    Console: owner "Feito ficou bom". Host tests after it: 42/42.
  - Next: SSAO as the "dynamic shadows" (when the owner asks); possible later: an HDR gamma row (2.2 / 2.4 / sRGB).
- PR #6 (branch `ps5-lightbar`: light bar, title art, controller layout, RetroAchievements trophies, HDR10; 26
  commits, the whole diff checked for SDK values, keys and local files) merged into main (40726fa, 2026-12-03).
- Owner: "O Ps5_Mesa faca no meu FORK ... e faca o apontamento no repositorio" (2026-12-03):
  - renan-marcel/PS5_Mesa: branch `mgs-hdr10` pushed, PR #1 merged into its main (13d2910; 1c38fdd inside). The
    local clone (`PS5_Longshot_Plus/.local/projects/PS5_Mesa`) has it as remote `fork` (origin stays mihawk-99).
  - renan-marcel/PS5_Vulkan (PS5_Longshot_Plus's submodule `ps5/deps/PS5_Vulkan`): `tools/build-radv.sh` pins
    1c38fdd3df432de57b0f8874c2209edc4eac7d08 (was 1ba9874), README names the fork; PR #1 merged (3929c45), local main
    there. So the next `tools/build-radv.sh release` makes radv-release with HDR10, and `ps5/local/radv_archive.txt`
    (radv-release-hdr10) can go. PS5_Longshot_Plus's own submodule pointer (still 05d9c17) is not committed: that
    repo is on the owner's branch fix/gpu-skip-bit63 with its own uncommitted changes.

## Next

- **M2 Task 6**: Review Focus on the console, `docs/ps5/port-notes.md` "Frame generation"; owner picks the default.
- Then the performance validation the owner asked for (Dock, r2vk vs Dawn, profile off), the whole-branch review,
  and M3 (FSR 3.1).
- Possible: 120 Hz at 1440p/4K (the display offers 119.88 Hz there too; the surface is 1080p today).

## Open issues

- Loading save-state slot 1 ("Create + L1") ends in FATAL guest read of 00000000 (likely a state from another build).
- r2_env.txt on the console: only a comment now (profile and self-test off).

- 4x MSAA on r2vk: game thread 80–87% busy, frames lost (Dock); Dawn at 4x not measured.
- Resize without leak (Review Focus 5 / Task 8 Step 3): internal resolution x10 not measured yet.

- `.wslconfig` processors 4 → 16 proposed, not answered (needs `wsl --shutdown`); a fresh configure takes ~20 min.
- The memory check of Task 5 reads the largest free direct-memory block; a VMA total in the log would be stronger.
- Game logs end without closing lines when the game is closed from the system (no crash report): expected.
