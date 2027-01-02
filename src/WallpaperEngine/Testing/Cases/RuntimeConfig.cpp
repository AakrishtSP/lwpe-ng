#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "WallpaperEngine/Application/ApplicationContext.h"
#include "WallpaperEngine/Application/RuntimeConfig.h"

using namespace WallpaperEngine::Application;
using Catch::Approx;

namespace {
ApplicationContext* makeContext (int& argc, char** argv) { return new ApplicationContext (argc, argv); }
} // namespace

TEST_CASE ("Runtime config: parser handles comments, normalized keys and malformed lines") {
    const auto parsed = RuntimeConfig::parseConfigText (
	"# comment\n"
	" position-x = 0.25 \n"
	"flip_x=true\n"
	"image_filter =\n"
	"missing_equals\n"
	"= 2\n"
    );

    REQUIRE (parsed.entries.size () == 3);
    CHECK (parsed.entries[0].key == "position_x");
    CHECK (parsed.entries[0].value == "0.25");
    CHECK (parsed.entries[1].key == "flip_x");
    CHECK (parsed.entries[1].value == "true");
    CHECK (parsed.entries[2].key == "image_filter");
    CHECK (parsed.entries[2].value.empty ());
    CHECK (parsed.errors.size () == 2);
}

TEST_CASE ("Runtime config: live settings apply with clamping and formatting") {
    char arg0[] = "lwpe";
    char* argv[] = { arg0 };
    ApplicationContext context (1, argv);
    std::string error;

    REQUIRE (RuntimeConfig::applySetting (context, "position-x", "2.5", false, error));
    CHECK (context.settings.render.positionX == Approx (1.0f));
    REQUIRE (RuntimeConfig::applySetting (context, "position_y", "-0.25", false, error));
    CHECK (context.settings.render.positionY == Approx (-0.25f));
    REQUIRE (RuntimeConfig::applySetting (context, "flip_x", "true", false, error));
    CHECK (context.settings.render.flipX);
    REQUIRE (RuntimeConfig::applySetting (context, "flip_y", "1", false, error));
    CHECK (context.settings.render.flipY);
    REQUIRE (RuntimeConfig::applySetting (context, "playback_rate", "2.5", false, error));
    CHECK (context.settings.render.playbackRate == Approx (2.5f));
    REQUIRE (RuntimeConfig::applySetting (context, "antialias", "fxaa", false, error));
    CHECK (context.settings.render.fxaa);
    CHECK (RuntimeConfig::formatSetting (context, "antialias") == "fxaa");
    REQUIRE (RuntimeConfig::applySetting (context, "image_filter", " materials/lut/LUTX32_AMBER.TEX ", false, error));
    CHECK (context.settings.render.imageFilter == "lutx32_amber");
    CHECK (RuntimeConfig::formatSetting (context, "image_filter") == "lutx32_amber");
    REQUIRE (RuntimeConfig::applySetting (context, "filter_strength", "1.5", false, error));
    CHECK (context.settings.render.filterStrength == Approx (1.0f));
    REQUIRE (RuntimeConfig::applySetting (context, "brightness", "1.2", false, error));
    CHECK (context.settings.render.brightness == Approx (1.2f));
    REQUIRE (RuntimeConfig::applySetting (context, "volume", "200", false, error));
    CHECK (context.settings.audio.volume == 128);
    REQUIRE (RuntimeConfig::applySetting (context, "fps", "120", false, error));
    CHECK (context.settings.render.maximumFPS == 120);
    REQUIRE (RuntimeConfig::applySetting (context, "disable_mouse", "true", false, error));
    CHECK_FALSE (context.settings.mouse.enabled);
    REQUIRE (RuntimeConfig::applySetting (context, "disable_parallax", "on", false, error));
    CHECK (context.settings.mouse.disableparallax);

    CHECK_FALSE (RuntimeConfig::applySetting (context, "scaling", "fill", false, error));
    CHECK (error.find ("restart") != std::string::npos);
    REQUIRE (RuntimeConfig::applySetting (context, "scaling", "fill", true, error));
    CHECK (RuntimeConfig::formatSetting (context, "scaling") == "fill");
    CHECK_FALSE (RuntimeConfig::applySetting (context, "not_a_key", "1", true, error));
}

TEST_CASE ("Runtime config: declarative monitor and background entries apply at startup") {
    char arg0[] = "lwpe";
    char* argv[] = { arg0 };
    ApplicationContext context (1, argv);
    std::string error;

    REQUIRE (RuntimeConfig::applySetting (context, "background", "/tmp/scene-a", true, error));
    CHECK (context.settings.general.defaultBackground == "/tmp/scene-a");
    REQUIRE (RuntimeConfig::applySetting (context, "monitor", "eDP-1, /tmp/scene-b, fill, border", true, error));
    CHECK (context.settings.render.mode == ApplicationContext::DESKTOP_BACKGROUND);
    CHECK (context.settings.general.screenBackgrounds.at ("eDP-1") == "/tmp/scene-b");
    CHECK (
	context.settings.general.screenScalings.at ("eDP-1")
	== WallpaperEngine::Render::WallpaperState::TextureUVsScaling::ZoomFillUVs
    );
    CHECK (context.settings.general.screenClamps.at ("eDP-1") == TextureFlags_ClampUVsBorder);
    CHECK_FALSE (RuntimeConfig::applySetting (context, "monitor", "eDP-1, /tmp/scene-b, bad-scaling", true, error));
}

TEST_CASE ("Runtime config: save updates managed keys and preserves comments and other lines") {
    const auto root = std::filesystem::temp_directory_path () / "lwpe-runtime-config-test";
    std::error_code ec;
    std::filesystem::remove_all (root, ec);
    std::filesystem::create_directories (root, ec);
    const auto path = root / "lwpe.conf";
    {
	std::ofstream out (path);
	out << "# keep this comment\n"
	    << "background = /tmp/scene\n"
	    << "scaling = fill\n"
	    << "position_x = 0\n"
	    << "brightness = 1\n"
	    << "custom_key = keep\n";
    }

    char arg0[] = "lwpe";
    char* argv[] = { arg0 };
    ApplicationContext context (1, argv);
    std::string error;
    REQUIRE (RuntimeConfig::applySetting (context, "position_x", "0.5", false, error));
    REQUIRE (RuntimeConfig::applySetting (context, "brightness", "1.25", false, error));
    REQUIRE (RuntimeConfig::applySetting (context, "flip_x", "true", false, error));
    REQUIRE (RuntimeConfig::applySetting (context, "image_filter", "lutx32_amber", false, error));
    const auto unrelated = path.string () + ".tmp";
    std::ofstream (unrelated) << "preserve";
    REQUIRE (RuntimeConfig::saveConfigFile (path, context, error));
    CHECK (std::filesystem::exists (unrelated));

    std::ifstream input (path);
    std::stringstream buffer;
    buffer << input.rdbuf ();
    const std::string text = buffer.str ();
    CHECK (text.find ("# keep this comment") != std::string::npos);
    CHECK (text.find ("background = /tmp/scene") != std::string::npos);
    CHECK (text.find ("scaling = fill") != std::string::npos);
    CHECK (text.find ("custom_key = keep") != std::string::npos);
    CHECK (text.find ("position_x = 0.5") != std::string::npos);
    CHECK (text.find ("brightness = 1.25") != std::string::npos);
    CHECK (text.find ("flip_x = true") != std::string::npos);
    CHECK (text.find ("image_filter = lutx32_amber") != std::string::npos);

    ApplicationContext second (1, argv);
    const auto parsed = RuntimeConfig::parseConfigText (text);
    for (const auto& entry : parsed.entries) {
	if (RuntimeConfig::isKnownSetting (entry.key)) {
	    REQUIRE (RuntimeConfig::applySetting (second, entry.key, entry.value, true, error));
	}
    }
    CHECK (second.settings.render.positionX == Approx (0.5f));
    CHECK (second.settings.render.brightness == Approx (1.25f));
    CHECK (second.settings.render.flipX);
    CHECK (second.settings.render.imageFilter == "lutx32_amber");
    std::filesystem::remove_all (root, ec);
}

TEST_CASE ("Runtime config: particle category filters parse, apply and format") {
    char arg0[] = "lwpe";
    char* argv[] = { arg0 };
    ApplicationContext context (1, argv);
    std::string error;

    REQUIRE (RuntimeConfig::applySetting (context, "disable_smoke", "true", true, error));
    CHECK (context.settings.general.disableSmokeParticles);
    CHECK (RuntimeConfig::formatSetting (context, "disable_smoke") == "true");
    REQUIRE (RuntimeConfig::applySetting (context, "disable_weather", "1", true, error));
    CHECK (context.settings.general.disableWeatherParticles);
    CHECK (RuntimeConfig::formatSetting (context, "disable_weather") == "true");
    REQUIRE (RuntimeConfig::applySetting (context, "disable_ambient_particles", "false", true, error));
    CHECK_FALSE (context.settings.general.disableAmbientParticles);
    CHECK (RuntimeConfig::formatSetting (context, "disable_ambient_particles") == "false");
    REQUIRE (RuntimeConfig::applySetting (context, "disable_godrays", "on", true, error));
    CHECK (context.settings.general.disableGodrays);
    CHECK (RuntimeConfig::formatSetting (context, "disable_godrays") == "true");
    CHECK_FALSE (RuntimeConfig::applySetting (context, "disable_smoke", "maybe", true, error));
}
