#pragma once

#include <vector>

namespace WallpaperEngine::Render::Objects {
/**
 * A cached base pass is only valid when no later pass writes into the same framebuffer; effect
 * chains ping-pong between the image's two composite FBOs, so a later pass can reuse the base target.
 */
[[nodiscard]] inline bool basePassCacheSafe (const std::vector<const void*>& passDestinations) {
    if (passDestinations.size () < 2 || passDestinations.front () == nullptr) {
	return false;
    }

    const void* base = passDestinations.front ();
    for (size_t i = 1; i < passDestinations.size (); ++i) {
	if (passDestinations[i] == base) {
	    return false;
	}
    }

    return true;
}
} // namespace WallpaperEngine::Render::Objects
