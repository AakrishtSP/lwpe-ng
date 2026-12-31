#pragma once

namespace WallpaperEngine::Render::Drivers::FramePacing {
/**
 * Returns the absolute deadline for the next frame, keeping a stable target FPS grid even when
 * code outside the measured render call takes a little time each loop.
 */
inline double advanceDeadline (const double previousDeadline, const double now, const double period) {
    if (previousDeadline <= 0.0 || now - previousDeadline > period) {
	return now + period;
    }
    return previousDeadline + period;
}
} // namespace WallpaperEngine::Render::Drivers::FramePacing
