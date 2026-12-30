#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/Objects/EffectFilter.h"

using WallpaperEngine::Render::Objects::EffectFilter::isGodraysShader;

TEST_CASE ("Godrays effect filter matches built-in godray shaders only") {
    CHECK (isGodraysShader ("effects/godrays_downsample2"));
    CHECK (isGodraysShader ("effects/godrays_cast"));
    CHECK (isGodraysShader ("effects/godrays_gaussian"));
    CHECK (isGodraysShader ("effects/godrays_combine"));
    CHECK_FALSE (isGodraysShader ("effects/tint"));
    CHECK_FALSE (isGodraysShader ("effects/shake"));
    CHECK_FALSE (isGodraysShader (""));
}
