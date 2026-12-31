#include "ApplicationContext.h"

#include "RuntimeConfig.h"
#include "Steam/FileSystem/FileSystem.h"
#include "WallpaperEngine/Data/JSON.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/VisualEffects.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string_view>

#include <argparse/argparse.hpp>

#define WORKSHOP_APP_ID 431960
#define APP_DIRECTORY "wallpaper_engine"

namespace {
float parseFloatOption (const char* option, const std::string& value) {
    try {
	size_t consumed = 0;
	const float parsed = std::stof (value, &consumed);
	if (consumed != value.size () || !std::isfinite (parsed)) {
	    sLog.exception ("Invalid numeric value for ", option, ": ", value);
	}
	return parsed;
    } catch (const std::invalid_argument&) {
	sLog.exception ("Invalid numeric value for ", option, ": ", value);
    } catch (const std::out_of_range&) {
	sLog.exception ("Out-of-range numeric value for ", option, ": ", value);
    }
    return 0.0f;
}
} // namespace

using namespace WallpaperEngine::Application;
using WallpaperEngine::Data::JSON::JSON;

std::filesystem::path ApplicationContext::resolvePlaylistItemPath (const std::string& raw) const {
    if (raw.empty ()) {
	return {};
    }

    std::string cleaned = raw;

    constexpr std::string_view windowsPrefix = "\\\\?\\";

    if (cleaned.rfind (windowsPrefix, 0) == 0) {
	cleaned = cleaned.substr (windowsPrefix.length ());
    }

    std::replace (cleaned.begin (), cleaned.end (), '\\', '/');

    if (cleaned.size () > 1 && cleaned[1] == ':') {
	cleaned = cleaned.substr (2);
    }

    if (!cleaned.empty () && cleaned.front () != '/') {
	cleaned.insert (cleaned.begin (), '/');
    }

    std::filesystem::path path = std::filesystem::path (cleaned).lexically_normal ();

    if (std::filesystem::is_regular_file (path)) {
	path = path.parent_path ();
    }

    return path;
}

std::filesystem::path ApplicationContext::configFilePath () const {
    try {
	return Steam::FileSystem::appDirectory (APP_DIRECTORY, "") / "config.json";
    } catch (std::runtime_error&) {
	sLog.exception ("Cannot locate wallpaper engine installation to read config.json");
	return {};
    }
}

std::optional<JSON> ApplicationContext::parseConfigJson (const std::filesystem::path& path) const {
    if (path.empty ()) {
	return std::nullopt;
    }

    std::ifstream configFile (path);

    if (!configFile.is_open ()) {
	sLog.exception ("Cannot open wallpaper engine config file at ", path);
	return std::nullopt;
    }

    try {
	return JSON::parse (configFile);
    } catch (const std::exception& e) {
	sLog.error ("Failed parsing wallpaper engine config.json: ", e.what ());
	return std::nullopt;
    }
}

std::optional<ApplicationContext::PlaylistDefinition>
ApplicationContext::buildPlaylistDefinition (const JSON& playlistJson, const std::string& fallbackName) const {
    PlaylistDefinition definition;
    definition.name = playlistJson.optional<std::string> ("name", fallbackName);
    definition.settings = this->parsePlaylistSettings (playlistJson);
    definition.items
	= this->collectPlaylistItems (playlistJson, definition.name.empty () ? fallbackName : definition.name);

    if (definition.items.empty ()) {
	return std::nullopt;
    }

    if (definition.name.empty ()) {
	if (fallbackName.empty ()) {
	    sLog.error ("Skipping playlist with no name");
	    return std::nullopt;
	}

	definition.name = fallbackName;
    }

    return definition;
}

uint32_t ApplicationContext::playlistDelaySeconds (const uint32_t delay, const std::string& timeunit) {
    std::string unit = timeunit;
    std::ranges::transform (unit, unit.begin (), [] (const unsigned char c) { return std::tolower (c); });

    uint64_t multiplier = 60;

    if (unit == "seconds" || unit == "second" || unit == "sec" || unit == "s") {
	multiplier = 1;
    } else if (unit == "hours" || unit == "hour" || unit == "hr" || unit == "h") {
	multiplier = 3600;
    } else if (!unit.empty () && unit != "minutes" && unit != "minute" && unit != "min" && unit != "m") {
	sLog.error ("Unknown playlist timeunit \"", timeunit, "\", treating the delay as minutes");
    }

    const uint64_t seconds = std::clamp<uint64_t> (static_cast<uint64_t> (delay) * multiplier, 1, UINT32_MAX);
    return static_cast<uint32_t> (seconds);
}

ApplicationContext::PlaylistSettings ApplicationContext::parsePlaylistSettings (const JSON& playlistJson) const {
    PlaylistSettings settings;
    const auto settingsJson = playlistJson.optional ("settings");
    const uint32_t delay = settingsJson ? settingsJson->optional<uint32_t> ("delay", 60) : 60;
    const std::string timeunit = settingsJson ? settingsJson->optional<std::string> ("timeunit", "minutes") : "minutes";
    settings.delaySeconds = playlistDelaySeconds (delay, timeunit);
    settings.mode = settingsJson ? settingsJson->optional<std::string> ("mode", "timer") : "timer";
    settings.order = settingsJson ? settingsJson->optional<std::string> ("order", "sequential") : "sequential";
    settings.updateOnPause = settingsJson ? settingsJson->optional<bool> ("updateonpause", false) : false;
    settings.videoSequence = settingsJson ? settingsJson->optional<bool> ("videosequence", false) : false;
    return settings;
}

std::vector<std::filesystem::path>
ApplicationContext::collectPlaylistItems (const JSON& playlistJson, const std::string& name) const {
    std::vector<std::filesystem::path> items;
    const auto jsonItems = playlistJson.optional ("items");

    if (!jsonItems.has_value () || !jsonItems->is_array ()) {
	sLog.error ("Skipping playlist ", name, ": missing items");
	return items;
    }

    for (const auto& rawItem : *jsonItems) {
	if (!rawItem.is_string ()) {
	    continue;
	}

	auto resolvedPath = this->resolvePlaylistItemPath (rawItem.get<std::string> ());

	if (resolvedPath.empty ()) {
	    continue;
	}

	if (!std::filesystem::exists (resolvedPath)) {
	    sLog.error ("Skipping playlist item not found: ", resolvedPath.string ());
	    continue;
	}

	items.push_back (resolvedPath);
    }

    if (items.empty ()) {
	sLog.error ("Skipping playlist ", name, ": no usable items found");
    }

    return items;
}

void ApplicationContext::registerPlaylist (PlaylistDefinition&& definition) {
    this->m_configPlaylists.insert_or_assign (definition.name, std::move (definition));
}

void ApplicationContext::loadPlaylistsFromConfig () {
    if (this->m_loadedConfigPlaylists) {
	return;
    }

    this->m_loadedConfigPlaylists = true;

    const auto configPath = this->configFilePath ();
    const auto root = this->parseConfigJson (configPath);
    if (!root.has_value ()) {
	return;
    }

    const auto steamUser = root->optional ("steamuser");

    if (!steamUser.has_value ()) {
	sLog.exception ("Cannot find steamuser section in config.json");
    }

    auto addPlaylist = [this] (const JSON& playlistJson, const std::string& fallbackName) {
	auto definition = this->buildPlaylistDefinition (playlistJson, fallbackName);
	if (!definition) {
	    return;
	}
	this->registerPlaylist (std::move (*definition));
    };

    if (const auto general = steamUser->optional ("general")) {
	if (const auto playlists = general->optional ("playlists")) {
	    for (const auto& playlist : *playlists) {
		try {
		    addPlaylist (playlist, playlist.optional<std::string> ("name", ""));
		} catch (const std::exception& e) {
		    sLog.error ("Failed parsing playlist: ", e.what ());
		}
	    }
	}
    }

    if (const auto wallpaperConfig = steamUser->optional ("wallpaperconfig")) {
	if (const auto selected = wallpaperConfig->optional ("selectedwallpapers")) {
	    for (const auto& entry : selected->items ()) {
		const auto playlist = entry.value ().optional ("playlist");

		if (!playlist.has_value ()) {
		    continue;
		}

		try {
		    addPlaylist (*playlist, entry.key ());
		} catch (const std::exception& e) {
		    sLog.error ("Failed parsing playlist for ", entry.key (), ": ", e.what ());
		}
	    }
	}
    }
}

const ApplicationContext::PlaylistDefinition& ApplicationContext::getPlaylistFromConfig (const std::string& name) {
    if (!this->m_loadedConfigPlaylists) {
	this->loadPlaylistsFromConfig ();
    }

    const auto cur = this->m_configPlaylists.find (name);

    if (cur == this->m_configPlaylists.end ()) {
	std::string available;

	for (auto it = this->m_configPlaylists.begin (); it != this->m_configPlaylists.end (); ++it) {
	    available += it->first;
	    if (std::next (it) != this->m_configPlaylists.end ()) {
		available += ", ";
	    }
	}

	const std::string availableText = available.empty () ? "" : std::string (". Available: ") + available;

	sLog.exception ("Playlist not found in config.json: ", name, availableText);
	throw std::runtime_error ("Playlist not found: " + name);
    }

    return cur->second;
}

ApplicationContext::ApplicationContext (int argc, char* argv[]) : m_argc (argc), m_argv (argv) { }

void ApplicationContext::loadSettingsFromArgv () {
    std::string lastScreen;
    bool cliScreenArgSeen = false;

    this->resolveConfigPathFromArgv ();

    argparse::ArgumentParser program ("linux-wallpaperengine", "0.0", argparse::default_arguments::help);

    auto& backgroundGroup = program.add_group ("Background options");
    auto& backgroundMode = backgroundGroup.add_mutually_exclusive_group (false);

    backgroundGroup.add_argument ("background id")
	.help ("The background to use as default for screens with no background specified")
	.default_value ("")
	.action ([this] (const std::string& value) -> void {
	    if (!value.empty ()) {
		this->settings.general.defaultBackground = translateBackground (value);
	    }
	});

    backgroundMode.add_argument ("-w", "--window")
	.help ("Window geometry to use for the given screen")
	.action ([this] (const std::string& value) -> void {
	    if (this->m_configHasMonitorEntries) {
		this->clearConfigScreensFromConfig ();
		this->settings.render.mode = NORMAL_WINDOW;
	    }
	    if (this->settings.render.mode == DESKTOP_BACKGROUND) {
		sLog.exception ("Cannot run in both background and window mode");
	    }
	    if (this->settings.render.mode == EXPLICIT_WINDOW) {
		sLog.exception ("Only one window at a time can be specified in explicit window mode");
	    }

	    this->settings.render.mode = EXPLICIT_WINDOW;

	    if (value.empty ()) {
		sLog.exception ("Window geometry cannot be empty");
	    }

	    const char* str = value.c_str ();
	    const char* delim1 = strchr (str, 'x');
	    const char* delim2 = delim1 ? strchr (delim1 + 1, 'x') : nullptr;
	    const char* delim3 = delim2 ? strchr (delim2 + 1, 'x') : nullptr;

	    if (delim1 == nullptr || delim2 == nullptr || delim3 == nullptr) {
		sLog.exception ("Window geometry must be in the format: XxYxWxH");
	    }

	    this->settings.render.window.geometry.x = strtol (str, nullptr, 10);
	    this->settings.render.window.geometry.y = strtol (delim1 + 1, nullptr, 10);
	    this->settings.render.window.geometry.z = strtol (delim2 + 1, nullptr, 10);
	    this->settings.render.window.geometry.w = strtol (delim3 + 1, nullptr, 10);
	})
	.append ();
    backgroundMode.add_argument ("-r", "--screen-root")
	.help ("The screen the following settings will have an effect on")
	.action ([this, &lastScreen, &cliScreenArgSeen] (const std::string& value) -> void {
	    if (!cliScreenArgSeen) {
		this->clearConfigScreensFromConfig ();
		cliScreenArgSeen = true;
	    }
	    if (this->settings.general.screenBackgrounds.find (value)
		!= this->settings.general.screenBackgrounds.end ()) {
		sLog.exception ("Cannot specify the same screen more than once: ", value);
	    }
	    for (const auto& group : this->settings.general.spanGroups) {
		if (std::find (group.screens.begin (), group.screens.end (), value) != group.screens.end ()) {
		    sLog.exception ("--screen-root: screen '", value, "' already belongs to a span group");
		}
	    }
	    if (this->settings.render.mode == EXPLICIT_WINDOW) {
		sLog.exception ("Cannot run in both background and window mode");
	    }

	    this->settings.render.mode = DESKTOP_BACKGROUND;
	    lastScreen = value;
	    this->settings.general.screenBackgrounds[lastScreen] = "";
	    this->settings.general.screenScalings[lastScreen] = this->settings.render.window.scalingMode;
	    this->settings.general.screenClamps[lastScreen] = this->settings.render.window.clamp;
	})
	.append ();
    backgroundGroup.add_argument ("--screen-span")
	.help ("Comma-separated list of screens to span a single wallpaper across")
	.action ([this, &lastScreen, &cliScreenArgSeen] (const std::string& value) -> void {
	    if (!cliScreenArgSeen) {
		this->clearConfigScreensFromConfig ();
		cliScreenArgSeen = true;
	    }
	    if (this->settings.render.mode == EXPLICIT_WINDOW) {
		sLog.exception ("Cannot run in both background and window mode");
	    }

	    this->settings.render.mode = DESKTOP_BACKGROUND;

	    SpanGroup group;
	    std::string screen;
	    std::istringstream ss (value);

	    while (std::getline (ss, screen, ',')) {
		if (screen.empty ()) {
		    continue;
		}
		if (this->settings.general.screenBackgrounds.find (screen)
		    != this->settings.general.screenBackgrounds.end ()) {
		    sLog.exception ("--screen-span: screen '", screen, "' is already configured individually");
		}
		// reject duplicates within this group
		if (std::find (group.screens.begin (), group.screens.end (), screen) != group.screens.end ()) {
		    sLog.exception ("--screen-span: duplicate screen name '", screen, "'");
		}
		// reject screens already claimed by another span group
		for (const auto& existing : this->settings.general.spanGroups) {
		    if (std::find (existing.screens.begin (), existing.screens.end (), screen)
			!= existing.screens.end ()) {
			sLog.exception ("--screen-span: screen '", screen, "' already belongs to another span group");
		    }
		}
		group.screens.push_back (screen);
	    }

	    if (group.screens.size () < 2) {
		sLog.exception ("--screen-span requires at least two comma-separated screen names");
	    }

	    group.scaling = this->settings.render.window.scalingMode;
	    group.clamp = this->settings.render.window.clamp;
	    this->settings.general.spanGroups.push_back (std::move (group));
	    // set lastScreen to a synthetic name so --bg/--scaling/--clamp can target this group
	    lastScreen = "span:" + value;
	    // register the synthetic name in screenBackgrounds so the rest of the pipeline sees it
	    this->settings.general.screenBackgrounds[lastScreen] = "";
	})
	.append ();
    backgroundGroup.add_argument ("-b", "--bg")
	.help ("After --screen-root or --screen-span, specifies the background to use")
	.action ([this, &lastScreen] (const std::string& value) -> void {
	    this->settings.general.screenBackgrounds[lastScreen] = translateBackground (value);
	    // set the default background to the last one used
	    this->settings.general.defaultBackground = translateBackground (value);
	    // if this targets a span group, update the group's background too
	    if (lastScreen.rfind ("span:", 0) == 0 && !this->settings.general.spanGroups.empty ()) {
		this->settings.general.spanGroups.back ().background = translateBackground (value);
	    }
	})
	.append ();
    backgroundGroup.add_argument ("--playlist")
	.help (
	    "Uses a playlist from wallpaper engine's config.json. If used after --screen-root it is applied to that "
	    "screen, otherwise it is used in window mode."
	)
	.action ([this, &lastScreen] (const std::string& value) -> void {
	    const auto& playlist = this->getPlaylistFromConfig (value);

	    if (lastScreen.empty ()) {
		this->settings.general.defaultPlaylist = playlist;
		if (this->settings.general.defaultBackground.empty () && !playlist.items.empty ()) {
		    this->settings.general.defaultBackground = playlist.items.front ();
		}
	    } else {
		this->settings.general.screenPlaylists[lastScreen] = playlist;
		if (!playlist.items.empty ()) {
		    this->settings.general.screenBackgrounds[lastScreen] = playlist.items.front ();
		}

		if (this->settings.general.defaultBackground.empty () && !playlist.items.empty ()) {
		    this->settings.general.defaultBackground = playlist.items.front ();
		}
	    }
	})
	.append ();
    backgroundGroup.add_argument ("--scaling")
	.help (
	    "Scaling mode to use when rendering the background, this applies to the previous --window, --screen-root, "
	    "or --screen-span output, or the default background if no other background is specified"
	)
	.choices ("stretch", "fit", "fill", "default")
	.action ([this, &lastScreen] (const std::string& value) -> void {
	    WallpaperEngine::Render::WallpaperState::TextureUVsScaling mode;

	    if (value == "stretch") {
		mode = WallpaperEngine::Render::WallpaperState::TextureUVsScaling::StretchUVs;
	    } else if (value == "fit") {
		mode = WallpaperEngine::Render::WallpaperState::TextureUVsScaling::ZoomFitUVs;
	    } else if (value == "fill") {
		mode = WallpaperEngine::Render::WallpaperState::TextureUVsScaling::ZoomFillUVs;
	    } else if (value == "default") {
		mode = WallpaperEngine::Render::WallpaperState::TextureUVsScaling::DefaultUVs;
	    } else {
		sLog.exception ("Invalid scaling mode: ", value);
	    }

	    if (this->settings.render.mode == DESKTOP_BACKGROUND) {
		this->settings.general.screenScalings[lastScreen] = mode;
		// also update span group if targeting one
		if (lastScreen.rfind ("span:", 0) == 0 && !this->settings.general.spanGroups.empty ()) {
		    this->settings.general.spanGroups.back ().scaling = mode;
		}
	    } else {
		this->settings.render.window.scalingMode = mode;
	    }
	})
	.append ();
    backgroundGroup.add_argument ("--clamp")
	.help (
	    "Clamp mode to use when rendering the background, this applies to the previous --window, --screen-root, "
	    "or --screen-span output, or the default background if no other background is specified"
	)
	.choices ("clamp", "border", "repeat")
	.action ([this, &lastScreen] (const std::string& value) -> void {
	    TextureFlags flags;

	    if (value == "clamp") {
		flags = TextureFlags_ClampUVs;
	    } else if (value == "border") {
		flags = TextureFlags_ClampUVsBorder;
	    } else if (value == "repeat") {
		flags = TextureFlags_NoFlags;
	    } else {
		sLog.exception ("Invalid clamp mode: ", value);
	    }

	    if (this->settings.render.mode == DESKTOP_BACKGROUND) {
		this->settings.general.screenClamps[lastScreen] = flags;
		// also update span group if targeting one
		if (lastScreen.rfind ("span:", 0) == 0 && !this->settings.general.spanGroups.empty ()) {
		    this->settings.general.spanGroups.back ().clamp = flags;
		}
	    } else {
		this->settings.render.window.clamp = flags;
	    }
	})
	.append ();

    backgroundGroup.add_argument ("--layer")
	.help (
	    "Wayland-only: which wlr-layer-shell layer to anchor the wallpaper to "
	    "(background, bottom, top, overlay). Default: bottom. "
	    "Use 'background' on niri to pair with the `place-within-backdrop` layer-rule, "
	    "otherwise the wallpaper will be cloned to every workspace in the overview."
	)
	.choices ("background", "bottom", "top", "overlay")
	.default_value (std::string ("bottom"))
	.action ([this] (const std::string& value) -> void {
	    if (value == "background") {
		this->settings.render.wayland.layer = WAYLAND_LAYER_BACKGROUND;
	    } else if (value == "bottom") {
		this->settings.render.wayland.layer = WAYLAND_LAYER_BOTTOM;
	    } else if (value == "top") {
		this->settings.render.wayland.layer = WAYLAND_LAYER_TOP;
	    } else if (value == "overlay") {
		this->settings.render.wayland.layer = WAYLAND_LAYER_OVERLAY;
	    } else {
		sLog.exception ("Invalid wlr-layer-shell layer: ", value);
	    }
	});

    auto& visualGroup = program.add_group ("Visual options");

    visualGroup.add_argument ("--position-x")
	.help ("Horizontal image offset as a fraction of the output width (-1 to 1)")
	.default_value ("0")
	.action ([this] (const std::string& value) -> void {
	    this->settings.render.positionX
		= WallpaperEngine::Render::VisualEffects::clampPosition (parseFloatOption ("--position-x", value));
	});

    visualGroup.add_argument ("--position-y")
	.help ("Vertical image offset as a fraction of the output height (-1 to 1, positive moves down)")
	.default_value ("0")
	.action ([this] (const std::string& value) -> void {
	    this->settings.render.positionY
		= WallpaperEngine::Render::VisualEffects::clampPosition (parseFloatOption ("--position-y", value));
	});

    visualGroup.add_argument ("--flip-x")
	.help ("Mirror the rendered image horizontally")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.render.flipX = true; });

    visualGroup.add_argument ("--flip-y")
	.help ("Mirror the rendered image vertically")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.render.flipY = true; });

    visualGroup.add_argument ("--playback-rate")
	.help ("Playback speed multiplier for scenes and videos (1 = normal, 0.5 = half speed, 2 = double)")
	.default_value ("1")
	.action ([this] (const std::string& value) -> void {
	    this->settings.render.playbackRate = WallpaperEngine::Render::VisualEffects::clampPlaybackRate (
		parseFloatOption ("--playback-rate", value)
	    );
	});

    visualGroup.add_argument ("--antialias")
	.help ("Final-pass anti-aliasing: off or fxaa")
	.choices ("off", "fxaa")
	.default_value (std::string ("off"))
	.action ([this] (const std::string& value) -> void { this->settings.render.fxaa = (value == "fxaa"); });

    visualGroup.add_argument ("--image-filter")
	.help ("Wallpaper Engine LUT image filter name (assets/materials/lut/*.tex, without extension)")
	.default_value ("")
	.action ([this] (const std::string& value) -> void {
	    this->settings.render.imageFilter
		= WallpaperEngine::Render::VisualEffects::normalizeImageFilterName (value);
	});

    visualGroup.add_argument ("--filter-strength")
	.help ("Image filter strength from 0 to 1 (default 1)")
	.default_value ("1")
	.action ([this] (const std::string& value) -> void {
	    this->settings.render.filterStrength
		= WallpaperEngine::Render::VisualEffects::clampUnit (parseFloatOption ("--filter-strength", value));
	});

    visualGroup.add_argument ("--brightness")
	.help ("Color correction brightness multiplier (1 = unchanged)")
	.default_value ("1")
	.action ([this] (const std::string& value) -> void {
	    this->settings.render.brightness = std::max (0.0f, parseFloatOption ("--brightness", value));
	});

    visualGroup.add_argument ("--contrast")
	.help ("Color correction contrast multiplier (1 = unchanged)")
	.default_value ("1")
	.action ([this] (const std::string& value) -> void {
	    this->settings.render.contrast = std::max (0.0f, parseFloatOption ("--contrast", value));
	});

    visualGroup.add_argument ("--saturation")
	.help ("Color correction saturation multiplier (1 = unchanged)")
	.default_value ("1")
	.action ([this] (const std::string& value) -> void {
	    this->settings.render.saturation = std::max (0.0f, parseFloatOption ("--saturation", value));
	});

    visualGroup.add_argument ("--hue-shift")
	.help ("Color correction hue shift in degrees (-180 to 180)")
	.default_value ("0")
	.action ([this] (const std::string& value) -> void {
	    this->settings.render.hueShift = parseFloatOption ("--hue-shift", value);
	});

    auto& performanceGroup = program.add_group ("Performance options");

    performanceGroup.add_argument ("-f", "--fps")
	.help ("Limits the FPS to the given number, useful to keep battery consumption low")
	.default_value (30)
	.store_into (this->settings.render.maximumFPS);

    performanceGroup.add_argument ("--hwdec")
	.help ("Selects the libmpv hardware decoder (auto, nvdec-copy, vaapi, vaapi-copy, or no). Default: auto")
	.choices ("auto", "nvdec-copy", "vaapi", "vaapi-copy", "no")
	.store_into (this->settings.render.hwdec);

    performanceGroup.add_argument ("--no-shader-cache")
	.help ("Do not read or write the on-disk translated shader cache")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.general.noShaderCache = true; });

    performanceGroup.add_argument ("--no-fullscreen-pause")
	.help ("Prevents the background pausing when an app is fullscreen")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.render.pauseOnFullscreen = false; });

    performanceGroup.add_argument ("--fullscreen-pause-only-active")
	.help ("Wayland only: pause only when a fullscreen window is active (activated)")
	.flag ()
	.action ([this] (const std::string& value) -> void {
	    this->settings.render.pauseOnFullscreenOnlyWhenActive = true;
	});

    performanceGroup.add_argument ("--fullscreen-pause-per-monitor")
	.help ("Wayland only: pause only the screens that have a fullscreen window, instead of all of them")
	.flag ()
	.action ([this] (const std::string& value) -> void {
	    this->settings.render.pauseOnFullscreenPerMonitor = true;
	});

    performanceGroup.add_argument ("--fullscreen-pause-any-window")
	.help (
	    "Wayland only: pause while a window is active (focused), not just fullscreen ones — tiling "
	    "compositors keep the wallpaper covered this way, and an empty workspace has no active window "
	    "so the wallpaper resumes"
	)
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.render.pauseOnAnyWindow = true; });

    performanceGroup.add_argument ("--fullscreen-pause-tiled-only")
	.help (
	    "Wayland only: with --fullscreen-pause-any-window, ignore floating windows and pause only "
	    "for fullscreen/maximized/tiled windows"
	)
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.render.pauseOnAnyWindowTiledOnly = true; });

    performanceGroup.add_argument ("--fullscreen-pause-ignore-appid")
	.help ("Wayland only: ignore fullscreen windows whose app_id contains this value (repeatable)")
	.action ([this] (const std::string& value) -> void {
	    if (!value.empty ()) {
		this->settings.render.fullscreenPauseIgnoreAppIds.push_back (value);
	    }
	})
	.append ();

    auto& audioGroup = program.add_group ("Sound settings");
    auto& audioSettingsGroup = audioGroup.add_mutually_exclusive_group (false);

    audioSettingsGroup.add_argument ("-v", "--volume")
	.help ("Volume for all the sounds in the background (0-128)")
	.default_value (64)
	.store_into (this->settings.audio.volume);

    audioSettingsGroup.add_argument ("-s", "--silent")
	.help ("Mutes all the sound the wallpaper might produce")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.audio.enabled = false; });

    audioGroup.add_argument ("--noautomute")
	.help ("Disables the automute when an app is playing sound")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.audio.automute = false; });

    audioGroup.add_argument ("--no-audio-processing")
	.help ("Disables audio processing for backgrounds")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.audio.audioprocessing = false; });

    audioGroup.add_argument ("--playback-mode")
	.help ("Audio playback mode: sequential, loop, shuffle (random is an alias for shuffle)")
	.choices ("sequential", "loop", "shuffle", "random")
	.action ([this] (const std::string& value) -> void {
	    this->settings.audio.playbackMode = value;
	    this->settings.audio.playbackModeExplicit = true;
	});

    audioGroup.add_argument ("--shuffle")
	.help ("Shuffle audio tracks (can be combined with --loop)")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.audio.shuffle = true; });

    audioGroup.add_argument ("--loop")
	.help ("Loop audio playlist (can be combined with --shuffle)")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.audio.loop = true; });

    auto& screenshotGroup = program.add_group ("Screenshot options");

    screenshotGroup.add_argument ("--screenshot")
	.help ("Takes a screenshot of the background for it's use with tools like PyWAL")
	.default_value ("")
	.action ([this] (const std::string& value) -> void {
	    this->settings.screenshot.take = true;
	    this->settings.screenshot.path = value;
	});

    screenshotGroup.add_argument ("--screenshot-delay")
	.help ("Minimum frames to wait before taking the screenshot (video wallpapers also wait for their first frame)")
	.default_value<uint32_t> (5)
	.store_into (this->settings.screenshot.delay);

    auto& contentGroup = program.add_group ("Content options");

    contentGroup.add_argument ("--assets-dir")
	.help ("Folder where the assets are stored")
	.default_value ("")
	.action ([this] (const std::string& value) -> void { this->settings.general.assets = value; });

    auto& configurationGroup = program.add_group ("Wallpaper configuration options");

    configurationGroup.add_argument ("--disable-particles")
	.help ("Disables particles for the backgrounds")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.general.disableParticles = true; });

    configurationGroup.add_argument ("--disable-smoke")
	.help ("Disables fog, smoke and mist particle systems")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.general.disableSmokeParticles = true; });

    configurationGroup.add_argument ("--disable-weather")
	.help ("Disables rain, snow, splash and lightning particle systems")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.general.disableWeatherParticles = true; });

    configurationGroup.add_argument ("--disable-ambient-particles")
	.help ("Disables dust, embers, stars and light-shaft particle systems")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.general.disableAmbientParticles = true; });

    configurationGroup.add_argument ("--disable-godrays")
	.help ("Disables god-ray / light-ray effects")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.general.disableGodrays = true; });

    configurationGroup.add_argument ("--effect-bounds")
	.help ("Draws known mask-preserving effect passes only over their non-empty mask regions")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.general.effectBounds = true; });

    configurationGroup.add_argument ("--no-effect-fusion")
	.help ("Disables fusion of built-in effect passes")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.general.noEffectFusion = true; });

    configurationGroup.add_argument ("--no-static-effect-cache")
	.help ("Disables reuse of cached static built-in effect passes")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.general.noStaticEffectCache = true; });

    configurationGroup.add_argument ("--no-godray-fast-path")
	.help ("Disables skipping negligible built-in godray passes")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.general.noGodrayFastPath = true; });

    configurationGroup.add_argument ("--disable-mouse")
	.help ("Disables mouse interaction with the backgrounds")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.mouse.enabled = false; });
    configurationGroup.add_argument ("--disable-parallax")
	.help ("Disables parallax effect for the backgrounds")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->settings.mouse.disableparallax = true; });

    configurationGroup.add_argument ("-l", "--list-properties")
	.help ("List all the available properties and their configuration")
	.flag ()
	.store_into (this->settings.general.onlyListProperties);

    configurationGroup.add_argument ("--set-property", "--property")
	.help ("Overrides the default value of the given property")
	.action ([this] (const std::string& value) -> void {
	    const std::string::size_type equals = value.find ('=');

	    // properties without value are treated as booleans for now
	    if (equals == std::string::npos) {
		this->settings.general.properties[value] = "1";
	    } else {
		this->settings.general.properties[value.substr (0, equals)] = value.substr (equals + 1);
	    }
	})
	.append ();

    auto& debuggingGroup = program.add_group ("Debugging options");

    debuggingGroup.add_argument ("-z", "--dump-structure")
	.help ("Dumps the structure of the backgrounds")
	.flag ()
	.store_into (this->settings.general.dumpStructure);

    debuggingGroup.add_argument ("--render-debug")
	.help (
	    "Scene render debug mode: base-only, no-solid-final, pass-log, object=<id>, skip-object=<id>, or "
	    "skip-effect=<id>. Can be repeated."
	)
	.action ([this] (const std::string& value) -> void {
	    const auto parseDebugId = [&value] (const std::string& prefix) -> std::optional<int> {
		try {
		    return std::stoi (value.substr (prefix.length ()));
		} catch (const std::invalid_argument&) {
		    sLog.exception ("Invalid numeric value for --render-debug ", value);
		} catch (const std::out_of_range&) {
		    sLog.exception ("Out-of-range numeric value for --render-debug ", value);
		}
		return std::nullopt;
	    };

	    if (value == "base-only") {
		this->settings.render.debug.baseOnly = true;
	    } else if (value == "no-solid-final") {
		this->settings.render.debug.noSolidFinal = true;
	    } else if (value == "pass-log") {
		this->settings.render.debug.passLog = true;
	    } else if (value.rfind ("object=", 0) == 0) {
		this->settings.render.debug.objectFilter = parseDebugId ("object=");
	    } else if (value.rfind ("skip-object=", 0) == 0) {
		if (const auto id = parseDebugId ("skip-object="); id.has_value ()) {
		    this->settings.render.debug.skipObjects.emplace_back (*id);
		}
	    } else if (value.rfind ("skip-effect=", 0) == 0) {
		if (const auto id = parseDebugId ("skip-effect="); id.has_value ()) {
		    this->settings.render.debug.skipEffects.emplace_back (*id);
		}
	    } else {
		sLog.exception ("Invalid render debug mode: ", value);
	    }
	})
	.append ();

    auto& configGroup = program.add_group ("Config and control options");

    configGroup.add_argument ("--config")
	.help ("Path to the declarative runtime config file (default: $XDG_CONFIG_HOME/lwpe-ng/lwpe.conf)")
	.action ([this] (const std::string& value) -> void {
	    if (!value.empty ()) {
		this->m_configPath = value;
		this->m_configExplicit = true;
	    }
	});

    configGroup.add_argument ("--no-config")
	.help ("Do not load any runtime config file")
	.flag ()
	.action ([this] (const std::string& value) -> void { this->m_configEnabled = false; });

    configGroup.add_argument ("--control-socket")
	.help ("Unix socket path used by lwpectl (default: $XDG_RUNTIME_DIR/lwpe-ng/<pid>.sock)")
	.action ([this] (const std::string& value) -> void { this->settings.general.controlSocket = value; });

    configGroup.add_argument ("--completions")
	.help ("Print a shell completion script (bash, zsh, or fish) and exit")
	.choices ("bash", "zsh", "fish")
	.action ([this] (const std::string& value) -> void { this->settings.general.completions = value; });

    program.add_epilog (
	"Usage examples:\n"
	"  linux-wallpaperengine --screen-root HDMI-1 --bg 2317494988 --scaling fill --clamp border\n"
	"    Runs the background 2317494988 on screen HDMI-1, scaling it to fill the screen and clamping the UVs to "
	"the border\n\n"
	"  linux-wallpaperengine 2317494988\n"
	"    Previews the background 2317494988 on a window\n\n"
	"  linux-wallpaperengine --screen-root HDMI-1 --bg 2317494988 --screen-root HDMI-2 --bg 1108150151\n"
	"    Runs two backgrounds on two screens, one on HDMI-1 and the other on HDMI-2\n\n"
	"  linux-wallpaperengine --screen-root HDMI-1 --screen-root HDMI-2 2317494988\n"
	"    Runs the background 2317494988 on two screens, one on HDMI-1 and the other on HDMI-2\n\n"
	"  linux-wallpaperengine --screen-span HDMI-1,HDMI-2 --bg 2317494988 --scaling fill\n"
	"    Spans the background 2317494988 across HDMI-1 and HDMI-2 as a single stretched wallpaper\n\n"
	"  lwpe ctl set flip_x true brightness 1.1\n"
	"    Changes runtime settings of the running engine via lwpectl\n\n"
    );

    if (this->m_configEnabled && !this->m_configPath.empty ()) {
	this->loadConfigFile (true, this->m_configExplicit);
    }

    try {
	program.parse_known_args (this->m_argc, this->m_argv);

	if (!this->settings.general.completions.empty ()) {
	    return;
	}

	if (this->settings.general.defaultBackground.empty ()) {
	    throw std::runtime_error ("At least one background ID must be specified");
	}

	this->settings.audio.volume = std::max (0, std::min (this->settings.audio.volume, 128));

	// use std::cout on this in case logging is disabled, this way it's easy to look at what is running
	std::stringbuf buffer;
	std::ostream bufferStream (&buffer);

	bufferStream << "Running with: ";

	for (int i = 0; i < this->m_argc; i++) {
	    bufferStream << this->m_argv[i];
	    bufferStream << " ";
	}

	std::cout << buffer.str () << std::endl;
	// perform some extra validation on the inputs
	this->validateAssets ();
	this->validateScreenshot ();

	// setup application state
	this->state.general.keepRunning = true;
	this->syncRuntimeState ();

#if DEMOMODE
	sLog.error ("WARNING: RUNNING IN DEMO MODE WILL STOP WALLPAPERS AFTER 5 SECONDS SO VIDEO CAN BE RECORDED");
	// special settings for demomode
	this->settings.render.maximumFPS = 30;
	this->settings.screenshot.take = false;
	this->settings.render.pauseOnFullscreen = false;
#endif /* DEMOMODE */
    } catch (const std::runtime_error& e) {
	throw std::runtime_error (
	    std::string (e.what ()) + ". Use " + std::string (this->m_argv[0]) + " --help for more information"
	);
    }
}

void ApplicationContext::syncRuntimeState () {
    this->state.audio.enabled = this->settings.audio.enabled;
    this->state.audio.volume.store (this->settings.audio.volume);
    this->state.mouse.enabled = this->settings.mouse.enabled;
}

void ApplicationContext::resolveConfigPathFromArgv () {
    this->m_configPath = RuntimeConfig::defaultConfigPath ();
    this->m_configExplicit = false;
    this->m_configEnabled = true;

    for (int i = 1; i < this->m_argc; ++i) {
	const std::string arg = this->m_argv[i];
	if (arg == "--help" || arg == "-h" || arg == "--completions" || arg.rfind ("--completions=", 0) == 0) {
	    // keep --help and --completions output free of config/handler logs
	    this->m_configEnabled = false;
	}
	if (arg == "--config" && i + 1 < this->m_argc) {
	    this->m_configPath = this->m_argv[++i];
	    this->m_configExplicit = true;
	} else if (arg.rfind ("--config=", 0) == 0) {
	    this->m_configPath = arg.substr (9);
	    this->m_configExplicit = true;
	} else if (arg == "--no-config") {
	    this->m_configEnabled = false;
	}
    }
}

void ApplicationContext::clearConfigScreensFromConfig () {
    if (!this->m_configHasMonitorEntries) {
	return;
    }
    this->settings.general.screenBackgrounds.clear ();
    this->settings.general.screenScalings.clear ();
    this->settings.general.screenClamps.clear ();
    this->settings.general.spanGroups.clear ();
    this->m_configHasMonitorEntries = false;
}

void ApplicationContext::updateConfigMtime () {
    std::error_code ec;
    const auto mtime = std::filesystem::last_write_time (this->m_configPath, ec);
    if (!ec) {
	this->m_configMtime = mtime;
	this->m_configMtimeValid = true;
    }
}

bool ApplicationContext::loadConfigFile (const bool allowStartupOnly, const bool logMissing) {
    if (this->m_configPath.empty ()) {
	return false;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file (this->m_configPath, ec)) {
	if (logMissing) {
	    sLog.error ("Config file not found: ", this->m_configPath.string ());
	}
	return false;
    }

    std::ifstream input (this->m_configPath);
    if (!input.is_open ()) {
	sLog.error ("Cannot open config file: ", this->m_configPath.string ());
	return false;
    }
    std::stringstream buffer;
    buffer << input.rdbuf ();
    const auto parsed = RuntimeConfig::parseConfigText (buffer.str ());
    for (const auto& error : parsed.errors) {
	sLog.error ("Config ", this->m_configPath.string (), ": ", error);
    }
    bool applied = false;
    for (const auto& entry : parsed.entries) {
	if (!allowStartupOnly && !RuntimeConfig::isLiveSetting (entry.key)) {
	    if (!RuntimeConfig::isKnownSetting (entry.key)) {
		sLog.error (
		    "Config ", this->m_configPath.string (), ":", entry.line, ": unknown setting '", entry.key, "'"
		);
	    }
	    continue;
	}
	std::string error;
	if (!RuntimeConfig::applySetting (*this, entry.key, entry.value, allowStartupOnly, error)) {
	    sLog.error ("Config ", this->m_configPath.string (), ":", entry.line, ": ", error);
	    continue;
	}
	applied = true;
	if (allowStartupOnly && entry.key == "monitor") {
	    this->m_configHasMonitorEntries = true;
	}
    }
    this->updateConfigMtime ();
    if (allowStartupOnly) {
	sLog.out ("Loaded config from ", this->m_configPath.string ());
    } else if (applied) {
	this->syncRuntimeState ();
	sLog.out ("Reloaded runtime config from ", this->m_configPath.string ());
    }
    return true;
}

bool ApplicationContext::reloadRuntimeConfig (std::string& error) {
    if (!this->m_configEnabled) {
	error = "config loading is disabled (--no-config)";
	return false;
    }
    if (this->m_configPath.empty ()) {
	error = "no config file path is available";
	return false;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file (this->m_configPath, ec)) {
	error = "config file not found: " + this->m_configPath.string ();
	return false;
    }
    if (!this->loadConfigFile (false, false)) {
	error = "cannot read config file: " + this->m_configPath.string ();
	return false;
    }
    this->syncRuntimeState ();
    return true;
}

bool ApplicationContext::saveRuntimeConfig (std::string& error) {
    if (!RuntimeConfig::saveConfigFile (this->m_configPath, *this, error)) {
	return false;
    }
    this->updateConfigMtime ();
    return true;
}

bool ApplicationContext::checkConfigFileChanged () {
    if (!this->m_configEnabled || this->m_configPath.empty ()) {
	return false;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file (this->m_configPath, ec)) {
	return false;
    }
    const auto mtime = std::filesystem::last_write_time (this->m_configPath, ec);
    if (ec) {
	return false;
    }
    if (this->m_configMtimeValid && mtime == this->m_configMtime) {
	return false;
    }
    std::string error;
    if (!this->reloadRuntimeConfig (error)) {
	sLog.error ("Failed to reload config: ", error);
	return false;
    }
    return true;
}

int ApplicationContext::getArgc () const { return this->m_argc; }

char** ApplicationContext::getArgv () const { return this->m_argv; }

std::filesystem::path ApplicationContext::translateBackground (const std::string& bgIdOrPath) {
    if (bgIdOrPath.find ('/') == std::string::npos) {
	return Steam::FileSystem::workshopDirectory (WORKSHOP_APP_ID, bgIdOrPath);
    }

    return bgIdOrPath;
}

bool ApplicationContext::screensUseBackground (
    const std::vector<std::string>& keys, const std::filesystem::path& background
) const {
    if (keys.empty ()) {
	return false;
    }

    for (const auto& key : keys) {
	std::filesystem::path current = this->settings.general.defaultBackground;

	if (key.rfind ("span:", 0) == 0) {
	    for (const auto& group : this->settings.general.spanGroups) {
		if (!group.screens.empty () && "span:" + group.screens.front () == key) {
		    if (!group.background.empty ()) {
			current = group.background;
		    }
		    break;
		}
	    }
	} else if (
	    const auto it = this->settings.general.screenBackgrounds.find (key);
	    it != this->settings.general.screenBackgrounds.end () && !it->second.empty ()
	) {
	    current = it->second;
	}

	if (current != background) {
	    return false;
	}
    }

    return true;
}

void ApplicationContext::validateAssets () {
    if (!this->settings.general.assets.empty ()) {
	sLog.out (
	    "Using wallpaper engine's assets at ", this->settings.general.assets, " based on --assets-dir parameter"
	);
    } else {
	try {
	    this->settings.general.assets = Steam::FileSystem::appDirectory (APP_DIRECTORY, "assets");
	} catch (std::runtime_error&) {
	    // set current path as assets' folder
	    this->settings.general.assets = std::filesystem::canonical ("/proc/self/exe").parent_path () / "assets";
	}
    }

    if (!this->settings.render.imageFilter.empty ()) {
	const auto filterPath
	    = this->settings.general.assets / "materials" / "lut" / (this->settings.render.imageFilter + ".tex");
	if (!std::filesystem::exists (filterPath)) {
	    sLog.exception ("Unknown image filter ", this->settings.render.imageFilter, " (expected ", filterPath, ")");
	}
    }
}

void ApplicationContext::validateScreenshot () const {
    if (!this->settings.screenshot.take) {
	return;
    }

    if (!this->settings.screenshot.path.has_extension ()) {
	sLog.exception ("Cannot determine screenshot format");
    }

    const std::string extension = this->settings.screenshot.path.extension ();

    if (extension != ".bmp" && extension != ".png" && extension != ".jpeg" && extension != ".jpg") {
	sLog.exception ("Cannot determine screenshot format, unknown extension ", extension);
    }
}
