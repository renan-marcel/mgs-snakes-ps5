# PS5 Vulkan engine (r2vk), upscaler and frame generation: design

Date: 2026-12-02. Branch: `ps5-vulkan-engine` (from `main` at 63878c5). Owner: the repository's owner.
Reference: the "Upscaler (AMD FSR 3.1) and frame generation on the PS5" document (PS5 Longshot Plus, `v0.3.40-plus`),
given in the conversation; section numbers below (§n) are that document's.

## 1. Intent

On the PS5 only, draw the game through a Vulkan engine of our own instead of Dawn, so that the console's GPU work is
ours to extend: an AMD FSR 3.1 upscaler and frame generation (the reference's built-in interpolation, then possibly
PS5_MihawkGen) at present time, with a display thread and frame pacing. Windows, Linux, macOS and Android keep Dawn,
unchanged.

Why: frame generation and FSR as the reference does them need direct Vulkan (push descriptors, `VkDevice` handed to
PS5_MihawkGen, raw compute passes). Gameplay runs at a locked **30 fps** on the console's 59.94 Hz output (measured:
899-900 frames per 30 s in play, the game thread 19-32% busy, i.e. the game's own rate, not a lack of speed), so a 2x
frame generation fills the display exactly.

## 2. Goals, non-goals, anti-goals

Goals
1. **M1 - engine parity.** On the PS5 the game draws through r2vk with the same picture as through Dawn (every effect:
   EFB copies, palettes, texture conversion, filters, the port's menu and toasts) and no lower frame rate.
2. **M2 - frame generation.** The reference's built-in interpolation (§5, §6) and display thread with pacing (§11):
   Off / Auto (fill to 60) / 2x / 3x / 4x, on the finished picture.
3. **M3 - AMD FSR 3.1 upscaler** (§3) replacing a plain upscale of a lower render resolution, with camera jitter (§4).
4. Display tab rows, **PS5 only**, saved in settings.ini (section 7 below).

Non-goals
- Any change to the desktop builds' rendering (Dawn stays; their menu shows none of the new rows).
- FSR 3.1 frame interpolation (§9: off on the console in the reference too, it smears the HUD).
- Lossless Scaling (§8: needs a player's DLL and GPL code).
- FSR 4.

Anti-goals (a failure even if it works)
- A picture that differs from Dawn's in any scene at M1 (a missing effect, wrong colours, broken copies).
- A frame rate below today's, or new stalls, with frame generation and the upscaler off.
- A desktop build that changes behaviour or needs anything new.
- Shipping anything made from the game.

## 3. Constraints

- Pinned stack: PS5_PayloadSDK 27d76d74, PS5_Vulkan (RADV) 05d9c17, PS5_Mesa 0f86253f. The WSL build machine has no
  network: every new dependency is vendored in the repository (or under `extern/`) with its licence.
- PS5 code only behind `__PROSPERO__` / CMake `PROSPERO`; desktop untouched (project rule).
- Build and deploy after each step (project rule).
- The repository is MIT. GPL-3.0 code (PS5_MihawkGen, lsfg) cannot be linked without the owner deciding the PS5 title's
  licence (section 9).
- Output: the console's display plane, 1920x1080 at 59.94 Hz (`patches/aurora/0059`), as Dawn's PS5 surface does it
  (`VK_KHR_display`, `vkCreateDisplayPlaneSurfaceKHR`).

## 4. Approaches considered

| Approach | Trade-off | Chosen |
|---|---|---|
| **WebGPU over Vulkan (r2vk)**: our library implements, on Vulkan, the ~50 WebGPU calls Aurora makes; on the PS5 it is linked in Dawn's place | Aurora's rendering logic stays as it is (lowest risk to the picture); shaders stay Aurora's WGSL, compiled to SPIR-V by Tint; we own the `VkDevice`. Cost: our own implementation of a WebGPU subset | **Yes** (owner, 2026-12-02) |
| Backend interface inside Aurora (WebGPU and Vulkan implementations) | Cleaner long term; refactors ~10k lines of Aurora and changes the desktop's path | No |
| Native rewrite of Aurora's gfx for the PS5 (`#ifdef` copies) | Full control, own GLSL; ~25k lines rewritten, two copies that drift apart | No |
| Keep Dawn, reach its Vulkan objects from outside (hybrid) | Least work; the engine stays Dawn's | No (owner chose a new engine) |

## 5. Design

### 5.1 Where r2vk sits

```
desktop:  Aurora -> webgpu_cpp.h -> wgpu* (C API) -> Dawn -> D3D12 / Vulkan / Metal
PS5:      Aurora -> webgpu_cpp.h -> wgpu* (C API) -> r2vk -> Vulkan (RADV)
                                                        |-> Tint: WGSL -> SPIR-V
                                                        |-> frame generation, FSR 3.1, display thread
```

- `webgpu_cpp.h` is Dawn's generated C++ wrapper over the C functions `wgpu*` (webgpu.h). r2vk implements the C
  functions Aurora reaches, nothing more; the headers come from the same Dawn tree (no API drift).
- The switch is the CMake option **`R2_PS5_ENGINE`** = `vulkan` (r2vk) or `dawn` (today's), PS5 builds only. Default
  `dawn` until M1's parity check passes on the console, then `vulkan`. Both stay buildable, so either can be put on the
  console to compare. (One link holds one `wgpu*` implementation, so it is a build switch, not a menu one.)
- Location: `ps5/r2vk/` (our code, MIT), compiled only by `ps5/CMakeLists.txt`.

### 5.2 The API surface (measured in Aurora, 2026-12-02)

Device and objects: instance/adapter/device creation, `CreateTexture`, `CreateView`, `CreateSampler`, `CreateBuffer`,
`CreateShaderModule` (WGSL), `CreateBindGroupLayout`, `CreatePipelineLayout`, `CreateBindGroup`,
`CreateRenderPipeline`, `CreateComputePipeline`, `CreateQuerySet`, `CreateCommandEncoder`.
Encoding: `BeginRenderPass` / `BeginComputePass` / `End`, `SetPipeline`, `SetBindGroup`, `SetVertexBuffer`,
`SetIndexBuffer`, `SetViewport`, `SetScissorRect`, `SetBlendConstant`, `SetImmediates`, `Draw`, `DrawIndexed`,
`DispatchWorkgroups`, `CopyBufferToBuffer`, `CopyBufferToTexture`, `CopyTextureToBuffer`, `CopyTextureToTexture`,
`WriteTimestamp`, `ResolveQuerySet`, debug groups and markers, `Finish`.
Queue and memory: `Submit`, `WriteBuffer`, `WriteTexture`, `OnSubmittedWorkDone`, `MapAsync`, `GetMappedRange`,
`GetConstMappedRange`, `Unmap`.
Surface: `Configure`, `GetCurrentTexture`, `Present`.
Callbacks Aurora sets: logging, uncaptured error, device lost (Dawn's cache-data callbacks become no-ops).

The full list is fixed by a script that greps Aurora (run in the build), so a call Aurora starts using fails the build
instead of failing on the console.

### 5.3 How the pieces map to Vulkan

- **Shaders**: WGSL -> Tint (reader + SPIR-V writer, already built in the PS5 tree for Dawn) -> `VkShaderModule`.
  Tint's reflection gives each binding's set/binding so bind group layouts match.
- **Bind groups**: one `VkDescriptorSetLayout` per bind group layout; bind groups are descriptor sets from pools sized
  per frame (Aurora creates many per frame: pooled and reset each frame, not freed one by one).
- **Pipelines**: render pipelines need the render pass's formats: r2vk uses `VK_KHR_dynamic_rendering` (RADV has it), so
  a pipeline needs only formats, not a `VkRenderPass`; created on first use and kept in a hash map (the WebGPU
  descriptor is the key). A Vulkan pipeline cache file on `/data` replaces Dawn's cache callbacks.
- **Resources**: textures and buffers through VulkanMemoryAllocator 3.3.0 (MIT, vendored under `extern/` - the reference
  uses the same, §1.1); `MapAsync` on host-visible memory completes at the next `OnSubmittedWorkDone`.
- **Barriers**: WebGPU hides them; r2vk tracks each texture's/buffer's last use and inserts `vkCmdPipelineBarrier2`
  between uses (synchronization2), per subresource for textures.
- **Submission**: one graphics queue; a fence per submit; deferred destruction of objects until their last submit
  completes.
- **Surface**: the display plane as Dawn's PS5 surface does it (`SwapChainVk.cpp`, `PS5DisplayPlane`), FIFO.

### 5.4 Frame generation (M2) - the reference's §5, §6, §11 on r2vk

- At `Present` the finished frame (game + HUD + the port's menu) goes through the reference's built-in interpolation:
  `copy`, `luma` (quarter size), `flow` (16x16 blocks, radius 8), `median` 3x3, `synth` per made frame (§6). Shaders
  written in GLSL, compiled to SPIR-V headers at development time (glslang, as §1.3) and checked in.
- Images as §5.4: frames x2, lumas x2, flows x2, three sets x multiplier; remade on a size/multiplier change.
- Display thread as §11: takes each set in order, frames on an even line (`step = interval / shown`), present ahead.
- Multiplier as §5.3: Auto = fill to the display's 60 (30 fps play -> 2x; 60 fps scenes -> nothing made), or fixed
  2x/3x/4x. A gap over 100 ms (loading) shows the game frame alone (§5.5).
- The port's menu is drawn after the game into the same picture: with the menu open frame generation pauses (the
  interpolation would smear the menu's text), as does any frame the HUD would make wrong (the HUD smear of §9's #1635
  is a known risk of colour-only interpolation; to be checked on the console, section 10).
- Memory steps as §10 (built-in only, so level 0/1 are the same; level 2 frees the images when direct memory runs short).

### 5.5 FSR 3.1 upscaler (M3) - the reference's §3, §4

- The FSR 3.1.4 GLSL passes of FidelityFX SDK v1.1.4 (MIT, vendored as `extern/fidelityfx-sdk/` with its licence),
  compiled to SPIR-V headers with the §3.2 options, recorded by r2vk as compute passes (§3.7).
- Render size: the EFB (Aurora's internal resolution) at the Render resolution row's percentage; output 1920x1080.
- Inputs: colour (EFB), depth (EFB depth, reversed as §3.4 asks), motion vectors, jitter.
- **Jitter**: the GameCube projection set through `GXSetProjection` gets the Halton(2,3) offset in `P[0][2]`, `P[1][2]`
  (§4), perspective projections only, in Aurora's GX layer (a PS5-only patch); off when FSR is off.
- **Motion vectors - the open risk**: the GameCube has none. M3 starts with a spike: camera-only motion from depth and
  the previous/current projection x view (the reference's `fsr3_prep.comp` route, which smeared moving characters).
  Whether GX gives a usable view matrix per frame (it gives per-draw position matrices) is the spike's question. If the
  result smears, FSR 3.1 is shipped off by default or not at all, and the decision comes back to the owner.

### 5.6 PS5_MihawkGen (M4, optional)

Only after the owner settles the licence (section 9). It would be the reference's §7 adapter on r2vk's `VkDevice`.

## 6. Milestones and how each is checked

| Milestone | Done when |
|---|---|
| M1a | r2vk clears and presents on the display plane (no game), built and deployed |
| M1b | The port's menu (ImGui) draws through r2vk |
| M1c | The game draws through r2vk: title, intro, a play area, the codec, a cutscene; logs clean |
| M1d | Parity: screenshots of the same scenes through Dawn and r2vk side by side, the owner's check; frame rate equal or better; `R2_PS5_ENGINE` default becomes `vulkan` |
| M2 | Frame generation rows work: Auto shows 60 fps in play (log), pacing even (display thread's 5 s report), no smear the owner rejects |
| M3 | Spike result reported; if usable, FSR 3.1 row works at each Render resolution step |

Every step: PS5 build, deploy, console log read; desktop build unchanged (built on Windows).

## 7. Display tab rows (PS5 only)

Under a new heading "UPSCALER AND FRAME GENERATION" on the Display page, `#ifdef __PROSPERO__`; settings.ini keys as the
reference's §13 where they exist:

| Row | Key | Values | Milestone |
|---|---|---|---|
| Frame generation | `frame_generation` | Off, Auto (fill to 60), 2x, 3x, 4x | M2 |
| Frame pacing | `frame_pacing` | On (default), Off | M2 |
| Upscaler | `upscaler` | Off (Aurora's own scaling), FSR 3.1 | M3 |
| Render resolution | `render_resolution` | Auto, 100, 92, 83, 75, 67, 58, 50, 33 % (§3.10's steps) | M3 |
| Sharpness | `sharpness` | 0-100 in 10s (§12's RCAS-style pass) | M2 (it runs on the display thread) |

Rows appear only when the engine is r2vk (with Dawn on the PS5 they are hidden). Defaults on the PS5: Frame generation
Auto, Frame pacing On, Upscaler Off until M3 is accepted, Sharpness 0.

## 8. Left to the builder

Internal layout of `ps5/r2vk/`, descriptor pool sizes, the barrier tracker's granularity, the pipeline hash, the exact
log lines (following the reference's §16 style), and the test scenes for M1d (the owner confirms the list).

## 9. Decisions for the owner later

- PS5_MihawkGen and lsfg are GPL-3.0: linking them makes the PS5 title GPL-3.0-or-later while the repository is MIT.
  M4 waits for that decision.
- If M3's spike shows smearing, whether FSR 3.1 ships at all.

## 10. Risks

- r2vk is our own WebGPU subset: correctness of barriers and formats is where parity can fail; M1 is checked scene by
  scene before anything else is built on it.
- Colour-only frame generation can smear the HUD and fast motion; Auto only fills 30 fps play.
- The PS5's direct memory: r2vk's allocations plus frame generation's images (about 50 MiB at 1080p x 3 sets x 2) are
  watched with the existing memory log line.
