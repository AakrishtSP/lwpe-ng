#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/FBOProvider.h"

using namespace WallpaperEngine::Render;

TEST_CASE ("Unused layer framebuffers support sizing and aliases without an OpenGL context") {
    FBOProvider targets (nullptr);
    auto layer
	= targets.create ("layer", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0f, { 1920, 1080 }, { 2048, 1080 });
    layer->setInitialColor (glm::vec4 (1.0f));
    targets.alias ("copy", "layer");
    CHECK (targets.find ("copy") == layer);
    CHECK (layer->getRealWidth () == 1920);
    CHECK (layer->getTextureWidth (0) == 2048);
    REQUIRE (layer->getFrames ().size () == 1);
    CHECK (layer->getFrames ().front ()->height1 == 1080);
}
