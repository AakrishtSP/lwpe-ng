# Renderer roadmap: pass planning, pass fusion, memory and video

This is a working roadmap for the renderer work discussed after the uncapped
benchmark (see [`benchmarks/README.md`](../benchmarks/README.md)). It does not
require Vulkan; GL 4.3 compute is an optional accelerator with a GL 3.3 fallback,
and a Vulkan backend is a separate later decision that can reuse the same
resource/pass model.

## Reference: what `WallpaperEngineLover/linux-wallpaperengine-kde` adds

That repository is an independent, much larger fork of upstream
`Almamu/linux-wallpaperengine` (not of this fork). Its goal is pixel/behaviour
parity with Wallpaper Engine 2.8; it has ~183k LOC under
`src/WallpaperEngine` (plus a Qt editor, V8 scripting via `libnode`, HarfBuzz
text, OpenAL-compatible audio, CEF 156, KDE/Plasma integration, HDR, transitions,
hotswap and 424 unit tests). Its relevant renderer tooling is:

- **Per-pass shader reuse and disk cache**: `ShaderCache` (translations, compiled
  GL programs, ~256 MB pruning) plus shared translated shaders/programs keyed by
  source digest; shader source can be released after link. No `--no-shader-cache`
  equivalent exists in this fork.
- **Pooled layer buffers**: most layers without effects/dependencies use shared
  FBOs named `sb.<w>.<h>.<flags>.<index>` (`CImage::usesPooledBuffer` /
  `assignLayerBuffers`), while named `_rt_imageLayerComposite_<id>_a/_b` buffers
  stay private. Effect A/B targets can also swap contents
  (`CFBO::swapContents`).
- **`--effect-bounds`**: pre-scans the opacity mask into 32-texel tiles and draws
  known mask-preserving effect passes (`shake`, `waterwaves`, `foliage sway`,
  `shimmer`, periodic waterwaves, `iris`) only over the occupied regions;
  requires GL 4.3 or `ARB_copy_image`. Huge saving on big layers with small
  masks.
- **Resolution/quality switches**: `--render-scale` (Wayland viewporter),
  `--resolution full|half|quarter`, `--reflections on|off`, `--ssaa`,
  `--post-processing`, plus gravity/hdr options — all a form of workload
  reduction, not shader fusion.
- **Web frames over dmabuf** (`--web-frames dmabuf/shm/auto`, browser in a
  disposable process) instead of a CPU readback/upload per frame.
- **Robustness/observability**: headless OpenGL driver, `DrawStats` counters,
  render regression scripts, `LWE_SANITIZE` (ASan/UBSan/TSan), `runtime_analysis.py`
  (valgrind/heaptrack/helgrind/callgrind + fuzz targets), parser/resource limits
  and a security policy.

**What it does not do:** it still renders effects as independent GL passes. It
has no render graph, transient-resource aliasing, pass fusion (tint/scroll/pulse
folded into a sampling shader), compute-shader effect chains, or a Vulkan
backend. It is also a different stack (V8 vs QuickJS, other CEF/driver
integration, extra dependencies), so it should not be merged wholesale here.

### What to borrow / not borrow

| From that fork | Decision here |
|---|---|
| Shader translation/program cache + shared `CPass` programs | **Borrow concept early** (phase 1); implement in our compact `Shader`/`CPass` model |
| Pooled layer FBOs and effect A/B swap | **Borrow** (phase 1/2) with explicit lifetime/usage tracking |
| `--effect-bounds` mask culling | **Borrow** (phase 1) behind a flag, validate with golden screenshots |
| `--render-scale`, resolution/reflections switches | **Consider** as optional quality settings, not core plan |
| dmabuf web frames / separate browser process | Out of scope for this roadmap (web wallpapers are a separate subsystem here) |
| Sanitizer/analysis tooling, headless driver, golden render tests | **Borrow the approach** in phase 0 |
| V8, HarfBuzz, OpenAL, KDE/HDR/editor/transitions/300-scene compatibility stack | **Do not import**; separate roadmap and large dependency/parity effort |

No mandatory new runtime dependency is needed for items 1–7. GPL-3.0 code can
be reused with attribution, but this roadmap assumes clean reimplementation of
the ideas in our own renderer.

## Measuring success

Use the uncapped benchmark setup already in `benchmarks/README.md` (headless
2560x1600 @ 2000 Hz, DRI/PRIME verification, timestamp hook, RSS/VRAM sampling)
as the acceptance harness:

- Per scene, record **max 1 s / mean / 1% low** FPS, engine GPU ms, CPU %,
  GPU busy %, RSS, VRAM, pass count, draw calls, shader program count, FBO
  allocations and aliases.
- Golden screenshots per scene/property preset; compare pixels (exact for
  structure/UI, tolerance for floating-point reorderings where unavoidable).
- Targets (not guarantees): godray scenes `3114170890` and `3659877246` gain
  20–35% iGPU mean; `3636445841`, `3533908186`, `3521337568` cut GPU frame time
  by 25–50%; `3233738686` gain 20–40%; `3470764447` cut CPU/decode cost without
  losing zero-copy; scene-switch RSS/VRAM drops immediately; no regression on
  the 7 already-fast scenes.

## Phase 0 — instrumentation and safety net (1–2 days)

- Add a `--render-debug stats` (or extend `--render-debug`) output behind a
  compile/runtime flag: per frame pass records, unique shader/program count,
  FBO allocations/reuses, draw calls, full-screen pixels shaded, and per-timing
  zones. Capture the baseline before changing anything.
- Add golden screenshot tests for the 13 benchmark scenes plus one property
  mutation and one live scene switch; store reference images externally or in
  a test fixture directory, with a tolerance-aware comparator.
- Build an ASan/UBSan configuration (`-fsanitize=address,undefined`, optional
  `-DLWE_SANITIZE` equivalent) and a fuzzer target for `scene.pkg`/texture/JSON
  parsers; run it once on the scene corpus. Add a sanitizer smoke test to CI.
- Split benchmark results per change so wins are attributable.

## Phase 1 — low-risk wins, borrow the good ideas (1–2 weeks)

These deliver measurable gains without a full graph rewrite:

1. **Shader/program cache and sharing (`CPass`, `Shader`, `GLSLContext`)**
   - Share translated GLSL and linked GL program objects by full source digest
     across `CPass` instances (today every pass compiles its own program).
   - Add an on-disk shader translation/program cache under
     `$XDG_CACHE_HOME/lwpe-ng/shaders` using atomic writes, checksum keys,
     versioning and pruning (cap ~128–256 MB); GL program binaries via
     `glGetProgramBinary` where supported, fall back to linking.
   - Release vertex/fragment source strings and glslang/SPIRV-Cross temporaries
     after link; keep only debug/source comments when `--render-debug` asks.
   - Add `--no-shader-cache` and clear stale entries on driver/version changes.
2. **FBO pooling / layer buffer reuse (`FBOProvider`, `CFBO`, `CImage`, `CScene`)**
   - Reuse pooled layer buffers by `(width, height, format, flags, index)` for
     layers proven not referenced by other layers/particles/fog/dependencies,
     matching the reference fork's `sb.*` rule using our own lifetime check.
   - Return buffers to a pool on layer release and scene switch; clear/reuse
     safely (GL has no explicit barriers but read-after-write ordering is
     implicit per command stream; do not alias two live reads).
   - Start with per-scene pools; later extend to transient aliasing by lifetime
     (phase 2) rather than only name matching.
3. **`--effect-bounds` mask culling (`CImage`, `CPass`, new `EffectBounds`)**
   - Pre-scan opacity masks at setup/property change into tiles; for a small
     allow-list of statistically mask-preserving built-in shaders, draw only
     occupied tiles/scissor regions (fallback to full quad for custom shaders,
     puppet meshes, passthrough children, GL < 4.3 / no `ARB_copy_image`).
   - Must handle animated masks (rescan per frame or dirty-region update) and
     live property changes; validate pixel-identical output on the golden corpus.
4. **Scene texture/shader lifetime and format reductions (`CImage`, `CTexture`,
   `TextureCache`, `CFBO`)**
   - On scene switch release uncached textures/video players/shaders/FBOs
     immediately (keep only the bounded shared asset cache).
   - Map FBO formats to the narrowest: `R8`/`RG8`/`RGBA8`/`RGBA16F` as authored;
     avoid unconditional RGBA8 for masks/mono targets; allocate mip levels only
     when sampled/animated.
   - Cap decoded image cache and track RSS/VRAM; expose stats in debug output.
5. **Godray fast path (`CImage::isGodraysEffect`, `CPass`, `{311,365}`)**
   - Keep `--disable-godrays`; add an optimized implementation path that merges
     each godray group's 4–5 passes into fewer lower-res passes / shared buffers
     and shares intermediate half-res targets across repeated groups where the
     result is identical. Validate against current screenshots at tolerance;
     keep old path under a hidden debug switch.
6. **Cheap quality knobs (optional, mirror reference fork):**
   `--render-scale` for Wayland viewporter and `--reflections off` to skip the
   scene copy/mip chain when reflection materials are unused. Useful for low-end
   outputs without changing default behaviour.

Acceptance for phase 1: measurable reduction in shader compile time/program count,
FBO count and scene-switch RSS/VRAM; 20%+ iGPU gain on `3114170890`/`3659877246`
from godray fast path/mask culling; pixel corpus within tolerance; no change on
fast scenes.

## Phase 2 — pass planner + simple pass fusion (2–4 weeks)

### 2a. Per-scene pass plan (`CImage`, `CScene`, `CPass`, `FBOProvider`, new `RenderPlan`)

- At scene setup and on property/effect visibility changes, compile each layer's
  effect chain into an explicit plan:
  - ordered pass nodes (`shader`, `target`, input bindings, framebuffer format/size,
    blend/depth/cull state);
  - transient vs persistent targets (which `_rt_*`/composite buffers are read by
    other layers, scripts, particles, references, post-processing);
  - read/write dependency edges and hazards (feedback loops, aliasing rules);
  - buffer assignment with ping-pong parity (`_a`/`_b`) and swap operations.
- Re-evaluate only affected layers on property/script changes; leave static plans
  unchanged between frames.
- Execute the plan with explicit GL ordering and, later, a backend-neutral
  command interface if a Vulkan backend is still desired. In GL, avoid redundant
  `glBindFramebuffer`/state calls by caching pipeline state per pass; add
  `glTextureBarrier`/memory barriers only where GL requires (feedback/loop).
- Alias transient `_rt_*` targets by (format,size,lifetime) using liveness from
  the plan; never alias a target still read by another node or deferred pass.

### 2b. Fuse trivial per-layer effects (`CImage`, `Shader`, `CPass`, new
shader-chain builder)

- Target effects that are a simple UV/transform or color operation and currently
  cost a whole full-screen pass per layer: `scroll`, `tint`, `opacity`, `pulse`,
  `shake` (vertex UV displacement + bounds), and `foliagesway` where it maps to a
  vertex/texture lookup. Implement as a generated wrapper shader that samples the
  layer texture with the combined transform/color, merging the effect's constants
  into uniforms (preserving live updates).
- Guard with strict eligibility rules: only exact built-in shader hashes,
  known material/constant semantics, no custom Workshop shaders, no feedback
  reads or non-trivial blend/compose changes; fall back to individual passes
  otherwise. Never fuse across a target that other layers read unless the plan
  proves equivalence.
- Validate against golden images (exact/tolerance) and retain a debug switch to
  disable fusion for A/B comparisons.
- Highest raw opportunity: `3636445841` (386 passes, 88 tint + 36 pulse + 32
  scroll), `3233738686` (36 foliage sway + pulse/shake), `3533908186` (20
  foliage sway + 16 shake).

Acceptance: `3636445841`/`3233738686`/`3533908186` show large pass-count drops
and 25–50% GPU/CPU time improvement; `--render-debug stats` proves fewer passes;
no visual regressions in the scene corpus.

## Phase 3 — collapse blur/glow/contrast chains + compute (4–8 weeks)

- **Chain collapse (GL 3.3 fallback + GL 4.3 compute path):**
  - `localcontrast` (`3636445841`: 56 gaussian + 56 downsample/combine passes):
    replace with a single downsampled blur/contrast compute or combined
    separable pass with shared intermediate targets instead of per-object chains.
  - `shine` (64 passes in `3533908186`), `waterwaves` (24), godrays (20–40),
    bloom/reflection chains: use half/quarter resolution throughout, merge
    cast/blur/combine stages, reuse shared scratch targets, avoid redundant
    composites.
  - Share chains across consecutive layers/objects only when their inputs and
    parameters are identical or can be atlased/batched without changing output;
    start with per-layer chain collapse, then profile sharing opportunities.
- **Compute path (`GL 4.3 / GL_ARB_compute_shader`; fallback to GL 3.3):**
  - blurs/local contrast/godrays via compute dispatches with shared memory and
    fewer taps; texture load/store or image2D; explicit `glMemoryBarrier` between
    chains.
  - particle update/reduction and audio spectrum bars only if profiling shows
    they are hot (currently scene/effect fragment work dominates); keep CPU
    fallback.
  - A later Vulkan backend can reuse the same pass/graph declarations; do not
    block phases 0–3 on Vulkan.
- **Dynamic effects/live updates:** dirty-chain rebuild on property changes;
  cache compiled chains; ensure script-driven effects still update per frame via
  uniforms rather than structural rebuilds.

Acceptance: GPU frame time on `3521337568`, `3533908186`, `3636445841`,
`3114170890`, `3659877246` reduced substantially; fast scenes unchanged; no
precision artifacts beyond tolerance.

## Phase 4 — video and async I/O (`GLPlayer`, `CTexture`, `CImage`, `WaylandOpenGLDriver`)

- Keep AMD VAAPI zero-copy and NVIDIA NVDEC zero-copy paths intact (benchmark
  `3470764447`); verify after every change.
- Evaluate reduced-resolution decode for scenes whose layer screen footprint is
  below the video's native resolution (e.g., 4K video textures displayed in a
  small/medium layer), exposed as an explicit quality option or automatically
  only when provably equivalent overhead; compare decode/upload/GPU savings.
- Move video frame setup/update work off the main render path where libmpv/GL
  permits (shared GL context or pre-upload staging); avoid CPU download/upload in
  copy modes; keep explicit sync/fence handling.
- Async shader compilation worker pool (build on phase 1 cache): compile chains
  in background on scene load, show last frame/placeholder while ready; avoid
  blocking startup for cold scenes.
- Web wallpapers if in scope later: dmabuf frame transfer/separate process from
  the reference fork instead of CPU BGRA upload per frame.

Acceptance: `3470764447` CPU per frame/mean FPS improved; zero-copy decoders still
selected; no video screenshot/first-frame regression; no dGPU wake on iGPU runs.

## Phase 5 — optional Vulkan backend (decision after phases 1–3)

Only worth doing if:
- the pass/resource model is already backend-neutral, and
- GL driver CPU overhead remains a measured bottleneck after shader cache,
  pooling/fusion/chain collapse.

If pursued, implement Vulkan behind the same `RenderPlan`/resource interfaces:
existing SPIR-V output skips SPIRV-Cross; add descriptor/push-constant layouts,
pipeline cache, explicit barriers/aliasing, Wayland swapchain with explicit sync,
fallbacks for X11/GL. Keep GL backend as default until parity/perf is proven.

## Profile result (2026-12-31)

Task 6 was run on the heaviest scene, `3636445841` (67.6 fps iGPU, 12.9 ms engine GPU/frame), using
`--render-debug pass-log` with per-pass `GL_TIME_ELAPSED` queries. Over the sampled frames:

- `effects/tint`: 4.38 ms/frame (34%)
- `genericimage4`: 3.45 ms/frame (27%)
- `effects/scroll`: 1.40 ms/frame (11%)
- `effects/pulse`: 1.22 ms/frame (9.5%)
- `effects/localcontrast` (combine + gaussian): 1.06 ms/frame (8.3%)
- `effects/waterwaves`: 0.57 ms/frame (4.4%)
- `effects/godrays_*`: 0.31 ms/frame (2.4%)

Conclusion: the next optimization target is **phase 2 pass fusion** (`tint`, `scroll`,
`pulse`, then `genericimage4` sampling) rather than pooled layer buffers. Phase 3
chain collapse still matters, but godrays are not the 363 bottleneck despite their
earlier benchmark impact on 311/365. Pooled layer buffers are therefore deferred to
a memory-focused pass, not the performance-critical path.

## Idle / lock pause

Task 7 is documented in `README.md` under "Pausing from other programs" using
`hypridle` `lock_cmd`/`unlock_cmd`/`before_sleep_cmd`/`after_sleep_cmd` and a
300-second idle listener that send `SIGUSR1`/`SIGUSR2`.

## Measured results (2026-12-31)

- **Task 2, EffectBounds (`3233738686`, 3 runs each):** mean FPS 111.89 -> 108.27 (-3.23%), engine GPU 7.277 -> 7.567 ms/frame (+3.99%), 1% low 82.70 -> 80.57. The integration is visually near-exact (max 2/255, 0 pixels > 2 at `--playback-rate 0`), but on this scene the scissor + `glCopyImageSubData` overhead slightly exceeds the saved fill. Keep `--effect-bounds` **opt-in** and reassess only for scenes/layers with much sparser masks.
- **Task 1, EffectBounds count and timing (`3521337568`, 3 runs each):** only **1 of 62 passes** is bounded (`effects/waterwaves`, 38 rects), 0 empty-mask skips, 29 full-fallback, 32 not routed through `renderBounded`. Off: mean 46.78 FPS, 18.56 ms/frame, 1% low 34.40. On: 44.61 FPS, 19.41 ms/frame, 1% low 34.28 (-4.6% FPS, +0.85 ms GPU). The single bounded pass cannot repay the scissor + `glCopyImageSubData` overhead. Keep `--effect-bounds` **opt-in**; `--render-debug pass-log` now logs each pass' outcome and fallback reason.
- **Task 2, profile `3521337568` (heaviest iGPU scene, 98 complete frames):** 60.8 passes/frame, 17.37 ms/frame GPU, 174.4M draw-target pixels/frame. Top shaders: `genericimage2` 2.30 ms (6.0 passes/frame), `workshop/2079971872/effects/blend` 1.80 ms (4x 1600x1600), `genericimage4` 1.66 ms, `scroll` 1.40 ms, `waterwaves` 1.14 ms, `genericimage3` 1.03 ms, `shine_cast` 1.03 ms, `transform` 0.92 ms, `filmgrain` 0.68 ms, `spin` 0.56 ms. `tint` is only ~1.1 passes/frame here, so a tint-only fix will not generalize; the real cost is large base-image passes and repeated workshop effect chains (`blend` x4, `scroll` x3, `spin`, `transform`, `fisheye`) on 1600x1600/2560x1280 targets.
- **Task 3, `effects/tint` analysis and rule (`3636445841`):** tint runs 22 passes/frame (7 full 2560x1600 composites + 15 layer-sized, ~59.8M px/frame); its fragment shader is cheap, so the 4.38 ms/frame is fill-rate/bandwidth. Added built-in `effects/tint` to EffectBounds (mask slot 1, `Reach::None`) with a blend-mode guard that rejects `BLENDMODE` 0/5/10, where a zero mask is not a no-op (alpha forced to 1, min, max). Visual check at `--playback-rate 0` on `3636445841`: max diff 0, mean 0, PASS; 4 tint passes/frame are bounded. End-to-end `--effect-bounds` off vs on (3 runs each): engine GPU mean 13.04 vs 13.03 ms/frame (median 12.81 vs 13.10), mean FPS 66.46 vs 67.94 (median 68.72 vs 67.11) — no consistent gain, because the full-target `glCopyImageSubData` costs about as much as the skipped fill. Keep `--effect-bounds` **opt-in**; reducing this scene's tint/scroll/pulse cost needs phase 2 pass fusion, not mask bounding.
- **Task 5, shader cache (`3636445841`):** cold 2.32 s vs warm 2.22 s wall time; `--no-shader-cache` 2.47 s vs cached 2.42 s. The cache helps, but modestly; Mesa/scene loading dominate.
- **Task 6, pass profile (`3636445841`):** `effects/tint` 4.38 ms (34%), `genericimage4` 3.45 ms (27%), `scroll` 1.40 ms (11%), `pulse` 1.22 ms (9.5%), `localcontrast` 1.06 ms (8.3%), `waterwaves` 0.57 ms (4.4%), godrays 0.31 ms (2.4%). Next optimization is phase 2 pass fusion (tint/scroll/pulse, then genericimage4 sampling), not pooled layer buffers or godrays.

## Cross-cutting risks

- **Workshop shader compatibility:** custom shaders/properties animate constants
  and depend on exact effect ordering; eligibility gates + pixel corpus are
  mandatory. Never fuse/change a custom shader.
- **GL state leaks/threading:** existing code relies on GL context current on the
  render thread; compute/async work must use shared-context synchronization
  carefully (test with ASan/TSan and real scenes).
- **Mask/region optimization correctness:** animated masks and script-driven
  opacity must invalidate cached tile maps; add per-frame dirty tests.
- **Memory/VRAM:** pooling/aliasing must track external references (scripts,
  particles, post-processing, reflection copies) — start conservative, add
  assertions/stats for double-use.
- **Scope:** do not mix this roadmap with a Rust/Zig rewrite or CEF/mpv changes;
  measure each phase independently against the benchmark harness.
