#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/Objects/CompositeSize.h"

using WallpaperEngine::Render::Objects::computeImageCompositeSize;
using Catch::Approx;

TEST_CASE ("Composite FBO size follows the scaled on-screen size") {
    // Workshop 3636445841 object 645: 4800x1056 authored, displayed at scale 0.29573.
    const glm::vec2 size = computeImageCompositeSize (
        { 4800.0f, 1056.0f }, { 0.29573f, 0.29573f, 0.29573f }, 2560, 1440, 2304.0f, 1296.0f
    );
    CHECK (size.x == Approx (1578.0f).margin (2.0f));
    CHECK (size.y == Approx (347.0f).margin (2.0f));
}

TEST_CASE ("Composite FBOs larger than the scene are capped proportionally") {
    const glm::vec2 size = computeImageCompositeSize (
        { 4000.0f, 2000.0f }, { 1.2125f, 1.2125f, 1.0f }, 2560, 1440, 2304.0f, 1296.0f
    );
    CHECK (size.x == Approx (2560.0f).margin (2.0f));
    CHECK (size.y == Approx (1280.0f).margin (2.0f));
}

TEST_CASE ("Composite FBOs never collapse to zero pixels") {
    const glm::vec2 size
        = computeImageCompositeSize ({ 10.0f, 10.0f }, { 0.0001f, 0.0001f, 1.0f }, 2560, 1440, 2560.0f, 1440.0f);
    CHECK (size.x >= 1.0f);
    CHECK (size.y >= 1.0f);
}
