#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/Objects/TextLayout.h"

using WallpaperEngine::Render::Objects::computeTextOrigin;
using WallpaperEngine::Render::Objects::decodeUtf8;
using Catch::Approx;

TEST_CASE ("UTF-8 text decodes multibyte characters into single code points") {
    const auto codepoints = decodeUtf8 ("Bilibili \xE5\xA4\x9C\xE8\x8E\xBA" "Night");
    REQUIRE (codepoints.size () == 16);
    CHECK (codepoints[9] == 0x591C); // 夜
    CHECK (codepoints[10] == 0x83BA); // 莺
    CHECK (decodeUtf8 ("\xF0\x9F\x8C\x99").front () == 0x1F319);
}

TEST_CASE ("Text vertical centre alignment is anchored on the object origin") {
    const glm::vec2 origin = computeTextOrigin ({ 200.0f, 100.0f }, { 400.0f, 300.0f }, { 32.0f, 32.0f }, "center", "center");
    CHECK (origin.x == Approx (-100.0f));
    CHECK (origin.y == Approx (-50.0f));
}

TEST_CASE ("Text horizontal and vertical alignment use box and padding") {
    const glm::vec2 topLeft
        = computeTextOrigin ({ 200.0f, 100.0f }, { 400.0f, 300.0f }, { 10.0f, 20.0f }, "left", "top");
    CHECK (topLeft.x == Approx (-190.0f));
    CHECK (topLeft.y == Approx (-130.0f));

    const glm::vec2 bottomRight
        = computeTextOrigin ({ 200.0f, 100.0f }, { 400.0f, 300.0f }, { 10.0f, 20.0f }, "right", "bottom");
    CHECK (bottomRight.x == Approx (-10.0f));
    CHECK (bottomRight.y == Approx (30.0f));
}
