# Benchmarks

Comparison of this fork against its previous revision and upstream
[Almamu/linux-wallpaperengine](https://github.com/Almamu/linux-wallpaperengine)
on a demanding 4K Workshop scene.

## Test environment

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

## Wallpaper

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

## Builds compared

| Label | Repository | Revision |
|---|---|---|
| Upstream | `Almamu/linux-wallpaperengine` `main` | `a0ddce5` (2026-10-30) |
| Previous | this fork | `78d2a69` (r830) |
| Current | this fork | `077d011` (r831, benchmarked revision) |

All three were built in Release mode on the same machine with the same
submodule revisions and compiler.

## Method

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

## iGPU-only comparison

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

## Default / out-of-the-box comparison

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

## What changed between previous and current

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

## Notes

- Current reaches 164.6–165.0 fps average against the 165 Hz refresh limit;
  the remaining variance is visible in the 1% low and p99 columns.
- The scene has several 4K video textures, so even current uses ~4.2 ms of
  graphics-engine GPU time per frame plus compositor work and VCN decode.
- Full per-run traces are not committed; only the summary metrics above are
  published in the CSV files.
