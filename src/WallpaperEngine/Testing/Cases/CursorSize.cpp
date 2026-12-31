#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/Drivers/Output/CursorSize.h"

using WallpaperEngine::Render::Drivers::Output::parseCursorSize;

TEST_CASE ("XCURSOR_SIZE parsing falls back instead of throwing") {
    CHECK (parseCursorSize ("24") == 24);
    CHECK (parseCursorSize ("32") == 32);
    CHECK (parseCursorSize ("1024") == 1024);
    CHECK (parseCursorSize ("24px") == 24);
    CHECK (parseCursorSize (nullptr) == 24);
    CHECK (parseCursorSize ("") == 24);
    CHECK (parseCursorSize ("abc") == 24);
    CHECK (parseCursorSize ("0") == 24);
    CHECK (parseCursorSize ("-5") == 24);
    CHECK (parseCursorSize ("99999") == 24);
    CHECK (parseCursorSize ("bad", 16) == 16);
}
