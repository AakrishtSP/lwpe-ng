#pragma once

#include <algorithm>
#include <cmath>

#include <glm/common.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace WallpaperEngine::Render::Objects {
/**
 * Sizes an image's composite/effect framebuffers at its on-screen pixel
 * density instead of its authored (often 4K/6K) scene-unit size. The object
 * scale is part of that density; omitting it created multi-thousand-pixel FBOs
 * for layers displayed a few hundred pixels tall. Layers larger than the scene
 * are capped proportionally to the scene render size.
 */
inline glm::vec2 computeImageCompositeSize (
    const glm::vec2& size, const glm::vec3& scale, const int renderWidth, const int renderHeight,
    const float visibleWidth, const float visibleHeight
) {
    glm::vec2 result = size * glm::vec2 (std::abs (scale.x), std::abs (scale.y));

    if (renderWidth > 0 && renderHeight > 0 && visibleWidth > 0.0f && visibleHeight > 0.0f) {
	result.x *= static_cast<float> (renderWidth) / visibleWidth;
	result.y *= static_cast<float> (renderHeight) / visibleHeight;
    }

    result = glm::max (result, glm::vec2 (1.0f));

    if (renderWidth > 0 && renderHeight > 0) {
	const float cap = std::min (
	    { 1.0f, static_cast<float> (renderWidth) / result.x, static_cast<float> (renderHeight) / result.y }
	);
	if (cap < 1.0f) {
	    result *= cap;
	}
    }

    return { std::max (1.0f, std::round (result.x)), std::max (1.0f, std::round (result.y)) };
}
} // namespace WallpaperEngine::Render::Objects
