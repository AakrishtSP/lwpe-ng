#pragma once

#include "WallpaperEngine/Data/Model/DynamicValue.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace WallpaperEngine::Scripting {
using WallpaperEngine::Data::Model::DynamicValue;

constexpr float kDegreesToRadians = 0.017453292519943295f;
constexpr float kRadiansToDegrees = 57.29577951308232f;
/**
 * Applies a numeric script result while preserving the property's current
 * vector type. Wallpaper Engine treats a scalar returned from a Vec3 property
 * script (e.g. `scale`) as a uniform scale, not as a type change to Float.
 */
inline void applyScriptNumber (DynamicValue& target, const double value) {
    const float f = static_cast<float> (value);

    switch (target.getType ()) {
	case DynamicValue::Vec2:
	    target.update (glm::vec2 (f), DynamicValue::UpdateSource::Script);
	    break;
	case DynamicValue::Vec3:
	    target.update (glm::vec3 (f), DynamicValue::UpdateSource::Script);
	    break;
	case DynamicValue::Vec4:
	    target.update (glm::vec4 (f), DynamicValue::UpdateSource::Script);
	    break;
	case DynamicValue::Int:
	    target.update (static_cast<int> (value), DynamicValue::UpdateSource::Script);
	    break;
	case DynamicValue::Boolean:
	    target.update (value != 0.0, DynamicValue::UpdateSource::Script);
	    break;
	default:
	    target.update (f, DynamicValue::UpdateSource::Script);
	    break;
    }
}
} // namespace WallpaperEngine::Scripting
