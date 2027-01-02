#pragma once

#include <glm/vec2.hpp>
#include <optional>

namespace WallpaperEngine::Input::Drivers {
inline glm::dvec2
waylandPointerPosition (const std::optional<glm::dvec2>& surfacePosition, glm::ivec2 logicalSize, double scale) {
    const auto point = surfacePosition.value_or (glm::dvec2 (logicalSize) * 0.5);
    return { point.x * scale, (logicalSize.y - point.y) * scale };
}
}
