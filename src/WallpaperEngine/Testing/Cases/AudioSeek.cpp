#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Audio/AudioSeek.h"

using WallpaperEngine::Audio::normalizeSeekWhence;

TEST_CASE ("Audio seek callback accepts FFmpeg AVSEEK_FORCE") {
    CHECK (normalizeSeekWhence (SEEK_SET) == SEEK_SET);
    CHECK (normalizeSeekWhence (SEEK_CUR) == SEEK_CUR);
    CHECK (normalizeSeekWhence (SEEK_END) == SEEK_END);
    CHECK (normalizeSeekWhence (SEEK_SET | AVSEEK_FORCE) == SEEK_SET);
    CHECK (normalizeSeekWhence (SEEK_CUR | AVSEEK_FORCE) == SEEK_CUR);
    CHECK (normalizeSeekWhence (SEEK_END | AVSEEK_FORCE) == SEEK_END);
}
