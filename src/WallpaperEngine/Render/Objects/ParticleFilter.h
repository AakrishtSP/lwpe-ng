#pragma once

#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <string>
#include <string_view>

namespace WallpaperEngine::Render::Objects::ParticleFilter {
struct DisabledFilters {
    bool smoke = false;
    bool weather = false;
    bool ambient = false;
};

inline bool containsAny (const std::string& text, const std::initializer_list<std::string_view>& keywords) {
    return std::any_of (keywords.begin (), keywords.end (), [&text] (const std::string_view keyword) {
	return text.find (keyword) != std::string::npos;
    });
}

inline bool shouldSkip (
    const std::string& name, const std::string& particleFile, const std::string& materialFile,
    const DisabledFilters& disabled
) {
    if (!disabled.smoke && !disabled.weather && !disabled.ambient) {
	return false;
    }

    std::string metadata = name + "\n" + particleFile + "\n" + materialFile;
    std::transform (metadata.begin (), metadata.end (), metadata.begin (), [] (const unsigned char c) {
	return static_cast<char> (std::tolower (c));
    });

    if (disabled.smoke && containsAny (metadata, { "fog", "smoke", "mist", "haze", "steam", "cloud" })) {
	return true;
    }
    if (disabled.weather
	&& containsAny (metadata, { "rain", "snow", "splash", "storm", "thunder", "lightning", "hail", "sleet", "drop" })) {
	return true;
    }
    if (disabled.ambient
	&& containsAny (
	    metadata, { "dust", "ember", "spark", "glitter", "star", "bokeh", "firefl", "light_shaft", "lightshaft",
			"godray", "mote" }
	)) {
	return true;
    }
    return false;
}
} // namespace WallpaperEngine::Render::Objects::ParticleFilter
