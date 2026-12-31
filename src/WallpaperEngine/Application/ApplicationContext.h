#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <glm/vec4.hpp>

#include "ApplicationState.h"
#include "WallpaperEngine/Data/JSON.h"

#include "../Render/TextureProvider.h"
#include "WallpaperEngine/Render/WallpaperState.h"

#include "WallpaperEngine/Data/Model/Project.h"

namespace WallpaperEngine::Application {
using namespace WallpaperEngine::Data::Assets;
/**
 * Application information as parsed off the command line arguments
 */
class ApplicationContext {
public:
    ApplicationContext (int argc, char* argv[]);

    /**
     * Parses the given argc and argv and builds settings for the app
     */
    void loadSettingsFromArgv ();

    /** Sync live engine state from runtime settings. */
    void syncRuntimeState ();

    /** Reload runtime settings from the config file. */
    bool reloadRuntimeConfig (std::string& error);

    /** Write current runtime settings back to the config file. */
    bool saveRuntimeConfig (std::string& error);

    /** Poll the config file mtime and reload runtime settings when it changes. */
    bool checkConfigFileChanged ();

    [[nodiscard]] const std::filesystem::path& getConfigPath () const { return this->m_configPath; }

    /** Resolve a background id or path to the actual directory. */
    static std::filesystem::path translateBackground (const std::string& bgIdOrPath);

    /** Whether every listed loaded-screen key currently points at the given background path. */
    [[nodiscard]] bool
    screensUseBackground (const std::vector<std::string>& keys, const std::filesystem::path& background) const;

    enum WINDOW_MODE {
	/** Default window mode */
	NORMAL_WINDOW = 0,
	/** Draw to the window server desktop */
	DESKTOP_BACKGROUND = 1,
	/** Explicit window mode with specified geometry */
	EXPLICIT_WINDOW = 2,
    };

    /**
     * Wayland-only: which wlr-layer-shell layer to anchor the wallpaper surface to.
     * Different compositors treat layers differently; e.g. niri's
     * `place-within-backdrop` layer-rule only applies to BACKGROUND surfaces.
     */
    enum WAYLAND_LAYER {
	WAYLAND_LAYER_BACKGROUND = 0,
	WAYLAND_LAYER_BOTTOM = 1,
	WAYLAND_LAYER_TOP = 2,
	WAYLAND_LAYER_OVERLAY = 3,
    };

    struct PlaylistSettings {
	/** Switch delay converted to seconds using the playlist's timeunit */
	uint32_t delaySeconds = 3600;
	std::string mode = "timer";
	std::string order = "sequential";
	bool updateOnPause = false;
	bool videoSequence = false;
    };

    struct PlaylistDefinition {
	std::string name;
	std::vector<std::filesystem::path> items;
	PlaylistSettings settings;
    };

    struct SpanGroup {
	std::vector<std::string> screens;
	std::filesystem::path background;
	WallpaperEngine::Render::WallpaperState::TextureUVsScaling scaling
	    = WallpaperEngine::Render::WallpaperState::TextureUVsScaling::DefaultUVs;
	TextureFlags clamp = TextureFlags_ClampUVs;
    };

    struct {
	/**
	 * General settings
	 */
	struct {
	    /** If the user requested a list of properties for the given background */
	    bool onlyListProperties;
	    /** If the user requested a dump of the background structure */
	    bool dumpStructure;
	    /** If the user requested the particles to be deactivated */
	    bool disableParticles;
	    /** If the user requested fog/smoke particle systems to be skipped */
	    bool disableSmokeParticles;
	    /** If the user requested rain/snow/weather particle systems to be skipped */
	    bool disableWeatherParticles;
	    /** If the user requested dust/embers/stars/light-shaft particles to be skipped */
	    bool disableAmbientParticles;
	    /** If the user requested god-ray / light-ray effects to be skipped */
	    bool disableGodrays;
	    /** If effect passes should only draw where their opacity mask is not empty */
	    bool effectBounds;
	    /** If translated shader cache on disk should be skipped */
	    bool noShaderCache;
	    /** If built-in effect pass fusion should be disabled */
	    bool noEffectFusion;
	    /** If cached built-in static effect passes should be rerun every frame */
	    bool noStaticEffectCache;
	    /** If the built-in godray fast path should be disabled */
	    bool noGodrayFastPath;
	    /** The path to the assets folder */
	    std::filesystem::path assets;
	    /** Optional Unix socket path used for runtime control (lwpectl) */
	    std::string controlSocket;
	    /** Requested shell completion script (bash, zsh, fish) */
	    std::string completions;
	    /** Background to load (provided as the final argument) as fallback for multi-screen setups */
	    std::filesystem::path defaultBackground;
	    /** The backgrounds specified for different screens */
	    std::map<std::string, std::filesystem::path> screenBackgrounds;
	    /** Properties to change values for */
	    std::map<std::string, std::string> properties;
	    /** The scaling mode for different screens */
	    std::map<std::string, WallpaperEngine::Render::WallpaperState::TextureUVsScaling> screenScalings;
	    /** The clamping mode for different screens */
	    std::map<std::string, TextureFlags> screenClamps;
	    /** Playlists selected per screen */
	    std::map<std::string, PlaylistDefinition> screenPlaylists;
	    /** Playlist used in window mode */
	    std::optional<PlaylistDefinition> defaultPlaylist;
	    /** Span groups: multiple monitors sharing one stretched wallpaper */
	    std::vector<SpanGroup> spanGroups;
	} general;

	/**
	 * Render settings
	 */
	struct {
	    /** The mode to run the background in */
	    WINDOW_MODE mode;
	    /** Maximum FPS */
	    int maximumFPS;
	    /** Hardware decoder passed to libmpv */
	    std::string hwdec;
	    /** Indicates if pausing should happen when something goes fullscreen */
	    bool pauseOnFullscreen;
	    /**
	     * Wayland-only: if true, only consider fullscreen toplevels that are also activated.
	     * Useful for compositors with "virtual" fullscreen windows (e.g. scrollable tiling).
	     */
	    bool pauseOnFullscreenOnlyWhenActive;
	    /**
	     * Wayland-only: pause only the outputs that have a fullscreen window on them, instead of every output.
	     */
	    bool pauseOnFullscreenPerMonitor;
	    /**
	     * Wayland-only: treat any non-minimized toplevel as a pause trigger, not just fullscreen ones.
	     * For tiling compositors (Hyprland, niri) where a window is usually maximized or fills the
	     * workspace, covering the wallpaper completely.
	     */
	    bool pauseOnAnyWindow;
	    /**
	     * Wayland-only: with pauseOnAnyWindow, only tiled/maximized/fullscreen windows count;
	     * floating windows do not pause the wallpaper (Hyprland IPC or toplevel MAXIMIZED state).
	     */
	    bool pauseOnAnyWindowTiledOnly;
	    /**
	     * Wayland-only: list of app_id substrings to ignore for fullscreen pause.
	     * Example: "firefox" will match "org.mozilla.firefox".
	     */
	    std::vector<std::string> fullscreenPauseIgnoreAppIds;
	    /** Render debugging switches for scene compatibility work */
	    struct {
		bool baseOnly;
		bool noSolidFinal;
		bool passLog;
		std::optional<int> objectFilter;
		std::vector<int> skipObjects;
		std::vector<int> skipEffects;
	    } debug;

	    struct {
		/** The window size used in explicit window */
		glm::ivec4 geometry;
		TextureFlags clamp;
		WallpaperEngine::Render::WallpaperState::TextureUVsScaling scalingMode;
	    } window;

	    struct {
		/** Which wlr-layer-shell layer to use for desktop backgrounds */
		WAYLAND_LAYER layer;
	    } wayland;

	    /** Horizontal image offset as a fraction of the output width (-1 to 1) */
	    float positionX;
	    /** Vertical image offset as a fraction of the output height (-1 to 1), positive moves down */
	    float positionY;
	    /** Mirror the final image horizontally */
	    bool flipX;
	    /** Mirror the final image vertically */
	    bool flipY;
	    /** Playback speed multiplier for scenes and videos (1 = normal) */
	    float playbackRate;
	    /** Enable FXAA in the final composite pass */
	    bool fxaa;
	    /** Wallpaper Engine LUT filter name (from assets/materials/lut, without extension) */
	    std::string imageFilter;
	    /** Strength of the image filter (0 to 1) */
	    float filterStrength;
	    /** Color correction parameters, 1.0 = unchanged except hueShift which is in degrees */
	    float brightness;
	    float contrast;
	    float saturation;
	    float hueShift;
	} render;

	/**
	 * Audio settings
	 */
	struct {
	    /** If the audio system is enabled */
	    bool enabled;
	    /** Sound volume (0-128) */
	    int volume;
	    /** If the audio must be muted if something else is playing sound */
	    bool automute;
	    /** If audio processing can be enabled or not */
	    bool audioprocessing;
	    /** Audio playback mode: sequential, loop, shuffle */
	    std::string playbackMode;
	    /** True if playbackMode was explicitly set via CLI */
	    bool playbackModeExplicit = false;
	    /** Shuffle tracks (independent of loop) */
	    bool shuffle = false;
	    /** Loop playlist (independent of shuffle) */
	    bool loop = false;
	} audio;

	/**
	 * Mouse input settings
	 */
	struct {
	    /** If the mouse movement is enabled */
	    bool enabled;
	    /** If the mouse parallax should be disabled */
	    bool disableparallax;
	} mouse;

	/**
	 * Screenshot settings
	 */
	struct {
	    /** If an screenshot should be taken */
	    bool take;
	    /** The frames to wait until the screenshot is taken */
	    uint32_t delay;
	    /** The path to where the screenshot must be saved */
	    std::filesystem::path path;
	} screenshot;
    } settings = {
        .general = {
            .onlyListProperties = false,
            .dumpStructure = false,
            .disableParticles = false,
            .disableSmokeParticles = false,
            .disableWeatherParticles = false,
            .disableAmbientParticles = false,
            .disableGodrays = false,
            .effectBounds = false,
            .noShaderCache = false,
            .noEffectFusion = false,
            .noStaticEffectCache = false,
            .noGodrayFastPath = false,
            .assets = "",
            .controlSocket = "",
            .completions = "",
            .defaultBackground = "",
            .screenBackgrounds = {},
            .properties = {},
            .screenScalings = {},
            .screenClamps = {},
            .screenPlaylists = {},
            .defaultPlaylist = std::nullopt,
            .spanGroups = {},
        },
        .render = {
            .mode = NORMAL_WINDOW,
            .maximumFPS = 30,
            .hwdec = "auto",
            .pauseOnFullscreen = true,
            .pauseOnFullscreenOnlyWhenActive = false,
            .pauseOnFullscreenPerMonitor = false,
            .pauseOnAnyWindow = false,
            .pauseOnAnyWindowTiledOnly = false,
            .fullscreenPauseIgnoreAppIds = {},
            .debug = {
                .baseOnly = false,
                .noSolidFinal = false,
	                .passLog = false,
	                .objectFilter = std::nullopt,
	                .skipObjects = {},
	                .skipEffects = {},
	            },
            .window = {
                .geometry = {},
                .clamp = TextureFlags_ClampUVs,
                .scalingMode = WallpaperEngine::Render::WallpaperState::TextureUVsScaling::DefaultUVs,
            },
            .wayland = {
                .layer = WAYLAND_LAYER_BOTTOM,
            },
            .positionX = 0.0f,
            .positionY = 0.0f,
            .flipX = false,
            .flipY = false,
            .playbackRate = 1.0f,
            .fxaa = false,
            .imageFilter = "",
            .filterStrength = 1.0f,
            .brightness = 1.0f,
            .contrast = 1.0f,
            .saturation = 1.0f,
            .hueShift = 0.0f,
        },
        .audio = {
            .enabled = true,
            .volume = 64,
            .automute = true,
            .audioprocessing = true,
            .playbackMode = "sequential",
        },
        .mouse = {
            .enabled = true,
            .disableparallax = false,
        },
        .screenshot = {
            .take = false,
            .delay = 5,
            .path = "",
        },
    };

    ApplicationState state;

    [[nodiscard]] int getArgc () const;
    [[nodiscard]] char** getArgv () const;

    /**
     * Converts a playlist delay + timeunit ("seconds", "minutes", "hours") into seconds,
     * clamped to at least one second
     */
    static uint32_t playlistDelaySeconds (uint32_t delay, const std::string& timeunit);

private:
    /** Program argument count on startup */
    int m_argc;
    /** Program arguments on startup */
    char** m_argv;

    /**
     * Validates the assets folder and ensures a valid one is present
     */
    void validateAssets ();

    /**
     * Validates the screenshot settings
     */
    void validateScreenshot () const;

    void loadPlaylistsFromConfig ();
    std::filesystem::path resolvePlaylistItemPath (const std::string& raw) const;
    std::filesystem::path configFilePath () const;
    std::optional<WallpaperEngine::Data::JSON::JSON> parseConfigJson (const std::filesystem::path& path) const;
    PlaylistSettings parsePlaylistSettings (const WallpaperEngine::Data::JSON::JSON& playlistJson) const;
    std::vector<std::filesystem::path>
    collectPlaylistItems (const WallpaperEngine::Data::JSON::JSON& playlistJson, const std::string& name) const;
    std::optional<PlaylistDefinition> buildPlaylistDefinition (
	const WallpaperEngine::Data::JSON::JSON& playlistJson, const std::string& fallbackName
    ) const;
    void registerPlaylist (PlaylistDefinition&& definition);
    [[nodiscard]] const PlaylistDefinition& getPlaylistFromConfig (const std::string& name);

    void resolveConfigPathFromArgv ();
    bool loadConfigFile (bool allowStartupOnly, bool logMissing);
    void clearConfigScreensFromConfig ();
    void updateConfigMtime ();

    std::map<std::string, PlaylistDefinition> m_configPlaylists;
    bool m_loadedConfigPlaylists = false;
    std::filesystem::path m_configPath;
    bool m_configEnabled = true;
    bool m_configExplicit = false;
    bool m_configHasMonitorEntries = false;
    bool m_configMtimeValid = false;
    std::filesystem::file_time_type m_configMtime {};
};
} // namespace WallpaperEngine::Application
