#pragma once

#include <filesystem>
#include <functional>
#include <map>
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
	using SetSceneCallback = std::function<bool (
	    const std::string& background, const std::map<std::string, std::string>& properties,
	    const std::string& scaling, std::string& error
	)>;

	explicit Server (ApplicationContext& context, SetSceneCallback setScene = {});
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
	SetSceneCallback m_setScene;
	int m_fd = -1;
	std::filesystem::path m_socketPath;
    };

    /** Entry point for `lwpectl` / `linux-wallpaperengine ctl`; args exclude argv[0] and the ctl token. */
    int runClient (const std::vector<std::string>& args);
} // namespace RuntimeControl
} // namespace WallpaperEngine::Application
