#pragma once

#include <cstdlib>

namespace WallpaperEngine::Render::Drivers::Output {
/** Parses XCURSOR_SIZE; malformed or out-of-range values fall back to 24 like the default cursor theme. */
inline int parseCursorSize (const char* text, const int fallback = 24) {
    if (text == nullptr || *text == '\0') {
	return fallback;
    }

    char* end = nullptr;
    const long size = std::strtol (text, &end, 10);

    if (end == text || size <= 0 || size > 1024) {
	return fallback;
    }

    return static_cast<int> (size);
}
}
