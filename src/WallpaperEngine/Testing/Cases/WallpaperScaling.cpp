#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/WallpaperState.h"

using WallpaperEngine::Render::TextureFlags_ClampUVs;
using WallpaperEngine::Render::WallpaperState;

namespace {
void update (WallpaperState& state, int width, int height, int projectionWidth, int projectionHeight) {
    state.updateState ({ 0, 0, width, height }, true, projectionWidth, projectionHeight);
}
} // namespace

TEST_CASE ("Wallpaper scaling: 16:9 scene on a 16:10 screen clips instead of smearing") {
    WallpaperState fill (WallpaperState::TextureUVsScaling::ZoomFillUVs, TextureFlags_ClampUVs);
    WallpaperState def (WallpaperState::TextureUVsScaling::DefaultUVs, TextureFlags_ClampUVs);
    update (fill, 3840, 2400, 3840, 2160);
    update (def, 3840, 2400, 3840, 2160);

    const auto fillUVs = fill.getTextureUVs ();
    const auto defUVs = def.getTextureUVs ();

    // crop the sides: U range stays inside [0, 1], no clamped edge rows are sampled
    CHECK (fillUVs.ustart == Catch::Approx (0.05f).margin (0.002f));
    CHECK (fillUVs.uend == Catch::Approx (0.95f).margin (0.002f));
    CHECK (fillUVs.vstart == 0.0f);
    CHECK (fillUVs.vend == 1.0f);
    CHECK (defUVs.ustart == fillUVs.ustart);
    CHECK (defUVs.uend == fillUVs.uend);
    CHECK (defUVs.vstart == fillUVs.vstart);
    CHECK (defUVs.vend == fillUVs.vend);
}

TEST_CASE ("Wallpaper scaling: fit samples the whole texture, CWallpaper letterboxes it") {
    WallpaperState fit (WallpaperState::TextureUVsScaling::ZoomFitUVs, TextureFlags_ClampUVs);
    update (fit, 3840, 2400, 3840, 2160);

    const auto uvs = fit.getTextureUVs ();
    CHECK (uvs.ustart == 0.0f);
    CHECK (uvs.uend == 1.0f);
    CHECK (uvs.vstart == 0.0f);
    CHECK (uvs.vend == 1.0f);
}
