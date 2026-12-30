#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

#include <glm/vec4.hpp>

namespace WallpaperEngine::Render::VisualEffects {
constexpr float MIN_PLAYBACK_RATE = 0.05f;
constexpr float MAX_PLAYBACK_RATE = 10.0f;
constexpr float MAX_POSITION_OFFSET = 1.0f;
constexpr float DEFAULT_FILTER_STRENGTH = 1.0f;
constexpr float DEFAULT_COLOR_VALUE = 1.0f;

inline float clampPosition (const float value) {
    if (!std::isfinite (value)) {
	return 0.0f;
    }
    return std::clamp (value, -MAX_POSITION_OFFSET, MAX_POSITION_OFFSET);
}

inline float clampPlaybackRate (const float value) {
    if (!std::isfinite (value)) {
	return 1.0f;
    }
    return std::clamp (value, MIN_PLAYBACK_RATE, MAX_PLAYBACK_RATE);
}

inline float clampUnit (const float value) {
    if (!std::isfinite (value)) {
	return 0.0f;
    }
    return std::clamp (value, 0.0f, 1.0f);
}

/**
 * Shifts a viewport by the normalized wallpaper position offset. Positive Y moves the image down
 * in screen coordinates, which is the negative direction in OpenGL's bottom-left viewport space.
 */
inline glm::ivec4 applyPositionOffset (const glm::ivec4& viewport, const float positionX, const float positionY) {
    const float x = clampPosition (positionX);
    const float y = clampPosition (positionY);
    if (x == 0.0f && y == 0.0f) {
	return viewport;
    }
    return { viewport.x + static_cast<int> (std::lround (x * static_cast<float> (viewport.z))),
	     viewport.y - static_cast<int> (std::lround (y * static_cast<float> (viewport.w))), viewport.z,
	     viewport.w };
}

/**
 * Advances a scaled playback clock. The first sample only establishes the real-time baseline, so a
 * non-default playback rate never starts with a jump from zero.
 */
inline double
advancePlaybackClock (double& playbackTime, double& lastRenderTime, const double renderTime, const double rate) {
    const double safeRate = clampPlaybackRate (static_cast<float> (rate));
    if (lastRenderTime < 0.0) {
	lastRenderTime = renderTime;
	return playbackTime;
    }
    playbackTime += std::max (0.0, renderTime - lastRenderTime) * safeRate;
    lastRenderTime = renderTime;
    return playbackTime;
}

inline std::string normalizeImageFilterName (const std::string& input) {
    const auto isSpace = [] (const unsigned char c) { return std::isspace (c) != 0; };
    auto begin = input.begin ();
    auto end = input.end ();
    while (begin != end && isSpace (static_cast<unsigned char> (*begin))) {
	++begin;
    }
    while (begin != end && isSpace (static_cast<unsigned char> (*(end - 1)))) {
	--end;
    }
    std::string name (begin, end);
    std::transform (name.begin (), name.end (), name.begin (), [] (const unsigned char c) {
	return static_cast<char> (std::tolower (c));
    });
    if (const auto slash = name.find_last_of ('/'); slash != std::string::npos) {
	name = name.substr (slash + 1);
    }
    if (name.size () > 4 && name.compare (name.size () - 4, 4, ".tex") == 0) {
	name.resize (name.size () - 4);
    }
    if (name.empty () || name == "none" || name == "off" || name == "neutral") {
	return "";
    }
    return name;
}

inline bool hasColorAdjustments (
    const float brightness, const float contrast, const float saturation, const float hueShiftDegrees,
    const std::string& imageFilter
) {
    return !imageFilter.empty () || brightness != DEFAULT_COLOR_VALUE || contrast != DEFAULT_COLOR_VALUE
	|| saturation != DEFAULT_COLOR_VALUE || hueShiftDegrees != 0.0f;
}
} // namespace WallpaperEngine::Render::VisualEffects
