#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/WallpaperState.h"
#include "WallpaperEngine/Render/Wallpapers/SceneRenderViewport.h"

using WallpaperEngine::Render::TextureFlags_ClampUVs;
using WallpaperEngine::Render::WallpaperState;
using WallpaperEngine::Render::Wallpapers::computeSceneRenderViewport;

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

TEST_CASE ("Scene render viewport: 16:9 scene on 16:10 output renders at output pixels and crops sides") {
    const auto fill = computeSceneRenderViewport (
	3840, 2160, 2560, 1600, WallpaperState::TextureUVsScaling::ZoomFillUVs
    );
    CHECK (fill.renderWidth == 2560);
    CHECK (fill.renderHeight == 1600);
    CHECK (fill.visibleWidth == Catch::Approx (3456.0f));
    CHECK (fill.visibleHeight == Catch::Approx (2160.0f));

    const auto def = computeSceneRenderViewport (
	3840, 2160, 2560, 1600, WallpaperState::TextureUVsScaling::DefaultUVs
    );
    CHECK (def.renderWidth == 2560);
    CHECK (def.renderHeight == 1600);
    CHECK (def.visibleWidth == Catch::Approx (3456.0f));
    CHECK (def.visibleHeight == Catch::Approx (2160.0f));

    const auto fit = computeSceneRenderViewport (
	3840, 2160, 2560, 1600, WallpaperState::TextureUVsScaling::ZoomFitUVs
    );
    CHECK (fit.renderWidth == 2560);
    CHECK (fit.renderHeight == 1440);
    CHECK (fit.visibleWidth == Catch::Approx (3840.0f));
    CHECK (fit.visibleHeight == Catch::Approx (2160.0f));

    // stretch keeps the whole authored scene without cropping
    const auto stretch = computeSceneRenderViewport (
	3840, 2160, 2560, 1600, WallpaperState::TextureUVsScaling::StretchUVs
    );
    CHECK (stretch.renderWidth == 2560);
    CHECK (stretch.renderHeight == 1600);
    CHECK (stretch.visibleWidth == Catch::Approx (3840.0f));
    CHECK (stretch.visibleHeight == Catch::Approx (2160.0f));

    // wider than the scene: crop top and bottom instead
    const auto wide = computeSceneRenderViewport (
	3840, 2160, 3440, 1440, WallpaperState::TextureUVsScaling::ZoomFillUVs
    );
    CHECK (wide.renderWidth == 3440);
    CHECK (wide.renderHeight == 1440);
    CHECK (wide.visibleWidth == Catch::Approx (3840.0f));
    CHECK (wide.visibleHeight == Catch::Approx (1607.44f).margin (0.01f));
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
