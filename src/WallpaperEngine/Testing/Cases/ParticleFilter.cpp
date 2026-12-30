#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/Objects/ParticleFilter.h"

using WallpaperEngine::Render::Objects::ParticleFilter::DisabledFilters;
using WallpaperEngine::Render::Objects::ParticleFilter::shouldSkip;

TEST_CASE ("Particle filters classify smoke, weather and ambient systems from scene metadata") {
    const DisabledFilters smoke { .smoke = true };
    const DisabledFilters weather { .weather = true };
    const DisabledFilters ambient { .ambient = true };

    CHECK (shouldSkip ("Fog 1", "particles/presets/fog1.json", "materials/presets/fog1.json", smoke));
    CHECK (shouldSkip ("", "particles/presets/fog2.json", "", smoke));
    CHECK_FALSE (shouldSkip ("Rain perspective", "particles/presets/rainperspective.json", "", smoke));
    CHECK (shouldSkip ("Rain perspective", "particles/presets/rainperspective.json", "", weather));
    CHECK (shouldSkip ("", "particles/presets/snowperspective.json", "", weather));
    CHECK_FALSE (shouldSkip ("Light shafts 1", "particles/presets/light_shafts_1.json", "", weather));
    CHECK (shouldSkip ("Light shafts 1", "particles/presets/light_shafts_1.json", "", ambient));
    CHECK (shouldSkip ("", "particles/presets/dust_motes_0.json", "", ambient));
    CHECK (shouldSkip ("Ember", "particles/workshop/1/ember.json", "", ambient));
    CHECK (shouldSkip ("Stars3", "particles/star.json", "", ambient));
    CHECK_FALSE (shouldSkip ("Magic charge", "particles/presets/magic_charge.json", "", ambient));
    CHECK_FALSE (shouldSkip ("Fog 1", "particles/presets/fog1.json", "", DisabledFilters {}));
}
