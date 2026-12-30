#pragma once

#include "WallpaperEngine/Data/JSON.h"
#include "WallpaperEngine/Data/Model/Object.h"

#include <string>

namespace WallpaperEngine::Render::Objects {
/**
 * Particle child definitions inherit the parent object's instance overrides; without them child
 * emitters ignore scene-level size/alpha/colour/rate tuning (e.g. Renoir's magic vortex).
 */
inline Data::JSON::JSON particleInstanceOverrideJson (const Data::Model::ParticleInstanceOverride& override) {
    const auto vec3String = [] (const glm::vec3& v) {
	return std::to_string (v.x) + " " + std::to_string (v.y) + " " + std::to_string (v.z);
    };

    return Data::JSON::JSON {
	{ "enabled", override.enabled->value->getBool () },
	{ "alpha", override.alpha->value->getFloat () },
	{ "size", override.size->value->getFloat () },
	{ "lifetime", override.lifetime->value->getFloat () },
	{ "rate", override.rate->value->getFloat () },
	{ "speed", override.speed->value->getFloat () },
	{ "count", override.count->value->getFloat () },
	{ "color", vec3String (override.color->value->getVec3 ()) },
	{ "colorn", vec3String (override.colorn->value->getVec3 ()) },
    };
}
}
