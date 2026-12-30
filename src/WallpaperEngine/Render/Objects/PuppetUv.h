#pragma once

#include <cstdint>

namespace WallpaperEngine::Render::Objects {
/**
 * Texture files may be padded past their real dimensions for compressed formats, while puppet mesh
 * UVs are normalized to the real content. Convert a UV into the padded GL texture's coordinate space.
 */
inline float puppetUvScale (const uint32_t realSize, const uint32_t textureSize) {
    return (realSize > 0 && textureSize > 0) ? static_cast<float> (realSize) / static_cast<float> (textureSize) : 1.0f;
}
}
