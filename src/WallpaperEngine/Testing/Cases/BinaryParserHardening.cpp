#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <memory>
#include <string>

#include "WallpaperEngine/Data/Assets/Package.h"
#include "WallpaperEngine/Data/Parsers/PackageParser.h"
#include "WallpaperEngine/Data/Parsers/TextureParser.h"
#include "WallpaperEngine/Data/Utils/BinaryReader.h"
#include "WallpaperEngine/Data/Utils/MemoryStream.h"
#include "WallpaperEngine/FileSystem/Adapters/Package.h"

using namespace WallpaperEngine::Data::Utils;
using namespace WallpaperEngine::Data::Parsers;

namespace {
// ---- little-endian buffer builders ----
void u32 (std::string& b, uint32_t v) {
    b.push_back (char (v & 0xFF));
    b.push_back (char ((v >> 8) & 0xFF));
    b.push_back (char ((v >> 16) & 0xFF));
    b.push_back (char ((v >> 24) & 0xFF));
}

// texture magics are read as 9 bytes and compared with strncmp(..., 9): 8 chars + NUL
void magic (std::string& b, const char* m) {
    b.append (m, 8);
    b.push_back ('\0');
}

std::shared_ptr<std::istream> streamOf (const std::string& bytes) {
    auto buf = std::make_unique<char[]> (bytes.size ());
    std::memcpy (buf.get (), bytes.data (), bytes.size ());
    return std::make_shared<MemoryStream> (std::move (buf), bytes.size ());
}

std::shared_ptr<BinaryReader> reader (const std::string& bytes) {
    return std::make_shared<BinaryReader> (streamOf (bytes));
}

// a complete, valid single-mipmap texture body; flags 0 = static, 4 = animated (IsGif)
std::string validTexture (uint32_t flags, int compressedSize, const std::string& payload) {
    std::string b;
    magic (b, "TEXV0005");
    magic (b, "TEXI0001");
    u32 (b, 0 /* ARGB8888 */);
    u32 (b, flags);
    u32 (b, 4);
    u32 (b, 4);
    u32 (b, 4);
    u32 (b, 4);
    u32 (b, 0 /* ignored */);
    magic (b, "TEXB0001");
    u32 (b, 1 /* imageCount */);
    u32 (b, 1 /* mipmapCount */);
    u32 (b, 1 /* mip width */);
    u32 (b, 1 /* mip height */);
    u32 (b, uint32_t (compressedSize)); // compression stays 0 for TEXB0001
    b += payload;
    return b;
}
} // namespace

TEST_CASE ("BinaryReader rejects truncated reads instead of returning garbage") {
    std::string b;
    b.push_back (0x11);
    b.push_back (0x22); // only 2 of the 4 bytes a uint32 needs

    REQUIRE_THROWS (reader (b)->nextUInt32 ());
}

TEST_CASE ("BinaryReader reads a complete uint32") {
    std::string b;
    u32 (b, 0xDEADBEEF);

    REQUIRE (reader (b)->nextUInt32 () == 0xDEADBEEF);
}

TEST_CASE ("BinaryReader null-terminated string stops at end of stream") {
    // no terminator present: must return what it read rather than spin on an indeterminate byte
    std::string b = "abc";

    REQUIRE (reader (b)->nextNullTerminatedString () == "abc");
}

TEST_CASE ("BinaryReader sized string round-trips and rejects oversized lengths") {
    SECTION ("valid length") {
	std::string b;
	u32 (b, 3);
	b += "abc";

	REQUIRE (reader (b)->nextSizedString () == "abc");
    }

    SECTION ("length beyond the stream is rejected before allocating") {
	std::string b;
	u32 (b, 0xFFFFFFFF);

	REQUIRE_THROWS (reader (b)->nextSizedString ());
    }
}

TEST_CASE ("MemoryStream refuses seeks outside the buffer") {
    SECTION ("in-range seek succeeds") {
	auto r = reader (std::string (4, 'x'));
	r->base ().seekg (2, std::ios::beg);

	REQUIRE (r->base ().good ());
	REQUIRE (r->base ().tellg () == 2);
    }

    SECTION ("out-of-range seek fails cleanly") {
	auto r = reader (std::string (4, 'x'));
	r->base ().seekg (1000, std::ios::beg);

	REQUIRE (r->base ().fail ());
    }
}

TEST_CASE ("PackageParser bounds the declared file count") {
    SECTION ("empty but well-formed package parses") {
	std::string b;
	u32 (b, 8);
	b += "PKGV0001";
	u32 (b, 0 /* filesCount */);

	REQUIRE_NOTHROW (PackageParser::parse (streamOf (b)));
    }

    SECTION ("absurd file count is rejected instead of reserving gigabytes") {
	std::string b;
	u32 (b, 8);
	b += "PKGV0001";
	u32 (b, 0xFFFFFFFF);

	REQUIRE_THROWS (PackageParser::parse (streamOf (b)));
    }
}

TEST_CASE ("TextureParser validates untrusted sizes and counts") {
    SECTION ("a valid static texture parses") {
	REQUIRE_NOTHROW (TextureParser::parse (*reader (validTexture (0, 4, std::string (4, '\0')))));
    }

    SECTION ("a negative mipmap size is rejected before new[]") {
	REQUIRE_THROWS (TextureParser::parse (*reader (validTexture (0, -1, ""))));
    }

    SECTION ("an animated texture with zero frames does not dereference an empty vector") {
	std::string b = validTexture (4 /* IsGif */, 4, std::string (4, '\0'));
	magic (b, "TEXS0001");
	u32 (b, 0 /* frameCount */);

	REQUIRE_THROWS (TextureParser::parse (*reader (b)));
    }
}

TEST_CASE ("Decoded mipmap bytes outlive the LZ4 input") {
    std::string data;
    u32 (data, 1 /* width */);
    u32 (data, 1 /* height */);
    u32 (data, 1 /* compressed */);
    u32 (data, 4 /* decoded size */);
    u32 (data, 5 /* block size */);
    data += "\x40RGBA"; // LZ4 block with four literal bytes

    Texture header;
    header.containerVersion = ContainerVersion_TEXB0002;
    const auto mipmap = TextureParser::parseMipmap (*reader (data), header);
    REQUIRE (std::string (mipmap->uncompressedData.get (), mipmap->uncompressedSize) == "RGBA");
}

TEST_CASE ("Package entries must fit within the data after the directory") {
    std::string b;
    u32 (b, 8);
    b += "PKGV0001";
    u32 (b, 1);
    u32 (b, 1);
    b += "x";
    u32 (b, 1);
    u32 (b, 2);
    REQUIRE_NOTHROW (PackageParser::parse (streamOf (b + "abc")));
    REQUIRE_THROWS (PackageParser::parse (streamOf (b + "ab")));
}

TEST_CASE ("TextureParser rejects short LZ4 output") {
    std::string data;
    u32 (data, 1);
    u32 (data, 1);
    u32 (data, 1);
    u32 (data, 4);
    u32 (data, 4);
    data += "\x30RGB";
    Texture header;
    header.containerVersion = ContainerVersion_TEXB0002;
    REQUIRE_THROWS (TextureParser::parseMipmap (*reader (data), header));
}

TEST_CASE ("Raw packaged video is seekable without materializing the payload") {
    std::string payload (100000, 'a');
    payload.back () = 'z';
    const auto texture = validTexture (TextureFlags_Video, payload.size (), payload);
    std::string pkg;
    u32 (pkg, 8);
    pkg += "PKGV0001";
    u32 (pkg, 1);
    u32 (pkg, 5);
    pkg += "v.tex";
    u32 (pkg, 2);
    u32 (pkg, texture.size () + 1);
    pkg += "xx" + texture + "!!";

    auto open = [] (const auto& adapter) {
	return TextureParser::parse (BinaryReader (adapter.open ("v.tex")))->images.at (0).front ();
    };
    MipmapSharedPtr first, second;
    {
	WallpaperEngine::FileSystem::Adapters::PackageAdapter adapter (PackageParser::parse (streamOf (pkg)));
	first = open (adapter);
	second = open (adapter);
    }
    REQUIRE_FALSE (first->uncompressedData);
    REQUIRE (first->videoStream);
    REQUIRE (second->videoStream);
    auto& video = *first->videoStream;
    video.seekg (-1, std::ios::end);
    CHECK (second->videoStream->get () == 'a');
    CHECK (video.get () == 'z');
    CHECK (video.get () == std::char_traits<char>::eof ());
    video.clear ();
    video.seekg (0);
    std::string actual (payload.size (), '\0');
    REQUIRE (video.read (actual.data (), actual.size ()));
    CHECK (actual == payload);
    video.seekg (1, std::ios::cur);
    CHECK (video.fail ());
}

TEST_CASE ("Packaged sound tracks open without reading the whole track") {
    for (const std::string name : { "a.mp3", "a.ogg", "a.wav", "a.flac" }) {
	std::string pkg;
	u32 (pkg, 8);
	pkg += "PKGV0001";
	u32 (pkg, 1);
	u32 (pkg, name.size ());
	pkg += name;
	u32 (pkg, 0);
	u32 (pkg, 100001);
	pkg += std::string (100000, 'a') + "z!";
	auto source = streamOf (pkg);
	WallpaperEngine::FileSystem::Adapters::PackageAdapter adapter (PackageParser::parse (source));
	const auto start = source->tellg ();
	auto track = adapter.open (name);
	CHECK (source->tellg () == start);
	CHECK (track->get () == 'a');
	CHECK (source->tellg () < std::streamoff (pkg.size () - 2));
	track->seekg (-1, std::ios::end);
	CHECK (track->get () == 'z');
	CHECK (track->get () == std::char_traits<char>::eof ());
    }
}
