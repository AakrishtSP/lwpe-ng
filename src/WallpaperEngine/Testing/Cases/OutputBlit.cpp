#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/OutputBlit.h"

using WallpaperEngine::Render::outputBlitFilter;
using WallpaperEngine::Render::outputBlitSafe;

TEST_CASE ("Output blit is skipped when the output framebuffer is multisampled") {
    // Window mode used to request a 4x MSAA surface: the scaled blit failed there and the window
    // only showed the clear color.
    CHECK_FALSE (outputBlitSafe (1, 0.0f, 1.0f, 0.0f, 1.0f));
    CHECK_FALSE (outputBlitSafe (1, 0.0f, 1.0f, 1.0f, 0.0f));

    CHECK (outputBlitSafe (0, 0.0f, 1.0f, 0.0f, 1.0f));
    CHECK (outputBlitSafe (0, 0.0f, 1.0f, 1.0f, 0.0f));
}

TEST_CASE ("Output blit is skipped when the wallpaper is cropped") {
    CHECK_FALSE (outputBlitSafe (0, 0.1f, 0.9f, 0.0f, 1.0f));
    CHECK_FALSE (outputBlitSafe (0, 0.0f, 1.0f, 0.1f, 0.9f));
    CHECK_FALSE (outputBlitSafe (0, 0.0f, 1.0f, 0.9f, 0.1f));
}

TEST_CASE ("Output blit filters scaled copies only") {
    CHECK (outputBlitFilter ({ 1920, 1080 }, { 1920, 1080 }) == GL_NEAREST);
    CHECK (outputBlitFilter ({ 3840, 2160 }, { 1280, 720 }) == GL_LINEAR);
    CHECK (outputBlitFilter ({ 1920, 1080 }, { 1920, 1200 }) == GL_LINEAR);
}
