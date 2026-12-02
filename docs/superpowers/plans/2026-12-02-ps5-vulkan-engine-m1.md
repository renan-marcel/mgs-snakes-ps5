# PS5 Vulkan engine (r2vk) M1 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** On the PS5, behind `R2_PS5_ENGINE=vulkan`, the game draws through r2vk (our WebGPU subset on Vulkan) with the same picture and frame rate as through Dawn; M2 (frame generation) and M3 (FSR 3.1) are outlined at the end.

**Architecture:** r2vk is a static library (`ps5/r2vk/`) that defines the `wgpu*` C functions of Dawn's `webgpu.h` that Aurora, ImGui's WebGPU backend and the port reach. Aurora gets a CMake hook (patch 0062) to link a different WebGPU target and drop its `WEBGPU_DAWN` code; on the PS5 with `R2_PS5_ENGINE=vulkan` that target is r2vk. Dawn is still configured for its headers (`dawn::dawn_headers`, `dawn::dawncpp_headers`) and Tint (`tint_api`, `tint_lang_wgsl_reader`, `tint_lang_spirv_writer`), but `webgpu_dawn` is not linked.

**Tech Stack:** C++20 (SDK clang 18 / libc++), Vulkan 1.3 on RADV (dynamic rendering, synchronization2), Tint (WGSL to SPIR-V), VulkanMemoryAllocator 3.3.0, CMake + Ninja in WSL Debian.

**Spec:** `docs/superpowers/specs/2026-12-02-ps5-vulkan-engine-design.md`

## Global Constraints

- PS5 code only behind `__PROSPERO__` / CMake `PROSPERO`; desktop builds unchanged (Windows build must configure and build with no new option set).
- Pinned stack: PS5_PayloadSDK 27d76d74, PS5_Vulkan (RADV) 05d9c17, PS5_Mesa 0f86253f. WSL has no network: new sources are vendored in the repository with their licence.
- VMA: 3.3.0, from `PS5_Longshot_Plus/.local/ps5-deps/downloads/vulkanmemoryallocator-v3.3.0.tar.gz` (MIT), vendored as `extern/vma/` (header + LICENSE.txt only).
- Vulkan headers: Dawn's `third_party/vulkan-headers` (already in the build tree).
- Vulkan entry: `vk_icdGetInstanceProcAddr(VK_NULL_HANDLE, "vkGetInstanceProcAddr")` from the linked RADV (as `patches/dawn/0001-ps5-platform.patch`).
- Output: display plane 1920x1080 at 59.94 Hz via `VK_KHR_display` / `vkCreateDisplayPlaneSurfaceKHR`, FIFO, as Dawn's `SwapChainVk.cpp` `PS5DisplayPlane` path; Aurora asks for it with `wgpu::SurfaceSourcePS5DisplayPlane` (`extern/aurora/lib/dawn/BackendBinding.cpp:139`).
- Switch: CMake cache `R2_PS5_ENGINE` = `dawn` (default until Task 9) | `vulkan`.
- Never ship anything made from the game; build and deploy after each step.
- Game title PPSA99203; r2vk probe title PPSA99204. Logs: `ps5/tools/fetch-log.py 192.168.1.177 <TITLE> --latest`.

## Review Focus

1. An object released by Aurora right after `Submit` while the GPU still uses it: kept until its submit's fence signals (Task 5 probe releases every buffer/texture right after submit for 600 frames; direct memory in the heartbeat stays flat).
2. A frame with more bind groups than one descriptor pool holds: a new pool is added, nothing fails (Task 6 host test `pools_grow`; probe draws 5000 bind groups in one frame).
3. A `wgpu*` function Aurora reaches at run time that r2vk only stubs: logs `r2vk: unimplemented wgpuXxx` and aborts, never draws a wrong picture silently (Task 2 stub generator; Task 8 log check).
4. WGSL Tint rejects or a pipeline Vulkan refuses: the uncaptured-error callback gets the message with the shader's label, same path as Dawn's errors (Task 6 probe feeds a broken WGSL and checks the log line).
5. Surface / render targets resized (Display settings change internal resolution, menu opens and closes): old images freed after their last use, no leak and no validation-visible stale view (Task 8: toggle internal resolution 10 times, direct memory back to its value).

---

### Task 1: Build and deploy tools in the repository

The game's build (`m4.sh`) and upload (`upload_disc.py`) live in the session scratchpad; the plan needs them durable.

**Files:**
- Create: `ps5/tools/game.sh` (from scratchpad `m4.sh`: `configure [CMAKE_ARGS...]` or build `[TARGETS...]`; build dir `${R2_PS5_BUILD:-$HOME/ps5-m3}`; extra configure args passed through so `-DR2_PS5_ENGINE=vulkan` works)
- Create: `ps5/tools/upload.py` (from scratchpad `upload_disc.py`: `upload.py PS5_VULKAN_TOOLS SRC DEST`)
- Modify: `docs/ps5/port-notes.md` ("How to build" section: the two commands)

- [ ] **Step 1:** Write both files; `game.sh` prints `configure_rc=`/`build_rc=` and the grouped error lines as `m4.sh` does.
- [ ] **Step 2:** Run (WSL): `ps5/tools/game.sh mgs_snakes`
  Expected: `build_rc=0`, `ninja: no work to do` or a clean link.
- [ ] **Step 3:** Upload `$HOME/ps5-m3/dist/PPSA99203/eboot.bin` to `/data/homebrew/PPSA99203/eboot.bin`.
  Expected: `... bytes of ... (same size)`, exit 0; the game boots to the title as before.
- [ ] **Step 4:** Commit `ps5: build and upload scripts in the repository`.

### Task 2: The engine switch and the measured API surface

**Files:**
- Create: `patches/aurora/0062-webgpu-target-option.patch` (made with `git -C extern/aurora diff` of the two changes below, after applying them in-tree)
  - `extern/aurora/CMakeLists.txt`: `set(AURORA_WEBGPU_TARGET dawn::webgpu_dawn CACHE STRING "WebGPU implementation to link")`, `option(AURORA_WEBGPU_DAWN "Use Dawn-only WebGPU extensions" ON)`.
  - `cmake/aurora_core.cmake:90,101`, `cmake/aurora_gx.cmake:60,62`, `cmake/AuroraDearImguiProvider.cmake:29-30`: `dawn::webgpu_dawn` becomes `${AURORA_WEBGPU_TARGET}`; `WEBGPU_DAWN` and `IMGUI_IMPL_WEBGPU_BACKEND_DAWN` stay defined only if `AURORA_WEBGPU_DAWN` (ImGui's backend: keep `IMGUI_IMPL_WEBGPU_BACKEND_DAWN` always, it only selects the header style, which is Dawn's).
- Modify: `ps5/ps5-cache.cmake` (`set(R2_PS5_ENGINE dawn CACHE STRING "PS5 WebGPU engine: dawn | vulkan")`; when `vulkan`: `AURORA_WEBGPU_TARGET=r2vk`, `AURORA_WEBGPU_DAWN=OFF`). The cache file runs before the project, so the `vulkan` branch is evaluated in `ps5/CMakeLists.txt` instead if a cache file cannot read `-D` values set after it: rule on it and ledger.
- Create: `ps5/r2vk/CMakeLists.txt` (target `r2vk` STATIC; links `dawn::dawncpp_headers` *headers only* — use its `INTERFACE_INCLUDE_DIRECTORIES`, not the target, which links `webgpu_dawn` — plus `tint_api tint_lang_wgsl_reader tint_lang_spirv_writer`; include `${dawn_SOURCE_DIR}/third_party/vulkan-headers/include` and `extern/vma`)
- Create: `ps5/r2vk/tools/gen-stubs.py` (reads Dawn's generated `webgpu.h`, writes `ps5/r2vk/stubs.gen.cpp`: every `WGPU_EXPORT` function not in `ps5/r2vk/implemented.txt` defined as a call to `r2vk::unimplemented("wgpuXxx")` returning a zeroed value)
- Create: `ps5/r2vk/core.h/.cpp` (`[[noreturn]] void r2vk::unimplemented(const char* name)`: `rt`-style log line `r2vk: unimplemented %s` to stderr, then `abort()`)
- Create: `ps5/r2vk/api.txt` (the measured surface, step 3)
- Modify: `ps5/CMakeLists.txt` (`add_subdirectory(r2vk)` when `R2_PS5_ENGINE STREQUAL vulkan`)

- [ ] **Step 1:** Apply the Aurora changes, configure the Dawn build: `ps5/tools/game.sh configure` then `ps5/tools/game.sh mgs_snakes`.
  Expected: `build_rc=0`, eboot byte-identical in function (desktop and PS5 Dawn path unchanged by the option defaults).
- [ ] **Step 2:** Configure a second build dir with r2vk containing only `core.cpp` and no stubs: `R2_PS5_BUILD=$HOME/ps5-r2vk ps5/tools/game.sh configure -DR2_PS5_ENGINE=vulkan` then `... game.sh mgs_snakes`.
  Expected: FAIL at link with `undefined symbol: wgpu...` lines.
- [ ] **Step 3:** Save the sorted unique undefined `wgpu*` names to `ps5/r2vk/api.txt` (header comment: how it was measured, date). This is the surface r2vk must implement; Tasks 4-6 fill `implemented.txt` from it.
- [ ] **Step 4:** Add the stub generator to the `r2vk` target (custom command producing `stubs.gen.cpp`); rebuild.
  Expected: `build_rc=0`; running the eboot logs `r2vk: unimplemented wgpuCreateInstance` and exits (upload to PPSA99203, read the log, then put the Dawn eboot back).
- [ ] **Step 5:** Windows: `tools/build.ps1` configure + build.
  Expected: builds as before (no new option needed).
- [ ] **Step 6:** Commit `ps5: R2_PS5_ENGINE switch; r2vk skeleton with the measured WebGPU surface`.

**Interfaces — Produces:** target `r2vk`; `r2vk::unimplemented(const char*)`; `ps5/r2vk/implemented.txt` (one `wgpuXxx` per line; each later task appends what it implements).

### Task 3: Host tests, formats and the barrier tracker

Pure logic, tested on the WSL host (no Vulkan device): a minimal harness, no framework (no network).

**Files:**
- Create: `ps5/r2vk/tests/test.h` (`CHECK(expr)`, `CHECK_EQ(a,b)`, `TEST(name)` self-registering), `ps5/r2vk/tests/main.cpp`, `ps5/r2vk/tests/run.sh` (host `clang++ -std=c++20` of the tests + the pure sources, Dawn's generated `webgpu.h` include dir from `$R2_PS5_BUILD`, Vulkan headers; prints `N passed, M failed`, exit 1 on failure)
- Create: `ps5/r2vk/formats.h/.cpp`, `ps5/r2vk/tracker.h/.cpp`, `ps5/r2vk/tests/test_formats.cpp`, `ps5/r2vk/tests/test_tracker.cpp`

**Interfaces — Produces:**
- `struct r2vk::FormatInfo { VkFormat vk; VkImageAspectFlags aspect; uint32_t blockBytes, blockWidth, blockHeight; bool depth, stencil, renderable; };`
- `const r2vk::FormatInfo& r2vk::formatInfo(WGPUTextureFormat);` (unknown formats: `vk == VK_FORMAT_UNDEFINED`)
- `enum class r2vk::Use : uint16_t { None, CopySrc, CopyDst, Sampled, StorageRead, StorageWrite, Color, DepthWrite, DepthRead, Present, Vertex, Index, Uniform, Indirect, HostRead, HostWrite };`
- `struct r2vk::SubRange { uint32_t baseMip, mipCount, baseLayer, layerCount; };`
- `class r2vk::TextureTrack { TextureTrack(uint32_t mips, uint32_t layers, VkImageAspectFlags); void use(VkImage, SubRange, Use, std::vector<VkImageMemoryBarrier2>& out); };`
- `class r2vk::BufferTrack { void use(VkBuffer, Use, std::vector<VkBufferMemoryBarrier2>& out); };`
- `VkImageLayout r2vk::layoutFor(Use, bool depthFormat);`

- [ ] **Step 1: Write the failing tests**

```cpp
TEST(formats_basic) {
  CHECK_EQ(formatInfo(WGPUTextureFormat_RGBA8Unorm).vk, VK_FORMAT_R8G8B8A8_UNORM);
  CHECK_EQ(formatInfo(WGPUTextureFormat_RGBA8Unorm).blockBytes, 4u);
  CHECK(formatInfo(WGPUTextureFormat_Depth32Float).depth);
  CHECK_EQ(formatInfo(WGPUTextureFormat_Depth32Float).aspect, VkImageAspectFlags(VK_IMAGE_ASPECT_DEPTH_BIT));
  CHECK_EQ(formatInfo(WGPUTextureFormat_BC1RGBAUnorm).blockBytes, 8u);
  CHECK_EQ(formatInfo(WGPUTextureFormat_BC1RGBAUnorm).blockWidth, 4u);
  CHECK_EQ(formatInfo(WGPUTextureFormat(0x7fff)).vk, VK_FORMAT_UNDEFINED);
}
TEST(formats_cover_aurora) {  // every format Aurora names (grep of extern/aurora/lib + src for TextureFormat::)
  for (auto f : kAuroraFormats) CHECK(formatInfo(f).vk != VK_FORMAT_UNDEFINED);
}
TEST(tracker_first_use_from_undefined) {
  TextureTrack t(1, 1, VK_IMAGE_ASPECT_COLOR_BIT); std::vector<VkImageMemoryBarrier2> b;
  t.use(img, {0,1,0,1}, Use::Color, b);
  CHECK_EQ(b.size(), 1u); CHECK_EQ(b[0].oldLayout, VK_IMAGE_LAYOUT_UNDEFINED);
  CHECK_EQ(b[0].newLayout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
}
TEST(tracker_read_after_read_no_barrier) { /* Sampled then Sampled: b empty */ }
TEST(tracker_color_then_sampled) { /* newLayout SHADER_READ_ONLY_OPTIMAL, srcStage COLOR_ATTACHMENT_OUTPUT, dstAccess SHADER_SAMPLED_READ */ }
TEST(tracker_one_mip_only) { /* 4 mips, use mip 1 CopyDst: one barrier with baseMipLevel 1, levelCount 1; then whole range Sampled: barriers cover mip 1 (from TRANSFER_DST) and mips 0,2,3 (from UNDEFINED) */ }
TEST(tracker_write_after_write_barrier) { /* StorageWrite twice: one barrier (WAW), same layout GENERAL */ }
TEST(buffer_copy_then_vertex) { /* BufferTrack: CopyDst then Vertex: one barrier TRANSFER_WRITE -> VERTEX_ATTRIBUTE_READ */ }
TEST(buffer_reads_merge) { /* Vertex then Uniform: no barrier */ }
```

- [ ] **Step 2:** Run `ps5/r2vk/tests/run.sh`. Expected: FAIL (compile errors: `formatInfo` undeclared).
- [ ] **Step 3:** Implement `formats.cpp` (table; depth formats use `DEPTH_STENCIL_ATTACHMENT_OPTIMAL` for writes and `DEPTH_STENCIL_READ_ONLY_OPTIMAL` for `DepthRead`/`Sampled` on depth) and `tracker.cpp` (per-subresource `Use` array; adjacent subresources with the same old state merged into one barrier; read→read of the same layout emits nothing).
- [ ] **Step 4:** Run `ps5/r2vk/tests/run.sh`. Expected: `9 passed, 0 failed`.
- [ ] **Step 5:** Commit `r2vk: formats and barrier tracker, host tests`.

### Task 4: Device, surface and a clear on the screen (M1a)

**Files:**
- Create: `ps5/r2vk/vk.h/.cpp` (dispatch table: `struct r2vk::Vk` of `PFN_vk*` loaded from `vk_icdGetInstanceProcAddr`; one global `r2vk::vk`)
- Create: `ps5/r2vk/objects.h` (the `struct WGPUXxxImpl` for every handle type in `api.txt`, each deriving `r2vk::RefCounted { std::atomic<uint32_t> refs{1}; virtual ~RefCounted(); }`; `AddRef`/`Release` for all of them in `objects.cpp`)
- Create: `ps5/r2vk/instance.cpp` (`wgpuCreateInstance`, `RequestAdapter`, `RequestDevice`, `WaitAny`, `ProcessEvents`, adapter info/limits/features, device queue, error and device-lost callbacks, `wgpuGetProcAddress` if in `api.txt`)
- Create: `ps5/r2vk/surface.cpp` (`wgpuInstanceCreateSurface` accepting only `WGPUSType_SurfaceSourcePS5DisplayPlane`; `Configure`, `GetCapabilities`, `GetCurrentTexture`, `Present`, `Unconfigure`)
- Create: `ps5/r2vk/encoder.cpp` (first cut: `CreateCommandEncoder`, `BeginRenderPass` with clear/store, `End`, `Finish`), `ps5/r2vk/queue.cpp` (`Submit` with one fence per submit, `OnSubmittedWorkDone`)
- Create: `ps5/probes/r2vk_probe.cpp`, `ps5/probes/r2vk_sce_sys/` (PPSA99204, "Twin Snakes PS5 r2vk Probe"; copy of `aurora_sce_sys` with the new id), target in `ps5/CMakeLists.txt` under the `vulkan` engine only

**Interfaces — Produces:** `r2vk::Device` (inside `WGPUDeviceImpl`: `VkInstance`, `VkPhysicalDevice`, `VkDevice`, `VkQueue`, queue family, `VmaAllocator`, `uint64_t submitSerial`, `uint64_t completedSerial`, `void retire()` polling fences); `r2vk::deferDestroy(Device&, uint64_t serial, std::function<void()>)`. Futures: every async call completes before it returns (`WaitAny` returns `Success` for any future id it issued).

Decisions fixed here: Vulkan 1.3 instance; device extensions `VK_KHR_swapchain`, `VK_KHR_dynamic_rendering`, `VK_KHR_synchronization2`, `VK_KHR_push_descriptor` (if RADV lists it; M2 uses it), `VK_KHR_display` on the instance; features reported to Aurora: `CoreFeaturesAndLimits`, `TextureCompressionBC` (if the device has it), `DualSourceBlending` (if `dualSrcBlend`). Limits: Vulkan's, `maxImmediateSize` = `maxPushConstantsSize`.

- [ ] **Step 1:** Write the probe: create instance/adapter/device through `webgpu_cpp.h` exactly as Aurora's `gpu.cpp` does (same descriptors, `WaitAny`), surface from `SurfaceSourcePS5DisplayPlane{width=1920,height=1080,refreshMilliHz=59940}` (field names from the struct), clear to a colour cycling with the frame number, present, 600 frames, then log `r2vk probe: %u frames in %.2f s (%.2f fps)`.
- [ ] **Step 2:** Build the probe with the engine's stubs only: `R2_PS5_BUILD=$HOME/ps5-r2vk ps5/tools/game.sh r2vk_probe`, upload, run. Expected: log `r2vk: unimplemented wgpuCreateInstance`.
- [ ] **Step 3:** Implement the files above (append each function to `implemented.txt`).
- [ ] **Step 4:** Build, upload PPSA99204, run. Expected: colour cycling on the TV; log `r2vk probe: 600 frames in 10.0x s (59.9x fps)`; device line naming the GPU.
- [ ] **Step 5:** `ps5/r2vk/tests/run.sh` (still green); commit `r2vk: device, display plane surface, clear and present (M1a)`.

### Task 5: Resources, uploads, copies and readback

**Files:**
- Create: `ps5/r2vk/resources.cpp` (buffers and textures through VMA; views; samplers with a hash cache; `Destroy` and last `Release` go through `deferDestroy` at the latest serial that used them)
- Create: `ps5/r2vk/staging.h/.cpp` (`class r2vk::Ring { Ring(size_t bytes); std::optional<size_t> alloc(size_t size, size_t align, uint64_t serial); void retire(uint64_t completedSerial); }` over one persistently mapped host buffer, 32 MiB, falling back to a one-off buffer when a single upload is larger)
- Modify: `ps5/r2vk/queue.cpp` (`WriteBuffer`, `WriteTexture` via the ring + copy recorded into the queue's pending upload command buffer, submitted before the next `Submit`), `ps5/r2vk/encoder.cpp` (`CopyBufferToBuffer`, `CopyBufferToTexture`, `CopyTextureToBuffer`, `CopyTextureToTexture`, `ClearBuffer` if in `api.txt`; each uses the trackers from Task 3 before recording)
- Create: `ps5/r2vk/tests/test_staging.cpp`
- Modify: `ps5/probes/r2vk_probe.cpp`

`MapAsync`: host-visible buffers only (`MapRead`/`MapWrite` usage → VMA `HOST_ACCESS_RANDOM`); the callback runs when the buffer's last serial completes (from `ProcessEvents`/`WaitAny`/`OnSubmittedWorkDone`, whichever polls first; `AllowSpontaneous` may run it inside `retire()`).

- [ ] **Step 1:** Failing host tests:

```cpp
TEST(ring_wraps_after_retire) { Ring r(1024); CHECK(r.alloc(600,16,1)); CHECK(!r.alloc(600,16,2)); r.retire(1); CHECK(r.alloc(600,16,2)); }
TEST(ring_alignment) { Ring r(1024); r.alloc(3,1,1); auto o = r.alloc(8,256,1); CHECK(o && *o % 256 == 0); }
TEST(ring_too_big) { Ring r(1024); CHECK(!r.alloc(2048,16,1)); }
```
- [ ] **Step 2:** `ps5/r2vk/tests/run.sh` → FAIL (`Ring` undeclared). **Step 3:** implement `staging`. **Step 4:** → `12 passed, 0 failed`.
- [ ] **Step 5:** Probe additions: write a 64x64 RGBA8 gradient with `WriteTexture`, copy to a second texture, copy to a map-read buffer, `MapAsync`, compare all bytes, log `r2vk probe: readback ok` or `readback mismatch at x,y`; every frame also create, write, use and immediately `Release` a 1 MiB buffer and a 256x256 texture (Review Focus 1), and log direct memory every 120 frames.
- [ ] **Step 6:** Build, upload, run. Expected: `readback ok`; the five memory lines within 1 MiB of each other; 59.9 fps line still.
- [ ] **Step 7:** Commit `r2vk: buffers, textures, uploads, copies and readback`.

### Task 6: Shaders, bind groups, pipelines and passes

**Files:**
- Create: `ps5/r2vk/wgsl.h/.cpp` (`struct r2vk::Spirv { std::vector<uint32_t> words; std::string error; };` `Spirv r2vk::compileWgsl(std::string_view source, std::string_view label);` via Tint's WGSL reader → SPIR-V writer; options: bindings remapped so WGSL `@group(g) @binding(b)` = Vulkan set `g` binding `b`, immediates → push constant block at offset 0)
- Create: `ps5/r2vk/binding.cpp` (`CreateBindGroupLayout` → `VkDescriptorSetLayout`; dynamic-offset buffers → `*_DYNAMIC` descriptors; `CreatePipelineLayout` with one push constant range of `maxImmediateSize` for all stages; `CreateBindGroup` from a `r2vk::Pools` that adds a new `VkDescriptorPool` when one is full, pools reset when the serial that last used them completes)
- Create: `ps5/r2vk/pipeline.cpp` (render pipelines with `VkPipelineRenderingCreateInfo`; dynamic viewport, scissor, blend constants, stencil reference; compute pipelines; `VkPipelineCache` loaded from and saved to `$R2_USER_DIR/r2vk-pipelines.bin` at device creation and every 60 s if it grew; `GetBindGroupLayout` if in `api.txt`)
- Create: `ps5/r2vk/pass.h/.cpp` (render pass: commands recorded into `std::vector<r2vk::Cmd>` (variant of SetPipeline, SetBindGroup with offsets, SetVertexBuffer, SetIndexBuffer, SetViewport, SetScissor, SetBlendConstant, SetStencilReference, SetImmediates, Draw, DrawIndexed, debug markers); `End()` walks them once to collect every bound resource's `Use`, emits the barriers, then `vkCmdBeginRendering`, replays, `vkCmdEndRendering`. Compute pass: recorded directly, barriers before each dispatch.)
- Modify: `ps5/r2vk/encoder.cpp` (`WriteTimestamp`, `ResolveQuerySet`, `CreateQuerySet` as in `api.txt`; debug groups → `VK_EXT_debug_utils` only if present, else no-ops)
- Create: `ps5/r2vk/tests/test_binding.cpp`

**Interfaces — Consumes:** `TextureTrack`/`BufferTrack` (Task 3), `deferDestroy` (Task 4), `Ring` (Task 5).

- [ ] **Step 1:** Failing host tests (the pool logic is split from Vulkan: `r2vk::PoolSet` counts per descriptor type and says when a new pool is needed):

```cpp
TEST(pools_grow) { PoolSet p(/*setsPerPool*/64); for (int i=0;i<5000;i++) p.take(oneUniformOneSampler); CHECK_EQ(p.poolCount(), 79u); }
TEST(pools_reset_on_retire) { PoolSet p(64); for(int i=0;i<200;i++) p.take(k, /*serial*/1); p.retire(1); CHECK_EQ(p.freePools(), p.poolCount()); }
TEST(pipeline_key_equal) { CHECK_EQ(hashKey(descA), hashKey(copyOf(descA))); CHECK(hashKey(descA) != hashKey(withBlend(descA, WGPUBlendFactor_One))); }
```
- [ ] **Step 2:** run.sh → FAIL. **Step 3:** implement. **Step 4:** run.sh → `15 passed, 0 failed`.
- [ ] **Step 5:** Probe additions: a textured quad (WGSL with a uniform buffer at dynamic offset, a sampler, the Task 5 gradient texture, immediates for a tint colour) drawn into an offscreen RGBA8 target, then sampled to the screen; readback of the offscreen target's centre pixel compared to the expected value; 5000 bind groups in one frame (Review Focus 2); one broken WGSL module (Review Focus 4) whose error must reach the uncaptured-error callback.
- [ ] **Step 6:** Build, upload, run. Expected log: `r2vk probe: quad pixel ok`, `r2vk probe: 5000 bind groups ok`, `r2vk probe: WGSL error reported: <label> ...`, fps line 59.9x.
- [ ] **Step 7:** Commit `r2vk: WGSL through Tint, bind groups, pipelines, render and compute passes`.

### Task 7: The game boots through r2vk; the port's menu draws (M1b)

**Files:** whatever the run reveals in `ps5/r2vk/` (functions still stubbed, formats, usages); `docs/ps5/port-notes.md` (new section "r2vk engine").

- [ ] **Step 1:** `R2_PS5_BUILD=$HOME/ps5-r2vk ps5/tools/game.sh mgs_snakes`, upload to PPSA99203, run. Expected first run: a log line `r2vk: unimplemented wgpuXxx` or a Vulkan error — each one is a gap to fill (systematic-debugging; ledger each).
- [ ] **Step 2:** Repeat until the log shows Aurora's `Graphics adapter information` with r2vk's device name, `Using limits`, `Enabling features`, and the game reaches the title (`stage n_title` line).
- [ ] **Step 3:** Open the port's menu (touch pad), walk every page, close it. Expected: the menu draws, no error line, no stall above the Dawn build's (frame gap lines in the heartbeat equal).
- [ ] **Step 4:** Put the Dawn eboot back on the console if the session ends here; commit `r2vk: the game boots and the menu draws (M1b)`.

### Task 8: The game draws through r2vk (M1c)

**Files:** `ps5/r2vk/*` fixes; `docs/ps5/port-notes.md`.

Scenes (the owner confirms the list, spec §8): title + menus, the intro FMV / cutscene, Dock (first play area, rain, water), a codec call, the item/weapon menus, the radar, first-person view, the pause menu, the port's menu over the game.

- [ ] **Step 1:** Play through the scene list on the r2vk build; for each scene record in the port notes: draws right (yes / what is wrong), log clean (yes / lines).
- [ ] **Step 2:** For each wrong scene, find the cause (systematic-debugging: compare with the Dawn build's log and picture; usual suspects: barrier missing between an EFB copy and its sampling, a format's swizzle, sRGB, depth range/clip control, sampler border/compare). Fix, rebuild, recheck that scene and the ones before it.
- [ ] **Step 3:** Review Focus 5: change Display → internal resolution 10 times and open/close the menu 10 times; the heartbeat's direct memory returns to within 2 MiB of its value before.
- [ ] **Step 4:** Review Focus 3: `grep -c "r2vk: unimplemented"` over every log of the session → 0.
- [ ] **Step 5:** Commit `r2vk: the game draws (M1c)`.

### Task 9: Parity check and the default flip (M1d)

**Files:**
- Create: `ps5/tools/compare.py` (two PNG folders, same names; prints per pair the PSNR and the share of pixels differing by more than 8/255; writes side-by-side PNGs for the owner)
- Modify: `ps5/ps5-cache.cmake` (default `R2_PS5_ENGINE` → `vulkan`), `docs/ps5/port-notes.md` (results table)

Screenshots: Aurora's own PNG capture (`lib/gfx/png_io.cpp`; find how it is triggered — if it has no trigger on the PS5, add one behind `__PROSPERO__` in the port: a menu row or a chord, saving to `$R2_USER_DIR/shots/`), taken at the same scenes on both builds.

- [ ] **Step 1:** Capture the Task 8 scenes on the Dawn build and on the r2vk build; fetch both folders.
- [ ] **Step 2:** `python ps5/tools/compare.py dawn/ r2vk/`. Expected: every scene ≥ 40 dB PSNR (cutscene frames differ in timing: compare paused scenes, or note them for the owner's eye).
- [ ] **Step 3:** Frame rate: 60 s in Dock on each build; heartbeat retrace counts equal (±1%), game thread busy no higher.
- [ ] **Step 4:** Show the owner the side-by-side images and the numbers; with their OK, flip the default to `vulkan`, rebuild both engines, deploy the r2vk build, Windows build unchanged.
- [ ] **Step 5:** Commit `PS5: r2vk is the default engine (M1d)`.

---

## M2 outline: frame generation, display thread, pacing (plan written after M1)

- r2vk owns present: `wgpuSurfacePresent` hands the finished image to a display thread (spec §5.4) instead of presenting.
- Built-in interpolation passes (copy, luma, flow 16x16 radius 8, median 3x3, synth) as GLSL → SPIR-V headers checked in (`ps5/r2vk/fg/`), glslang run on Windows at development time.
- Display thread: sets in order, frames on an even line (`step = interval / shown`), gap > 100 ms shows the game frame alone, menu open pauses generation.
- Settings and Display rows (PS5 only, r2vk only): `frame_generation` Off/Auto/2x/3x/4x (default Auto), `frame_pacing` On/Off, `sharpness` 0-100.
- Checks: Auto shows 60 fps in Dock (log), display thread's 5 s pacing report even, owner's look at HUD smear.

## M3 outline: AMD FSR 3.1 upscaler

- Vendor FidelityFX SDK v1.1.4 FSR 3.1.4 GLSL passes (`PS5_Longshot_Plus/third_party/fidelityfx-sdk`, MIT) as `extern/fidelityfx-sdk/`, compiled to SPIR-V headers.
- Spike first: jitter in `GXSetProjection` (Halton 2,3, perspective only) and camera-only motion vectors from depth and the previous/current projection; report smear to the owner before going on.
- Rows: `upscaler` Off/FSR 3.1, `render_resolution` Auto/100/92/83/75/67/58/50/33 %.
