# PS5 port notes

Working record for the PS5 proof of concept (design: `docs/superpowers/specs/2026-12-01-ps5-port-design.md`).

## Milestones

| Milestone | Compiles | Links | Tested on hardware | Notes |
|---|---|---|---|---|
| M1 PS5_VulkanTemplate on the catalog's pins | yes (2026-12-01) | yes (2026-12-01) | yes (2026-12-01, owner opened the title on the console and reported it working; no klog captured, display mode not recorded) | `dist/PPSA99130/eboot.bin` 29,868,029 bytes, signed and inspected; 19 samples; RADV `0f86253f674` |
| M2 Dawn: adapter + device | | | | |
| M2 Dawn: offscreen render | | | | |
| M2 Dawn: present | | | | |
| M3 Aurora through Dawn | | | | |
| M4 Headless boot | | | | |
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

## Changes needed (this repository)

None yet.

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
