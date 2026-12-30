#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/Drivers/Detectors/WaylandPause.h"

using namespace WallpaperEngine::Render::Drivers::Detectors;

namespace {
PausePolicy anyWindowPolicy (bool tiledOnly, bool hasHyprlandIpc) {
    return PausePolicy {
	.pauseOnAnyWindow = true,
	.pauseOnAnyWindowTiledOnly = tiledOnly,
	.pauseOnFullscreenOnlyWhenActive = false,
	.hasHyprlandIpc = hasHyprlandIpc,
    };
}
}

TEST_CASE ("Wayland pause: fullscreen behavior is unchanged") {
    const PausePolicy policy {
	.pauseOnAnyWindow = false,
	.pauseOnAnyWindowTiledOnly = false,
	.pauseOnFullscreenOnlyWhenActive = false,
	.hasHyprlandIpc = true,
    };

    CHECK_FALSE (isWindowPauseRelevant (policy, false, true, false, false));
    CHECK (isWindowPauseRelevant (policy, true, true, false, false));
    CHECK (isWindowPauseRelevant (policy, true, false, false, false));

    PausePolicy activeOnly = policy;
    activeOnly.pauseOnFullscreenOnlyWhenActive = true;
    CHECK_FALSE (isWindowPauseRelevant (activeOnly, true, false, false, false));
    CHECK (isWindowPauseRelevant (activeOnly, true, true, false, false));
}

TEST_CASE ("Wayland pause: tiled-only mode ignores floating windows on Hyprland") {
    const PausePolicy policy = anyWindowPolicy (true, true);

    // Hyprland IPC decides floating vs tiled in anythingFullscreen()
    CHECK (isWindowPauseRelevant (policy, false, true, false, false));
    CHECK_FALSE (isWindowPauseRelevant (policy, false, false, false, false));
    CHECK_FALSE (isWindowPauseRelevant (policy, false, true, true, false));

    CHECK (shouldIgnoreFloatingFocusedWindow (true, true, true, false));
    CHECK_FALSE (shouldIgnoreFloatingFocusedWindow (true, true, true, true));
    CHECK_FALSE (shouldIgnoreFloatingFocusedWindow (true, true, false, false));
    CHECK_FALSE (shouldIgnoreFloatingFocusedWindow (true, false, true, false));
    CHECK_FALSE (shouldIgnoreFloatingFocusedWindow (false, true, true, false));
}

TEST_CASE ("Wayland pause: without Hyprland IPC only fullscreen/maximized windows pause in tiled-only mode") {
    const PausePolicy policy = anyWindowPolicy (true, false);

    CHECK (isWindowPauseRelevant (policy, true, true, false, false));
    CHECK (isWindowPauseRelevant (policy, false, true, false, true));
    CHECK_FALSE (isWindowPauseRelevant (policy, false, true, false, false));
    CHECK_FALSE (isWindowPauseRelevant (policy, false, true, true, true));
}
