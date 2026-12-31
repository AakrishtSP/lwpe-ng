# Renderer roadmap

Working roadmap for lwpe-ng renderer work after the uncapped benchmark (see
[`benchmarks/README.md`](../benchmarks/README.md)). The KDE fork
(`WallpaperEngineLover/linux-wallpaperengine-kde`, v0.9.13) is the reference;
it still renders effects as independent GL passes and has no pass fusion or
render graph. Work is measured with the headless 2560x1600 @ 2000 Hz iGPU
harness, 3 runs per configuration with medians and spreads.

## Status

| Item | State | Evidence |
|---|---|---|
| Pass GPU timing and pass-log | done | `GL_TIME_ELAPSED` per-pass timings under `--render-debug pass-log`; pass-profile data below. |
| Shared shaders/programs and on-disk shader cache | done | Implemented with `--no-shader-cache`; startup single-sample cold 2.32 s vs warm 2.22 s (`--no-shader-cache` 2.47 s vs cached 2.42 s); **no clear gain measured**. |
| Sanitizer option and CI workflow | done | `LWE_SANITIZE` CMake option and `.github/workflows/sanitizers.yml`; ASan/UBSan unit-test build passes. Real-scene sanitizer run remains deferred. |
| Patched glslang/SPIRV-Cross packages | done | Replaced the Almamu forks with our thin patch set on upstream `vulkan-sdk-1.4.370.0` (`patches/`). AUR packages `glslang-lwpe` / `spirv-cross-lwpe` provide the static libs; CMake uses them when installed and otherwise fetches upstream + patches. Details under [Stock compiler test](#stock-compiler-test). |
| EffectBounds diagnostics | done | `--render-debug pass-log` logs bounded rects and full-fallback reason for every pass. |
| EffectBounds (`--effect-bounds`) | rejected | Only 1 pass/frame bounded on `3521337568`; 4 tint + 2 waterwaves passes/frame on `3636445841` with the trialed tint rule. Off/on is slower or neutral on `3233738686`, `3521337568` and `3636445841`, and the KDE fork shows no gain either. The KDE fork's "large saving on big layers with small masks" claim was **not reproduced**. Kept opt-in only; removal recommended (awaiting approval). |
| Tint EffectBounds rule | rejected | Added in `1c59572` (mask slot 1, safe mix-mode guard excluding `BLENDMODE` 0/5/10), visual diff max 0 on `3636445841`, but no end-to-end gain; reverted in `41538a4`. |
| Bounded-pass copy-sync fix | done | Restored KDE parity in `b9bfeef`: skip the full `input -> written` copy when both FBOs already hold the same picture and copy drawn regions back `written -> input`; unit tested. Re-measured: still slightly slower with `--effect-bounds`. |
| Golden pixel bound check | done | `tools/check_effect_bounds.py` renders off/on at `--playback-rate 0`, compares pixels with tolerance, and now fails if zero passes were bounded. |
| Idle / lock pause | done | Documented in `README.md` with `hypridle` commands sending `SIGUSR1`/`SIGUSR2`. |
| Built-in effect pass fusion | done | Implemented (`fd2e3cf`, verified digests incl. scene.pkg variants, `--no-effect-fusion` switch, final screen pass excluded). Fuses 8 internal chains on `3636445841`, removing 14 passes/frame. 3-run medians: GPU **12.72 -> 8.71 ms (-31.5%)**, FPS **68.92 -> 98.64 (+43.1%)**, 1% low **52.48 -> 74.55**; spreads do not overlap. Pixels: time 0 max 0; fixed times 1.7/2.9/4.3/5.6 s max 2/6/3/3 (8-bit intermediate quantization, >2 fraction <=0.0052%). |
| Pooled layer buffers | deferred | Profile shows fill-rate/effect passes and base-image sampling dominate; no measured FBO-allocation payoff. Revisit as a memory/RSS pass, not the next performance step. |
| Godray fast path | done | Measured godrays: `3114170890` 10 passes / 4.17 ms/frame, `3659877246` 5 passes / 1.45 ms/frame; disabling godrays saves 27.7% / 14.2% GPU. `f3fe3e5` skips built-in godray groups with static `rayintensity <= 0.02` (guarded by exact digests, local binds/targets, `BLENDMODE=9`, `COPYBG=0`) behind `--no-godray-fast-path`. On `3114170890`: fixed-time pixels max 0 (5 times), 5 passes/frame removed; 3-run medians GPU **9.73 -> 8.67 ms (-10.9%)**, FPS **87.10 -> 96.58 (+10.9%)**, 1% low **67.09 -> 71.16**. `3659877246`/`3636445841` unchanged (pixels max 0). |
| Blur/glow/contrast chain collapse | rejected | Cross-resolution collapse of `localcontrast` (1/4-res blur + full-res combine) or `shine` (1/2-res ray/blur + full-res combine) multiplies blur taps at full resolution (13x at 4x or 2x pixels), so it would be slower; KDE has no prior art. |
| Static `localcontrast` cache | done | `ce8f0cf`: skips the 4-pass built-in localcontrast chain on static cached layers (objects 645/655/662/669); 16 passes/frame removed after frame 0 (28 -> 12 localcontrast passes), pixel diff max 0. 3-run medians: GPU **8.73 -> 8.32 ms (-4.7%)**, FPS **97.75 -> 102.63 (+5.0%)**, 1% low **74.58 -> 77.80**; `--no-static-effect-cache` restores old path. |
| Video/async I/O and Vulkan | deferred | No new measurement; keep existing zero-copy paths and revisit only if GL CPU overhead remains a proven bottleneck after the above. |

## Measured results

### Pass profile: `3521337568` (heaviest iGPU scene)

98 complete frames, 60.8 passes/frame, **17.37 ms/frame GPU**, 174.4M draw-target
pixels/frame. Top shaders: `genericimage2` 2.30 ms (6.0 passes/frame),
`workshop/2079971872/effects/blend` 1.80 ms (4x 1600x1600), `genericimage4`
1.66 ms, `scroll` 1.40 ms, `waterwaves` 1.14 ms, `genericimage3` 1.03 ms,
`shine_cast` 1.03 ms, `transform` 0.92 ms, `filmgrain` 0.68 ms, `spin` 0.56 ms.
Built-in tint is rare (~1.1 passes/frame); the cost is base-image sampling plus
repeated custom Workshop effect chains, which must not be fused.

### Pass profile: `3636445841`

291 pass records over 3 frames: 97 passes/frame, **13.83 ms/frame GPU**.
Top costs: `effects/tint` 4.38 ms (22 passes/frame; 7 full 2560x1600 composites
and 15 layer-sized, ~59.8M px/frame), `genericimage4` 3.45 ms (14.7 passes),
`effects/scroll` 1.40 ms (8), `effects/pulse` 1.22 ms (9), `localcontrast`
1.32 ms across combine/gaussian/downsample (28), `effects/waterwaves` 0.57 ms
(2), `effects/lwefusedshake_25_0` 0.45 ms, `effects/xray` 0.41 ms, godrays
0.31 ms. Tint is cheap per pixel; its cost is fill-rate/bandwidth.

### EffectBounds eligibility and pass breakdown

- **`3521337568`** (54 logged frames): **1 bounded pass/frame**
  (`effects/waterwaves`, 38 rects, 2111x817). Rest per frame: 11 base/first
  passes with no ping-pong input (11 `genericimage4`/`genericimage2`), 9 with no
  rule or `MASK=0` (`effects/shake` has no mask; custom/generic shaders lack
  rules), 5 non-main/sub FBO pairs (`flat`, `genericimage3`, `shine_combine`),
  4 explicit-target passes (`shine` downsample/cast/gaussian), and intentional
  bypasses (12 puppet mesh, 11 passthrough, 2.4 particles).
- **`3636445841`** (57 logged frames): **6 bounded passes/frame with the tint
  rule** (4 tint + 2 waterwaves); after reverting tint, 2/frame. Rest per frame:
  23 no rule or `MASK=0` (14 no rule: pulse/scroll/xray/lwefusedshake; 9 tint
  with no mask), 25 non-main/sub FBO pairs (tint, localcontrast combine, pulse,
  scroll, godrays combine, genericimage3), 25 explicit-target passes
  (localcontrast/godrays), 12.1 base `genericimage4` passes with no input, 2
  dense-mask full-rect tint passes, 2.7 particle bypasses.
- **Verdict:** no digest mismatch, missing-rule bug or mask-loading bug was
  found; bounded rules match at runtime (waterwaves, tint trial). The no-gain
  cause is an **inherent eligibility limit shared with KDE** (few eligible
  passes, most without a mask/rule/ping-pong pair) plus the missing copy-sync
  optimization, which was a real port deviation but fixing it did not produce a
  gain beyond noise. The KDE original also bounds only waterwaves on these
  scenes and shows no gain.

### EffectBounds before/after timing (iGPU, 3 runs each, medians)

| Configuration | `3521337568` off | `3521337568` on | `3636445841` off | `3636445841` on |
|---|---:|---:|---:|---:|
| lwpe-ng, before copy-sync (tint trial) | - | - | 12.81 ms / 68.72 FPS | 13.10 ms / 67.11 FPS |
| lwpe-ng, after copy-sync (tint trial) | 16.75 ms / 53.25 FPS | 17.16 ms / 51.75 FPS | 12.67 ms / 70.30 FPS | 12.88 ms / 69.44 FPS |
| KDE fork `03e80ae` | 25.36 ms / 35.38 FPS | 25.93 ms / 34.66 FPS | 56.56 ms / 16.77 FPS | 56.53 ms / 16.81 FPS |

Spreads (min..max, GPU ms): lwpe-ng `352` off 16.72..16.75, on 17.08..17.21;
`363` off 12.64..12.72, on 12.87..12.99. KDE `352` off 25.20..25.54, on
25.87..25.97; `363` off 56.12..56.96, on 55.93..56.99. Copy-sync narrowed the
`363` on-minus-off gap from 0.29 ms to 0.21 ms, still slower, and `352` remains
~0.41 ms slower ON. Earlier `3233738686` (3 runs): mean FPS 111.89 -> 108.27,
GPU 7.277 -> 7.567 ms/frame, 1% low 82.70 -> 80.57; pixel diff max 2, 0 pixels
>2. `3636445841` with the tint rule: pixel diff max 0, bounded=6, PASS.
Caption: KDE was compared only against its own off/on baseline, not against
lwpe-ng absolute numbers.

### GL verification and CPU check

Apitrace `--api egl` traces on both scenes (2 frames each) show scissors are set
only in ON runs: `glScissor` calls 1 -> 77 (`352`) and 1 -> 215 (`363`),
`GL_SCISSOR_TEST` enables 0 -> 2 and 0 -> 12. Pixel-drawn profiling was
unavailable (`--ppd` reports 0 pixels on this Mesa/EGL setup), and
`glCopyImageSubData` is invisible to apitrace because GLEW calls it through a
resolved function pointer; copy GPU time therefore could not be read from the
trace. RenderDoc was skipped because pixels and GL state were correct.
`perf` showed no steady-state render-loop hot spot (samples dominated by
startup/regex and screenshot encoding; Gallium share rose ~2.4 points); the
CPU% rise on ON runs is consistent with more split draw calls/scissor state.

### Shader cache and sanitizers

Shader cache: cold vs warm single sample 2.32 s vs 2.22 s; `--no-shader-cache`
2.47 s vs cached 2.42 s — **no clear gain measured** (Mesa/scene loading
dominates). Sanitizers: ASan/UBSan unit tests pass; a real-scene sanitizer
run was not done.

### Stock compiler test

Tested stock Arch `glslang`/`spirv-cross` 1.4.370 against all 13 scene
corpus with `--no-shader-cache` (the earlier "11/13 pass" result was masked
by the on-disk shader cache from the fork build). All 13 scenes fail when
compiled cold; the cached scenes only appeared to pass because the fork
build had already populated the cache. With `applyLinkedVaryingCompatibility`
disabled the link-stage `vec4 v_TexCoord` vs `vec2 v_TexCoord` mismatch
disappears on 9/13 scenes, but 4/13 still fail on loose HLSL-style GLSL:
scalar `max(vec2, float)`, `vec4` to `vec2` varying assignment, `vec4`
passed to a `vec2` parameter/assigned to `float`, and the reverse
`vec2`/`vec4` varying link mismatch. Stock packages are not a drop-in
replacement; lwpe-ng now carries the needed varying promotion and implicit
casts as a thin patch set on upstream `vulkan-sdk-1.4.370.0` (`patches/`),
provided by the `glslang-lwpe` / `spirv-cross-lwpe`
AUR packages or fetched and patched by CMake. These patches are not
upstreamable to Khronos as-is because the source shaders are non-standard
GLSL, and issue trackers on the Almamu forks are disabled.

### Fusion ceiling on `3636445841` (throwaway skip build)

Normal binary vs throwaway build skipping exact `effects/tint`, `effects/scroll`
and `effects/pulse` passes, 3 runs each on iGPU, medians (spread): engine GPU
**12.70 ms (12.66..12.72) -> 5.36 ms (5.35..5.39), -57.8%**; mean FPS **69.62
(69.49..70.47) -> 158.96 (157.70..159.29), +128.3%**; 1% low 59.42 -> 110.52.
Spreads do not overlap. The >=15% gate passed -> **GO for fusion**, but this is
an upper-bound ceiling (skipping removes the passes' visual contribution); the
throwaway build was reverted and not committed.

### Built-in pass fusion (`3636445841`)

Implemented fusion of internal consecutive built-in `tint`/`scroll`/`pulse`
passes into one virtual pass (`--no-effect-fusion` restores the old path;
custom Workshop shaders, dependencies, puppet meshes and final screen passes
stay separate). 8 chains fused per frame (objects 25, 29, 33, 51, 85, 116, 215,
225), removing 14 passes/frame. 3 runs each, medians (spread):
`--no-effect-fusion` GPU **12.72 ms (12.72..12.75)**, FPS **68.92
(68.62..69.07)**, 1% low **52.48 (51.14..58.81)**; fused GPU **8.71 ms
(8.67..8.76)**, FPS **98.64 (97.52..99.10)**, 1% low **74.55 (74.08..75.35)**
— GPU -31.5%, FPS +43.1%. Fixed-time screenshots: time 0 max diff 0; fixed
1.7/2.9/4.3/5.6 s max 2/6/3/3 levels (intermediate 8-bit quantization, >2
pixels <=0.0052%), within tolerance. The fused shader clamps after each stage
to match intermediate RGBA8 FBOs.

### Static localcontrast cache (`3636445841`)

Objects 645/655/662/669 render the same static `localcontrast` result every
frame after the base pass cache starts skipping their static base pass.
`ce8f0cf` caches those four wipes when the built-in 4-pass digest chain,
effect-local binds, static constants and safe destinations all match;
`--no-static-effect-cache` disables it. Fixed-time pixels (1.7 s, 2.9 s) are
max diff 0. 3 runs each, medians (spread): `--no-static-effect-cache` GPU
**8.73 ms (8.70..8.76)**, FPS **97.75 (97.51..98.16)**, 1% low **74.58
(74.02..75.30)**; cached GPU **8.32 ms (8.30..8.34)**, FPS **102.63
(101.97..103.00)**, 1% low **77.80 (75.23..80.22)** — GPU -4.7%, FPS +5.0%.

### Godray cost and fast path (`3114170890`, `3659877246`)

Pass profile: `3114170890` runs two godray groups on object 16 (10
passes/frame, 4.17 ms/frame: cast 1.79, combine 1.28, gaussian 0.58,
downsample 0.51); `3659877246` runs one group (5 passes, 1.45 ms: cast 0.66,
combine 0.42, gaussian 0.20, downsample 0.17). `--disable-godrays` 3-run
medians: `3114170890` 9.81 -> 7.09 ms GPU (88.22 -> 117.52 FPS), `3659877246`
5.13 -> 4.40 ms (149.25 -> 168.18 FPS). Cross-resolution pass fusion is not
viable (cast is 30/50 half-res taps; combine is full-res). `f3fe3e5` skips
built-in godray groups whose static `rayintensity <= 0.02` after exact shader
digest/bind/target/combo checks. Fixed-time pixel diffs on `3114170890` at
0/1.7/2.9/4.3/5.6 s are max 0; 5 passes/frame removed. 3-run medians
(`--no-godray-fast-path` vs default): GPU **9.73 -> 8.67 ms (-10.9%)**, FPS
**87.10 -> 96.58 (+10.9%)**, 1% low **67.09 -> 71.16**; spreads do not
overlap. `3659877246` and `3636445841` remain pixel-identical (max 0).

## Remaining plan (ordered by measured payoff)

1. **Decide EffectBounds disposition:** recommend removing it (and the opt-in
   flag) because no measured scene or KDE baseline benefits; keep only if a
   future scene shows sparse masks where off/on clears noise. Removal awaits
   user approval.
2. **Re-measure deferred items before starting them:** pooled layer buffers
   (memory/RSS pass), video/async shader compile work, and optional Vulkan
   backend only after GL CPU overhead is proven to dominate (current CPU ~14%,
   GPU-bound).

Cross-cutting risks: custom Workshop shaders can animate constants/order and
must never be fused or bounded; GL state changes need pixel/golden checks
(animated/script masks must invalidate cached tile maps); keep AMD iGPU default
and no dGPU wake.
