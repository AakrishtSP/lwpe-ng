#include <sstream>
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

TEST_CASE ("Audio seeks report absolute offsets and size queries preserve position") {
    using WallpaperEngine::Audio::seekAudio;
    std::istringstream input ("abcdef");
    CHECK (seekAudio (input, 2, SEEK_SET) == 2);
    CHECK (seekAudio (input, 0, AVSEEK_SIZE) == 6);
    CHECK (seekAudio (input, 1, SEEK_CUR | AVSEEK_FORCE) == 3);
    CHECK (seekAudio (input, -1, SEEK_END) == 5);
    CHECK (input.get () == 'f');
    CHECK (seekAudio (input, 1, SEEK_END) < 0);
    CHECK (seekAudio (input, 0, SEEK_SET) == 0);
    CHECK (seekAudio (input, 0, 99) < 0);
}
