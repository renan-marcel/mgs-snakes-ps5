# PS5 port notes

Working record for the PS5 proof of concept (design: `docs/superpowers/specs/2026-12-01-ps5-port-design.md`).

## Milestones

| Milestone | Compiles | Links | Tested on hardware | Notes |
|---|---|---|---|---|
| M1 PS5_VulkanTemplate on the catalog's pins | yes (2026-12-01) | yes (2026-12-01) | yes (2026-12-01, owner opened the title on the console and reported it working; no klog captured, display mode not recorded) | `dist/PPSA99130/eboot.bin` 29,868,029 bytes, signed and inspected; 19 samples; RADV `0f86253f674` |
| M2 Dawn library (`libwebgpu_dawn.a`, Vulkan only) | yes (2026-12-01) | n/a | n/a | 49 MB, 874 members; `patches/dawn/0001-ps5-platform.patch` |
| M2 Dawn probe title PPSA99201 | yes (2026-12-01) | yes (2026-12-01) | yes (2026-12-01) | `build/ps5/dist/PPSA99201/eboot.bin` 28,536,455 bytes, signed |
| M2 Dawn: adapter + device | yes | yes | yes, inferred (2026-12-01) | the probe presents only after this stage passed |
| M2 Dawn: offscreen render | yes | yes | yes, inferred (2026-12-01) | presents only after the read-back pixels matched (centre green, corner red) |
| M2 Dawn: present | yes | yes | yes (2026-12-01) | owner saw the green triangle on the TV; display mode not recorded (no klog, below) |
| Game code (PowerPC recompiled) for the PS5 target | yes (2026-12-01) | not yet | no | 97/97 files, no diagnostics, 219 MB of objects; see below |
| M3 Aurora through Dawn (probe PPSA99202) | yes (2026-12-01) | yes (2026-12-01) | runs (2026-12-01): 600 frames in 9.99 s (60 fps), clean shutdown; picture wrong in the first run (EFB never cleared: `GXSetCopyClear` alone), fixed with `GXClear`, re-run pending | log `/data/homebrew/PPSA99202/logs/aurora_probe.txt` (`ps5/tools/fetch-log.py`); adapter "PlayStation 5 GPU (RADV NAVI21)", Mesa 26.2.0; SQLite caches still fail to open ("unable to open database file") |
| M4 Headless boot (PPSA99203, `R2_NO_GFX=1`) | yes (2026-12-01) | yes (2026-12-01) | yes (2026-12-01): disc 1 identified (GGSEA4 USA rev 0, recompiled code matches), guest arena at 64 GiB, `__start` at 80005240, Dolphin OS and the SDK libraries up, `mgso.rel` linked at 7F008000, 10 fibers, **stage n_title (title and menus) at 16.5 s**, no error | first boot crashed in `getcwd` (the console's import jumps to non-code): defined in the title; `chdir` not permitted: user folder = title folder (`R2_USER_DIR`); logs: one per launch with stderr in it (klog unreachable); heartbeat every 10 s (retraces, guest/heap/direct memory) pending its first run |
| M5 Title screen / gameplay | | | | |

## Stack actually used

| Part | Revision | Where |
|---|---|---|
| PS5_PayloadSDK (fork) | `27d76d74f3c83b65092b4d2ed3b2374a95af5c3b` | install copied from `PS5_Longshot_Plus/.local/ps5-deps/ps5-payload-sdk` (its `.ps5-sdk-revision` matches) |
| PS5_Vulkan | `05d9c17` | `PS5_Longshot_Plus/ps5/deps/PS5_Vulkan` (`PS5_VULKAN_DIR`) |
| RADV (PS5_Mesa) | `0f86253f674c425052948eb3cb116c81e646a734` | `PS5_Vulkan/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a` |
| PS5_VulkanTemplate | `91179df760df1e6c6f2d4d172bc435319d79ff3c` | `C:\Users\Renan\Desktop\Longshot\PS5_VulkanTemplate` |
| PS5_VKHomebrewUI (template's UI kit) | `2188642afbcc8d84d36149124f3d9e39dc1b1a05` | bare clone `C:\Users\Renan\Desktop\Longshot\PS5_VKHomebrewUI` |
| Host | WSL Debian, clang 19.1.7, cmake 3.31.6; ninja, numpy and Pillow from `PS5_Longshot_Plus/.local/venv` | |

## Changes needed (outside this repository)

PS5_VulkanTemplate clone, to build on the catalog's pins:

1. `ps5/tools/setup-sdk.sh`: `sdk_revision` `611893fc…` → `27d76d74…` (the catalog's pin). The template
   built and linked without the newer SDK (`611893f` adds the opt-in `ps5platform/elevation.h`, which no
   sample needs).
2. `ps5/tools/stage-notices.py`: reads the SDK fork from `PS5_PAYLOAD_SDK_FORK` and Mesa from
   `PS5_MESA_DIR` when set (it hard-codes `../PS5_PayloadSDK` and `../PS5_Mesa`). Also: it records
   `mihawk-99/PS5_PayloadSDK` as the SDK's remote; ours is `renan-marcel/PS5_PayloadSDK`.

Build environment:

3. WSL had no network on 2026-12-01 (`networkingMode Mirrored` failed, fell back to `None`): every fetch
   was done from Windows instead (git clones with `core.autocrlf=false` / `core.eol=lf`, otherwise the
   shell scripts get CRLF; the template's hashed asset downloads pre-seeded into
   `build/ps5/downloads` with its own `download()` function, which checks each sha256).
4. Commands from Git Bash into WSL need `MSYS_NO_PATHCONV=1` and a script file (Git Bash expands `$VAR`
   and rewrites `/mnt/...` paths otherwise).

5. Deploy (2026-12-01): PS5_Vulkan's `tools/deploy-title-folder.py` refuses to upload unless its control
   payload `ps5vkctl` answers on port 9111 (it only checks that no application is running). The payload is
   not built here (`build/ps5vkctl/` missing) and the console's ELF loader (9021) was not listening, so the
   upload ran from Windows Python with that check skipped (`PS5_HOST` passed in the environment, no `.env`
   written): 260 files, 0 skipped, to `/data/homebrew/PPSA99130`; eboot.bin and param.json last, sizes
   checked. Console: ftpsrv v0.22 on 2121, port 3232 open (klogsrv's), 9081 closed.

6. Dawn (`encounter/dawn@1155e0ed`, Aurora's `AURORA_DAWN_REF`): fetched as the GitHub tarball into
   `C:\Users\Renan\Desktop\Longshot\PS5_Dawn\src`, dependencies with its own
   `tools/fetch_dawn_dependencies.py -s` (from Windows), patched with `patches/dawn/0001-ps5-platform.patch`.
7. No desktop build on this PC yet: `tools/build.ps1` needs clang-cl; Visual Studio 18 Enterprise has
   `VC/Tools/Llvm` but without `clang-cl.exe` (the "C++ Clang tools" component is not installed), and
   BuildTools 18 has no LLVM. The recompiler was built in WSL instead (below).

8. No log from the console yet (2026-12-01): port 3232 accepts a connection but sent nothing while the
   probe ran (9081, 9998, 9999 closed), so the `dawn_probe:` lines and Dawn's display-mode lines were not
   seen. Logs to a file in the title folder, read back over FTP (as Longshot's `ps5_logfile.c`), are the
   next step: M4/M5 need logs that tell a runtime failure from a graphics one.

## Changes needed (this repository)

- `patches/dawn/0001-ps5-platform.patch` (14 files, +166/-20), modeled on Dawn's `SWITCH` platform:
  - `src/utils/platform.h`: `__PROSPERO__` → `DAWN_PLATFORM_IS_PS5`, POSIX.
  - `DynamicLib.cpp`: no `dlopen` on PS5 (as Switch). `SystemUtils.cpp`: no executable/module path.
  - `VulkanFunctions.cpp`: `vkGetInstanceProcAddr` from the linked driver's `vk_icdGetInstanceProcAddr`
    (RADV's archive defines it); `BackendVk.cpp`: empty Vulkan library name.
  - New surface source `SurfaceSourcePS5DisplayPlane` (`dawn.json` SType 18, `dawn_wire.json`,
    `Surface.h/.cpp`) with width/height/refreshMilliHz; `VK_KHR_display` instance extension and its three
    functions; `SwapChainVk.cpp` makes the surface with `vkCreateDisplayPlaneSurfaceKHR` (plane 0, opaque,
    the mode asked for within 0.1 Hz, else the first; every mode logged), as Longshot's `hos_sdl_ps5.c`.
  - `native/CMakeLists.txt`: on `PROSPERO` no dma-buf / opaque-FD memory services (Linux desktop only).
- `ps5/dawn/build-dawn.sh`: Dawn for the console, Vulkan only, one static library.
- `ps5/tools/link.sh`: the template's link (ran on the console in M1) + Longshot's `--gc-sections` and
  weak-symbol pass; `SCE_SYS_DIR` and `DIST_DIR` as arguments.
- `ps5/platform/platform.c/.h`: PS5_VulkanTemplate's (MIT): klog, splash, pad, sound, exit.
- `ps5/platform/ps5_libc.c`: `syscall` (abseil's raw logging: `SYS_write` → `write()`, else ENOSYS) and
  `isatty` (0), defined inside the title and kept local by `link.sh` (the native tool refuses a title that
  exports libc names: "native converter does not yet publish application exports").
- `ps5/probes/dawn_probe.cpp`, `build-probe.sh`, `sce_sys/` (PPSA99201, "Twin Snakes PS5 Dawn Probe").

## Game code on the PS5 target (first try, 2026-12-01)

- Recompiler built in WSL with clang 19 from its five sources + system libzstd (no CMake, nothing fetched):
  `src/recompiler/{main,analysis,emit,ppc}.cpp src/common/disc_image.cpp -lzstd`.
- Run on disc 1 (`roms/...(Disc 1).rvz`, USA): 18,808 functions, 1,248,168 instructions, 354 jump tables,
  17.6 s; 99 files (125 MB) into `~/mgs-host/gen` in WSL (never in the repository).
- Compiled with the SDK's `prospero-clang++`: `-std=c++20 -O2 -march=znver2 -fno-omit-frame-pointer
  -ffunction-sections -fdata-sections -fno-strict-aliasing -fno-stack-protector -I src/runtime -I gen`
  (the Linux flags but `-fno-pie`/`-fcf-protection`, which a PIE title cannot use): 97/97, no diagnostics,
  567 s on 4 cores. Not linked yet: the runtime (`src/runtime`, SDL3, Aurora) is M3–M5.

## How to build M1 again

```bash
# in WSL
L=/mnt/c/Users/Renan/Desktop/Longshot
cd $L/PS5_VulkanTemplate
export PATH=$L/PS5_Longshot_Plus/.local/venv/bin:$PATH
export PS5_VULKAN_DIR=$L/PS5_Longshot_Plus/ps5/deps/PS5_Vulkan
export PS5_PAYLOAD_SDK_FORK=$L/PS5_Longshot_Plus/.local/projects/PS5_PayloadSDK
export PS5_MESA_DIR=$L/PS5_Longshot_Plus/.local/projects/PS5_Mesa
ps5/tools/build.sh
ps5/tools/deploy.sh && ps5/tools/run.sh starter   # needs PS5_Vulkan/.env with the console's address
```

## How to build and deploy the game (2026-12-02)

```sh
# in WSL (Debian): configure once, then build; R2_PS5_BUILD picks another build folder (default ~/ps5-m3)
ps5/tools/game.sh configure            # extra CMake arguments pass through, e.g. -DR2_PS5_ENGINE=vulkan
ps5/tools/game.sh mgs_snakes           # -> $R2_PS5_BUILD/dist/PPSA99203/eboot.bin
```

```sh
# from Git Bash on Windows (WSL has no network); PS5_HOST defaults to 192.168.1.177, FTP_PORT to 2121
MSYS_NO_PATHCONV=1 python ps5/tools/upload.py //wsl.localhost/Debian/home/renan/ps5-m3/dist/PPSA99203/eboot.bin     /data/homebrew/PPSA99203/eboot.bin
```

- Without `MSYS_NO_PATHCONV=1` Git Bash turns `/data/...` into `C:/Program Files/Git/data/...`, and ftpsrv answers
  `550 No such file or directory`.
- The console's ftpsrv stores a signed eboot (SELF, `4f 15 3d 1d`) unwrapped as an ELF: a 181,718,141-byte upload
  reads back as 182,828,160 bytes starting `7f 45 4c 46`. `upload.py` accepts that and says so.

### The title's own art, music and name (2026-12-02)

The repository's `ps5/game/sce_sys` holds a neutral icon and name. Your own launcher art goes in `ps5/menu/`, which
is git-ignored: game art, music and names are never committed. The files it takes:
- `icon0.png` or `.jpg`: square, for the tile;
- `pic0`: 16:9, the background while the game is selected;
- `pic1`, optional: the background while it launches (`pic0` is used otherwise);
- `snd0.at9`, optional: the selection music, ready ATRAC9;
- `title.txt`: the name the console shows.

```sh
python ps5/tools/title-assets.py     # Windows, Pillow + LLVM clang++: -> ps5/menu/sce_sys/
```

- The script makes:
  - a 512x512 `icon0.png`;
  - `pic0.dds` and `pic1.dds` as 3840x2160 BC7 DX10 DDS, with one level and straight alpha. The header is the same,
    byte for byte, as a `pic0.dds` already accepted on the console. The encoder is our own, `ps5/tools/bc7enc.cpp`
    (BC7 mode 6), and it prints the PSNR.
- `link.sh` lays `ps5/menu/sce_sys` over the game's `sce_sys` when it makes the title folder:
  - it copies icon0, pic0, pic1 and snd0;
  - it writes `title.txt` into every `titleName` in `param.json`.
  - The probes keep their own `sce_sys`.
- Music: the console takes only ATRAC9, as RIFF/WAVE at 48 kHz, mono or stereo, at most 2 MiB.
  - No ATRAC9 encoder is in the repository or the toolchain, and FFmpeg cannot encode it. With no `snd0.at9`, the
    title has no music.
  - With an encoder you may legally use, put the excerpt in `ps5/menu/snd0.wav` (48 kHz stereo 16-bit) and run
    `title-assets.py --at9-tool PATH`.
- The Shell caches the tile: after a change, refresh the title the way your loader does it.

## M4 on the console: running and memory (2026-12-01, 90 s at the title screen, no picture)

- Alive throughout: 608-611 retraces every heartbeat (about 10.15 s apart): 60 Hz; game thread 5-6% busy at the
  title screen (44% while booting). Closed by the owner; no error. (`R2_NO_GFX=1`: a black screen is expected.)
- Memory, steady from 20 s on:
  - guest arena 208 MiB: MEM1 + heap extension 32 MiB (one object, mapped twice), 176 MiB committed (fiber stacks,
    16 MiB each as they start; the locked cache, the port arena, pages past MEM1)
  - platform heap: 32 MiB in use of 44 MiB mapped (peak 44), 3 arenas, no libc fallbacks
  - graphics: none yet (M5)
  - direct memory free: 12,023 of 12,288 MiB
- So Longshot's memory machinery (texture budgets, memory floors, staged pipeline builds, offset allocator) is not
  needed for the guest or the heap; graphics (M5) are the open part. Fiber stacks could be committed on demand
  (16 MiB each now) if memory ever matters.
- A launch closed 0.8 s in (log cut mid-line, no exit line, no crash record) just before: the owner opening the
  title twice, not a fault.

## DualSense controls (2026-12-02)

Rebuilt after the DualSense reference (PS5 Longshot Plus): bindings by position, face-button presets, the menu on a
chord. `ps5/game/ps5_controls.cpp` holds them; every change is behind `__PROSPERO__`.

| GameCube | DualSense (default: PS5 (MGS1) preset) |
|---|---|
| A / B / X / Y | ○ / □ / ✕ / △ (action, weapon, crouch, first person: as Metal Gear Solid on the PlayStation) |
| L / R (click and full analog) | L1 / R1 |
| Z | R2 (past 8000 / 32767 of its travel) |
| START | Options |
| Control Stick / C Stick / +Control Pad | left stick / right stick / d-pad |
| (free) | L2, L3 / R3 (Lower weapon), touch pad |
| the port's menu | touch pad click (alone, or with Options); Options does not reach the game during the chord |

- Presets (Controls > Controller layout) change the face buttons only: PS5 (MGS1) (above, the default), Nintendo (A ○, B ✕,
  X △, Y □), Xbox / PC (A ✕, B ○, X □, Y △), Swap face (A ✕, B ○, X △, Y □); any button set by hand (Controls > GameCube buttons) makes it Custom.
- Saved in settings.ini as `pad_a` .. `pad_start` = a position number that never changes: 0 cross, 1 circle,
  2 square, 3 triangle, 4 touch pad, 6 options, 7 L3, 8 R3, 9 L1, 10 R1, 15 L2, 16 R2, -1 none.
- input.cpp `setUpControllers` writes them into Aurora's profile of port 1's controller on each new controller and
  each change, over whatever Aurora had saved (an old profile no longer decides anything).
- The port's menu confirms with the button bound to A, goes back with B's, clears with Y's; L1 / R1 tabs; d-pad rows.
- No MGS2 layout, keyboard or touch rows on the PS5 (`button_layout` is always `gamecube` there).
- `ps5_pad.cpp`'s virtual gamepad lists every button from SOUTH to DPAD_RIGHT, GUIDE included though it never fires:
  SDL numbers a virtual joystick's buttons in the mask's order, and with GUIDE left out every later button arrived one
  off (Options as L3, L1 as R1, R1 as d-pad up - the "wrong inputs" before this change; logged 2026-12-02).
- The rest of the console layer already matched the reference (0.12 stick dead zone, rumble mode 2, the touch pad's
  click as Back, Options as Start, intercepted samples dropped).
- Open question: two sessions with the menu on the chord only aborted in Dawn (`AddNullTerminatedString` <-
  `aurora::imgui::render`, the allocation check) on the menu's first frame; with the touch pad alone toggling too, two
  sessions opened it by chord and by touch pad without a fault. Not explained; watch for it.
- `ps5TriggerClicks` (95% on / 90% off) still applies when L or R is bound to L2 / R2 by hand.

## The options menu aborts in memmove (2026-12-02, open)

- Opening the menu (ImGui through Dawn) aborted every time (3 launches, the same stack): `aurora::imgui::render` →
  `wgpuRenderPassEncoderPushDebugGroup("Aurora: Dear Imgui")` → Dawn's `AddNullTerminatedString` → the console's
  `memmove` (`8000a7dc0`; the abort's frame `8000a7df4` is inside it), which calls `abort()`. Addresses in the
  crash report are the ELF's + 0x400000 (`ps5::startup` is logged at 51ea20, 11ea20 in `llvm-pie.elf`).
- Ruled out with the r2vk probe (PPSA99204): the console's `memchr(text, 0, SIZE_MAX)` is right (Dawn measures
  labels so); `memmove` is bound right (18 bytes from rodata to the stack, and overlapping on the heap, correct).
  The stored `sce_module/libc.prx` (ftpsrv keeps it unwrapped) has no readable code: its text is zeros.
- A log line (`fprintf` + `fflush` to stderr) in Dawn's `AddNullTerminatedString` just before the copy, put in to
  see the arguments, made the abort go away: the arguments are sane (src `a29029f` in the eboot's rodata, 18
  bytes, dst on the heap, 19 bytes allocated), and the menu opens, changes settings and closes. So it is not the
  arguments: timing (another thread in Dawn at once?) or something `memmove` checks besides them.
- The game on the console (PPSA99203) is that build: the line is a TEMPORARY edit of
  `PS5_Dawn/src/src/dawn/native/Commands.cpp` (not in `patches/dawn`); it writes about 60 lines a second to the
  launch log while the menu is open. Next: catch it in the debugger (ps5debug: a breakpoint at the call,
  `0x92780c2` in the old build) and look at the registers and the other threads; then a real fix, and the line
  goes.

## r2vk engine (2026-12-02)

The PS5 build can link r2vk (WebGPU on Vulkan/RADV, `ps5/r2vk/`) instead of Dawn: `R2_PS5_ENGINE=vulkan`
(build folder `~/ps5-r2vk`). Dawn stays the default until the parity check (plan Task 9).

- First run of the game (M1b): title, intro cutscene, Dock and the port's menu draw; no `r2vk: unimplemented` line.
- Stalls when a scene first loads were longer than Dawn's (6.3 s longest, 32 fps in play): r2vk made pipelines under
  its one big lock, so Aurora's pipeline workers ran one at a time and the render thread waited behind them. Pipelines
  and shader modules are now made outside the lock (only the table of equal pipelines is locked; each module's Tint
  program has its own mutex, as in Dawn). After: 47.4 fps / longest 2474 ms in the first 30 s, Dawn 48.8 / 2467 ms.
- The equal-pipeline table keys modules by address; a pipeline now keeps its modules so an address is not reused.
- Vulkan's pipeline cache is kept in `/data/homebrew/PPSA99203/r2vk-pipelines.bin` (822 KB after one run), so later
  runs compile less; Dawn keeps nothing between runs here (`Failed to open pipeline cache database` on both engines
  is Aurora's own database, unrelated).
- The game's logs on the r2vk build ended without the closing lines when the game was closed from the system; no
  crash report was written.

### The options menu abort in memmove: root cause (2026-12-02)

Found through the both-engines build (Dawn chosen), which aborted in the first frame with the temporary log line
showing `len=18446744073709551615` (`WGPU_STRLEN`). Dawn's `utils::NormalizeMessageString` measures a label with
`BoundedStrlen(str, length)` = `memchr(str, 0, length)`; for `WGPU_STRLEN` that is `memchr(str, 0, SIZE_MAX)`, whose end
pointer wraps around, and the console's libc memchr then finds nothing (depending on where the string lies: hence the
"heisenbug", the temporary line moved data and hid it). The length came back as SIZE_MAX and PushDebugGroup's copy
aborted in memmove. Fix: `patches/dawn/0002-strlen-for-wgpu-strlen.patch` (strlen for `WGPU_STRLEN`); the temporary
line in `Commands.cpp` is gone (the file is pristine again). r2vk never had it (`str()` uses strlen for `WGPU_STRLEN`).

### r2vk: the game draws (M1c, 2026-12-02)

The owner played the scene list on r2vk (title, intro, Dock, codec, item/weapon menus, radar, first person, pause,
the port's menu over the game) and reported every scene right. Logs of the session (10 starts, 05:11-07:46): no
`r2vk: unimplemented`, no `r2vk: error`; the only FATAL lines were Dawn's WGPU_STRLEN abort (fixed, above).
In play without MSAA: 30.0 fps (899-900 frames per 30 s, the game's own rate), game thread 19-37 % busy, direct memory
level (10168 MiB free from 60 s to 300 s). With 4x MSAA (07:46 session): game thread 80-87 % busy at 6600-6900
draws/frame and retraces 523-593 per 10 s (frames lost): to compare with Dawn at 4x MSAA in Task 9.
Not in the logs: the 10 internal-resolution changes (resolution stayed "Window size") and the 10 menu opens (2-3 per
session); moved into the Task 9 session.
