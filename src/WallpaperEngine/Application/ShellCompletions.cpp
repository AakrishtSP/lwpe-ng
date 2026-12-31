#include "ShellCompletions.h"

#include "RuntimeConfig.h"

#include <algorithm>
#include <cctype>
#include <ostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {
std::string lower (std::string value) {
    std::ranges::transform (value, value.begin (), [] (const unsigned char c) { return std::tolower (c); });
    return value;
}

std::string join (const std::vector<std::string>& values, const char* separator) {
    std::string result;
    for (const auto& value : values) {
	if (!result.empty ()) {
	    result += separator;
	}
	result += value;
    }
    return result;
}

std::vector<std::string> controlKeys () {
    auto keys = WallpaperEngine::Application::RuntimeConfig::liveSettingKeys ();
    const std::vector<std::string> extra = {
	"background",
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
    keys.insert (keys.end (), extra.begin (), extra.end ());
    return keys;
}

std::string engineFish (const std::string& command) {
    const std::vector<std::pair<std::string, std::string>> valueOptions = {
	{ "--scaling", "stretch fit fill default" },
	{ "--clamp", "clamp border repeat" },
	{ "--layer", "background bottom top overlay" },
	{ "--antialias", "off fxaa" },
	{ "--hwdec", "auto nvdec-copy vaapi vaapi-copy no" },
	{ "--playback-mode", "sequential loop shuffle random" },
	{ "--completions", "bash zsh fish" },
    };
    const std::vector<std::pair<std::string, std::string>> valueHelp = {
	{ "--window", "Window geometry XxYxWxH" },
	{ "--screen-root", "Screen to render on" },
	{ "--screen-span", "Comma-separated screens to span" },
	{ "--bg", "Background id or path" },
	{ "--playlist", "Playlist from config.json" },
	{ "--position-x", "Horizontal offset" },
	{ "--position-y", "Vertical offset" },
	{ "--playback-rate", "Playback speed multiplier" },
	{ "--image-filter", "LUT image filter name" },
	{ "--filter-strength", "Image filter strength" },
	{ "--brightness", "Brightness multiplier" },
	{ "--contrast", "Contrast multiplier" },
	{ "--saturation", "Saturation multiplier" },
	{ "--hue-shift", "Hue rotation in degrees" },
	{ "--fps", "Maximum FPS" },
	{ "--fullscreen-pause-ignore-appid", "App id substring to ignore when pausing" },
	{ "--volume", "Volume 0-128" },
	{ "--screenshot", "Screenshot output path" },
	{ "--screenshot-delay", "Frames to wait before screenshot" },
	{ "--assets-dir", "Assets directory" },
	{ "--set-property", "Scene property name=value" },
	{ "--render-debug", "Render debug mode" },
	{ "--config", "Config file path" },
	{ "--control-socket", "Control socket path" },
    };
    const std::vector<std::pair<std::string, std::string>> flagHelp = {
	{ "--flip-x", "Mirror horizontally" },
	{ "--flip-y", "Mirror vertically" },
	{ "--no-fullscreen-pause", "Disable fullscreen pause" },
	{ "--fullscreen-pause-only-active", "Pause only on active fullscreen window" },
	{ "--fullscreen-pause-per-monitor", "Pause only screens with fullscreen windows" },
	{ "--fullscreen-pause-any-window", "Pause while any window is focused" },
	{ "--fullscreen-pause-tiled-only", "Only count tiled/maximized/fullscreen windows" },
	{ "--silent", "Mute audio" },
	{ "--noautomute", "Disable automute" },
	{ "--no-audio-processing", "Disable audio processing" },
	{ "--shuffle", "Shuffle audio playlist" },
	{ "--loop", "Loop audio playlist" },
	{ "--disable-particles", "Disable particles" },
	{ "--disable-smoke", "Disable fog/smoke particles" },
	{ "--disable-weather", "Disable rain/snow particles" },
	{ "--disable-ambient-particles", "Disable dust/embers/stars/light-shaft particles" },
	{ "--disable-godrays", "Disable god-ray / light-ray effects" },
	{ "--effect-bounds", "Only draw known masked effects where their mask is non-empty" },
	{ "--no-shader-cache", "Skip the on-disk translated shader cache" },
	{ "--disable-mouse", "Disable mouse interaction" },
	{ "--disable-parallax", "Disable parallax" },
	{ "--list-properties", "List scene properties" },
	{ "--dump-structure", "Dump scene structure" },
	{ "--no-config", "Do not load the runtime config file" },
    };

    std::ostringstream out;
    out << "complete -c " << command << " -f\n";
    for (const auto& [option, description] : flagHelp) {
	out << "complete -c " << command << " -l " << option.substr (2) << " -d '" << description << "'\n";
    }
    out << "complete -c " << command << " -s h -l help -d 'Show help'\n";
    for (const auto& [option, description] : valueOptions) {
	out << "complete -c " << command << " -l " << option.substr (2) << " -x -a '" << description << "' -d '"
	    << option << "'\n";
    }
    for (const auto& [option, description] : valueHelp) {
	out << "complete -c " << command << " -l " << option.substr (2) << " -r -d '" << description << "'\n";
    }
    out << "complete -c " << command << " -n '__fish_use_subcommand' -a ctl -d 'Control a running engine'\n";
    return out.str ();
}
} // namespace

std::string WallpaperEngine::Application::ShellCompletions::generateEngine (const std::string& rawShell) {
    const std::string shell = lower (rawShell);
    const std::string options
	= "--help --window --screen-root --screen-span --bg --playlist --scaling --clamp --layer "
	  "--position-x --position-y --flip-x --flip-y --playback-rate --antialias --image-filter "
	  "--filter-strength --brightness --contrast --saturation --hue-shift --fps --hwdec "
	  "--no-fullscreen-pause --fullscreen-pause-only-active --fullscreen-pause-per-monitor "
	  "--fullscreen-pause-any-window --fullscreen-pause-tiled-only --fullscreen-pause-ignore-appid "
	  "--volume --silent --noautomute --no-audio-processing --playback-mode --shuffle --loop "
	  "--screenshot --screenshot-delay --assets-dir --disable-particles --disable-smoke --disable-weather "
	  "--disable-ambient-particles --disable-godrays --effect-bounds --no-effect-fusion --no-static-effect-cache --no-godray-fast-path --no-shader-cache --disable-mouse --disable-parallax "
	  "--list-properties --set-property --dump-structure --render-debug --config --no-config "
	  "--control-socket --completions";
    if (shell == "bash") {
	return "_linux_wallpaperengine() {\n"
	       "    local cur prev\n"
	       "    COMPREPLY=()\n"
	       "    cur=\"${COMP_WORDS[COMP_CWORD]}\"\n"
	       "    prev=\"${COMP_WORDS[COMP_CWORD-1]}\"\n"
	       "    local opts=\""
	    + options
	    + "\"\n"
	      "    case \"$prev\" in\n"
	      "        --scaling) COMPREPLY=( $(compgen -W \"stretch fit fill default\" -- \"$cur\") ); return 0 ;;\n"
	      "        --clamp) COMPREPLY=( $(compgen -W \"clamp border repeat\" -- \"$cur\") ); return 0 ;;\n"
	      "        --layer) COMPREPLY=( $(compgen -W \"background bottom top overlay\" -- \"$cur\") ); return 0 "
	      ";;\n"
	      "        --antialias) COMPREPLY=( $(compgen -W \"off fxaa\" -- \"$cur\") ); return 0 ;;\n"
	      "        --hwdec) COMPREPLY=( $(compgen -W \"auto nvdec-copy vaapi vaapi-copy no\" -- \"$cur\") ); "
	      "return 0 ;;\n"
	      "        --playback-mode) COMPREPLY=( $(compgen -W \"sequential loop shuffle random\" -- \"$cur\") ); "
	      "return 0 ;;\n"
	      "        --completions) COMPREPLY=( $(compgen -W \"bash zsh fish\" -- \"$cur\") ); return 0 ;;\n"
	      "        --config|--assets-dir|--screenshot|--control-socket) COMPREPLY=( $(compgen -f -- \"$cur\") ); "
	      "return 0 ;;\n"
	      "    esac\n"
	      "    if [[ \"$cur\" == -* ]]; then\n"
	      "        COMPREPLY=( $(compgen -W \"$opts\" -- \"$cur\") )\n"
	      "    elif [[ $COMP_CWORD -eq 1 ]]; then\n"
	      "        COMPREPLY=( $(compgen -W \"ctl\" -- \"$cur\") )\n"
	      "    fi\n"
	      "}\n"
	      "complete -F _linux_wallpaperengine linux-wallpaperengine lwpe lwpe-ng\n";
    }
    if (shell == "zsh") {
	return "#compdef linux-wallpaperengine lwpe lwpe-ng\n"
	       "_linux_wallpaperengine() {\n"
	       "    _arguments -s \\\n"
	       "        '(-h --help)'{-h,--help}'[Show help]' \\\n"
	       "        '*--screen-root=[Screen to render on]:screen:' \\\n"
	       "        '*--screen-span=[Comma-separated screens to span]:screens:' \\\n"
	       "        '*--bg=[Background id or path]:background:_files -/' \\\n"
	       "        '--window=[Window geometry XxYxWxH]:geometry:' \\\n"
	       "        '--playlist=[Playlist from config.json]:playlist:' \\\n"
	       "        '--scaling=[Scaling mode]:mode:(stretch fit fill default)' \\\n"
	       "        '--clamp=[Clamp mode]:mode:(clamp border repeat)' \\\n"
	       "        '--layer=[Layer-shell layer]:layer:(background bottom top overlay)' \\\n"
	       "        '--position-x=[Horizontal offset]:fraction:' \\\n"
	       "        '--position-y=[Vertical offset]:fraction:' \\\n"
	       "        '--flip-x[Mirror horizontally]' '--flip-y[Mirror vertically]' \\\n"
	       "        '--playback-rate=[Playback speed multiplier]:rate:' \\\n"
	       "        '--antialias=[Anti-aliasing mode]:mode:(off fxaa)' \\\n"
	       "        '--image-filter=[LUT image filter name]:filter:' \\\n"
	       "        '--filter-strength=[Image filter strength]:strength:' \\\n"
	       "        '--brightness=[Brightness multiplier]:value:' \\\n"
	       "        '--contrast=[Contrast multiplier]:value:' \\\n"
	       "        '--saturation=[Saturation multiplier]:value:' \\\n"
	       "        '--hue-shift=[Hue rotation in degrees]:degrees:' \\\n"
	       "        '--fps=[Maximum FPS]:fps:' \\\n"
	       "        '--hwdec=[Hardware decoder]:mode:(auto nvdec-copy vaapi vaapi-copy no)' \\\n"
	       "        '--no-fullscreen-pause[Disable fullscreen pause]' \\\n"
	       "        '--fullscreen-pause-only-active[Pause only on active fullscreen window]' \\\n"
	       "        '--fullscreen-pause-per-monitor[Pause only screens with fullscreen windows]' \\\n"
	       "        '--fullscreen-pause-any-window[Pause while any window is focused]' \\\n"
	       "        '--fullscreen-pause-tiled-only[Only count tiled/maximized/fullscreen windows]' \\\n"
	       "        '*--fullscreen-pause-ignore-appid=[App id substring to ignore]:appid:' \\\n"
	       "        '(-v --volume --silent)'{-v,--volume}'=[Volume 0-128]:volume:' \\\n"
	       "        '(--volume --silent)'{-s,--silent}'[Mute audio]' \\\n"
	       "        '--noautomute[Disable automute]' \\\n"
	       "        '--no-audio-processing[Disable audio processing]' \\\n"
	       "        '--playback-mode=[Audio playback mode]:mode:(sequential loop shuffle random)' \\\n"
	       "        '--shuffle[Shuffle audio playlist]' '--loop[Loop audio playlist]' \\\n"
	       "        '--screenshot=[Screenshot output path]:path:_files' \\\n"
	       "        '--screenshot-delay=[Frames to wait before screenshot]:frames:' \\\n"
	       "        '--assets-dir=[Assets directory]:path:_files -/' \\\n"
	       "        '--disable-particles[Disable particles]' \\\n"
	       "        '--disable-smoke[Disable fog/smoke particles]' \\\n"
	       "        '--disable-weather[Disable rain/snow particles]' \\\n"
	       "        '--disable-ambient-particles[Disable dust/embers/stars/light-shaft particles]' \\\n"
	       "        '--disable-godrays[Disable god-ray / light-ray effects]' \\\n"
	       "        '--effect-bounds[Only draw known masked effects where their mask is non-empty]' \\\n"
	       "        '--no-shader-cache[Skip the on-disk translated shader cache]' \\\n"
	       "        '--disable-mouse[Disable mouse interaction]' \\\n"
	       "        '--disable-parallax[Disable parallax]' \\\n"
	       "        '--list-properties[List scene properties]' \\\n"
	       "        '*--set-property=[Scene property name=value]:property:' \\\n"
	       "        '--dump-structure[Dump scene structure]' \\\n"
	       "        '*--render-debug=[Render debug mode]:mode:' \\\n"
	       "        '--config=[Config file path]:path:_files' \\\n"
	       "        '--no-config[Do not load the runtime config file]' \\\n"
	       "        '--control-socket=[Control socket path]:path:_files' \\\n"
	       "        '--completions=[Print shell completions]:shell:(bash zsh fish)' \\\n"
	       "        '*:argument:_files -/'\n"
	       "}\n"
	       "_linux_wallpaperengine \"$@\"\n";
    }
    if (shell == "fish") {
	std::string output;
	for (const auto& command : { "linux-wallpaperengine", "lwpe", "lwpe-ng" }) {
	    output += engineFish (command);
	}
	return output;
    }
    return {};
}

std::string WallpaperEngine::Application::ShellCompletions::generateControl (const std::string& rawShell) {
    const std::string shell = lower (rawShell);
    const auto liveKeys = WallpaperEngine::Application::RuntimeConfig::liveSettingKeys ();
    const auto allKeys = controlKeys ();
    const std::string setKeys = join (liveKeys, " ");
    const std::string getKeys = join (allKeys, " ");

    if (shell == "bash") {
	return "_lwpectl() {\n"
	       "    local cur prev cmd i\n"
	       "    COMPREPLY=()\n"
	       "    cur=\"${COMP_WORDS[COMP_CWORD]}\"\n"
	       "    prev=\"${COMP_WORDS[COMP_CWORD-1]}\"\n"
	       "    local commands=\"set get reload save scene\"\n"
	       "    local set_keys=\""
	    + setKeys
	    + "\"\n"
	      "    local get_keys=\""
	    + getKeys
	    + "\"\n"
	      "    local opts=\"--help --completions --socket --pid\"\n"
	      "    case \"$prev\" in\n"
	      "        --completions) COMPREPLY=( $(compgen -W \"bash zsh fish\" -- \"$cur\") ); return 0 ;;\n"
	      "        -s|--socket) COMPREPLY=( $(compgen -f -- \"$cur\") ); return 0 ;;\n"
	      "        --pid) return 0 ;;\n"
	      "    esac\n"
	      "    case \"$cur\" in\n"
	      "        --completions=*) COMPREPLY=( $(compgen -W \"bash zsh fish\" -P \"--completions=\" -- "
	      "\"${cur#--completions=}\") ); return 0 ;;\n"
	      "        --socket=*) COMPREPLY=( $(compgen -f -P \"--socket=\" -- \"${cur#--socket=}\") ); return 0 ;;\n"
	      "    esac\n"
	      "    for ((i=1; i<COMP_CWORD; i++)); do\n"
	      "        case \"${COMP_WORDS[i]}\" in\n"
	      "            -s|--socket|--pid) ((i++)) ;;\n"
	      "            set|get|reload|save) cmd=\"${COMP_WORDS[i]}\"; break ;;\n"
	      "        esac\n"
	      "    done\n"
	      "    if [[ \"$cur\" == -* && -z \"$cmd\" ]]; then\n"
	      "        COMPREPLY=( $(compgen -W \"$opts\" -- \"$cur\") )\n"
	      "        return 0\n"
	      "    fi\n"
	      "    if [[ -z \"$cmd\" ]]; then\n"
	      "        COMPREPLY=( $(compgen -W \"$commands\" -- \"$cur\") )\n"
	      "        return 0\n"
	      "    fi\n"
	      "    if [[ \"$cmd\" == \"get\" ]]; then\n"
	      "        COMPREPLY=( $(compgen -W \"$get_keys\" -- \"$cur\") )\n"
	      "        return 0\n"
	      "    fi\n"
	      "    if [[ \"$cmd\" == \"set\" ]]; then\n"
	      "        case \"$prev\" in\n"
	      "            flip_x|flip_y|disable_mouse|disable_parallax|disable_particles|disable_smoke|disable_weather|disable_ambient_particles|disable_godrays|no_automute|no_audio_processing|no_fullscreen_pause|fullscreen_pause_only_active|pause_on_any_window|pause_on_tiled_only) COMPREPLY=( $(compgen -W \"true false\" -- "
	      "\"$cur\") ) ;;\n"
	      "            antialias) COMPREPLY=( $(compgen -W \"off fxaa\" -- \"$cur\") ) ;;\n"
	      "            \"\") COMPREPLY=( $(compgen -W \"$set_keys\" -- \"$cur\") ) ;;\n"
	      "            *) case \" $set_keys \" in *\" $prev \"*) return 0 ;; esac; COMPREPLY=( $(compgen -W "
	      "\"$set_keys\" -- \"$cur\") ) ;;\n"
	      "        esac\n"
	      "    fi\n"
	      "}\n"
	      "complete -F _lwpectl lwpectl\n";
    }
    if (shell == "zsh") {
	return "#compdef lwpectl\n"
	       "_lwpectl() {\n"
	       "    local -a commands set_keys get_keys\n"
	       "    commands=('set:Change runtime settings live' 'get:Print runtime setting(s)' 'reload:Reload config "
	       "file' 'save:Save current settings to config')\n"
	       "    set_keys=("
	    + setKeys
	    + ")\n"
	      "    get_keys=("
	    + getKeys
	    + ")\n"
	      "    _arguments -C \\\n"
	      "        '(-h --help)'{-h,--help}'[Show help]' \\\n"
	      "        '--completions=[Print shell completions]:shell:(bash zsh fish)' \\\n"
	      "        '(-s --socket)'{-s,--socket}'[Control socket path]:path:_files' \\\n"
	      "        '--pid=[Target engine process id]:pid:' \\\n"
	      "        '1:command:->commands' \\\n"
	      "        '*::arg:->args'\n"
	      "    case \"$state\" in\n"
	      "        commands) _describe 'command' commands ;;\n"
	      "        args)\n"
	      "            case \"$words[1]\" in\n"
	      "                set)\n"
	      "                    if (( (CURRENT - 2) % 2 == 0 )); then\n"
	      "                        _values 'setting' $set_keys\n"
	      "                    else\n"
	      "                        case \"$words[CURRENT-1]\" in\n"
	      "                            flip_x|flip_y|disable_mouse|disable_parallax|disable_particles|disable_smoke|disable_weather|disable_ambient_particles|disable_godrays|no_automute|no_audio_processing|no_fullscreen_pause|fullscreen_pause_only_active|pause_on_any_window|pause_on_tiled_only) _values 'value' true false "
	      ";;\n"
	      "                            antialias) _values 'value' off fxaa ;;\n"
	      "                            *) _message 'value' ;;\n"
	      "                        esac\n"
	      "                    fi\n"
	      "                    ;;\n"
	      "                get)\n"
	      "                    if (( CURRENT == 2 )); then _values 'setting' $get_keys; fi\n"
	      "                    ;;\n"
	      "                scene)\n"
	      "                    if (( CURRENT == 2 )); then _files -/; fi\n"
	      "                    ;;\n"
	      "            esac\n"
	      "            ;;\n"
	      "    esac\n"
	      "}\n"
	      "_lwpectl \"$@\"\n";
    }
    if (shell == "fish") {
	return "complete -c lwpectl -f\n"
	       "complete -c lwpectl -s h -l help -d 'Show help'\n"
	       "complete -c lwpectl -l completions -x -a 'bash zsh fish' -d 'Print shell completions'\n"
	       "complete -c lwpectl -s s -l socket -r -F -d 'Control socket path'\n"
	       "complete -c lwpectl -l pid -x -d 'Target engine process id'\n"
	       "complete -c lwpectl -n '__fish_use_subcommand' -a set -d 'Change runtime settings live'\n"
	       "complete -c lwpectl -n '__fish_use_subcommand' -a get -d 'Print runtime setting(s)'\n"
	       "complete -c lwpectl -n '__fish_use_subcommand' -a reload -d 'Reload config file'\n"
	       "complete -c lwpectl -n '__fish_use_subcommand' -a save -d 'Save current settings to config'\n"
	       "complete -c lwpectl -n '__fish_use_subcommand' -a scene -d 'Load a scene live'\n"
	       "complete -c lwpectl -n '__fish_seen_subcommand_from set' -a '"
	    + setKeys
	    + "' -d 'Runtime setting'\n"
	      "complete -c lwpectl -n '__fish_seen_subcommand_from set' -a 'true false' -d 'Boolean value'\n"
	      "complete -c lwpectl -n '__fish_seen_subcommand_from set' -a 'off fxaa' -d 'Antialias mode'\n"
	      "complete -c lwpectl -n '__fish_seen_subcommand_from get' -a '"
	    + getKeys + "' -d 'Runtime setting'\n";
    }
    return {};
}

bool WallpaperEngine::Application::ShellCompletions::printEngine (
    const std::string& shell, std::ostream& out, std::ostream& error
) {
    const std::string script = generateEngine (shell);
    if (script.empty ()) {
	error << "Unsupported shell '" << shell << "' (expected bash, zsh, or fish)\n";
	return false;
    }
    out << script;
    return true;
}

bool WallpaperEngine::Application::ShellCompletions::printControl (
    const std::string& shell, std::ostream& out, std::ostream& error
) {
    const std::string script = generateControl (shell);
    if (script.empty ()) {
	error << "Unsupported shell '" << shell << "' (expected bash, zsh, or fish)\n";
	return false;
    }
    out << script;
    return true;
}
