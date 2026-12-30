#include "RuntimeControl.h"

#include "ApplicationContext.h"
#include "RuntimeConfig.h"
#include "ShellCompletions.h"
#include "WallpaperEngine/Data/JSON.h"
#include "WallpaperEngine/Logging/Log.h"

#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

using namespace WallpaperEngine::Application;

namespace {
std::string trim (const std::string& value) {
    const auto first = value.find_first_not_of (" \t\r\n");
    if (first == std::string::npos) {
	return {};
    }
    const auto last = value.find_last_not_of (" \t\r\n");
    return value.substr (first, last - first + 1);
}

bool fillAddress (sockaddr_un& address, const std::filesystem::path& path, std::string& error) {
    const std::string pathString = path.string ();
    if (pathString.empty ()) {
	error = "empty socket path";
	return false;
    }
    if (pathString.size () >= sizeof (address.sun_path)) {
	error = "socket path is too long: " + pathString;
	return false;
    }
    address = {};
    address.sun_family = AF_UNIX;
    std::strncpy (address.sun_path, pathString.c_str (), sizeof (address.sun_path) - 1);
    return true;
}

void setTimeouts (const int fd) {
    const timeval timeout { .tv_sec = 2, .tv_usec = 0 };
    setsockopt (fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof (timeout));
    setsockopt (fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof (timeout));
}

bool sendAll (const int fd, const std::string& data) {
    std::size_t sent = 0;
    while (sent < data.size ()) {
	const ssize_t result = send (fd, data.data () + sent, data.size () - sent, MSG_NOSIGNAL);
	if (result < 0) {
	    if (errno == EINTR) {
		continue;
	    }
	    return false;
	}
	sent += static_cast<std::size_t> (result);
    }
    return true;
}

bool requestSocket (
    const std::filesystem::path& path, const std::string& request, std::string& payload, std::string& error
) {
    sockaddr_un address {};
    if (!fillAddress (address, path, error)) {
	return false;
    }

    const int fd = socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
	error = std::string ("cannot create socket: ") + std::strerror (errno);
	return false;
    }
    setTimeouts (fd);

    if (connect (fd, reinterpret_cast<const sockaddr*> (&address), sizeof (address)) < 0) {
	error = "cannot connect to " + path.string () + ": " + std::strerror (errno);
	close (fd);
	return false;
    }

    if (!sendAll (fd, request + "\n")) {
	error = std::string ("cannot send request: ") + std::strerror (errno);
	close (fd);
	return false;
    }

    std::string response;
    char buffer[4096];
    for (;;) {
	const ssize_t count = recv (fd, buffer, sizeof (buffer), 0);
	if (count == 0) {
	    break;
	}
	if (count < 0) {
	    if (errno == EINTR) {
		continue;
	    }
	    error = std::string ("cannot read response: ") + std::strerror (errno);
	    close (fd);
	    return false;
	}
	response.append (buffer, static_cast<std::size_t> (count));
    }
    close (fd);

    const auto newline = response.find ('\n');
    const std::string status = newline == std::string::npos ? response : response.substr (0, newline);
    if (status == "ok") {
	payload = newline == std::string::npos ? "" : response.substr (newline + 1);
	return true;
    }
    if (status.rfind ("err ", 0) == 0) {
	error = status.substr (4);
    } else {
	error = "unexpected response from engine: " + status;
    }
    return false;
}

std::filesystem::path resolveSocketPath (const std::string& explicitSocket, const int explicitPid, std::string& error) {
    if (!explicitSocket.empty ()) {
	return explicitSocket;
    }
    if (explicitPid > 0) {
	return RuntimeControl::socketPathForPid (explicitPid);
    }
    if (const char* envSocket = std::getenv ("LWPE_SOCKET"); envSocket != nullptr && *envSocket != '\0') {
	return envSocket;
    }

    const auto directory = RuntimeControl::runtimeDirectory ();
    std::error_code ec;
    std::vector<int> pids;
    if (std::filesystem::is_directory (directory, ec)) {
	for (const auto& entry : std::filesystem::directory_iterator (directory, ec)) {
	    if (ec) {
		break;
	    }
	    if (entry.path ().extension () != ".sock") {
		continue;
	    }
	    try {
		const int pid = std::stoi (entry.path ().stem ().string ());
		if (pid > 0) {
		    if (::kill (pid, 0) != 0 && errno == ESRCH) {
			std::filesystem::remove (entry.path (), ec);
			continue;
		    }
		    pids.push_back (pid);
		}
	    } catch (const std::exception&) { }
	}
    }

    if (pids.empty ()) {
	error = "no running lwpe-ng instance found (looked in " + directory.string () + ")";
	return {};
    }
    if (pids.size () > 1) {
	std::string list;
	for (const int pid : pids) {
	    if (!list.empty ()) {
		list += ", ";
	    }
	    list += std::to_string (pid);
	}
	error = "multiple lwpe-ng instances are running; use --pid <pid> or --socket <path> (pids: " + list + ")";
	return {};
    }
    return directory / (std::to_string (pids.front ()) + ".sock");
}

std::string jsonToPropertyString (const WallpaperEngine::Data::JSON::JSON& value) {
    if (value.is_string ()) {
	return value.get<std::string> ();
    }
    if (value.is_boolean ()) {
	return value.get<bool> () ? "true" : "false";
    }
    if (value.is_null ()) {
	return {};
    }
    if (value.is_array ()) {
	std::string result;
	for (const auto& item : value) {
	    if (!result.empty ()) {
		result += ",";
	    }
	    result += jsonToPropertyString (item);
	}
	return result;
    }
    return value.dump ();
}

void printUsage (std::ostream& out) {
    std::string keys;
    for (const auto& key : RuntimeConfig::liveSettingKeys ()) {
	if (!keys.empty ()) {
	    keys += ", ";
	}
	keys += key;
    }
    out << "Usage: lwpectl [options] <command> [args]\n"
	<< "\n"
	<< "Talk to a running lwpe-ng engine over its runtime control socket.\n"
	<< "\n"
	<< "Options:\n"
	<< "  -h, --help              Show this help\n"
	<< "      --completions SHELL Print shell completions (bash, zsh, fish)\n"
	<< "  -s, --socket PATH       Control socket path (default: $XDG_RUNTIME_DIR/lwpe-ng/<pid>.sock)\n"
	<< "      --pid PID           Target a specific engine process\n"
	<< "\n"
	<< "Commands:\n"
	<< "  set <key> <value> [<key> <value> ...]  Change runtime settings live\n"
	<< "  get [key]                               Print one setting or all runtime settings\n"
	<< "  reload                                  Re-read runtime settings from the config file\n"
	<< "  save                                    Write current runtime settings to the config file\n"
	<< "  scene <background> [<properties-json>] [<scaling>] [<key> <value> ...]\n"
	<< "                                          Load a scene live with optional property overrides and settings\n"
	<< "\n"
	<< "Runtime keys:\n"
	<< "  " << keys << "\n"
	<< "\n"
	<< "Config file:\n"
	<< "  " << RuntimeConfig::defaultConfigPath ().string () << " (or --config PATH)\n"
	<< "\n"
	<< "Examples:\n"
	<< "  lwpectl set flip_x true brightness 1.1\n"
	<< "  lwpectl --pid 1234 get\n"
	<< "  lwpectl save\n";
}

void printCommandUsage (const std::string& command, std::ostream& out) {
    if (command == "set") {
	out << "Usage: lwpectl [options] set <key> <value> [<key> <value> ...]\n"
	    << "Change one or more live runtime settings on the running engine.\n";
    } else if (command == "get") {
	out << "Usage: lwpectl [options] get [key]\n"
	    << "Print one runtime setting, or all runtime settings when no key is given.\n";
    } else if (command == "reload") {
	out << "Usage: lwpectl [options] reload\n"
	    << "Re-read runtime settings from the engine's config file.\n";
    } else if (command == "save") {
	out << "Usage: lwpectl [options] save\n"
	    << "Write the current runtime settings back to the engine's config file.\n";
    } else if (command == "scene") {
	out << "Usage: lwpectl [options] scene <background> [<properties-json>] [<scaling>] [<key> <value> ...]\n"
	    << "Load a background scene and property overrides live, optionally applying runtime settings too.\n";
    } else {
	out << "Unknown command '" << command << "'. Use lwpectl --help for the command list.\n";
    }
}
} // namespace

std::filesystem::path RuntimeControl::runtimeDirectory () {
    if (const char* runtime = std::getenv ("XDG_RUNTIME_DIR"); runtime != nullptr && *runtime != '\0') {
	return std::filesystem::path (runtime) / "lwpe-ng";
    }
    return std::filesystem::temp_directory_path () / ("lwpe-ng-" + std::to_string (getuid ()));
}

std::filesystem::path RuntimeControl::socketPathForPid (const int pid) {
    return runtimeDirectory () / (std::to_string (pid) + ".sock");
}

RuntimeControl::Server::Server (ApplicationContext& context, SetSceneCallback setScene) :
    m_context (context), m_setScene (std::move (setScene)) { }

RuntimeControl::Server::~Server () { this->stop (); }

bool RuntimeControl::Server::start (std::string& error) {
    if (this->m_fd >= 0) {
	return true;
    }

    this->m_socketPath = !this->m_context.settings.general.controlSocket.empty ()
	? std::filesystem::path (this->m_context.settings.general.controlSocket)
	: socketPathForPid (static_cast<int> (getpid ()));

    const auto directory = this->m_socketPath.parent_path ();
    if (!directory.empty ()) {
	std::error_code ec;
	std::filesystem::create_directories (directory, ec);
	if (ec) {
	    error = "cannot create control directory " + directory.string () + ": " + ec.message ();
	    return false;
	}
	::chmod (directory.c_str (), 0700);
    }

    sockaddr_un address {};
    if (!fillAddress (address, this->m_socketPath, error)) {
	return false;
    }

    const int fd = socket (AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
	error = std::string ("cannot create control socket: ") + std::strerror (errno);
	return false;
    }

    ::unlink (this->m_socketPath.c_str ());
    if (bind (fd, reinterpret_cast<const sockaddr*> (&address), sizeof (address)) < 0) {
	error = "cannot bind control socket " + this->m_socketPath.string () + ": " + std::strerror (errno);
	close (fd);
	return false;
    }
    ::chmod (this->m_socketPath.c_str (), 0600);

    if (listen (fd, 16) < 0) {
	error = std::string ("cannot listen on control socket: ") + std::strerror (errno);
	close (fd);
	::unlink (this->m_socketPath.c_str ());
	return false;
    }

    this->m_fd = fd;
    sLog.out ("Runtime control socket: ", this->m_socketPath.string ());
    return true;
}

void RuntimeControl::Server::poll () {
    if (this->m_fd < 0) {
	return;
    }

    for (;;) {
	const int client = accept4 (this->m_fd, nullptr, nullptr, SOCK_CLOEXEC);
	if (client < 0) {
	    if (errno == EINTR) {
		continue;
	    }
	    break;
	}
	setTimeouts (client);

	std::string request;
	char buffer[4096];
	for (;;) {
	    const ssize_t count = recv (client, buffer, sizeof (buffer), 0);
	    if (count <= 0) {
		break;
	    }
	    request.append (buffer, static_cast<std::size_t> (count));
	    if (request.find ('\n') != std::string::npos || request.size () > 65536) {
		break;
	    }
	}

	const auto newline = request.find ('\n');
	if (newline != std::string::npos) {
	    request.resize (newline);
	}
	if (!request.empty () && request.back () == '\r') {
	    request.pop_back ();
	}

	const std::string response = this->handleRequest (trim (request));
	sendAll (client, response);
	close (client);
    }
}

void RuntimeControl::Server::stop () {
    if (this->m_fd >= 0) {
	close (this->m_fd);
	this->m_fd = -1;
    }
    if (!this->m_socketPath.empty ()) {
	std::error_code ec;
	std::filesystem::remove (this->m_socketPath, ec);
	this->m_socketPath.clear ();
    }
}

std::string RuntimeControl::Server::handleRequest (const std::string& request) {
    std::istringstream stream (request);
    std::string command;
    stream >> command;
    std::string rest;
    std::getline (stream, rest);
    rest = trim (rest);

    std::string error;
    if (command == "ping") {
	return "ok\n";
    }

    if (command == "get") {
	if (rest.empty ()) {
	    std::string output = "ok\n";
	    for (const auto& key : RuntimeConfig::liveSettingKeys ()) {
		if (const auto value = RuntimeConfig::formatSetting (this->m_context, key); value.has_value ()) {
		    output += key + " = " + *value + "\n";
		}
	    }
	    return output;
	}
	const std::string key = RuntimeConfig::normalizeKey (rest);
	if (!RuntimeConfig::isKnownSetting (key)) {
	    return "err unknown setting '" + key + "'\n";
	}
	const auto value = RuntimeConfig::formatSetting (this->m_context, key);
	if (!value.has_value ()) {
	    return "err setting '" + key + "' has no single value\n";
	}
	return "ok\n" + *value + "\n";
    }

    if (command == "set") {
	const auto separator = rest.find_first_of (" \t");
	const std::string key
	    = RuntimeConfig::normalizeKey (separator == std::string::npos ? rest : rest.substr (0, separator));
	const std::string value = separator == std::string::npos ? "" : trim (rest.substr (separator + 1));
	if (key.empty ()) {
	    return "err usage: set <key> <value>\n";
	}
	if (!RuntimeConfig::applySetting (this->m_context, key, value, false, error)) {
	    return "err " + error + "\n";
	}
	this->m_context.syncRuntimeState ();
	const auto formatted = RuntimeConfig::formatSetting (this->m_context, key).value_or ("");
	return "ok\n" + key + " = " + formatted + "\n";
    }

    if (command == "scene") {
	if (!this->m_setScene) {
	    return "err live scene switching is not available\n";
	}
	try {
	    const auto payload = WallpaperEngine::Data::JSON::JSON::parse (rest);
	    if (!payload.is_object ()) {
		return "err scene request must be a JSON object\n";
	    }
	    const std::string background = payload.value ("background", std::string {});
	    if (background.empty ()) {
		return "err scene request is missing background\n";
	    }
	    std::map<std::string, std::string> properties;
	    if (const auto it = payload.find ("properties"); it != payload.end () && !it->is_null ()) {
		if (!it->is_object ()) {
		    return "err scene properties must be a JSON object\n";
		}
		for (const auto& [key, value] : it->items ()) {
		    properties[key] = jsonToPropertyString (value);
		}
	    }
	    const std::string scaling = payload.value ("scaling", std::string {});
	    if (!this->m_setScene (background, properties, scaling, error)) {
		return "err " + error + "\n";
	    }
	    return "ok\nScene loaded\n";
	} catch (const std::exception& e) {
	    return "err invalid scene request: " + std::string (e.what ()) + "\n";
	}
    }

    if (command == "reload") {
	if (!this->m_context.reloadRuntimeConfig (error)) {
	    return "err " + error + "\n";
	}
	return "ok\nReloaded " + this->m_context.getConfigPath ().string () + "\n";
    }

    if (command == "save") {
	if (!this->m_context.saveRuntimeConfig (error)) {
	    return "err " + error + "\n";
	}
	return "ok\nSaved " + this->m_context.getConfigPath ().string () + "\n";
    }

    return "err unknown command '" + command + "'\n";
}

int RuntimeControl::runClient (const std::vector<std::string>& args) {
    std::string explicitSocket;
    int explicitPid = -1;
    std::size_t index = 0;

    for (; index < args.size (); ++index) {
	const std::string& arg = args[index];
	if (arg == "-h" || arg == "--help") {
	    printUsage (std::cout);
	    return 0;
	}
	if (arg == "--completions") {
	    if (++index >= args.size ()) {
		std::cerr << "lwpectl: --completions needs a shell (bash, zsh, fish)\n";
		return 1;
	    }
	    return ShellCompletions::printControl (args[index], std::cout, std::cerr) ? 0 : 1;
	}
	if (arg.rfind ("--completions=", 0) == 0) {
	    return ShellCompletions::printControl (arg.substr (14), std::cout, std::cerr) ? 0 : 1;
	}
	if (arg == "-s" || arg == "--socket") {
	    if (++index >= args.size ()) {
		std::cerr << "lwpectl: " << arg << " needs a path\n";
		return 1;
	    }
	    explicitSocket = args[index];
	} else if (arg.rfind ("--socket=", 0) == 0) {
	    explicitSocket = arg.substr (9);
	} else if (arg == "--pid") {
	    if (++index >= args.size ()) {
		std::cerr << "lwpectl: --pid needs a value\n";
		return 1;
	    }
	    try {
		explicitPid = std::stoi (args[index]);
	    } catch (const std::exception&) {
		explicitPid = -1;
	    }
	    if (explicitPid <= 0) {
		std::cerr << "lwpectl: invalid pid '" << args[index] << "'\n";
		return 1;
	    }
	} else if (arg.rfind ("--pid=", 0) == 0) {
	    try {
		explicitPid = std::stoi (arg.substr (6));
	    } catch (const std::exception&) {
		explicitPid = -1;
	    }
	    if (explicitPid <= 0) {
		std::cerr << "lwpectl: invalid pid '" << arg.substr (6) << "'\n";
		return 1;
	    }
	} else if (!arg.empty () && arg.front () == '-') {
	    std::cerr << "lwpectl: unknown option '" << arg << "'\n";
	    return 1;
	} else {
	    break;
	}
    }

    if (index >= args.size ()) {
	printUsage (std::cerr);
	return 1;
    }
    const std::string command = args[index++];
    if (index < args.size () && (args[index] == "-h" || args[index] == "--help")) {
	printCommandUsage (command, std::cout);
	return command == "set" || command == "get" || command == "reload" || command == "save" ? 0 : 1;
    }

    std::string error;
    const auto socketPath = resolveSocketPath (explicitSocket, explicitPid, error);
    if (socketPath.empty ()) {
	std::cerr << "lwpectl: " << error << "\n";
	return 1;
    }

    if (command == "set") {
	const auto remaining = args.size () - index;
	if (remaining < 2 || remaining % 2 != 0) {
	    std::cerr << "lwpectl: usage: set <key> <value> [<key> <value> ...]\n";
	    return 1;
	}
	for (std::size_t i = index; i + 1 < args.size (); i += 2) {
	    std::string payload;
	    if (!requestSocket (socketPath, "set " + args[i] + " " + args[i + 1], payload, error)) {
		std::cerr << "lwpectl: " << error << "\n";
		return 1;
	    }
	    if (!payload.empty ()) {
		std::cout << payload;
	    }
	}
	return 0;
    }

    if (command == "get") {
	if (args.size () - index > 1) {
	    std::cerr << "lwpectl: usage: get [key]\n";
	    return 1;
	}
	const std::string request = args.size () == index + 1 ? "get " + args[index] : "get";
	std::string payload;
	if (!requestSocket (socketPath, request, payload, error)) {
	    std::cerr << "lwpectl: " << error << "\n";
	    return 1;
	}
	std::cout << payload;
	return 0;
    }

    if (command == "scene") {
	if (index >= args.size ()) {
	    std::cerr << "lwpectl: usage: scene <background> [<properties-json>] [<scaling>] [<key> <value> ...]\n";
	    return 1;
	}
	const std::string background = args[index++];
	std::string propertiesJson = "{}";
	if (index < args.size () && !args[index].empty () && args[index].front () == '{') {
	    propertiesJson = args[index++];
	}
	std::string scaling;
	if (index < args.size ()
	    && (args[index] == "default" || args[index] == "fill" || args[index] == "fit"
		|| args[index] == "stretch")) {
	    scaling = args[index++];
	}
	if ((args.size () - index) % 2 != 0) {
	    std::cerr << "lwpectl: usage: scene <background> [<properties-json>] [<scaling>] [<key> <value> ...]\n";
	    return 1;
	}
	try {
	    WallpaperEngine::Data::JSON::JSON request = WallpaperEngine::Data::JSON::JSON::object ();
	    request["background"] = background;
	    request["properties"] = WallpaperEngine::Data::JSON::JSON::parse (propertiesJson);
	    if (!scaling.empty ()) {
		request["scaling"] = scaling;
	    }
	    std::string payload;
	    if (!requestSocket (socketPath, "scene " + request.dump (), payload, error)) {
		std::cerr << "lwpectl: " << error << "\n";
		return 1;
	    }
	    if (!payload.empty ()) {
		std::cout << payload;
	    }
	} catch (const std::exception& e) {
	    std::cerr << "lwpectl: invalid scene request: " << e.what () << "\n";
	    return 1;
	}
	for (std::size_t i = index; i + 1 < args.size (); i += 2) {
	    std::string payload;
	    if (!requestSocket (socketPath, "set " + args[i] + " " + args[i + 1], payload, error)) {
		std::cerr << "lwpectl: " << error << "\n";
		return 1;
	    }
	}
	return 0;
    }

    if (command == "reload" || command == "save") {
	if (args.size () != index) {
	    std::cerr << "lwpectl: usage: " << command << "\n";
	    return 1;
	}
	std::string payload;
	if (!requestSocket (socketPath, command, payload, error)) {
	    std::cerr << "lwpectl: " << error << "\n";
	    return 1;
	}
	std::cout << payload;
	return 0;
    }

    std::cerr << "lwpectl: unknown command '" << command << "'\n";
    return 1;
}
