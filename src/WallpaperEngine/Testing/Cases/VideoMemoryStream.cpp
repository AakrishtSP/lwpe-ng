#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/VideoPlayback/MPV/MemoryStreamProtocol.h"

using namespace WallpaperEngine::VideoPlayback::MPV;

TEST_CASE ("Video stream takes ownership of the original mipmap bytes and supports replay") {
    auto payload = std::make_unique<char[]> (3);
    payload[0] = 'a';
    payload[2] = 'b';
    const auto original = payload.get ();

    MemoryStreamProtocol stream (std::move (payload), 3);
    REQUIRE (stream.m_buffer.get () == original);
    REQUIRE (stream.m_size == 3);
    stream.seekg (2);
    CHECK (stream.get () == 'b');
    stream.seekg (0);
    CHECK (stream.get () == 'a');
}
