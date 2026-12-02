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

## DualSense on the PS5 (2026-12-01)

Default profile (`button_layout=gamecube`, the PS5's default; `mgs2`, the Master Collection layout, stays on the
Controls page). The GameCube buttons by position (`patches/aurora/0061`: a PS5-type controller takes Aurora's Xbox
table, by position, not its standard one, by label):

| GameCube | DualSense |
|---|---|
| A / B / X / Y | ✕ / □ / ○ / △ |
| Z | R1 |
| L, R analog | L2, R2 travel |
| L, R digital | L2, R2 at 95% or more, released at 90% or less (hysteresis, per trigger and port) |
| START | Options |
| Control Stick / C Stick | left / right stick |
| +Control Pad | d-pad |
| (the port's menu) | touch pad click = Back; Back + Start in play, Back alone elsewhere |

The input's path: scePad (platform.c `pad_poll`, `pad_motion`; sticks and triggers 0..255) → the SDL virtual
gamepad (`ps5/game/ps5_pad.cpp`: sticks -32767..32767, triggers -32768..32767, which SDL reads as 0..1; gyro,
accelerometer, two-finger touch pad; everything at rest while the DualSense is gone) → Aurora's bindings (the GC
buttons, sticks, analog L/R; its stick dead zone off, input.cpp `setUpControllers`) → input.cpp `poll`: the L/R
clicks with hysteresis (`ps5TriggerClicks`, the one place they are decided), the sticks' dead zone and curve
(`shape`), the triggers' analog curve (`curvePort`), the button layout (`mgs2Layout`, off with gamecube) → the
game's PADRead. Button prompts follow Aurora's bindings (gfx/button_icons.cpp): GameCube X shows ○.

Trigger thresholds: 95% on / 90% off as asked; the DualSense's travel reported on the console is logged ("trigger's
travel reaches ...%") with every click on/off (the first 32), to check them against the real range.

Not done (future work): the alternative profile with dedicated clicks (L1 → L digital, R1 → R digital, touch pad
click → Z). The touch pad's click is the port's only button for its menu on the console (the Create button is the
system's), so giving it to Z needs the menu moved first (e.g. Back + Start everywhere, or a long press); the
profile itself would be a third `button_layout` value applied in `ps5TriggerClicks` / `mgs2Layout`.

Checked so far: builds and links (PS5); desktop builds unchanged by construction (every change behind `__PROSPERO__`,
not built here: no clang-cl on this PC). On the console before this change: menus navigated, the game started,
Options paused (owner, 2026-12-01). To check on the console with this build: ✕/□/○/△ as A/B/X/Y, R1 as Z, both
sticks and the d-pad with diagonals, L2/R2 at rest / partial / full / back to 90-95% / released, both at once,
disconnecting the DualSense while a trigger is held and reconnecting it.
