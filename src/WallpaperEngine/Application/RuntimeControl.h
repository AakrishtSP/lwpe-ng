#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace WallpaperEngine::Application {
class ApplicationContext;

namespace RuntimeControl {
    /** Directory holding per-instance control sockets. */
    std::filesystem::path runtimeDirectory ();

    /** Socket path used by an engine process with the given pid. */
    std::filesystem::path socketPathForPid (int pid);

    /** Non-blocking Unix socket server polled from the render loop. */
    class Server {
    public:
	explicit Server (ApplicationContext& context);
	~Server ();

	Server (const Server&) = delete;
	Server& operator= (const Server&) = delete;

	bool start (std::string& error);
	void poll ();
	void stop ();

	[[nodiscard]] const std::filesystem::path& getPath () const { return m_socketPath; }

    private:
	std::string handleRequest (const std::string& request);

	ApplicationContext& m_context;
	int m_fd = -1;
	std::filesystem::path m_socketPath;
    };

    /** Entry point for `lwpectl` / `linux-wallpaperengine ctl`; args exclude argv[0] and the ctl token. */
    int runClient (const std::vector<std::string>& args);
} // namespace RuntimeControl
} // namespace WallpaperEngine::Application
