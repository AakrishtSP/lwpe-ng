#include "RuntimeConfig.h"

#include "ApplicationContext.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/VisualEffects.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>
#include <fstream>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>

using namespace WallpaperEngine::Application;
using namespace WallpaperEngine::Render;

namespace {
constexpr const char* WHITESPACE = " \t\r\n";

std::string trim (const std::string_view value) {
    const auto first = value.find_first_not_of (WHITESPACE);
    if (first == std::string_view::npos) {
	return {};
    }
    const auto last = value.find_last_not_of (WHITESPACE);
    return std::string (value.substr (first, last - first + 1));
}

std::string lower (std::string value) {
    std::ranges::transform (value, value.begin (), [] (const unsigned char c) { return std::tolower (c); });
    return value;
}

bool parseBool (const std::string& text, bool& out) {
    const std::string value = lower (trim (text));
    if (value == "true" || value == "1" || value == "yes" || value == "on") {
	out = true;
	return true;
    }
    if (value == "false" || value == "0" || value == "no" || value == "off") {
	out = false;
	return true;
    }
    return false;
}

bool parseFloat (const std::string& text, float& out) {
    const std::string value = trim (text);
    if (value.empty ()) {
	return false;
    }
    errno = 0;
    char* end = nullptr;
    const float parsed = std::strtof (value.c_str (), &end);
    if (errno != 0 || end == value.c_str () || *end != '\0' || !std::isfinite (parsed)) {
	return false;
    }
    out = parsed;
    return true;
}

bool parseInt (const std::string& text, int& out) {
    const std::string value = trim (text);
    if (value.empty ()) {
	return false;
    }
    errno = 0;
    char* end = nullptr;
    const long parsed = std::strtol (value.c_str (), &end, 10);
    if (errno != 0 || end == value.c_str () || *end != '\0' || parsed < INT_MIN || parsed > INT_MAX) {
	return false;
    }
    out = static_cast<int> (parsed);
    return true;
}

bool parseScaling (const std::string& text, WallpaperState::TextureUVsScaling& out) {
    const std::string value = lower (trim (text));
    if (value == "default") {
	out = WallpaperState::TextureUVsScaling::DefaultUVs;
    } else if (value == "stretch") {
	out = WallpaperState::TextureUVsScaling::StretchUVs;
    } else if (value == "fit") {
	out = WallpaperState::TextureUVsScaling::ZoomFitUVs;
    } else if (value == "fill") {
	out = WallpaperState::TextureUVsScaling::ZoomFillUVs;
    } else {
	return false;
    }
    return true;
}

const char* scalingName (const WallpaperState::TextureUVsScaling value) {
    switch (value) {
	case WallpaperState::TextureUVsScaling::StretchUVs:
	    return "stretch";
	case WallpaperState::TextureUVsScaling::ZoomFitUVs:
	    return "fit";
	case WallpaperState::TextureUVsScaling::ZoomFillUVs:
	    return "fill";
	case WallpaperState::TextureUVsScaling::DefaultUVs:
	    return "default";
    }
    return "default";
}

bool parseClamp (const std::string& text, TextureFlags& out) {
    const std::string value = lower (trim (text));
    if (value == "clamp") {
	out = TextureFlags_ClampUVs;
    } else if (value == "border") {
	out = TextureFlags_ClampUVsBorder;
    } else if (value == "repeat") {
	out = TextureFlags_NoFlags;
    } else {
	return false;
    }
    return true;
}

const char* clampName (const TextureFlags value) {
    if (value == TextureFlags_ClampUVs) {
	return "clamp";
    }
    if (value == TextureFlags_ClampUVsBorder) {
	return "border";
    }
    return "repeat";
}

std::vector<std::string> splitComma (const std::string& text) {
    std::vector<std::string> parts;
    std::stringstream stream (text);
    std::string part;
    while (std::getline (stream, part, ',')) {
	parts.push_back (trim (part));
    }
    return parts;
}

std::string formatFloat (const float value) {
    std::ostringstream stream;
    stream << std::setprecision (7) << value;
    return stream.str ();
}

std::string formatBool (const bool value) { return value ? "true" : "false"; }

const std::vector<std::string> LIVE_KEYS = {
    "position_x",   "position_y",      "flip_x",        "flip_y",           "playback_rate", "antialias",
    "image_filter", "filter_strength", "brightness",    "contrast",         "saturation",    "hue_shift",
    "fps",          "volume",          "disable_mouse", "disable_parallax",
};

const std::set<std::string> STARTUP_KEYS = {
    "background",
    "monitor",
    "scaling",
    "clamp",
    "silent",
    "hwdec",
    "disable_particles",
    "disable_smoke",
    "disable_weather",
    "disable_ambient_particles",
    "disable_godrays",
    "no_automute",
    "no_audio_processing",
    "no_fullscreen_pause",
    "fullscreen_pause_only_active",
    "pause_on_any_window",
    "pause_on_tiled_only",
    "fullscreen_pause_ignore_appid",
};
} // namespace

std::filesystem::path RuntimeConfig::defaultConfigPath () {
    if (const char* xdg = std::getenv ("XDG_CONFIG_HOME"); xdg != nullptr && *xdg != '\0') {
	return std::filesystem::path (xdg) / "lwpe-ng" / "lwpe.conf";
    }
    if (const char* home = std::getenv ("HOME"); home != nullptr && *home != '\0') {
	return std::filesystem::path (home) / ".config" / "lwpe-ng" / "lwpe.conf";
    }
    return {};
}

std::string RuntimeConfig::normalizeKey (std::string_view input) {
    std::string result = trim (input);
    result = lower (std::move (result));
    std::replace (result.begin (), result.end (), '-', '_');
    return result;
}

RuntimeConfig::ParseResult RuntimeConfig::parseConfigText (const std::string& text) {
    ParseResult result;
    std::istringstream stream (text);
    std::string raw;
    int lineNumber = 0;

    while (std::getline (stream, raw)) {
	++lineNumber;
	const std::string line = trim (raw);
	if (line.empty () || line.front () == '#') {
	    continue;
	}
	const auto equals = line.find ('=');
	if (equals == std::string::npos) {
	    result.errors.push_back ("line " + std::to_string (lineNumber) + ": expected key = value");
	    continue;
	}
	const std::string key = normalizeKey (line.substr (0, equals));
	if (key.empty ()) {
	    result.errors.push_back ("line " + std::to_string (lineNumber) + ": missing key");
	    continue;
	}
	bool validKey = true;
	for (const char c : key) {
	    if (!(std::isalnum (static_cast<unsigned char> (c)) || c == '_')) {
		result.errors.push_back ("line " + std::to_string (lineNumber) + ": invalid key '" + key + "'");
		validKey = false;
		break;
	    }
	}
	if (validKey) {
	    result.entries.push_back ({ lineNumber, key, trim (line.substr (equals + 1)) });
	}
    }
    return result;
}

bool RuntimeConfig::isKnownSetting (const std::string& key) {
    return isLiveSetting (key) || STARTUP_KEYS.contains (key);
}

bool RuntimeConfig::isLiveSetting (const std::string& key) {
    return std::find (LIVE_KEYS.begin (), LIVE_KEYS.end (), key) != LIVE_KEYS.end ();
}

std::vector<std::string> RuntimeConfig::liveSettingKeys () { return LIVE_KEYS; }

bool RuntimeConfig::applySetting (
    ApplicationContext& context, const std::string& rawKey, const std::string& rawValue, const bool allowStartupOnly,
    std::string& error
) {
    const std::string key = normalizeKey (rawKey);
    const std::string value = trim (rawValue);
    auto& settings = context.settings;
    auto fail = [&error] (const std::string& message) {
	error = message;
	return false;
    };

    if (!isKnownSetting (key)) {
	return fail ("unknown setting '" + key + "'");
    }
    if (!allowStartupOnly && !isLiveSetting (key)) {
	return fail ("setting '" + key + "' requires a restart");
    }

    if (key == "position_x") {
	float parsed = 0.0f;
	if (!parseFloat (value, parsed)) {
	    return fail ("invalid number for position_x: " + value);
	}
	settings.render.positionX = VisualEffects::clampPosition (parsed);
    } else if (key == "position_y") {
	float parsed = 0.0f;
	if (!parseFloat (value, parsed)) {
	    return fail ("invalid number for position_y: " + value);
	}
	settings.render.positionY = VisualEffects::clampPosition (parsed);
    } else if (key == "flip_x" || key == "flip_y") {
	bool parsed = false;
	if (!parseBool (value, parsed)) {
	    return fail ("invalid boolean for " + key + ": " + value);
	}
	if (key == "flip_x") {
	    settings.render.flipX = parsed;
	} else {
	    settings.render.flipY = parsed;
	}
    } else if (key == "playback_rate") {
	float parsed = 0.0f;
	if (!parseFloat (value, parsed)) {
	    return fail ("invalid number for playback_rate: " + value);
	}
	settings.render.playbackRate = VisualEffects::clampPlaybackRate (parsed);
    } else if (key == "antialias") {
	const std::string mode = lower (value);
	if (mode == "fxaa" || mode == "on" || mode == "true" || mode == "1") {
	    settings.render.fxaa = true;
	} else if (mode == "off" || mode == "none" || mode == "false" || mode == "0") {
	    settings.render.fxaa = false;
	} else {
	    return fail ("invalid antialias mode: " + value + " (expected off or fxaa)");
	}
    } else if (key == "image_filter") {
	settings.render.imageFilter = VisualEffects::normalizeImageFilterName (value);
    } else if (key == "filter_strength") {
	float parsed = 0.0f;
	if (!parseFloat (value, parsed)) {
	    return fail ("invalid number for filter_strength: " + value);
	}
	settings.render.filterStrength = VisualEffects::clampUnit (parsed);
    } else if (key == "brightness" || key == "contrast" || key == "saturation") {
	float parsed = 0.0f;
	if (!parseFloat (value, parsed)) {
	    return fail ("invalid number for " + key + ": " + value);
	}
	const float safe = std::max (0.0f, parsed);
	if (key == "brightness") {
	    settings.render.brightness = safe;
	} else if (key == "contrast") {
	    settings.render.contrast = safe;
	} else {
	    settings.render.saturation = safe;
	}
    } else if (key == "hue_shift") {
	float parsed = 0.0f;
	if (!parseFloat (value, parsed)) {
	    return fail ("invalid number for hue_shift: " + value);
	}
	settings.render.hueShift = parsed;
    } else if (key == "fps") {
	int parsed = 0;
	if (!parseInt (value, parsed)) {
	    return fail ("invalid integer for fps: " + value);
	}
	settings.render.maximumFPS = std::max (1, parsed);
    } else if (key == "volume") {
	int parsed = 0;
	if (!parseInt (value, parsed)) {
	    return fail ("invalid integer for volume: " + value);
	}
	settings.audio.volume = std::clamp (parsed, 0, 128);
    } else if (key == "disable_mouse" || key == "disable_parallax") {
	bool parsed = false;
	if (!parseBool (value, parsed)) {
	    return fail ("invalid boolean for " + key + ": " + value);
	}
	if (key == "disable_mouse") {
	    settings.mouse.enabled = !parsed;
	} else {
	    settings.mouse.disableparallax = parsed;
	}
    } else if (key == "background") {
	if (value.empty ()) {
	    return fail ("background cannot be empty");
	}
	settings.general.defaultBackground = ApplicationContext::translateBackground (value);
    } else if (key == "monitor") {
	const auto parts = splitComma (value);
	if (parts.size () < 2 || parts.size () > 4 || parts[0].empty () || parts[1].empty ()) {
	    return fail ("monitor expects: screen, background [, scaling [, clamp]]");
	}
	WallpaperState::TextureUVsScaling scaling = settings.render.window.scalingMode;
	TextureFlags clamp = settings.render.window.clamp;
	const bool hasScaling = parts.size () >= 3 && !parts[2].empty ();
	const bool hasClamp = parts.size () >= 4 && !parts[3].empty ();
	if (hasScaling && !parseScaling (parts[2], scaling)) {
	    return fail ("invalid scaling for monitor: " + parts[2]);
	}
	if (hasClamp && !parseClamp (parts[3], clamp)) {
	    return fail ("invalid clamp for monitor: " + parts[3]);
	}
	const auto backgroundPath = ApplicationContext::translateBackground (parts[1]);
	settings.render.mode = ApplicationContext::DESKTOP_BACKGROUND;
	settings.general.screenBackgrounds[parts[0]] = backgroundPath;
	if (hasScaling) {
	    settings.general.screenScalings[parts[0]] = scaling;
	} else {
	    settings.general.screenScalings.erase (parts[0]);
	}
	if (hasClamp) {
	    settings.general.screenClamps[parts[0]] = clamp;
	} else {
	    settings.general.screenClamps.erase (parts[0]);
	}
	if (settings.general.defaultBackground.empty ()) {
	    settings.general.defaultBackground = backgroundPath;
	}
    } else if (key == "scaling") {
	if (!parseScaling (value, settings.render.window.scalingMode)) {
	    return fail ("invalid scaling mode: " + value);
	}
    } else if (key == "clamp") {
	if (!parseClamp (value, settings.render.window.clamp)) {
	    return fail ("invalid clamp mode: " + value);
	}
    } else if (key == "silent") {
	bool parsed = false;
	if (!parseBool (value, parsed)) {
	    return fail ("invalid boolean for silent: " + value);
	}
	settings.audio.enabled = !parsed;
    } else if (key == "hwdec") {
	const std::string mode = lower (value);
	if (mode != "auto" && mode != "nvdec-copy" && mode != "vaapi" && mode != "vaapi-copy" && mode != "no") {
	    return fail ("invalid hwdec mode: " + value);
	}
	settings.render.hwdec = mode;
    } else if (
	key == "no_automute" || key == "no_audio_processing" || key == "no_fullscreen_pause"
	|| key == "fullscreen_pause_only_active" || key == "pause_on_any_window" || key == "pause_on_tiled_only"
	|| key == "disable_particles" || key == "disable_smoke" || key == "disable_weather"
	|| key == "disable_ambient_particles" || key == "disable_godrays"
    ) {
	bool parsed = false;
	if (!parseBool (value, parsed)) {
	    return fail ("invalid boolean for " + key + ": " + value);
	}
	if (key == "no_automute") {
	    settings.audio.automute = !parsed;
	} else if (key == "no_audio_processing") {
	    settings.audio.audioprocessing = !parsed;
	} else if (key == "no_fullscreen_pause") {
	    settings.render.pauseOnFullscreen = !parsed;
	} else if (key == "fullscreen_pause_only_active") {
	    settings.render.pauseOnFullscreenOnlyWhenActive = parsed;
	} else if (key == "pause_on_any_window") {
	    settings.render.pauseOnAnyWindow = parsed;
	} else if (key == "pause_on_tiled_only") {
	    settings.render.pauseOnAnyWindowTiledOnly = parsed;
	} else if (key == "disable_smoke") {
	    settings.general.disableSmokeParticles = parsed;
	} else if (key == "disable_weather") {
	    settings.general.disableWeatherParticles = parsed;
	} else if (key == "disable_ambient_particles") {
	    settings.general.disableAmbientParticles = parsed;
	} else if (key == "disable_godrays") {
	    settings.general.disableGodrays = parsed;
	} else {
	    settings.general.disableParticles = parsed;
	}
    } else if (key == "fullscreen_pause_ignore_appid") {
	settings.render.fullscreenPauseIgnoreAppIds.clear ();
	for (const auto& part : splitComma (value)) {
	    if (!part.empty ()) {
		settings.render.fullscreenPauseIgnoreAppIds.push_back (part);
	    }
	}
    }
    return true;
}

std::optional<std::string> RuntimeConfig::formatSetting (const ApplicationContext& context, const std::string& rawKey) {
    const std::string key = normalizeKey (rawKey);
    const auto& settings = context.settings;

    if (key == "position_x") {
	return formatFloat (settings.render.positionX);
    }
    if (key == "position_y") {
	return formatFloat (settings.render.positionY);
    }
    if (key == "flip_x") {
	return formatBool (settings.render.flipX);
    }
    if (key == "flip_y") {
	return formatBool (settings.render.flipY);
    }
    if (key == "playback_rate") {
	return formatFloat (settings.render.playbackRate);
    }
    if (key == "antialias") {
	return settings.render.fxaa ? "fxaa" : "off";
    }
    if (key == "image_filter") {
	return settings.render.imageFilter;
    }
    if (key == "filter_strength") {
	return formatFloat (settings.render.filterStrength);
    }
    if (key == "brightness") {
	return formatFloat (settings.render.brightness);
    }
    if (key == "contrast") {
	return formatFloat (settings.render.contrast);
    }
    if (key == "saturation") {
	return formatFloat (settings.render.saturation);
    }
    if (key == "hue_shift") {
	return formatFloat (settings.render.hueShift);
    }
    if (key == "fps") {
	return std::to_string (settings.render.maximumFPS);
    }
    if (key == "volume") {
	return std::to_string (settings.audio.volume);
    }
    if (key == "disable_mouse") {
	return formatBool (!settings.mouse.enabled);
    }
    if (key == "disable_parallax") {
	return formatBool (settings.mouse.disableparallax);
    }
    if (key == "background") {
	return settings.general.defaultBackground.string ();
    }
    if (key == "scaling") {
	return scalingName (settings.render.window.scalingMode);
    }
    if (key == "clamp") {
	return clampName (settings.render.window.clamp);
    }
    if (key == "silent") {
	return formatBool (!settings.audio.enabled);
    }
    if (key == "hwdec") {
	return settings.render.hwdec;
    }
    if (key == "disable_particles") {
	return formatBool (settings.general.disableParticles);
    }
    if (key == "disable_smoke") {
	return formatBool (settings.general.disableSmokeParticles);
    }
    if (key == "disable_weather") {
	return formatBool (settings.general.disableWeatherParticles);
    }
    if (key == "disable_ambient_particles") {
	return formatBool (settings.general.disableAmbientParticles);
    }
    if (key == "disable_godrays") {
	return formatBool (settings.general.disableGodrays);
    }
    if (key == "no_automute") {
	return formatBool (!settings.audio.automute);
    }
    if (key == "no_audio_processing") {
	return formatBool (!settings.audio.audioprocessing);
    }
    if (key == "no_fullscreen_pause") {
	return formatBool (!settings.render.pauseOnFullscreen);
    }
    if (key == "fullscreen_pause_only_active") {
	return formatBool (settings.render.pauseOnFullscreenOnlyWhenActive);
    }
    if (key == "pause_on_any_window") {
	return formatBool (settings.render.pauseOnAnyWindow);
    }
    if (key == "pause_on_tiled_only") {
	return formatBool (settings.render.pauseOnAnyWindowTiledOnly);
    }
    if (key == "fullscreen_pause_ignore_appid") {
	std::string joined;
	for (const auto& part : settings.render.fullscreenPauseIgnoreAppIds) {
	    if (!joined.empty ()) {
		joined += ",";
	    }
	    joined += part;
	}
	return joined;
    }
    if (key == "monitor") {
	return std::nullopt;
    }
    return std::nullopt;
}

bool RuntimeConfig::saveConfigFile (
    const std::filesystem::path& path, const ApplicationContext& context, std::string& error
) {
    if (path.empty ()) {
	error = "no config file path is available";
	return false;
    }

    std::map<std::string, std::string> values;
    for (const auto& key : LIVE_KEYS) {
	if (const auto formatted = formatSetting (context, key); formatted.has_value ()) {
	    values[key] = *formatted;
	}
    }

    std::vector<std::string> inputLines;
    if (std::filesystem::exists (path)) {
	std::ifstream input (path);
	if (!input.is_open ()) {
	    error = "cannot read config file " + path.string ();
	    return false;
	}
	std::string line;
	while (std::getline (input, line)) {
	    inputLines.push_back (line);
	}
	if (input.bad ()) {
	    error = "failed while reading config file " + path.string ();
	    return false;
	}
    }

    std::vector<std::string> outputLines;
    std::set<std::string> written;
    for (const auto& line : inputLines) {
	const std::string trimmed = trim (line);
	if (trimmed.empty () || trimmed.front () == '#') {
	    outputLines.push_back (line);
	    continue;
	}
	const auto equals = line.find ('=');
	if (equals == std::string::npos) {
	    outputLines.push_back (line);
	    continue;
	}
	const std::string key = normalizeKey (line.substr (0, equals));
	const auto valueIt = values.find (key);
	if (valueIt == values.end ()) {
	    outputLines.push_back (line);
	    continue;
	}
	if (written.insert (key).second) {
	    outputLines.push_back (valueIt->second.empty () ? key + " =" : key + " = " + valueIt->second);
	}
    }
    for (const auto& key : LIVE_KEYS) {
	if (!written.contains (key)) {
	    const auto& value = values[key];
	    outputLines.push_back (value.empty () ? key + " =" : key + " = " + value);
	}
    }

    std::error_code ec;
    if (const auto parent = path.parent_path (); !parent.empty ()) {
	std::filesystem::create_directories (parent, ec);
	if (ec) {
	    error = "cannot create config directory " + parent.string () + ": " + ec.message ();
	    return false;
	}
    }

    auto temporary = path.string () + ".tmp.XXXXXX";
    const int fd = mkstemp (temporary.data ());
    if (fd < 0) {
	error = "cannot create temporary config file for " + path.string ();
	return false;
    }
    auto* output = fdopen (fd, "w");
    if (!output) {
	close (fd);
	std::filesystem::remove (temporary, ec);
	error = "cannot write config file " + path.string ();
	return false;
    }
    for (const auto& line : outputLines) {
	std::fwrite (line.data (), 1, line.size (), output);
	std::fputc ('\n', output);
    }
    const bool failed = std::ferror (output);
    if (std::fclose (output) != 0 || failed) {
	std::filesystem::remove (temporary, ec);
	error = "failed while writing config file " + path.string ();
	return false;
    }
    std::filesystem::rename (temporary, path, ec);
    if (ec) {
	std::filesystem::remove (temporary, ec);
	error = "cannot replace config file " + path.string ();
	return false;
    }
    return true;
}
