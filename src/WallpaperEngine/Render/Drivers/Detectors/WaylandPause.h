#pragma once

namespace WallpaperEngine::Render::Drivers::Detectors {
struct PausePolicy {
    bool pauseOnAnyWindow = false;
    bool pauseOnAnyWindowTiledOnly = false;
    bool pauseOnFullscreenOnlyWhenActive = false;
    bool hasHyprlandIpc = false;
};

/**
 * Decides whether one active Wayland toplevel should keep the wallpaper paused.
 * The tiled-only check without Hyprland IPC relies on the toplevel MAXIMIZED/FULLSCREEN states;
 * Hyprland reports floating state through its IPC and is filtered separately.
 */
inline bool isWindowPauseRelevant (
    const PausePolicy& policy, const bool fullscreen, const bool activated, const bool minimized, const bool maximized
) {
    if (policy.pauseOnAnyWindow) {
	if (!activated || minimized) {
	    return false;
	}
	if (policy.pauseOnAnyWindowTiledOnly && !policy.hasHyprlandIpc && !fullscreen && !maximized) {
	    return false;
	}
	return true;
    }
    if (!fullscreen) {
	return false;
    }
    if (policy.pauseOnFullscreenOnlyWhenActive && !activated) {
	return false;
    }
    return true;
}

inline bool shouldIgnoreFloatingFocusedWindow (
    const bool pauseOnAnyWindow, const bool pauseOnAnyWindowTiledOnly, const bool floating, const bool fullscreen
) {
    return pauseOnAnyWindow && pauseOnAnyWindowTiledOnly && floating && !fullscreen;
}
}
