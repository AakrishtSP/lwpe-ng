#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/VisualEffects.h"

using namespace WallpaperEngine::Render::VisualEffects;
using Catch::Approx;

TEST_CASE ("Visual effects: position offsets move the draw viewport by screen fractions") {
    const glm::ivec4 viewport { 100, 50, 2000, 1000 };
    const auto moved = applyPositionOffset (viewport, 0.25f, 0.1f);
    CHECK (moved.x == 600);
    CHECK (moved.y == -50);
    CHECK (moved.z == viewport.z);
    CHECK (moved.w == viewport.w);

    const auto clamped = applyPositionOffset (viewport, -5.0f, 5.0f);
    CHECK (clamped.x == viewport.x - viewport.z);
    CHECK (clamped.y == viewport.y - viewport.w);
    CHECK (applyPositionOffset (viewport, 0.0f, 0.0f) == viewport);
}

TEST_CASE ("Visual effects: playback clock scales time from the second sample") {
    double playbackTime = 0.0;
    double lastRenderTime = -1.0;
    CHECK (advancePlaybackClock (playbackTime, lastRenderTime, 10.0, 2.0) == Approx (0.0));
    CHECK (lastRenderTime == Approx (10.0));
    CHECK (advancePlaybackClock (playbackTime, lastRenderTime, 11.0, 0.5) == Approx (0.5));
    CHECK (advancePlaybackClock (playbackTime, lastRenderTime, 12.0, 2.0) == Approx (2.5));
    // going backwards (e.g. driver time reset) never makes playback run backwards
    CHECK (advancePlaybackClock (playbackTime, lastRenderTime, 5.0, 2.0) == Approx (2.5));
    CHECK (clampPlaybackRate (0.0f) == Approx (MIN_PLAYBACK_RATE));
    CHECK (clampPlaybackRate (100.0f) == Approx (MAX_PLAYBACK_RATE));
    CHECK (clampPlaybackRate (-1.0f) == Approx (MIN_PLAYBACK_RATE));
}

TEST_CASE ("Visual effects: image filter names normalize and color adjustments detect non-defaults") {
    CHECK (normalizeImageFilterName ("  materials/lut/LUTX32_AMBER.TEX ") == "lutx32_amber");
    CHECK (normalizeImageFilterName ("lutx32_amber.tex") == "lutx32_amber");
    CHECK (normalizeImageFilterName ("none") == "");
    CHECK (normalizeImageFilterName ("neutral") == "");
    CHECK (normalizeImageFilterName ("") == "");
    CHECK_FALSE (hasColorAdjustments (1.0f, 1.0f, 1.0f, 0.0f, ""));
    CHECK (hasColorAdjustments (1.0f, 1.0f, 1.0f, 0.0f, "lutx32_amber"));
    CHECK (hasColorAdjustments (1.1f, 1.0f, 1.0f, 0.0f, ""));
    CHECK (hasColorAdjustments (1.0f, 1.0f, 1.0f, 30.0f, ""));
    CHECK (clampUnit (2.0f) == Approx (1.0f));
    CHECK (clampUnit (-1.0f) == Approx (0.0f));
}
