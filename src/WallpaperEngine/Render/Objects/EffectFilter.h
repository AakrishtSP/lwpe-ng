#pragma once

#include <string_view>

namespace WallpaperEngine::Render::Objects::EffectFilter {
inline bool isGodraysShader (const std::string_view shader) {
    return shader.rfind ("effects/godrays", 0) == 0;
}
} // namespace WallpaperEngine::Render::Objects::EffectFilter
