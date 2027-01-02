<p align="center"><img src="assets/logo.svg" alt="lwpe-ng" width="120"></p>

<h1 align="center">lwpe-ng</h1>

<p align="center"><b>Wallpaper Engine on Linux, minus the stutter.</b><br>Run Steam Workshop live wallpapers on Wayland natively — tuned for AMD iGPUs, with live control from the shell.</p>

<p align="center">
  <a href="https://aur.archlinux.org/packages/lwpe-ng-git"><img src="https://img.shields.io/aur/version/lwpe-ng-git?style=for-the-badge&logo=archlinux&logoColor=white&label=AUR&color=1793D1" alt="AUR version"></a>
  <a href="https://github.com/AakrishtSP/lwpe-ng/actions/workflows/cmake.yml"><img src="https://img.shields.io/github/actions/workflow/status/AakrishtSP/lwpe-ng/cmake.yml?branch=main&style=for-the-badge&logo=githubactions&logoColor=white&label=build" alt="Build"></a>
  <a href="https://github.com/AakrishtSP/lwpe-ng/graphs/commit-activity"><img src="https://img.shields.io/github/commit-activity/m/AakrishtSP/lwpe-ng?style=for-the-badge&logo=git&logoColor=white&label=commits&color=6E5494" alt="Commit activity"></a>
  <a href="https://github.com/AakrishtSP/lwpe-ng/stargazers"><img src="https://img.shields.io/github/stars/AakrishtSP/lwpe-ng?style=for-the-badge&logo=github&color=E3B341" alt="Stars"></a>
</p>
<p align="center">
  <img src="https://img.shields.io/badge/Wayland-%7C%20X11-3584E4?style=flat-square" alt="Wayland | X11">
  <img src="https://img.shields.io/badge/made%20with-C%2B%2B%20%2F%20OpenGL-00599C?style=flat-square&logo=cplusplus&logoColor=white" alt="C++ / OpenGL">
  <img src="https://img.shields.io/badge/tuned%20for-AMD%20iGPU-ED1C24?style=flat-square&logo=amd&logoColor=white" alt="Tuned for AMD iGPU">
  <img src="https://img.shields.io/badge/license-GPL--3.0-555?style=flat-square" alt="License GPL-3.0">
  <a href="https://github.com/AakrishtSP/lwpe-ng/issues"><img src="https://img.shields.io/github/issues-raw/AakrishtSP/lwpe-ng?style=flat-square" alt="Issues"></a>
</p>

<p align="center">
  <a href="https://aur.archlinux.org/packages/lwpe-ng-git"><b>Install from AUR</b></a> ·
  <a href="#install">Install</a> ·
  <a href="#usage">Usage</a> ·
  <a href="#benchmarks">Benchmarks</a> ·
  <a href="#common-issues">Common issues</a> ·
  <a href="#why-this-fork">Why this fork</a> ·
  <a href="#special-thanks">Special thanks</a>
</p>

<p align="center"><img src="docs/images/example.gif" alt="A Wallpaper Engine scene running with lwpe-ng" width="100%"></p>

> [!WARNING]
> **You need Wallpaper Engine from Steam.** The engine loads assets and scenes installed by the official Wallpaper Engine client; without them most backgrounds will not run. X11 also needs a compositor-free desktop background. This is an educational project that evolved into a functional OpenGL wallpaper engine — expect some limitations and quirks.
>
> This is an unofficial community fork, not affiliated with Valve or Wallpaper Engine.

> [!NOTE]
> This fork is developed and tested on Wayland (Hyprland). X11-only pull requests are not taken, apart from one small fullscreen-detection fix (#748) that merged cleanly.

<details>
<summary><b>Table of contents</b></summary>

- [Why this fork](#why-this-fork)
- [See it](#see-it)
- [Install](#install)
- [System requirements](#system-requirements)
- [Usage](#usage)
- [Runtime configuration and lwpectl](#runtime-configuration-and-lwpectl)
- [Pausing from other programs](#pausing-from-other-programs)
- [Examples](#examples)
- [Wayland & X11 support](#wayland--x11-support)
- [Benchmarks](#benchmarks)
- [Common issues](#common-issues)
- [Special thanks](#special-thanks)
- [License](#license)

</details>

## Why this fork

**This is a community fork** of [Almamu/linux-wallpaperengine](https://github.com/Almamu/linux-wallpaperengine). It started by pulling in open upstream pull requests that fix real problems, but it is no longer waiting on upstream: it carries its own fixes and keeps updating independently. If upstream's `next-v2` rewrite lands and solves most of the problems, this fork may wind down, but until then it keeps going. Report bugs here first; if a bug also happens with upstream, report it there too.

What this fork adds on top of upstream:

- **Scenes:** particles work again with the Dec 2026 Wallpaper Engine assets (#763), `ropetrail` particles draw per-particle trails instead of connecting every particle into screen-spanning lines, flipped image layers such as reflections (#764), puppet-animated characters (#750), hidden layers that other layers are built from, point lights and layer opacity (#762, #749), Workshop shaders that rely on HLSL leniencies (#751), parallax depth (#741), scene scripts that read user properties (#757, #758).
- **Text:** correct size including scaled-down clock and date text (so lines no longer overlap), position, parent transforms and rotation (#716, #750, #759).
- **Display:** 16:9 wallpapers on 16:10 screens clip or letterbox to the monitor aspect instead of smearing the first/last pixel row into the leftover bands.
- **Wayland:** wallpaper comes back after a monitor reconnects (#723), no surface resize on mode changes (#736), `--fullscreen-pause-per-monitor` (#705), `--fullscreen-pause-any-window` for tiling compositors (pauses while any window is focused, resumes on empty workspaces and when Hyprland hides a special workspace), pause and resume with `SIGUSR1`/`SIGUSR2` (#754).
- **Video and web:** fixed GL fence leak (#696), one decoder shared by screens showing the same video (#756), video in web wallpapers (#729), web wallpapers working on Wayland (#687), audio queueing (#740), `--screenshot` waiting for the first video frame (#701).
- **Stability:** runs without a D-Bus session bus (#726), media polling every 2 s instead of every frame (#738), no crash on bad JSON values (#721), hardened file parsers (#631), better colour and vector parsing (#715, #719).

Bring **Wallpaper Engine**-style live wallpapers to Linux! This project allows you to run animated wallpapers from Steam’s Wallpaper Engine right on your desktop.

## See it

![example1](docs/images/example.gif)
![example2](docs/images/example2.gif)

Want to see more examples of backgrounds that work? Head over to the [project's website](https://wpengine.alma.mu/#showcase).

## Install

### Arch Linux (AUR)

You can install this directly from the AUR using your favorite AUR helper:

```bash
yay -S lwpe-ng-git
```

> [!NOTE]
> This builds the latest `main` of this fork. It provides the same `linux-wallpaperengine` command, so tools such as the DankMaterialShell plugin keep working, and it replaces `linux-wallpaperengine-git` (upstream's package) if you have it installed. It also installs the shorter aliases `lwpe` and `lwpe-ng`, the `lwpectl` control client, shell completions, and man pages (`man lwpe`, `man lwpectl`). The AUR package uses Arch's `cef` package (`-DLWPE_USE_SYSTEM_CEF=ON`) instead of downloading CEF/Chromium during the build. The packaging file is in [`packaging/archlinux/PKGBUILD`](packaging/archlinux/PKGBUILD).

### Get Wallpaper Engine assets

You **must own and install Wallpaper Engine** via Steam. This provides the required assets used by many backgrounds.

Right now the application will automatically detect everything for you as long as the official Wallpaper Engine is installed in one of these locations:

```
~/.steam/steam/steamapps/common
~/.local/share/Steam/steamapps/common
~/.var/app/com.valvesoftware.Steam/.local/share/Steam/steamapps/common
~/snap/steam/common/.local/share/Steam/steamapps/common
```

> [!TIP]
> If Wallpaper Engine is installed in one of these paths, the assets will be detected automatically.

#### If assets aren't found automatically

If the assets are not detected automatically, you'll see a message like this:

```
Cannot find a valid assets folder, resolved to 'assets'
```

You can copy the `assets` folder manually:

1. In Steam, right-click **Wallpaper Engine** → **Manage** → **Browse local files**
2. Copy the `assets` folder
3. Paste it into the same folder where the `linux-wallpaperengine` binary is located (build/output if you followed the build instructions)

Another option is to specify the path manually with the `--assets-dir` option, like this:

```bash
linux-wallpaperengine --assets-dir /path/to/assets
```

### Build from source

> [!NOTE]
> If you installed the AUR package, you can skip this step.

Clone the repo:

```bash
git clone https://github.com/AakrishtSP/lwpe-ng.git
cd lwpe-ng
```

Build it:

```bash
mkdir build && cd build
cmake -DCMAKE_BUILD_TYPE='Release' ..
make
```

CMake prefers system libraries when available (`nlohmann-json`, `stb`, `argparse`,
`kissfft`, `quickjs-ng` on Arch). For glslang/SPIRV-Cross it uses the patched
packages installed in `/opt/glslang-lwpe` and `/opt/spirv-cross-lwpe`
(`glslang-lwpe` and `spirv-cross-lwpe` on the AUR) when present; otherwise it
fetches upstream `vulkan-sdk-1.4.370.0` and applies [`patches/`](patches/) at
configure time. Any other missing pinned dependency is fetched automatically.
If your distro ships CEF headers, wrapper sources, and `libcef.so`
(`cef` on Arch Linux), pass `-DLWPE_USE_SYSTEM_CEF=ON` to link against it
instead of downloading the CEF binary distribution.
There are no git submodules to initialize.

Once the build process is finished, this should create a new `output` folder containing the app and all the required support files to run.

## System requirements

To compile and run this, you'll need:

- OpenGL 3.3 support
- CMake
- LZ4, Zlib
- SDL2
- FFmpeg
- X11 or Wayland
- Xrandr (for X11)
- GLFW3, GLEW, GLUT, GLM
- MPV
- PulseAudio
- FFTW3
- nlohmann-json, stb, argparse, kissfft, quickjs-ng (system packages preferred; fetched if missing)

### Ubuntu 22.04

```bash
sudo apt-get update
sudo apt-get install build-essential cmake patch libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl-dev libglew-dev freeglut3-dev libsdl2-dev liblz4-dev libavcodec-dev libavformat-dev libavutil-dev libswscale-dev libxxf86vm-dev libglm-dev libglfw3-dev libmpv-dev mpv libmpv1 libpulse-dev libpulse0 libfftw3-dev libfreetype-dev
```

### Ubuntu 24.04

```bash
sudo apt-get update
sudo apt-get install build-essential cmake patch libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl-dev libglew-dev freeglut3-dev libsdl2-dev liblz4-dev libavcodec-dev libavformat-dev libavutil-dev libswscale-dev libxxf86vm-dev libglm-dev libglfw3-dev libmpv-dev mpv libmpv2 libpulse-dev libpulse0 libfftw3-dev libfreetype-dev
```

### Alt Linux

```bash
sudo epm update
sudo epm install gcc-c++ make cmake libXrandr-devel libXinerama-devel libXcursor-devel libXi-devel libGL-devel libGLEW-devel freeglut-devel libSDL2-devel liblz4-devel libavcodec-devel libavformat-devel libavutil-devel libswscale-devel libXxf86vm-devel libglm-devel libglfw3-devel libmpv-devel mpv libpulseaudio-devel libpulseaudio libfftw3-devel libpng-devel libffi-devel libswresample-devel libgmpxx-devel
```

### Fedora 42

```bash
sudo dnf update
sudo dnf install gcc g++ cmake libXrandr-devel libXinerama-devel libXcursor-devel libXi-devel mesa-libGL-devel glew-devel freeglut-devel SDL2-devel lz4-devel ffmpeg ffmpeg-free-devel libXxf86vm-devel glm-devel glfw-devel mpv mpv-devel pulseaudio-libs-devel fftw-devel gmp-devel
```

## Usage

Basic syntax:

```bash
linux-wallpaperengine [options] <background_id or path>
```

You can use either:

- A Steam Workshop ID (e.g. `1845706469`)
- A path to a background folder

### What about a GUI?

Implementing a GUI is out of scope for now.
There's a few developers that decided to focus on this and created their own.
If you're one of those developers, feel free to open an issue to get your project included here!

- [simple-linux-wallpaperengine-gui](https://github.com/Maxnights/simple-linux-wallpaperengine-gui) by @Maxnights
- [linux-wallpaper-engine](https://github.com/jagrat7/linux-wallpaper-engine) by @jagrat7
- [wallpaperengine-gui](https://github.com/MikiDevLog/wallpaperengine-gui) by @MikiDevLog
- [linux-wallpaperengine-controllfer for Noctalia Shell](https://noctalia.dev/plugins/linux-wallpaperengine-controller/) by @PaloMiku
- [waypaper](https://github.com/anufrievroman/waypaper) by @anufrievroman

### Common options

| Option | Description |
|--------|-------------|
| `--silent` | Mute background audio |
| `--volume <val>` | Set audio volume |
| `--noautomute` | Don't mute when other apps play audio |
| `--no-audio-processing` | Disable audio reactive features |
| `--fps <val>` | Limit frame rate |
| `--hwdec <mode>` | Set libmpv hardware decoding: `auto`, `nvdec-copy`, `vaapi`, `vaapi-copy`, or `no` (default: `auto`; on AMD iGPUs `auto` uses zero-copy `vaapi`) |
| `--window <XxYxWxH>` | Run in windowed mode with custom size/position |
| `--screen-root <screen>` | Set as background for specific screen |
| `--screen-span <screen-1>,<screen-2>,...` | Stretch a single wallpaper across multiple screens |
| `--bg <id/path>` | Assign a background to a specific screen (use after `--screen-root`/`--screen-span`) |
| `--scaling <mode>` | Wallpaper scaling: `stretch`, `fit`, `fill`, or `default` |
| `--clamp <mode>` | Set texture clamping: `clamp`, `border`, `repeat` |
| `--position-x <fraction>` | Shift the rendered image horizontally (-1 to 1 of the output width) |
| `--position-y <fraction>` | Shift the rendered image vertically (-1 to 1 of the output height, positive moves down) |
| `--flip-x` | Mirror the rendered image horizontally |
| `--flip-y` | Mirror the rendered image vertically |
| `--playback-rate <rate>` | Playback speed multiplier for scenes and videos (1 = normal; scenes and mpv videos honour it) |
| `--antialias <off\|fxaa>` | Final-pass FXAA anti-aliasing (default: off) |
| `--image-filter <name>` | Wallpaper Engine LUT image filter from `assets/materials/lut/*.tex` (name without `.tex`, e.g. `lutx32_amber`) |
| `--filter-strength <0..1>` | Mix strength for `--image-filter` (default: 1) |
| `--brightness <mult>` | Color correction brightness multiplier (default: 1) |
| `--contrast <mult>` | Color correction contrast multiplier (default: 1) |
| `--saturation <mult>` | Color correction saturation multiplier (default: 1) |
| `--hue-shift <degrees>` | Color correction hue rotation in degrees (-180 to 180) |
| `--assets-dir <path>` | Set custom path for assets |
| `--screenshot <file>` | Save screenshot (PNG, JPEG, BMP) |
| `--screenshot-delay <frames>` | Minimum frames to wait before capturing; video wallpapers also wait for their first decoded frame |
| `--list-properties` | Show customizable properties of a wallpaper |
| `--set-property name=value` | Override a specific property |
| `--disable-particles` | Disable particles for the backgrounds |
| `--disable-godrays` | Disable god-ray / light-ray effects |
| `--disable-mouse` | Disable mouse interaction |
| `--disable-parallax` | Disable parallax effect on backgrounds that support it |
| `--effect-bounds` | Draw known mask-preserving effect passes only where their opacity mask is not empty |
| `--no-shader-cache` | Skip the on-disk translated shader cache |
| `--no-fullscreen-pause` | Prevent pausing while fullscreen apps are running |
| `--fullscreen-pause-only-active` | Wayland only: pause only when a fullscreen window is active |
| `--fullscreen-pause-any-window` | Wayland only: pause while a window is active (focused), not just fullscreen ones — for tiling compositors (Hyprland, niri) where the workspace's window covers the wallpaper; an empty workspace has no active window so the wallpaper resumes |
| `--fullscreen-pause-tiled-only` | Wayland only: with `--fullscreen-pause-any-window`, ignore floating windows that are not fullscreen/maximized (on Hyprland floating state comes from its IPC) |
| `--fullscreen-pause-per-monitor` | Wayland only: pause only the screens that have a fullscreen window, instead of all of them |
| `--fullscreen-pause-ignore-appid <val>` | Wayland only: ignore fullscreen windows whose app_id contains `<val>` (repeatable) |
| `--layer <mode>` | Set wlr-layer-shell layer: `background`, `bottom`, `top`, `overlay` |
| `--config <path>` | Declarative runtime config file (default: `$XDG_CONFIG_HOME/lwpe-ng/lwpe.conf`) |
| `--no-config` | Ignore the runtime config file (the DMS plugin uses this to keep per-scene settings authoritative) |
| `--control-socket <path>` | Unix socket for `lwpectl` (default: `$XDG_RUNTIME_DIR/lwpe-ng/<pid>.sock`) |
| `--completions <shell>` | Print shell completions for `bash`, `zsh`, or `fish` and exit |

## Runtime configuration and lwpectl

`lwpe-ng` can be driven by a declarative config file, similar to Hyprland + `hyprctl`. Settings are applied live where the engine supports it; changing them does not restart the wallpaper process.

Default config path: `$XDG_CONFIG_HOME/lwpe-ng/lwpe.conf` (or `~/.config/lwpe-ng/lwpe.conf`). Use `--config <path>` to choose another file or `--no-config` to ignore it. CLI flags override config values at startup.

```
# ~/.config/lwpe-ng/lwpe.conf
background = 3659877246
scaling = fill
fps = 60
position_x = 0.0
flip_x = false
antialias = off
image_filter = lutx32_amber
filter_strength = 0.8
brightness = 1.0
contrast = 1.0
saturation = 1.0
hue_shift = 0
playback_rate = 1.0
# monitor = eDP-1, 3659877246, fill, clamp
```

Runtime settings (live-updatable by `lwpectl`, `reload`, and automatic config-file watching):
`position_x`, `position_y`, `flip_x`, `flip_y`, `playback_rate`, `antialias`, `image_filter`, `filter_strength`, `brightness`, `contrast`, `saturation`, `hue_shift`, `fps`, `volume`, `disable_mouse`, `disable_parallax`.

Startup-only keys (accepted in the config file; changing them at runtime requires restarting the engine):
`background`, `monitor`, `scaling`, `clamp`, `silent`, `hwdec`, `disable_particles`, `no_automute`, `no_audio_processing`, `no_fullscreen_pause`, `fullscreen_pause_only_active`, `pause_on_any_window`, `pause_on_tiled_only`, `fullscreen_pause_ignore_appid`.

`monitor = <screen>, <background>[, <scaling>[, <clamp>]]` can be repeated to declare backgrounds per screen at startup; if `--screen-root`/`--screen-span` is passed on the CLI, those override config monitor lines. `background = <id-or-path>` sets the default background.

The engine watches the config file and applies changed runtime values automatically, and `lwpectl` talks to the running engine over its Unix socket:

```bash
lwpectl set flip_x true brightness 1.1      # live update (no instance: add --pid <pid>)
lwpectl get brightness                      # query one setting
lwpectl get                                 # print all runtime settings
lwpectl scene /path/to/scene '{"key":"value"}' fill   # swap scene live with properties/scaling
lwpectl reload                              # re-read the config file
lwpectl save                                # write current runtime settings back to the config file
lwpectl --pid 1234 set image_filter ""      # target a specific engine process
```

`scene` swaps the background in the running engine without restarting the process; optional JSON property overrides, scaling mode, and trailing runtime key/value pairs are applied in the same call. This is what the DMS plugin uses for seamless scene and scene-property changes.

`save` writes only the managed runtime keys back to the config file; comments, `monitor` lines, and other config lines are preserved. If `lwpectl` is not in `PATH`, `linux-wallpaperengine ctl <args>` is equivalent. `save` does not change monitor/background declarations — restart the engine for startup-only changes.

Shell completions can be generated with `linux-wallpaperengine --completions bash|zsh|fish` and `lwpectl --completions bash|zsh|fish`; the Arch package generates and installs them for `linux-wallpaperengine`, `lwpe`, `lwpe-ng`, and `lwpectl`.

## Pausing from other programs

Once the wallpaper is running, send `SIGUSR1` to pause it and, later, `SIGUSR2` to resume it:

```bash
linux-wallpaperengine --screen-root HDMI-A-1 --bg 1845706469 &
pid=$!
```

```bash
# when the wallpaper can't be seen
kill -USR1 $pid
```

```bash
# when it can be seen again
kill -USR2 $pid
```

This pauses the same way a fullscreen window does: rendering stops and video wallpapers pause playback, their audio included. It's meant for shells, bars and scripts that know when the wallpaper can't be seen (for example when tiled windows cover it), and works with or without `--no-fullscreen-pause`.

On tiling compositors a window is usually maximized or fills the whole workspace, so it covers the wallpaper without ever being fullscreen. `--fullscreen-pause-any-window` makes the engine pause the same way for the *active (focused)* window — compositors report workspace visibility through nothing else (no output events, no workspace events), and switching to an empty workspace deactivates the window, so the wallpaper resumes there. Add `--fullscreen-pause-tiled-only` to keep ignoring floating/non-maximized windows (detected via Hyprland IPC, or the toplevel `MAXIMIZED` state elsewhere) so covering the wallpaper with a small floating window does not pause it; a fullscreen window on a visible workspace still keeps it paused even while a floating window has focus. The `--fullscreen-pause-ignore-appid` list still applies.

The two ways of pausing add up: the wallpaper runs only while neither applies. While paused by `SIGUSR1`, closing a fullscreen window doesn't resume it; `SIGUSR2` doesn't either while a fullscreen window still pauses it, and it resumes once that window is gone.

Don't send the signals until the wallpaper has started: they're handled from very early on, but a signal that arrives as the process is still starting up ends it. Only the latest signal counts, so a `SIGUSR1` followed straight away by `SIGUSR2` may not pause it at all.

Signal the process you started rather than using `pkill`: web wallpapers start Chromium helper processes from the same binary, and those shouldn't get these signals.

Prefer this to `SIGSTOP`/`SIGCONT`. A stopped process can't service its audio streams, which can leave PipeWire waiting on it, and a video's audio clock keeps running on the sound server, so the video fast-forwards to catch up once it's continued.

### Idle / lock pause with hypridle

`hypridle` can send those signals when the session idles or locks, without any engine code:

```ini
# ~/.config/hypr/hypridle.conf
general {
    lock_cmd = kill -USR1 $(pidof linux-wallpaperengine)
    unlock_cmd = kill -USR2 $(pidof linux-wallpaperengine)
    before_sleep_cmd = kill -USR1 $(pidof linux-wallpaperengine)
    after_sleep_cmd = kill -USR2 $(pidof linux-wallpaperengine)
}

listener {
    timeout = 300
    on-timeout = kill -USR1 $(pidof linux-wallpaperengine)
    on-resume = kill -USR2 $(pidof linux-wallpaperengine)
}
```

`pidof` signals every engine instance; if you run several, start each with a distinct `--control-file` and script the signal to the pid you started. `kill -USR1` only pauses, it does not stop the process.

## Examples

### Run a background by ID

```bash
linux-wallpaperengine 1845706469
```

### Run a background from a folder

```bash
linux-wallpaperengine ~/backgrounds/1845706469/
```

### Assign backgrounds to screens with scaling

```bash
linux-wallpaperengine \
  --scaling stretch --screen-root eDP-1 --bg 2667198601 \
  --scaling fill --screen-root HDMI-1 --bg 2667198602
```

### Stretch one wallpaper across multiple monitors

```bash
linux-wallpaperengine \
  --scaling fill --screen-span HDMI-A-1,DP-2,DP-3 --bg 1845706469
```

### Run a background on a monitor and set the wayland layer to `background`

```bash
linux-wallpaperengine \
  --layer background --screen-root eDP-1 --bg 2667198601
```

### Run in a window

```bash
linux-wallpaperengine --window 0x0x1280x720 1845706469
```

### Limit FPS to save power

```bash
linux-wallpaperengine --fps 30 1845706469
```

### Take a screenshot

```bash
linux-wallpaperengine --screenshot ~/wallpaper.png 1845706469
```

`--screenshot-delay` sets the minimum number of rendered frames to wait before capturing. Video wallpapers additionally wait until the video backend produced its first frame, so screenshots of video backgrounds are not captured before anything was decoded.

This can be useful as output for pywal or other color systems that use images as basis to generate a set of colors to apply to your system.

### View and change properties

```bash
linux-wallpaperengine --list-properties 2370927443
```

The output includes all the relevant information for each of the different properties:

```
barcount - slider
	Description: Bar Count
	Value: 64
	Minimum value: 16
	Maximum value: 64
	Step: 1

bloom - boolean
	Description: Bloom
	Value: 0
frequency - combolist
	Description: Frequency
	Value: 2
		Posible values:
		16 -> 1
		32 -> 2
		64 -> 3

owl - boolean
	Description: Owl
	Value: 0
rain - boolean
	Description: Rain
	Value: 1
schemecolor - color
	Description: ui_browse_properties_scheme_color
	R: 0.14902 G: 0.23137 B: 0.4 A: 1
visualizer - boolean
	Description: <hr>Add Visualizer<hr>
	Value: 1
visualizercolor - color
	Description: Bar Color
	R: 0.12549 G: 0.215686 B: 0.352941 A: 1
visualizeropacity - slider
	Description: Bar Opacity
	Value: 1
	Minimum value: 0
	Maximum value: 1
	Step: 0.1

visualizerwidth - slider
	Description: Bar Spacing
	Value: 0.25
	Minimum value: 0
	Maximum value: 0.5
	Step: 0.01
```

Any of these values can be modified with the `--set-property` switch. Say you want to enable the bloom in this background, you would do so like this:

```
linux-wallpaperengine --set-property bloom=1 2370927443
```

## Wayland & X11 support

- **Wayland**: Works with compositors that support `wlr-layer-shell-unstable`. Uses `xdg-output-unstable-v1` for accurate monitor positioning (required for `--screen-span`).
- **X11**: Requires XRandr. Use `--screen-root <screen_name>` (as shown in `xrandr`).

> [!WARNING]
> For X11 users: currently doesn't work if a compositor or desktop environment (e.g. GNOME, KDE, Nautilus) is drawing the background.

## Benchmarks

### All wallpapers: AMD iGPU vs NVIDIA dGPU (uncapped)

Current `main` (`6832e6c`, r891) on **all 13 installed Workshop wallpapers**, uncapped: headless Hyprland output at 2560×1600 @ 2000 Hz, `--fps 4000` (no `--fps 144` limit), 3 s warmup + 8 s measured:

<p align="center"><img src="benchmarks/graphs/averages.svg" alt="Mean max, mean and mean 1% low FPS across 13 wallpapers, uncapped: AMD iGPU vs NVIDIA dGPU" width="100%"></p>

| Metric (13 wallpapers, uncapped) | AMD Radeon 780M iGPU | NVIDIA RTX 5060 Laptop dGPU |
|---|---:|---:|
| Mean max FPS (1 s) | 213.2 | **344.2** |
| Mean FPS | 198.5 | **336.4** |
| Mean 1% low FPS | 112.0 | **199.0** |

- NVIDIA wins 12 of 13 scenes (1.35×–3.95× mean FPS); the iGPU wins only the cheap 2K Hollow Knight scene (598.3 vs 436.2 fps) because dGPU presentation goes through the AMD-driven compositor.
- Low-FPS scenes are effect-chain/GPU-bound (`3521337568` 52.2 fps, `3636445841` 99.4, `3533908186` 72.5) or godray-heavy (`3114170890` 98.8). `--disable-godrays` lifts `3114170890` to 125.7 fps on iGPU / 336.1 on dGPU, `3659877246` from 140.8 to 174.1, and gives a smaller gain on `3636445841` (99.4→106.8, godrays are only 5% of its passes).
- The dGPU is forced with `__NV_PRIME_RENDER_OFFLOAD=1` and NVIDIA's EGL vendor; default playback stays on the AMD iGPU and does not wake the dGPU. Exact NVIDIA launch command and render-node/decoder verification are in [the benchmark notes](benchmarks/README.md#how-the-nvidia-run-was-actually-launched-and-verified).
- On the physical 165 Hz `eDP-1` panel, Wayland `wl_surface_frame` callbacks cap the engine at 165 fps (`--fps` only sleeps below refresh, it cannot exceed callbacks); games show >165 FPS because their counters track rendered/submitted frames and they often present uncapped, while the panel still displays at most 165 updates/s. Headless at 2000 Hz is used only to expose the engine's uncapped GPU limit and is still AMD-composited, so the NVIDIA numbers include the PRIME presentation hop.

Per-wallpaper max/mean/1% low, explanations for every low-FPS scene, the godrays on/off graph, NVIDIA support notes and [raw CSV](benchmarks/results-all-gpus.csv) are in [benchmarks/README.md](benchmarks/README.md#all-wallpapers-amd-igpu-vs-nvidia-dgpu-uncapped).

### Single heavy scene (fork vs upstream, r831)

Historical comparison at revision `077d011` (r831) on the 4K audio-reactive Workshop scene [Elaina (3470764447)](https://steamcommunity.com/sharedfiles/filedetails/?id=3470764447):

| Build | Avg FPS | 1% low FPS | Engine GPU | Engine CPU |
|---|---:|---:|---:|---:|
| Upstream `a0ddce5` | 23.3 | 15.7 | 21.2 ms | 437.0% |
| Previous fork `78d2a69` (r830) | 51.2 | 30.5 | 6.9 ms | 784.6% |
| **Current `077d011` (r831)** | **164.6** | **114.6** | **4.2 ms** | **21.2%** |

iGPU-only runs with `CUDA_VISIBLE_DEVICES=` so older builds cannot fall back to the NVIDIA dGPU. See [benchmarks/README.md](benchmarks/README.md#single-heavy-scene-upstream-vs-fork-r831) for the wallpaper details, methodology, default (out-of-the-box) results and raw CSVs.

## Common issues

### Black screen when setting as screen's background

This can be caused by a few different things depending on your environment and setup.

### X11

Common symptom of a compositor drawing to the background which prevents Wallpaper Engine from being properly visible. The only solution currently is disabling the compositor so Wallpaper Engine can properly draw on the screen.

### NVIDIA

Some users have had issues with GLFW initialization and other OpenGL errors. These are generally something that's worth reporting in the issues. Sometimes adding this variable when running Wallpaper Engine helps and/or solves the issue:

```bash
__GL_THREADED_OPTIMIZATIONS=0 linux-wallpaperengine
```

On hybrid laptops the engine renders on the AMD iGPU by default and does not wake the NVIDIA dGPU. It can be forced onto the NVIDIA GPU with `__NV_PRIME_RENDER_OFFLOAD=1` and `__EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/10_nvidia.json`; libmpv then auto-selects zero-copy `nvdec`. Uncapped, it is faster than the iGPU on 12 of 13 benchmarked wallpapers (mean 336.4 vs 198.5 fps; mean 1% low 199.0 vs 112.0). `--disable-godrays` skips god-ray passes for extra speed on godray-heavy scenes (e.g. `3114170890`: 98.8→125.7 fps on iGPU, 297.5→336.1 on dGPU); see [NVIDIA support notes](benchmarks/README.md#nvidia-support-notes) and the [benchmarks](benchmarks/README.md).

We'll be looking at improving this in the future, but for now it can be a useful workaround.

## Special thanks

- [Almamu](https://github.com/Almamu) and everyone who contributed to [linux-wallpaperengine](https://github.com/Almamu/linux-wallpaperengine), including the authors of the pull requests merged in this fork
- [RePKG](https://github.com/notscuffed/repkg) – for texture flag insights
- [RenderDoc](https://github.com/baldurk/renderdoc) – the best OpenGL debugger out there!

## License

[GPL-3.0](LICENSE) — same as upstream `linux-wallpaperengine`.
