#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/Objects/BasePassCache.h"

using WallpaperEngine::Render::Objects::basePassCacheSafe;

TEST_CASE ("Base pass cache is disabled when a later effect pass reuses the base FBO") {
    int base = 0;
    int effectA = 0;
    int effectB = 0;
    int scene = 0;

    // Single effect: base renders to its FBO once, the effect reads it and writes elsewhere.
    CHECK (basePassCacheSafe ({ &base, &effectB }));

    // Two chained effects on distinct FBOs never touch the base target.
    CHECK (basePassCacheSafe ({ &base, &effectA, &effectB }));

    // Three chained effects ping-pong back into the base FBO (one-piece scene, object 43):
    // skipping the base pass would leave the previous frame's effect output in that FBO.
    CHECK_FALSE (basePassCacheSafe ({ &base, &effectA, &base, &scene }));

    // Explicit effect target that aliases the base FBO is unsafe too.
    CHECK_FALSE (basePassCacheSafe ({ &base, &base }));

    // Later passes reusing each other is fine as long as the base target stays untouched.
    CHECK (basePassCacheSafe ({ &base, &effectA, &effectA, &scene }));

    // Degenerate pass lists cannot cache.
    CHECK_FALSE (basePassCacheSafe ({ &base }));
    CHECK_FALSE (basePassCacheSafe ({ nullptr, &effectA }));
}
