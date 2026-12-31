#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

#include "WallpaperEngine/Data/Utils/Fnv1a.h"
#include "WallpaperEngine/Render/Shaders/ShaderCache.h"

using namespace WallpaperEngine::Render::Shaders;
using namespace WallpaperEngine::Data::Utils;

namespace {
class TempDir {
public:
    TempDir () {
	static std::atomic<uint64_t> serial { 0 };
	this->path = std::filesystem::temp_directory_path ()
	    / ("lwpe-shader-cache-test-" + std::to_string (getpid ()) + "-"
	       + std::to_string (serial.fetch_add (1, std::memory_order_relaxed)));
	std::filesystem::remove_all (this->path);
	std::filesystem::create_directories (this->path);
    }
    ~TempDir () {
	std::error_code error;
	std::filesystem::remove_all (this->path, error);
    }
    std::filesystem::path path;
};
}

TEST_CASE ("FNV-1a matches the standard reference vectors") {
    CHECK (fnv1a ("") == 0xcbf29ce484222325ULL);
    CHECK (fnv1aHex ("") == "cbf29ce484222325");
    CHECK (fnv1aHex ("a") == "af63dc4c8601ec8c");
    CHECK (fnv1aHex ("foobar") == "85944171f73967e8");
}

TEST_CASE ("ShaderCache round-trips translations") {
    TempDir dir;
    ShaderCache cache (dir.path);
    REQUIRE (cache.enabled ());
    CHECK_FALSE (cache.loadTranslation ("missing").has_value ());

    const ShaderCache::Translation value { "#version 330\nvoid main(){}\n", "#version 330\nout vec4 c;\nvoid main(){c=vec4(1.0);}\n" };
    cache.storeTranslation ("key", value);

    const auto loaded = cache.loadTranslation ("key");
    REQUIRE (loaded.has_value ());
    CHECK (loaded->vertex == value.vertex);
    CHECK (loaded->fragment == value.fragment);
    CHECK_FALSE (cache.loadTranslation ("other-key").has_value ());
}

TEST_CASE ("ShaderCache rejects corrupt files and honours disabled") {
    TempDir dir;
    ShaderCache cache (dir.path);
    const ShaderCache::Translation value { "vertex", "fragment" };
    cache.storeTranslation ("key", value);

    const auto file = dir.path / ("t-" + fnv1aHex ("key"));
    {
	std::ofstream out (file, std::ios::binary | std::ios::trunc);
	out << "not-a-cache-file";
    }
    CHECK_FALSE (cache.loadTranslation ("key").has_value ());

    cache.setEnabled (false);
    CHECK_FALSE (cache.enabled ());
    cache.storeTranslation ("disabled-key", value);
    CHECK_FALSE (cache.loadTranslation ("disabled-key").has_value ());
    cache.setEnabled (true);
    CHECK (cache.loadTranslation ("key").has_value () == false);
}

TEST_CASE ("ShaderCache prunes oldest entries when over its limit") {
    TempDir dir;
    ShaderCache cache (dir.path, 150);
    const ShaderCache::Translation value { std::string (20, 'v'), std::string (20, 'f') };

    cache.storeTranslation ("a", value);
    cache.storeTranslation ("b", value);
    const auto a = dir.path / ("t-" + fnv1aHex ("a"));
    const auto b = dir.path / ("t-" + fnv1aHex ("b"));
    const auto old = std::filesystem::file_time_type::clock::now () - std::chrono::hours (2);
    const auto older = old - std::chrono::hours (2);
    std::filesystem::last_write_time (a, older);
    std::filesystem::last_write_time (b, old);

    cache.storeTranslation ("c", value);
    CHECK_FALSE (std::filesystem::exists (a));
    CHECK_FALSE (std::filesystem::exists (b));
    REQUIRE (cache.loadTranslation ("c").has_value ());
    CHECK (cache.loadTranslation ("c")->vertex == value.vertex);
}
