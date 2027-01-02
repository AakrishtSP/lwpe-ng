#pragma once

#include <algorithm>
#include <cmath>

namespace WallpaperEngine::VideoPlayback::MPV::VideoPacing {
struct State {
    bool initialized = false;
    bool forceRender = false;
    double nextDue = 0.0;
};

inline double framePeriod (const double fps, const double playbackRate) {
    return 1.0 / (std::max (1.0, fps) * std::max (0.01, playbackRate));
}

inline double tolerance (const double period) { return std::min (0.004, period * 0.25); }

inline void reset (State& state) { state = State {}; }

// A shared texture must keep playing while any output is visible.
inline bool shouldUpdateTexturePause (bool pause, bool allOutputsPaused) {
    return !pause || allOutputsPaused;
}

inline void prepare (State& state, const double now, const double period) {
    if (!state.initialized || now - state.nextDue > 0.25) {
	state.nextDue = now;
	state.initialized = true;
    }
}

inline bool shouldWait (const State& state, const double now, const double period) {
    return !state.forceRender && now + tolerance (period) < state.nextDue;
}

inline bool shouldSkip (const State& state, const double now, const double period) {
    return !state.forceRender && now + tolerance (period) >= state.nextDue + period;
}

inline void onRendered (State& state, const double now, const double period) {
    if (state.forceRender) {
	state.forceRender = false;
	state.nextDue = now + period;
    } else {
	state.nextDue += period;
	if (state.nextDue < now) {
	    state.nextDue = now;
	}
    }
}

inline void onSkipped (State& state, const bool nextFrameReady, const double now, const double period) {
    state.nextDue += period;
    if (nextFrameReady) {
	state.nextDue = now;
    } else {
	// Only one skip per engine frame: never skip the next decoded frame too when the decoder
	// has not produced it yet, or a single late frame turns into a multi-frame video freeze.
	state.forceRender = true;
    }
}
} // namespace WallpaperEngine::VideoPlayback::MPV::VideoPacing
