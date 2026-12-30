# AGENTS.md

This repository is `lwpe-ng`, a Wayland-first fork of `linux-wallpaperengine` with AMD iGPU performance work and its own compatibility fixes.

## Build and test

```bash
cmake --build build --target tests linux-wallpaperengine -j"$(nproc)"
./build/output/tests
```

Run the full test suite before committing. Add tests for any pure logic you introduce or change instead of relying only on manual wallpaper checks.

## Bug and regression rule

Every bug or regression fix must include a regression test:

- Add the test under `src/WallpaperEngine/Testing/Cases/` and register the file in the `tests` executable in `CMakeLists.txt`.
- The test must reproduce the failure (it would fail before the fix) and pass after it.
- Prefer small, deterministic, display-independent unit tests. Only use the OpenGL render harness when the bug cannot be isolated from GL state.
- Do not leave debug logging, temporary screenshot/FBO dumps, or local file paths in the change.

## Visual checks

For rendering regressions, verify with an actual scene using the built binary, for example:

```bash
./build/output/linux-wallpaperengine --screen-root eDP-1 --bg <sceneId> \
    --screenshot /tmp/check.jpg --screenshot-delay 120 --layer background
```

Capture more than one delay/frame and inspect the output; also run the affected scene live when possible. `--render-debug pass-log` and `--dump-structure` are useful for tracing effect/pass issues.

## Environment constraints

- Target AMD iGPU rendering only; do not add NVIDIA PRIME offload dependencies or wake the dGPU for normal playback.
- Keep automated work from blanking/locking the display during long tests.
- Preserve upstream compatibility with the standard `linux-wallpaperengine` CLI and Steam Workshop asset formats.
