# PS5: choosing the graphics engine in the menu, implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** One PS5 eboot carries both engines (Dawn and r2vk); a Display row picks which one the next start uses.

**Architecture:** r2vk is compiled with its `wgpu*` functions renamed (`r2vk_wgpu*`, a generated header forced into
its sources), so it links next to Dawn without clashing. Aurora, ImGui's backend and the port are compiled with every
`wgpu*` call renamed to `r2dispatch_wgpu*` (a second generated header); a generated dispatcher sends each call to Dawn's
`wgpu*` or to `r2vk_wgpu*`, chosen once at start from settings.ini. Desktop builds untouched.

**Tech Stack:** C++20, CMake, Python 3 (generators, as `ps5/r2vk/tools/gen-stubs.py`), Dawn (pinned), r2vk.

**Spec:** `docs/superpowers/specs/2026-12-02-ps5-vulkan-engine-design.md` (this adds an owner request of 2026-12-02:
"Escolher Dawn/r2vk no menu"; the spec's §7 rows "appear only when the engine is r2vk" now means the running engine).

## Global Constraints

- PS5 code only behind `__PROSPERO__` / CMake `PROSPERO`; desktop builds unchanged.
- Build and deploy after each step; per task the console test first, the PC host tests after it; the handoff
  `docs/superpowers/handoffs/2026-12-02-ps5-vulkan-engine-handoff.md` rewritten at the end of every task.
- `R2_PS5_ENGINE` gains a third value `both` (the new default once Task 4 passes); `dawn` and `vulkan` keep building a
  single-engine eboot exactly as today.
- The choice takes effect at the next start (like Anti-aliasing): Aurora makes one device per run.
- Default `gfx_engine=r2vk` (the owner made r2vk the PS5 default on 2026-12-02).

## Review Focus

1. A Dawn-only call or chained struct reaching r2vk (Aurora is compiled with `WEBGPU_DAWN`): r2vk must ignore unknown
   sTypes and the dispatcher must have an answer for every Dawn-only function: no abort, no `unimplemented`.
2. settings.ini with an unknown `gfx_engine` value, or r2vk failing to make its device: the game starts on Dawn and the
   log says why.
3. A call made before the engine is chosen (static initialisers): the dispatcher defaults to Dawn, never a null table.
4. Eboot size and start time: both engines linked; the log reports the size, the start-to-title time must not grow by
   more than 1 s.
5. The M2/M3 rows: hidden when the running engine is Dawn, shown with r2vk, whatever the row says for the next start.

---

### Task 1: r2vk links beside Dawn (renamed exports)

**Files:**
- Modify: `ps5/r2vk/tools/gen-stubs.py` (also writes `rename.gen.h`: `#define wgpuX r2vk_wgpuX` per api.txt name)
- Modify: `ps5/r2vk/CMakeLists.txt` (with `R2_PS5_ENGINE=both`: `-include rename.gen.h` on r2vk's sources)
- Modify: `CMakeLists.txt` (accept `both`)
- Test: `ps5/r2vk/tests/check-exports.sh` (nm over `libr2vk.a`: no defined `wgpu*` symbol; every api.txt name defined as `r2vk_wgpu*`)

- [ ] **Step 1:** Write `check-exports.sh`; run it on today's `libr2vk.a`. Expected: FAIL (`wgpuQueueSubmit` defined).
- [ ] **Step 2:** Generator + CMake change; configure `~/ps5-both` with `R2_PS5_ENGINE=both`, build `r2vk`.
- [ ] **Step 3:** Run `check-exports.sh`. Expected: PASS.
- [ ] **Step 4:** Rebuild `r2vk_probe` with `R2_PS5_ENGINE=vulkan` (unrenamed) and run it on the console. Expected: the
  Task 6 lines as before (nothing changed for the single-engine build). Then host tests; commit.

### Task 2: the dispatcher

**Interfaces:**
- Produces: `extern "C" void r2dispatchSelect(int engine)` (0 Dawn, 1 r2vk; called once, before the first wgpu call),
  `extern "C" int r2dispatchEngine()`.

**Files:**
- Create: `ps5/r2vk/tools/gen-dispatch.py` → `dispatch.gen.cpp` (each `r2dispatch_wgpuX(args)` calls
  `g_engine ? r2vk_wgpuX(args) : wgpuX(args)`; signatures from Dawn's `webgpu.h`, as gen-stubs.py reads them) and
  `dispatch_rename.gen.h` (`#define wgpuX r2dispatch_wgpuX`)
- Modify: `cmake` for the PS5 `both` build: `-include dispatch_rename.gen.h` on aurora_core, aurora_gx, imgui_backends
  and the port's sources that call wgpu (a list in `ps5/CMakeLists.txt`)
- Measure: the Dawn-only functions Aurora calls with `WEBGPU_DAWN` on (`nm -u` of aurora's objects minus api.txt);
  each one gets an r2vk answer (a no-op with a log line once, or the implementation) — recorded in the ledger.
- Modify: r2vk entry points that walk `nextInChain`: unknown sTypes skipped (they are today: check every walk).
- Test: `ps5/r2vk/tests/test_dispatch.cpp` (host: a fake Dawn and a fake r2vk function; select 0 → Dawn's called,
  select 1 → r2vk's; before select → Dawn's)

- [ ] **Step 1:** Write `test_dispatch.cpp`; run. Expected: FAIL (no dispatcher).
- [ ] **Step 2:** Generators, CMake, the Dawn-only answers.
- [ ] **Step 3:** Host test passes; `both` build links (`mgs_snakes`), eboot size in the ledger.
- [ ] **Step 4:** Console, engine forced by `R2_GFX_ENGINE=r2vk` / `dawn` in the title's environment file (temporary):
  title + Dock on each. Expected: log `gpu engine: Dawn` / `gpu engine: r2vk`, no `unimplemented`. Host tests; commit.

### Task 3: the Display row and settings.ini

**Files:**
- Modify: `src/runtime/settings.h/.cpp` (`gfxEngine`: 0 Dawn, 1 r2vk; key `gfx_engine=dawn|r2vk`, `#ifdef __PROSPERO__`)
- Modify: `src/runtime/gfx/menu.cpp` (`pageDisplay`, under SCREEN: "Graphics engine" Dawn / Vulkan (r2vk), "TAKES
  EFFECT AT THE NEXT START" as the Anti-aliasing row; PS5 and `both` builds only)
- Modify: the PS5 start (`ps5/` platform start, before Aurora's init): read the setting, `r2dispatchSelect`; if r2vk's
  device fails, log it and select Dawn (Review Focus 2)
- Test: the settings round trip in the existing settings tests if there are any; else a host check in
  `ps5/r2vk/tests/` of the parse function's three cases (dawn, r2vk, unknown → dawn)

- [ ] **Step 1:** Failing test of the parse; Step 2: implement; Step 3: build, deploy; console: switch the row, restart,
  the log names the other engine; switch back. Then host tests; commit.

### Task 4: both engines by default, checks

- [ ] **Step 1:** `R2_PS5_ENGINE` default → `both` (`gfx_engine` default `r2vk`).
- [ ] **Step 2:** Console: start-to-title time on Dawn in the `both` eboot vs the Dawn-only eboot (Review Focus 4);
  Dock 60 s on each engine: fps equal to the single-engine builds (±1%).
- [ ] **Step 3:** Port notes section "Choosing the engine"; handoff; commit `PS5: both engines in one eboot, chosen in
  Display`.
