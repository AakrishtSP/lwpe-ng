#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace WallpaperEngine::Application {
class ApplicationContext;

namespace RuntimeConfig {
    struct Entry {
	int line = 0;
	std::string key;
	std::string value;
    };

    struct ParseResult {
	std::vector<Entry> entries;
	std::vector<std::string> errors;
    };

    /** Default user config path: $XDG_CONFIG_HOME/lwpe-ng/lwpe.conf or ~/.config/lwpe-ng/lwpe.conf */
    std::filesystem::path defaultConfigPath ();

    /** Trim whitespace, lowercase, convert '-' to '_' (so CLI-style keys work in config files) */
    std::string normalizeKey (std::string_view key);

    /** Parse a declarative key = value config file. */
    ParseResult parseConfigText (const std::string& text);

    bool isKnownSetting (const std::string& key);
    bool isLiveSetting (const std::string& key);

    /** Canonical order used by `get` and `save`. */
    std::vector<std::string> liveSettingKeys ();

    /**
     * Apply one setting value to the application context.
     * @param allowStartupOnly true while loading config at startup; false for lwpectl/reload.
     */
    bool applySetting (
	ApplicationContext& context, const std::string& key, const std::string& value, bool allowStartupOnly,
	std::string& error
    );

    /** Format the current value of a setting, if it has a scalar representation. */
    std::optional<std::string> formatSetting (const ApplicationContext& context, const std::string& key);

    /** Update managed runtime keys in an existing config file, preserving comments and other lines. */
    bool saveConfigFile (const std::filesystem::path& path, const ApplicationContext& context, std::string& error);
} // namespace RuntimeConfig
} // namespace WallpaperEngine::Application
