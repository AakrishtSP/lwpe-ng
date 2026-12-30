#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/Objects/PuppetUv.h"

using WallpaperEngine::Render::Objects::puppetUvScale;

TEST_CASE ("Puppet UVs are scaled from real content to padded texture dimensions") {
    const float scaleX = puppetUvScale (2371, 2432);
    const float scaleY = puppetUvScale (2160, 2176);

    REQUIRE (scaleX == Catch::Approx (2371.0f / 2432.0f));
    REQUIRE (scaleY == Catch::Approx (2160.0f / 2176.0f));
    CHECK (puppetUvScale (0, 2432) == 1.0f);
    CHECK (puppetUvScale (2371, 0) == 1.0f);
}
