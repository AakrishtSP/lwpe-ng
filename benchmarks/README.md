# Benchmarks

Two benchmark sets on the same laptop:

1. [All wallpapers: AMD iGPU vs NVIDIA dGPU (uncapped)](#all-wallpapers-amd-igpu-vs-nvidia-dgpu-uncapped) — current build, all 13 installed Workshop wallpapers, no FPS cap, plus per-scene analysis and `--disable-godrays` results.
2. [Single heavy scene: upstream vs fork (r831)](#single-heavy-scene-upstream-vs-fork-r831) — historical comparison of this fork, its previous revision and upstream on one demanding 4K scene at the 165 Hz eDP-1 output.

## All wallpapers: AMD iGPU vs NVIDIA dGPU (uncapped)

### Test environment

| | |
|---|---|
| Date | 2026-12-31 |
| CPU | AMD Ryzen 7 260 (16 threads) |
| GPU (iGPU) | AMD Radeon 780M (Mesa 26.3.3, radeonsi), `/dev/dri/renderD128` |
| GPU (dGPU) | NVIDIA GeForce RTX 5060 Laptop GPU, 8 GB (driver 620.85.02, proprietary EGL), `/dev/dri/renderD129` |
| Output | Hyprland **headless** virtual output, 2560×1600 @ **2000 Hz** (uncapped; not eDP-1, so the 165 Hz panel does not limit results) |
| Compositor | Hyprland 0.57.2 on Wayland 1.26.0 |
| OS / kernel | Arch Linux, Linux 7.3.10-zen1-1-zen |
| Libraries | libmpv 0.42.0, GCC 16.2.1 |
| Build | current `main` at `7e0a783` (code revision `9a3a777`, r862) |
| Engine settings | `--fps 4000 --volume 50 --scaling fill --layer background --disable-mouse --noautomute --no-fullscreen-pause --no-config` |
| Session state | DMS wallpaper plugin disabled, engine launched manually on the headless output, user eDP-1 workspace untouched |

**No FPS cap:** the old `--fps 144` limit is gone. The headless virtual output runs at 2560×1600 @ 2000 Hz and the engine gets `--fps 4000`, so Wayland callback pacing is above any scene's GPU limit (fastest measured scene averages 626 fps) and the engine never sleeps on the cap. The headless output was created for the benchmark and removed afterwards.

**Why headless instead of eDP-1 (and why games can exceed 165 FPS):** the engine's Wayland driver waits on the compositor's `wl_surface_frame` callbacks (`WaylandOpenGLDriver::dispatchWaylandEvents`) before drawing each frame. `eDP-1` sends those callbacks at 165 Hz, so on the physical panel any scene stops at 165 fps regardless of `--fps 4000`; `--fps` only adds sleep *below* the refresh rate, it cannot exceed callbacks. Games often show more than 165 FPS because the counter measures **rendered/submitted frames**, not frames the panel actually scans out: games usually present uncapped (vsync off, mailbox/immediate, or tearing) and let extra frames be dropped or torn before scanout, while the 165 Hz panel still shows at most 165 updates per second. Frame generation also reports more frames than are displayed. A wallpaper is intentionally callback-paced to avoid wasting GPU/battery, so the only way to see its real GPU headroom on this machine was a faster-callback virtual output (2000 Hz headless). Caveat: that headless output is still hosted by Hyprland on the AMD iGPU, so NVIDIA renders on `renderD129` and its surface is imported/presented through the AMD-driven compositor (standard PRIME offload). Absolute dGPU numbers include that cross-GPU hop; it is also why the iGPU wins the very light `3367595082` scene.

### How the NVIDIA run was actually launched (and verified)

The headless output and exact NVIDIA invocation (AMD runs are the same command without the two NVIDIA env vars, plus `CUDA_VISIBLE_DEVICES=`):

```bash
# 1. temporary headless output; eDP-1 is not touched
hyprctl output create headless
# take its name (HEADLESS-6 in the benchmark run) from:
hyprctl monitors all -j
hyprctl eval 'hl.monitor({ output = "HEADLESS-6", mode = "2560x1600@2000", position = "1920x0", scale = 1 })'

# 2. NVIDIA run
__NV_PRIME_RENDER_OFFLOAD=1 \
__EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/10_nvidia.json \
  ./build/output/linux-wallpaperengine \
    --screen-root HEADLESS-6 --bg /home/asp/.local/share/Steam/steamapps/workshop/content/431960/<id> \
    --volume 50 --fps 4000 --scaling fill --layer background \
    --disable-mouse --noautomute --no-fullscreen-pause --no-config
# append --disable-godrays for the godrays-off runs

# 3. cleanup
hyprctl output remove HEADLESS-6
```

- **`__NV_PRIME_RENDER_OFFLOAD=1`** tells GLVND/EGL to choose the discrete NVIDIA device on a hybrid laptop.
- **`__EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/10_nvidia.json`** restricts EGL vendor discovery to the NVIDIA proprietary EGL implementation; without it the Wayland platform display resolves to Mesa's AMD vendor on this hybrid setup. This uses the already-installed NVIDIA driver/EGL JSON, so no NVIDIA-specific dependency or PRIME-offload code was added. (This is GLVND/EGL vendor selection, not Mesa's `DRI_PRIME`.)
- **AMD iGPU run:** same command with those two variables unset and `CUDA_VISIBLE_DEVICES=` added, so `libmpv` cannot fall back to NVIDIA decode; the engine also auto-selects `vaapi` because the GL renderer string contains `AMD`.
- **Verification per run:** `/proc/PID/fd` showed `renderD129` (NVIDIA, by-path `pci-0000:01:00.0-render`) for every NVIDIA run and only `renderD128` (AMD, `pci-0000:64:00.0-render`) for every iGPU run; video scenes on NVIDIA also opened `renderD128` for presentation. Logs confirm `VO: [libmpv] 3840x2160 cuda[nv12]` with `Using hardware decoding (nvdec)` on the dGPU versus `vaapi[nv12]` on the iGPU.
- **GPU utilization:** `nvidia-smi` was not spawned during measurement (polling it added frame-time glitches); utilization was read directly from NVML via `libnvidia-ml.so.1` every 200 ms.

The DMS wallpaper plugin was re-enabled and the headless output removed afterwards, leaving the user's eDP-1 workspace restored.

### Method

- All 13 wallpapers in the local Steam Workshop directory (`~/.local/share/Steam/steamapps/workshop/content/431960`).
- Warm-up: 3 seconds after the first presented frame. Measurement window: 8 seconds. One run per wallpaper per GPU for the baseline (26 runs); three wallpapers with godrays were additionally measured with `--disable-godrays` on both GPUs (6 runs). 32 rows total in [`results-all-gpus.csv`](results-all-gpus.csv).
- **Max FPS** = highest 1-second sliding-window average FPS during the measurement.
- **Mean FPS** = average FPS over the whole measurement window.
- **1% low FPS** = reciprocal of the mean of the slowest 1% frame intervals.
- FPS and frame times come from an `eglSwapBuffers` timestamp `LD_PRELOAD` hook.
- **Engine CPU** = process CPU time as a percentage of one core (100% = one core; includes mpv/decoder threads; rises with frame rate).
- **Engine GPU** (iGPU only) = `drm-engine-gfx` GPU time from `/proc/PID/fdinfo` divided by presented frames. The NVIDIA driver does not expose DRM engine counters in fdinfo, so this is blank for the dGPU.
- **GPU utilization** sampled every 200 ms: `gpu_busy_percent` from amdgpu sysfs on the iGPU, `nvmlDeviceGetUtilizationRates` on the dGPU.
- "Low" scenes below were inspected with `--render-debug pass-log`; pass counts are records for the sampled screenshot frames and are used for proportions, not as per-frame absolutes.

### Graphs

<p align="center"><img src="graphs/averages.svg" alt="Mean max, mean and mean 1% low FPS across 13 wallpapers, uncapped: AMD iGPU vs NVIDIA dGPU" width="100%"></p>

<p align="center"><img src="graphs/avg-fps.svg" alt="Mean FPS by wallpaper, uncapped, AMD iGPU vs NVIDIA dGPU" width="100%"></p>

<p align="center"><img src="graphs/one-pct-low.svg" alt="1% low FPS by wallpaper, uncapped, AMD iGPU vs NVIDIA dGPU" width="100%"></p>

### Averages (13 wallpapers, uncapped)

| Metric | AMD Radeon 780M iGPU | NVIDIA RTX 5060 Laptop dGPU | Delta |
|---|---:|---:|---:|
| Mean max FPS (1 s) | 205.4 | **343.6** | +67.3% |
| Mean FPS | 200.4 | **338.3** | +68.8% |
| Mean 1% low FPS | 123.2 | **211.8** | +71.9% |
| Fastest scene (mean) | **626.5** (`3367595082`) | 457.4 (`3367595082`) | iGPU +37.0% |
| Slowest scene (mean) | 52.8 (`3521337568`) | 186.0 (`3533908186`) | +252.0% |
| Mean GPU utilization | 94.9% | 76.1% | — |
| Mean engine CPU (100% = one core) | 16.6% | 24.1% | rises with frame rate |
| Mean engine GPU frame time (amdgpu fdinfo) | 6.51 ms | not exposed | — |

- NVIDIA is faster on **12 of 13** wallpapers, by **1.28×–4.01×** mean FPS. The only exception is `3367595082` (Hollow Knight 2k, 626.5 vs 457.4 fps): the scene is cheap enough (1.17 ms GPU per frame on the iGPU) that the dGPU's cross-GPU presentation through the AMD-driven compositor costs more than it saves.
- On the heavy wallpapers the difference is largest: Edgerunner Lucy **4.01×** (52.8→211.9), Furina scene **3.35×** (85.2→285.4), Expedition 33 Renoir **3.22×** (67.6→217.4), Elaina **3.08×** (118.7→365.1), Arlecchino **2.65×** (111.6→296.2), Melinoë **2.64×** (70.6→186.0), yzpe **2.20×** (143.7→316.7).

### Per-wallpaper results (max / mean / 1% low)

Sorted by iGPU mean FPS (lowest first, same order as the charts).

| ID | Wallpaper | iGPU max | iGPU mean | iGPU 1% low | dGPU max | dGPU mean | dGPU 1% low | Mean speedup |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| `3521337568` | Cyberpunk: Edgerunner-Lucy [4K] | 53.6 | 52.8 | 43.3 | 216.5 | **211.9** | **149.9** | **4.01×** |
| `3636445841` | Clair Obscur Expedition 33 - Renoir [Mirror Edition] | 69.7 | 67.6 | 50.9 | 220.0 | **217.4** | **154.4** | **3.22×** |
| `3533908186` | Melinoë \| Hades II | 71.8 | 70.6 | 54.8 | 195.3 | **186.0** | **104.4** | **2.64×** |
| `3114170890` | Genshin Impact - Furina 芙宁娜 | 87.1 | 85.2 | 66.4 | 289.5 | **285.4** | **203.7** | **3.35×** |
| `3233738686` | Arlecchino \| Genshin Impact | 113.3 | 111.6 | 81.1 | 299.6 | **296.2** | **191.5** | **2.65×** |
| `3470764447` | Elaina — Day Night Gradient (4K video, audio reactive) | 128.6 | 118.7 | 55.8 | 375.3 | **365.1** | **185.0** | **3.08×** |
| `3659877246` | yzpe | 150.1 | 143.7 | 102.9 | 322.2 | **316.7** | **184.7** | **2.20×** |
| `3303732055` | Doctor Doom Ironman | 247.6 | 242.1 | 158.9 | 412.6 | **408.4** | **244.5** | **1.69×** |
| `3177039827` | 葬送的芙莉莲 Frieren vs Frieren | 262.3 | 249.4 | 157.5 | 421.1 | **414.9** | **256.0** | **1.66×** |
| `2433978536` | one piece | 266.7 | 264.4 | 169.4 | 443.6 | **440.0** | **284.7** | **1.66×** |
| `3090291177` | Genshin Impact Furina 芙宁娜 | 278.7 | 273.8 | 173.9 | 420.3 | **415.6** | **283.2** | **1.52×** |
| `3583974091` | Genshin columbina | 305.0 | 298.3 | 146.9 | 390.3 | **382.7** | **223.3** | **1.28×** |
| `3367595082` | Hollow Knight 2k (sound reactive) | 636.3 | **626.5** | **340.0** | 460.8 | 457.4 | 287.3 | 0.73× |

### Why the low-FPS wallpapers are slow, and godrays

The seven scenes below ~150 fps on the iGPU are GPU/CPU-bound for different reasons. Godrays are only one of them.

- **`3521337568` Edgerunner Lucy (52.8 fps iGPU / 211.9 fps dGPU):** heaviest render-pass load: 219 pass records across 20 objects and 25 shaders, with layers of `waterwaves`, `scroll`, `shine_gaussian`, `blend` and `shake` plus 33 particle-setup references. GPU-bound at 96% iGPU busy and **16.66 ms engine GPU per frame**. No godrays.
- **`3636445841` Expedition 33 Renoir (67.6 / 217.4):** largest pass chain: **386 pass records** across 24 objects, dominated by `effects/tint` (88 records), `localcontrast_gaussian` (56), `genericimage4` (56), `pulse` (36), `scroll` (32) and `localcontrast_downsample4/combine` (28+28). Godrays are only **20 of 386** records (5.2%), so disabling them barely helps. It is the local-contrast + tint/pulse chain, not godrays.
- **`3533908186` Melinoë | Hades II (70.6 / 186.0):** 232 pass records across 6 objects: 64 `shine_*` passes, 24 `waterwaves`, 20 `foliagesway`, 16 `shake`, 12 `puppetwarp` and 8 `iris`; **12.34 ms engine GPU per frame** on the iGPU. No godrays.
- **`3114170890` Furina scene (85.2 / 285.4):** **godray-dominated.** 84 pass records for one object, of which **40 (48%)** are `effects/godrays_*` (16 Gaussian, 8 downsample, 8 cast, 8 combine), on top of shine/water/twirl layers. Disabling godrays gives a large jump on both GPUs (table below).
- **`3233738686` Arlecchino (111.6 / 296.2):** 69 pass records across 3 objects but very heavy per-object work: **36 `foliagesway` passes** (repeated layered foliage), 8 `waterwaves`, puppet warp on an 8,484-vertex / 49,704-triangle mesh, 6 particle systems and a 38 MB package. 7.3 ms engine GPU/frame iGPU. No godrays.
- **`3470764447` Elaina (118.7 / 365.1):** **five 4K 60 fps video textures** (336 MB package) decoded with VAAPI (iGPU) or NVDEC (dGPU) plus audio-reactive bars, scripts and particles. CPU is the main limiter alongside 4K decode/upload: 52.6% of one core on the iGPU and 48.4% on the dGPU (much higher than the ~10% typical for shader-only scenes). No godrays; dGPU's zero-copy NVDEC path gives 3.08×.
- **`3659877246` yzpe (143.7 / 316.7):** **20 of 63 pass records (32%) are godrays**, plus 12 `waterwaves`, 6 particle systems and `depthparallax`. Disabling godrays gives a moderate gain, especially in 1% low.

#### Godrays on vs off (`--disable-godrays`)

Only three packages contain built-in `effects/godrays` shaders: `3114170890`, `3636445841`, `3659877246` (30 `godrays` string hits each; all other 10 packages have 0). The other 10 scenes are unchanged by the flag.

<p align="center"><img src="graphs/godrays.svg" alt="Mean FPS with godrays on vs --disable-godrays for the three wallpapers that use god-rays" width="100%"></p>

| Scene | Godray passes | iGPU on → off (max / mean / 1% low) | dGPU on → off (max / mean / 1% low) |
|---|---:|---|---|
| `3114170890` Furina scene | 40 / 84 (48%) | 87.1 / 85.2 / 66.4 → **115.4 / 114.7 / 86.0** (+34.7% mean) | 289.5 / 285.4 / 203.7 → **344.5 / 342.2 / 232.6** (+19.9% mean) |
| `3636445841` Expedition 33 Renoir | 20 / 386 (5.2%) | 69.7 / 67.6 / 50.9 → 70.7 / 69.5 / 53.8 (+2.8% mean) | 220.0 / 217.4 / 154.4 → 223.6 / 220.0 / 153.7 (+1.2% mean) |
| `3659877246` yzpe | 20 / 63 (32%) | 150.1 / 143.7 / 102.9 → **170.9 / 162.1 / 108.8** (+12.8% mean) | 322.2 / 316.7 / 184.7 → **339.9 / 335.5 / 207.5** (+5.9% mean) |

- `3636445841` confirms the pass share: godrays are only 5.2% of its pass records, so the flag gives ~1–3%. Its low FPS is the local-contrast/tint effect chain.
- `3114170890` gains the most from `--disable-godrays`: ~+30 fps on iGPU (+35%), ~+57 fps on dGPU (+20%), and 1% low rises from 66.4 to 86.0 on iGPU.
- `3659877246` gains ~+18 fps (+13%) on iGPU and ~+19 fps (+6%) on dGPU, and dGPU 1% low from 184.7 to 207.5.
- No other scene is affected by the flag; note that disabling godrays removes the visible light-ray effect, so use it only when you prefer the speed.

### NVIDIA support notes

- **How it runs:** the engine works on the NVIDIA dGPU through standard EGL + PRIME offload; no NVIDIA-specific dependencies are required. libmpv auto-selects `nvdec` (zero-copy CUDA/GL interop, `VO: [libmpv] 3840x2160 cuda[nv12]`), and `--hwdec auto` only special-cases AMD to `vaapi`, leaving NVIDIA to mpv's auto choice. The forced `__NV_PRIME_RENDER_OFFLOAD=1` + NVIDIA EGL vendor env is needed on this hybrid laptop because the active output/compositor stays on the AMD iGPU; normal playback does **not** wake the dGPU by itself (by design).
- **Uncapped results:** the dGPU is faster on 12 of 13 wallpapers (mean 338.3 vs 200.4 fps; 1% low 211.8 vs 123.2 fps; max 343.6 vs 205.4 fps). The exception is the very light `3367595082` (457.4 vs 626.5 fps) where the cross-GPU presentation hop through the AMD-hosted output dominates the 1.17 ms iGPU frame cost.
- **Scale filter warning:** on NVIDIA, each video layer logs `[lavfi] failed to configure the filter graph` / `Disabling filter scale.00 because it has failed.` (`5` lines for `3470764447`, `1` for `3583974091`). `GLPlayer` sets the 1080p `scale` filter for every `hwdec` other than `vaapi`, but `nvdec` is also zero-copy and mpv's CUDA path cannot use the software scale filter, so mpv drops it. Rendering and decode still work; only the copy-decoder downscale optimization is skipped (expected for zero-copy decode). It is a cosmetic log warning rather than a failure.
- **What is not supported/tested here:** NVIDIA `engine_gpu_ms` measurement (driver does not expose DRM engine counters in fdinfo); NVIDIA on native eDP-only or X11 sessions; multi-monitor mixes; explicit `--hwdec nvdec-copy`/`vaapi` modes. No NVIDIA-specific code or dependencies were added.

## Single heavy scene: upstream vs fork (r831)

Historical comparison of this fork against its previous revision and upstream
[Almamu/linux-wallpaperengine](https://github.com/Almamu/linux-wallpaperengine)
on a demanding 4K Workshop scene. The all-wallpaper section above uses the
current r862 build; this section is kept for the r831 optimization comparison.

### Test environment

| | |
|---|---|
| Date | 2026-12-30 |
| CPU | AMD Ryzen 7 260 (16 threads) |
| GPU | AMD Radeon 780M iGPU (Mesa 26.3.3, radeonsi) |
| Display | eDP-1, 2560×1600 @ 165 Hz, XRGB8888 / sRGB, SDR |
| Compositor | Hyprland 0.57.2 on Wayland 1.26.0, `decoration:screen_shader` empty |
| OS / kernel | Arch Linux, Linux 7.3.10-zen1-1-zen |
| Libraries | libmpv 0.42.0, GCC 16.2.1 |
| Engine settings | `--fps 144 --volume 50 --scaling fill --layer background --disable-mouse --noautomute` |
| Session state | DMS wallpaper plugin disabled, engine launched manually, empty workspace, DPMS kept on |

The laptop also has an NVIDIA dGPU. The iGPU-only run below restricts the
engine so that it cannot fall back to NVIDIA decoding.

### Wallpaper

[【Time Variation时间变化】Elaina 伊蕾娜：闲憩微息——夜莺Night【魔女之旅】Day Night Gradient](https://steamcommunity.com/sharedfiles/filedetails/?id=3470764447)

- Workshop ID: `3470764447` (Scene)
- 336 MB `scene.pkg`, 3840×2160, tagged *Video Texture* and *Audio responsive*
- Chosen as a difficult scene benchmark: multiple 4K 60 fps video textures,
  layered effects, audio reactivity and interactive scripts. On this iGPU it
  is heavy enough to keep the previous builds well below 60 fps.

This scene also logs some unsupported object/shader warnings on all three
builds (`1` failed object on current/previous, `5` on upstream). It still
renders and runs on all three, but it is a performance comparison rather than
a pixel-exact fidelity test.

### Builds compared

| Label | Repository | Revision |
|---|---|---|
| Upstream | `Almamu/linux-wallpaperengine` `main` | `a0ddce5` (2026-10-30) |
| Previous | this fork | `78d2a69` (r830) |
| Current | this fork | `077d011` (r831, benchmarked revision) |

All three were built in Release mode on the same machine with the same
submodule revisions and compiler.

### Method

- Exact command (same flags for every build):

  ```bash
  linux-wallpaperengine --screen-root eDP-1 --bg 3470764447 --volume 50 \
    --fps 144 --scaling fill --layer background --disable-mouse --noautomute
  ```

  `--fps 144` is the normal desktop setting. When the cap is close to the
  output refresh rate, the Wayland driver lets compositor frame callbacks pace
  rendering, so the current build reaches the 165 Hz display limit instead of
  sleeping.
- Each run was warmed up for 4 seconds after the first presented frame, then
  measured for 12 seconds. One warm-up run plus three measured runs per build;
  tables show the median of the three measured runs. Raw runs are in
  [`results-igpu.csv`](results-igpu.csv) and
  [`results-default.csv`](results-default.csv).
- FPS and frame times come from an `eglSwapBuffers` timestamp hook. **1% low**
  is the reciprocal of the mean of the slowest 1% frame intervals.
- **Engine CPU** is process CPU time as a percentage of one core (100% = one
  core; values can exceed 100% because mpv/decoder threads are included).
- **Engine GPU** is `drm-engine-gfx` GPU time from `/proc/PID/fdinfo` divided
  by presented frames. It excludes fixed-function video decode, but includes
  copy/scale/upload shaders run on the graphics engine.

### iGPU-only comparison

Run with `CUDA_VISIBLE_DEVICES=` so mpv cannot pick NVIDIA decoding. Current
still selects zero-copy `vaapi` on the AMD iGPU; previous and upstream do not
pass the Wayland display to libmpv and fall back to `vaapi-copy` on the same
iGPU.

| Build | Avg FPS | 1% low FPS | p99 frame | Engine CPU | Engine GPU |
|---|---:|---:|---:|---:|---:|
| Upstream `a0ddce5` | 23.3 | 15.7 | 62.5 ms | 437.0% | 21.2 ms |
| Previous `78d2a69` | 51.2 | 30.5 | 31.3 ms | 784.6% | 6.9 ms |
| **Current `077d011`** | **164.6** | **114.6** | **8.0 ms** | **21.2%** | **4.2 ms** |

- Current vs previous: **3.2×** average FPS, **3.8×** 1% low, **1.6×** lower
  engine GPU frame cost.
- Current vs upstream: **7.1×** average FPS, **7.3×** 1% low, **5.0×** lower
  engine GPU frame cost.

### Default / out-of-the-box comparison

Same command with no environment override. On this hybrid laptop, previous
and upstream let mpv auto-select `nvdec-copy`, waking the NVIDIA dGPU and
copying/scaling decoded frames through the CPU. Current auto-selects AMD
`vaapi` zero-copy on the iGPU. This table shows the real default behavior, but
it is not an iGPU-only comparison for the older builds.

| Build | Decoder chosen | Avg FPS | 1% low FPS | p99 frame | Engine CPU | Engine GPU |
|---|---|---:|---:|---:|---:|---:|
| Upstream `a0ddce5` | `nvdec-copy` (NVIDIA) | 42.6 | 33.4 | 29.5 ms | 232.4% | 15.0 ms |
| Previous `78d2a69` | `nvdec-copy` (NVIDIA) | 57.1 | 44.1 | 22.0 ms | 888.5% | 6.2 ms |
| **Current `077d011`** | **`vaapi` zero-copy (AMD iGPU)** | **164.6** | **99.2** | **8.9 ms** | **21.5%** | **4.2 ms** |

### What changed between previous and current

`077d011` adds the main iGPU rendering and video-path optimizations:

- Auto-select zero-copy VAAPI on AMD instead of `nvdec-copy`/`nvdec`.
- Pass the Wayland display to libmpv for zero-copy GL interop.
- Pace untimed video textures by wall clock so playback speed follows the
  source fps instead of the monitor refresh rate.
- Cache image base passes while uniform/texture state is unchanged.
- Share one particle refraction snapshot per scene instead of blitting the
  scene framebuffer for every particle system.
- Blit the final fullscreen copy instead of running a shader pass over every
  pixel, and drop the redundant MSAA requirement on the Wayland EGL surface.

Previous already included earlier fork work (refresh-paced callbacks, uniform
and geometry caching, 1080p mpv output cap, skipping unchanged video frames,
screenshot/PulseAudio fixes); upstream lacks those as well.

### Notes

- Current reaches 164.6–165.0 fps average against the 165 Hz refresh limit;
  the remaining variance is visible in the 1% low and p99 columns.
- The scene has several 4K video textures, so even current uses ~4.2 ms of
  graphics-engine GPU time per frame plus compositor work and VCN decode.
- Full per-run traces are not committed; only the summary metrics above are
  published in the CSV files.
