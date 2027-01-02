# Benchmarks

Three benchmark sets on the same laptop:

1. [Latest optimization pass (2027-01-02)](#latest-optimization-pass-2027-01-02) — all 13 installed Workshop wallpapers paired on the AMD iGPU (`87753eb` → `8482059`), plus idle/paused and frame-binding measurements (`8482059` → `eb23c2f`).
2. [All wallpapers: AMD iGPU vs NVIDIA dGPU (uncapped)](#all-wallpapers-amd-igpu-vs-nvidia-dgpu-uncapped) — r891 comparison of iGPU vs dGPU, no FPS cap, plus per-scene analysis and `--disable-godrays` results.
3. [Single heavy scene: upstream vs fork (r831)](#single-heavy-scene-upstream-vs-fork-r831) — historical comparison of this fork, its previous revision and upstream on one demanding 4K scene at the 165 Hz eDP-1 output.

## Latest optimization pass (2027-01-02)

Same laptop and Hyprland **headless** 2560×1600 @ **2000 Hz** AMD iGPU setup as below, with muted audio and `--no-config`. Warm-up was 3 seconds, measured window 8 seconds, and each build ran twice per scene with reversed execution order. The baseline is `87753eb`; the new build at the time of measurement was `8482059` (lazy FBO allocation and package-backed raw video/audio streams).

Raw runs: [`results-2027-01-02-paired.csv`](results-2027-01-02-paired.csv) (52 rows: 13 scenes × 2 builds × 2 runs).

### All 13 wallpapers: baseline `87753eb` → `8482059`

Two-run means; RSS is process `VmRSS`, GPU is AMD DRM VRAM+GTT. Absolute FPS is intentionally uncapped on the temporary headless output; the graphics workload is effectively identical between builds, so the win is memory, not throughput.

| Scene | Avg FPS base → new | 1% low base → new | RSS MiB base → new | GPU MiB base → new |
|---|---:|---:|---:|---:|
| `3521337568` | 53.1 → 53.1 | 45.0 → 43.4 | 252.9 → 253.2 | 647.6 → 510.1 |
| `3533908186` | 72.0 → 72.3 | 57.4 → 58.1 | 233.4 → 233.1 | 404.3 → 386.7 |
| `3636445841` | 103.8 → 104.5 | 75.9 → 75.9 | 254.6 → 246.6 | 806.5 → 743.9 |
| `3114170890` | 104.8 → 104.8 | 78.2 → 78.6 | 239.3 → 239.4 | 347.0 → 312.7 |
| `3233738686` | 112.7 → 108.4 | 48.7 → 74.2 | 251.6 → 245.6 | 366.2 → 330.9 |
| `3470764447` | 127.2 → 128.5 | 64.4 → 62.3 | 976.9 → 682.4 | 1627.5 → 1414.0 |
| `3659877246` | 147.9 → 150.8 | 98.9 → 102.3 | 250.0 → 243.2 | 318.7 → 287.0 |
| `3303732055` | 246.1 → 243.6 | 148.6 → 146.5 | 231.9 → 231.2 | 228.3 → 207.7 |
| `2433978536` | 270.7 → 247.7 | 168.6 → 131.5 | 231.1 → 231.6 | 523.3 → 427.1 |
| `3177039827` | 274.7 → 277.3 | 176.8 → 173.5 | 227.9 → 228.4 | 199.9 → 180.1 |
| `3090291177` | 332.4 → 318.3 | 199.5 → 179.6 | 237.4 → 237.6 | 220.4 → 203.8 |
| `3583974091` | 335.7 → 334.9 | 164.5 → 167.2 | 528.1 → 365.4 | 467.5 → 434.0 |
| `3367595082` | 610.2 → 616.3 | 300.5 → 310.3 | 229.9 → 229.4 | 257.2 → 219.1 |

- **Means across the 13 scenes:** RSS **318.9 → 282.1 MiB** (-36.8 MiB), GPU VRAM+GTT **493.4 → 435.2 MiB** (-58.2 MiB), average FPS 214.7 → 212.3 and 1% low 125.2 → 123.3 (within run-to-run noise; the apparent drops on `2433978536` and `3090291177` did not reproduce in reversed-order runs).
- Largest memory wins: `3470764447` RSS **977 → 682 MiB** and GPU **1628 → 1414 MiB**; `3583974091` RSS **528 → 365 MiB**; `3521337568` GPU **648 → 510 MiB**.
- `3521337568` remains the most expensive GPU workload at ~53 FPS / ~16.7 ms engine GPU per frame.

### Idle/paused and rendering overhead: `8482059` → `eb23c2f`

Targeted short runs on five representative scenes (`cover` = output fully covered, `manual` = manually paused, `playback` = active playback, `resume` = after resume). Raw runs: [`results-2027-01-02-idle.csv`](results-2027-01-02-idle.csv).

| Scene | State | CPU % (one core) | Schedules/s | RSS MiB | GPU/GTT MiB | glBindTexture/frame |
|---|---|---:|---:|---:|---:|---:|
| `3583974091` | cover | 2.566 → 0.374 | 4124.0 → 136.0 | 330.7 → 316.7 | 391.2 → 391.7 | — |
| `3583974091` | playback-5s | 11.203 → 10.509 | 1202.0 → 1116.0 | 351.6 → 349.5 | 437.0 → 404.3 | 378.6 → 93.0 |
| `3583974091` | manual | 0.931 → 0.482 | 336.0 → 209.0 | 351.6 → 349.5 | 449.9 → 404.3 | — |
| `3470764447` | playback-5s | 16.726 → 17.084 | 2321.0 → 2294.0 | 679.7 → 666.1 | 1413.6 → 1381.1 | 65.05 → 33.1 |
| `3470764447` | manual | 2.215 → 0.454 | 510.0 → 213.0 | 679.7 → 666.1 | 1478.3 → 1381.1 | — |
| `3090291177` | playback-5s | 2.071 → 1.675 | 278.0 → 182.0 | 202.4 → 198.9 | 214.1 → 181.5 | 12.0 → 10.0 |
| `3090291177` | manual | 0.265 → 0.073 | 105.0 → 20.0 | 202.4 → 198.9 | 214.1 → 181.5 | — |
| `3521337568` | playback-8s | 5.414 → 5.338 | 560.0 → 502.0 | 241.0 → 239.7 | 510.1 → 477.5 | 439.6 → 186.1 |
| `3636445841` | playback-8s | 6.849 → 6.27 | 758.0 → 686.0 | 248.5 → 242.6 | 742.0 → 707.3 | 389.6 → 202.6 |

- Covered/paused CPU drops sharply (`3583974091` cover 2.57% → 0.37%; `3470764447` manual 2.22% → 0.45%; `3090291177` manual 0.27% → 0.07%) because pause/cover wakeups no longer run the render/audio loop continuously.
- Redundant texture bindings fall 48–75% across the sampled playback scenes.
- Validation for `eb23c2f`: Release build passed; 175 tests / 1,287 assertions; pause/resume and live scene replacement checked on AMD; screenshot comparisons inspected; DMS plugin and `eDP-1` restored.

Caveat: these are short targeted runs (no multi-hour soak, swap pressure, or multi-monitor transitions). GPU memory overlaps system memory on an iGPU, so do not add it to RSS. The historical sections below use their original builds (`r891` and `r831`) and were not re-run on `eb23c2f`.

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
| Libraries | libmpv 0.42.0, GCC 16.2.1, patched glslang/SPIRV-Cross 1.4.370 |
| Build | current `main` at `6832e6c` (r891, patched upstream glslang/SPIRV-Cross 1.4.370) |
| Engine settings | `--fps 4000 --volume 50 --scaling fill --layer background --disable-mouse --noautomute --no-fullscreen-pause --no-config` |
| Session state | DMS wallpaper plugin disabled, engine launched manually on the headless output, user eDP-1 workspace untouched |

**No FPS cap:** the old `--fps 144` limit is gone. The headless virtual output runs at 2560×1600 @ 2000 Hz and the engine gets `--fps 4000`, so Wayland callback pacing is above any scene's GPU limit (fastest measured scene averages 598 fps; 643 fps peak second) and the engine never sleeps on the cap. The headless output was created for the benchmark and removed afterwards.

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
- Warm-up: 3 seconds after the first presented frame. Measurement window: 8 seconds. One run per wallpaper per GPU for the baseline (26 runs); three wallpapers with godrays were additionally measured with `--disable-godrays` on both GPUs (6 runs). 32 rows total in [`results-all-gpus.csv`](results-all-gpus.csv). These are single-run points; 1% low is stutter-sensitive.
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
| Mean max FPS (1 s) | 213.2 | **344.2** | +61.5% |
| Mean FPS | 198.5 | **336.4** | +69.5% |
| Mean 1% low FPS | 112.0 | **199.0** | +77.8% |
| Fastest scene (mean) | **598.3** (`3367595082`) | 436.2 (`3367595082`) | iGPU +37.1% |
| Slowest scene (mean) | 52.2 (`3521337568`) | 187.1 (`3533908186`) | +258.3% |
| Mean GPU utilization | 94.9% | 75.9% | — |
| Mean engine CPU (100% = one core) | 16.9% | 24.6% | rises with frame rate |
| Mean engine GPU frame time (amdgpu fdinfo) | 6.08 ms | not exposed | — |

- NVIDIA is faster on **12 of 13** wallpapers, by **1.35×–3.95×** mean FPS. The only exception is `3367595082` (Hollow Knight 2k, 598.3 vs 436.2 fps): the scene is cheap enough (1.17 ms GPU per frame on the iGPU) that the dGPU's cross-GPU presentation through the AMD-driven compositor costs more than it saves.
- On the heavy wallpapers the difference is largest: Edgerunner Lucy **3.95×** (52.2→206.2), Furina scene **3.01×** (98.8→297.5), Elaina **2.91×** (126.2→366.9), Melinoë **2.58×** (72.5→187.1), Expedition 33 Renoir **2.57×** (99.4→255.3), Arlecchino **2.57×** (114.3→293.8), yzpe **2.24×** (140.8→315.4).

### Per-wallpaper results (max / mean / 1% low)

Sorted by iGPU mean FPS (lowest first, same order as the charts).

| ID | Wallpaper | iGPU max | iGPU mean | iGPU 1% low | dGPU max | dGPU mean | dGPU 1% low | Mean speedup |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| `3521337568` | Cyberpunk: Edgerunner-Lucy [4K] | 54.8 | 52.2 | 38.0 | 213.2 | **206.2** | **140.0** | **3.95×** |
| `3533908186` | Melinoë \| Hades II | 73.6 | 72.5 | 57.3 | 194.9 | **187.1** | **108.0** | **2.58×** |
| `3114170890` | Genshin Impact - Furina 芙宁娜 | 99.8 | 98.8 | 72.2 | 300.1 | **297.5** | **206.4** | **3.01×** |
| `3636445841` | Clair Obscur Expedition 33 - Renoir [Mirror Edition] | 106.4 | 99.4 | 69.4 | 259.3 | **255.3** | **175.8** | **2.57×** |
| `3233738686` | Arlecchino \| Genshin Impact | 116.4 | 114.3 | 82.1 | 297.3 | **293.8** | **195.0** | **2.57×** |
| `3470764447` | Elaina — Day Night Gradient (4K video, audio reactive) | 142.4 | 126.2 | 58.5 | 372.6 | **366.9** | **192.3** | **2.91×** |
| `3659877246` | yzpe | 148.6 | 140.8 | 87.5 | 321.6 | **315.4** | **198.6** | **2.24×** |
| `3303732055` | Doctor Doom Ironman | 257.2 | 215.7 | 119.9 | 406.1 | **401.8** | **243.1** | **1.86×** |
| `3177039827` | 葬送的芙莉莲 Frieren vs Frieren | 269.1 | 253.9 | 159.1 | 417.0 | **404.8** | **247.5** | **1.59×** |
| `2433978536` | one piece | 265.7 | 259.7 | 150.4 | 445.1 | **427.9** | **135.4** | **1.65×** |
| `3090291177` | Genshin Impact Furina 芙宁娜 | 276.3 | 270.1 | 147.6 | 410.0 | **405.1** | **270.2** | **1.50×** |
| `3583974091` | Genshin columbina | 317.5 | 278.2 | 128.6 | 382.6 | **375.5** | **214.4** | **1.35×** |
| `3367595082` | Hollow Knight 2k (sound reactive) | 643.1 | **598.3** | **285.0** | 454.5 | **436.2** | **260.8** | 0.73× |

### Why the low-FPS wallpapers are slow, and godrays

The seven scenes below ~150 fps on the iGPU are GPU/CPU-bound for different reasons. Godrays are only one of them.

- **`3521337568` Edgerunner Lucy (52.2 fps iGPU / 206.2 fps dGPU):** heaviest render-pass load: 219 pass records across 20 objects and 25 shaders, with layers of `waterwaves`, `scroll`, `shine_gaussian`, `blend` and `shake` plus 33 particle-setup references. GPU-bound at 96.8% iGPU busy and **16.86 ms engine GPU per frame**. No godrays.
- **`3636445841` Expedition 33 Renoir (99.4 / 255.3):** largest pass chain: **386 pass records** across 24 objects, dominated by `effects/tint` (88 records), `localcontrast_gaussian` (56), `genericimage4` (56), `pulse` (36), `scroll` (32) and `localcontrast_downsample4/combine` (28+28). Godrays are only **20 of 386** records (5.2%), so disabling them gives a modest gain (~7.5% iGPU / 3.9% dGPU). It is the local-contrast + tint/pulse chain, not godrays.
- **`3533908186` Melinoë | Hades II (72.5 / 187.1):** 232 pass records across 6 objects: 64 `shine_*` passes, 24 `waterwaves`, 20 `foliagesway`, 16 `shake`, 12 `puppetwarp` and 8 `iris`; **12.25 ms engine GPU per frame** on the iGPU. No godrays.
- **`3114170890` Furina scene (98.8 / 297.5):** **godray-dominated.** 84 pass records for one object, of which **40 (48%)** are `effects/godrays_*` (16 Gaussian, 8 downsample, 8 cast, 8 combine), on top of shine/water/twirl layers. Disabling godrays gives a large jump on both GPUs (table below).
- **`3233738686` Arlecchino (114.3 / 293.8):** 69 pass records across 3 objects but very heavy per-object work: **36 `foliagesway` passes** (repeated layered foliage), 8 `waterwaves`, puppet warp on an 8,484-vertex / 49,704-triangle mesh, 6 particle systems and a 38 MB package. 7.29 ms engine GPU/frame iGPU. No godrays.
- **`3470764447` Elaina (126.2 / 366.9):** **five 4K 60 fps video textures** (336 MB package) decoded with VAAPI (iGPU) or NVDEC (dGPU) plus audio-reactive bars, scripts and particles. CPU is the main limiter alongside 4K decode/upload: 49.9% of one core on the iGPU and 46.5% on the dGPU (much higher than the ~10% typical for shader-only scenes). No godrays; dGPU's zero-copy NVDEC path gives 2.91×.
- **`3659877246` yzpe (140.8 / 315.4):** **20 of 63 pass records (32%) are godrays**, plus 12 `waterwaves`, 6 particle systems and `depthparallax`. Disabling godrays gives a moderate gain, especially in 1% low.

#### Godrays on vs off (`--disable-godrays`)

Only three packages contain built-in `effects/godrays` shaders: `3114170890`, `3636445841`, `3659877246` (30 `godrays` string hits each; all other 10 packages have 0). The other 10 scenes are unchanged by the flag.

<p align="center"><img src="graphs/godrays.svg" alt="Mean FPS with godrays on vs --disable-godrays for the three wallpapers that use god-rays" width="100%"></p>

| Scene | Godray passes | iGPU on → off (max / mean / 1% low) | dGPU on → off (max / mean / 1% low) |
|---|---:|---|---|
| `3114170890` Furina scene | 40 / 84 (48%) | 99.8 / 98.8 / 72.2 → **127.5 / 125.7 / 91.3** (+27.2% mean) | 300.1 / 297.5 / 206.4 → **344.8 / 336.1 / 112.6** (+13.0% mean) |
| `3636445841` Expedition 33 Renoir | 20 / 386 (5.2%) | 106.4 / 99.4 / 69.4 → 108.9 / 106.8 / 73.3 (+7.5% mean) | 259.3 / 255.3 / 175.8 → 270.7 / 265.2 / 191.4 (+3.9% mean) |
| `3659877246` yzpe | 20 / 63 (32%) | 148.6 / 140.8 / 87.5 → **181.3 / 174.1 / 110.7** (+23.7% mean) | 321.6 / 315.4 / 198.6 → **343.4 / 339.6 / 213.1** (+7.7% mean) |

- `3636445841` confirms the pass share: godrays are only 5.2% of its pass records, so the flag gives ~4–8%. Its low FPS is the local-contrast/tint effect chain.
- `3114170890` gains the most from `--disable-godrays`: ~+27 fps on iGPU (+27%), ~+39 fps on dGPU (+13%), and 1% low rises from 72.2 to 91.3 on iGPU.
- `3659877246` gains ~+33 fps (+24%) on iGPU and ~+24 fps (+8%) on dGPU, and 1% low rises from 87.5 to 110.7 on iGPU / 198.6 to 213.1 on dGPU.
- No other scene is affected by the flag; note that disabling godrays removes the visible light-ray effect, so use it only when you prefer the speed.
- Single-run caveat: 1% lows are stutter-sensitive (`3114170890` dGPU off recorded 112.6 and `2433978536` dGPU 135.4); overall means stay close to the previous benchmark pass.

### NVIDIA support notes

- **How it runs:** the engine works on the NVIDIA dGPU through standard EGL + PRIME offload; no NVIDIA-specific dependencies are required. libmpv auto-selects `nvdec` (zero-copy CUDA/GL interop, `VO: [libmpv] 3840x2160 cuda[nv12]`), and `--hwdec auto` only special-cases AMD to `vaapi`, leaving NVIDIA to mpv's auto choice. The forced `__NV_PRIME_RENDER_OFFLOAD=1` + NVIDIA EGL vendor env is needed on this hybrid laptop because the active output/compositor stays on the AMD iGPU; normal playback does **not** wake the dGPU by itself (by design).
- **Uncapped results:** the dGPU is faster on 12 of 13 wallpapers (mean 336.4 vs 198.5 fps; 1% low 199.0 vs 112.0 fps; max 344.2 vs 213.2 fps). The exception is the very light `3367595082` (436.2 vs 598.3 fps) where the cross-GPU presentation hop through the AMD-hosted output dominates the 1.17 ms iGPU frame cost.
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
