#include <catch2/catch_test_macros.hpp>

#include <sstream>

#include "WallpaperEngine/Data/Utils/PackageStream.h"
#include "WallpaperEngine/VideoPlayback/MPV/MemoryStreamProtocol.h"

using namespace WallpaperEngine::VideoPlayback::MPV;

int64_t mem_read (void* cookie, char* buf, uint64_t bytes);

TEST_CASE ("Video stream takes ownership of the original mipmap bytes and supports replay") {
    auto payload = std::make_unique<char[]> (3);
    payload[0] = 'a';
    payload[2] = 'b';
    const auto original = payload.get ();

    MemoryStreamProtocol stream (std::move (payload), 3);
    REQUIRE (dynamic_cast<WallpaperEngine::Data::Utils::MemoryStream&> (*stream.input).m_buffer.get () == original);
    REQUIRE (stream.m_size == 3);
    stream.input->seekg (2);
    CHECK (stream.input->get () == 'b');
    stream.input->seekg (0);
    CHECK (stream.input->get () == 'a');
}

TEST_CASE ("Video reads distinguish package truncation from normal end of stream") {
    using namespace WallpaperEngine::Data;
    auto package = std::make_shared<Assets::Package> ();
    auto source = std::make_shared<std::istringstream> ("abcd");
    package->file = std::make_unique<Utils::BinaryReader> (source);
    MemoryStreamProtocol stream (std::make_unique<Utils::PackageStream> (package, 0, 4), 4);
    char bytes[8];

    SECTION ("short final read") {
	CHECK (mem_read (&stream, bytes, sizeof (bytes)) == 4);
	CHECK (mem_read (&stream, bytes, sizeof (bytes)) == 0);
    }
    SECTION ("file truncated after opening") {
	source->str ("ab");
	CHECK (mem_read (&stream, bytes, sizeof (bytes)) == -1);
    }
}
