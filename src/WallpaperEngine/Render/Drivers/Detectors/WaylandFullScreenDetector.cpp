#include "WaylandFullScreenDetector.h"
#include "WaylandPause.h"

#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/Drivers/VideoFactories.h"
#include "wlr-foreign-toplevel-management-unstable-v1-protocol.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>
#include <wayland-client.h>

namespace WallpaperEngine::Render::Drivers::Detectors {

struct WaylandFullscreenToplevel {
    bool pending = false;
    bool current = false;
    bool pendingActivated = false;
    bool currentActivated = false;
    bool pendingMinimized = false;
    bool currentMinimized = false;
    bool pendingMaximized = false;
    bool currentMaximized = false;
    /** True when this toplevel is currently contributing to the fullscreen count. Stored as a
     * committed decision (not recomputed from mutable appId/current state) so an app_id change
     * that makes a previously counted window ignored still produces the matching decrement */
    bool countedRelevant = false;
    bool countedFullscreen = false;
    std::string appId {};
    /** Outputs the toplevel is on, as bound on the detector's connection */
    std::set<wl_output*> outputs {};
    WaylandFullscreenDetectorCallbackData* const data;
};

namespace {

    bool icontains (std::string_view haystack, std::string_view needle) {
	if (needle.empty ()) {
	    return true;
	}
	if (haystack.empty ()) {
	    return false;
	}

	auto toLower = [] (unsigned char c) {
	    if (c >= 'A' && c <= 'Z') {
		return static_cast<unsigned char> (c - 'A' + 'a');
	    }
	    return c;
	};

	for (size_t i = 0; i + needle.size () <= haystack.size (); ++i) {
	    bool match = true;
	    for (size_t j = 0; j < needle.size (); ++j) {
		if (toLower (static_cast<unsigned char> (haystack[i + j]))
		    != toLower (static_cast<unsigned char> (needle[j]))) {
		    match = false;
		    break;
		}
	    }
	    if (match) {
		return true;
	    }
	}

	return false;
    }

    void toplevelHandleTitle (void*, struct zwlr_foreign_toplevel_handle_v1*, const char*) { }

    void toplevelHandleAppId (void* data, struct zwlr_foreign_toplevel_handle_v1*, const char* appId) {
	const auto state = static_cast<WaylandFullscreenToplevel*> (data);
	if (appId) {
	    state->appId = appId;
	}
    }

    void toplevelHandleOutputEnter (void* data, struct zwlr_foreign_toplevel_handle_v1*, struct wl_output* output) {
	static_cast<WaylandFullscreenToplevel*> (data)->outputs.insert (output);
    }

    void toplevelHandleOutputLeave (void* data, struct zwlr_foreign_toplevel_handle_v1*, struct wl_output* output) {
	static_cast<WaylandFullscreenToplevel*> (data)->outputs.erase (output);
    }

    void
    toplevelHandleParent (void*, struct zwlr_foreign_toplevel_handle_v1*, struct zwlr_foreign_toplevel_handle_v1*) { }

    void toplevelHandleState (void* data, struct zwlr_foreign_toplevel_handle_v1*, struct wl_array* state) {
	const auto toplevel = static_cast<WaylandFullscreenToplevel*> (data);
	const auto begin = static_cast<uint32_t*> (state->data);

	toplevel->pending = false;
	toplevel->pendingActivated = false;
	toplevel->pendingMinimized = false;
	toplevel->pendingMaximized = false;

	for (auto it = begin; it < begin + state->size / sizeof (uint32_t); ++it) {
	    if (*it == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_FULLSCREEN) {
		toplevel->pending = true;
	    }
	    if (*it == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_ACTIVATED) {
		toplevel->pendingActivated = true;
	    }
	    if (*it == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_MINIMIZED) {
		toplevel->pendingMinimized = true;
	    }
	    if (*it == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_MAXIMIZED) {
		toplevel->pendingMaximized = true;
	    }
	}
    }

    bool isAppIgnored (const std::vector<std::string>& ignoreAppIds, const std::string& appId) {
	if (appId.empty ()) {
	    return false;
	}
	for (const auto& ignore : ignoreAppIds) {
	    if (!ignore.empty () && icontains (appId, ignore)) {
		return true;
	    }
	}
	return false;
    }

    // Hyprland keeps the last focused window marked activated when its special workspace hides
    // over an empty workspace (it never sends the deactivating state event), so the toplevel
    // protocol alone reports a window that is not on screen. Ask its socket whether the focused
    // window's workspace is actually shown on some monitor
    std::optional<std::string> queryHyprland (const std::string& socketPath, const char* request) {
	int fd = socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (fd < 0) {
	    return std::nullopt;
	}

	timeval timeout {};
	timeout.tv_usec = 50000;
	if (setsockopt (fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof (timeout)) != 0
	    || setsockopt (fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof (timeout)) != 0) {
	    close (fd);
	    return std::nullopt;
	}

	sockaddr_un addr {};
	addr.sun_family = AF_UNIX;
	if (socketPath.size () >= sizeof (addr.sun_path)) {
	    close (fd);
	    return std::nullopt;
	}
	std::strncpy (addr.sun_path, socketPath.c_str (), sizeof (addr.sun_path) - 1);

	if (connect (fd, reinterpret_cast<sockaddr*> (&addr), sizeof (addr)) != 0) {
	    close (fd);
	    return std::nullopt;
	}

	if (send (fd, request, std::strlen (request), MSG_NOSIGNAL) < 0) {
	    close (fd);
	    return std::nullopt;
	}
	shutdown (fd, SHUT_WR);

	std::string response;
	char buffer[4096];
	ssize_t readBytes = 0;
	while ((readBytes = recv (fd, buffer, sizeof (buffer), 0)) > 0) {
	    response.append (buffer, static_cast<std::size_t> (readBytes));
	}
	close (fd);

	if (response.empty ()) {
	    return std::nullopt;
	}

	return response;
    }

    struct HyprlandFocusedWindowState {
	bool hidden = false;
	bool floating = false;
	bool fullscreen = false;
	std::set<std::string> fullscreenOutputs {};
    };

    bool workspaceIsVisible (const nlohmann::json& monitors, const std::string& workspace) {
	for (const auto& monitor : monitors) {
	    const auto active = monitor.value ("activeWorkspace", nlohmann::json::object ());
	    const auto special = monitor.value ("specialWorkspace", nlohmann::json::object ());
	    if (active.value ("name", std::string {}) == workspace
		|| special.value ("name", std::string {}) == workspace) {
		return true;
	    }
	}
	return false;
    }

    HyprlandFocusedWindowState queryHyprlandFocusedWindow (
	const std::string& socketPath, const std::vector<std::string>& ignoreAppIds, const bool includeFullscreenOutputs
    ) {
	HyprlandFocusedWindowState result;
	const auto activeWindow = queryHyprland (socketPath, "j/activewindow");
	const auto monitors = queryHyprland (socketPath, "j/monitors");
	if (!activeWindow || !monitors) {
	    return result;
	}

	try {
	    const auto monitorsJson = nlohmann::json::parse (*monitors);
	    const auto window = nlohmann::json::parse (*activeWindow);
	    // without a focused window there is no stale activation to suppress
	    if (window.contains ("workspace") && window["workspace"].is_object ()) {
		const auto workspace = window["workspace"].value ("name", std::string {});
		if (!workspace.empty ()) {
		    result.floating = window.value ("floating", false);
		    result.fullscreen
			= window.value ("fullscreen", 0) != 0 || window.value ("fullscreenClient", 0) != 0;
		    result.hidden = !workspaceIsVisible (monitorsJson, workspace);
		}
	    }

	    // Hyprland reports fullscreen windows as MAXIMIZED in foreign-toplevel state, so ask its
	    // clients list for real fullscreen windows on visible workspaces
	    if (includeFullscreenOutputs) {
		const auto clients = queryHyprland (socketPath, "j/clients");
		if (clients) {
		    for (const auto& client : nlohmann::json::parse (*clients)) {
			if (!client.value ("mapped", true) || client.value ("hidden", false)) {
			    continue;
			}
			const bool fullscreen
			    = client.value ("fullscreen", 0) != 0 || client.value ("fullscreenClient", 0) != 0;
			if (!fullscreen || isAppIgnored (ignoreAppIds, client.value ("class", std::string {}))) {
			    continue;
			}
			const auto workspace
			    = client.value ("workspace", nlohmann::json::object ()).value ("name", std::string {});
			if (workspace.empty () || !workspaceIsVisible (monitorsJson, workspace)) {
			    continue;
			}
			const int monitorId = client.value ("monitor", -1);
			std::string monitorName {};
			for (const auto& monitor : monitorsJson) {
			    if (monitor.value ("id", -1) == monitorId) {
				monitorName = monitor.value ("name", std::string {});
				break;
			    }
			}
			result.fullscreenOutputs.insert (monitorName);
		    }
		}
	    }
	} catch (const nlohmann::json::exception&) {
	    return result;
	}
	return result;
    }

    bool isRelevant (
	const WaylandFullScreenDetector& detector, const WallpaperEngine::Application::ApplicationContext& ctx,
	const bool fullscreen, const bool activated, const bool minimized, const bool maximized,
	const std::string& appId
    ) {
	// --fullscreen-pause-any-window: an activated (focused) toplevel is enough to pause, tiling
	// compositors (Hyprland, niri) usually have it maximized or filling the workspace. Activation
	// follows workspace visibility: switching to an empty workspace deactivates the window, so
	// the wallpaper resumes; counting every mapped toplevel instead left it paused behind hidden
	// workspaces, as compositors do not report workspace changes any other way
	const PausePolicy policy {
	    .pauseOnAnyWindow = ctx.settings.render.pauseOnAnyWindow,
	    .pauseOnAnyWindowTiledOnly = ctx.settings.render.pauseOnAnyWindowTiledOnly,
	    .pauseOnFullscreenOnlyWhenActive = ctx.settings.render.pauseOnFullscreenOnlyWhenActive,
	    .hasHyprlandIpc = detector.hasHyprlandIpc (),
	};
	if (!isWindowPauseRelevant (policy, fullscreen, activated, minimized, maximized)) {
	    return false;
	}
	return !isAppIgnored (ctx.settings.render.fullscreenPauseIgnoreAppIds, appId);
    }

    bool isFullscreenWindowRelevant (const WaylandFullscreenToplevel& toplevel) {
	const auto& ctx = toplevel.data->detector->getApplicationContext ();
	if (!toplevel.pending) {
	    return false;
	}
	if (ctx.settings.render.pauseOnFullscreenOnlyWhenActive && !toplevel.pendingActivated) {
	    return false;
	}
	return !isAppIgnored (ctx.settings.render.fullscreenPauseIgnoreAppIds, toplevel.appId);
    }

    bool isFullscreenRelevant (const WaylandFullscreenToplevel& toplevel) {
	const auto& ctx = toplevel.data->detector->getApplicationContext ();
	return isRelevant (
	    *toplevel.data->detector, ctx, toplevel.pending, toplevel.pendingActivated, toplevel.pendingMinimized,
	    toplevel.pendingMaximized, toplevel.appId
	);
    }

    void toplevelHandleDone (void* data, struct zwlr_foreign_toplevel_handle_v1* handle) {
	const auto toplevel = static_cast<WaylandFullscreenToplevel*> (data);

	const bool pendingRelevant = isFullscreenRelevant (*toplevel);
	const bool pendingFullscreen = isFullscreenWindowRelevant (*toplevel);

	if (toplevel->countedRelevant != pendingRelevant) {
	    if (pendingRelevant) {
		++(*toplevel->data->fullscreenCount);
	    } else {
		if (*toplevel->data->fullscreenCount == 0) {
		    sLog.error ("Fullscreen count underflow on ", toplevel->appId, "!!!");
		} else {
		    --(*toplevel->data->fullscreenCount);
		}
	    }
	}
	if (toplevel->countedFullscreen != pendingFullscreen) {
	    if (pendingFullscreen) {
		++(*toplevel->data->fullscreenWindowCount);
	    } else {
		if (*toplevel->data->fullscreenWindowCount == 0) {
		    sLog.error ("Fullscreen window count underflow on ", toplevel->appId, "!!!");
		} else {
		    --(*toplevel->data->fullscreenWindowCount);
		}
	    }
	}

	toplevel->current = toplevel->pending;
	toplevel->currentActivated = toplevel->pendingActivated;
	toplevel->currentMinimized = toplevel->pendingMinimized;
	toplevel->currentMaximized = toplevel->pendingMaximized;
	toplevel->countedRelevant = pendingRelevant;
	toplevel->countedFullscreen = pendingFullscreen;
    }

    void toplevelHandleClosed (void* data, struct zwlr_foreign_toplevel_handle_v1* handle) {
	const auto toplevel = static_cast<WaylandFullscreenToplevel*> (data);

	if (toplevel->countedRelevant) {
	    if (*toplevel->data->fullscreenCount == 0) {
		sLog.error ("Fullscreen count underflow on close of ", toplevel->appId, "!!!");
	    } else {
		--(*toplevel->data->fullscreenCount);
	    }
	}
	if (toplevel->countedFullscreen) {
	    if (*toplevel->data->fullscreenWindowCount == 0) {
		sLog.error ("Fullscreen window count underflow on close of ", toplevel->appId, "!!!");
	    } else {
		--(*toplevel->data->fullscreenWindowCount);
	    }
	}

	toplevel->data->toplevels->erase (toplevel);
	zwlr_foreign_toplevel_handle_v1_destroy (handle);
	delete toplevel;
    }

    constexpr struct zwlr_foreign_toplevel_handle_v1_listener toplevelHandleListener = {
	.title = toplevelHandleTitle,
	.app_id = toplevelHandleAppId,
	.output_enter = toplevelHandleOutputEnter,
	.output_leave = toplevelHandleOutputLeave,
	.state = toplevelHandleState,
	.done = toplevelHandleDone,
	.closed = toplevelHandleClosed,
	.parent = toplevelHandleParent,
    };

    void handleToplevel (
	void* data, struct zwlr_foreign_toplevel_manager_v1* manager, struct zwlr_foreign_toplevel_handle_v1* handle
    ) {
	const auto cb
	    = static_cast<WallpaperEngine::Render::Drivers::Detectors::WaylandFullscreenDetectorCallbackData*> (data);
	const auto toplevel = new WaylandFullscreenToplevel {
	    .pending = false,
	    .current = false,
	    .pendingActivated = false,
	    .currentActivated = false,
	    .pendingMinimized = false,
	    .currentMinimized = false,
	    .countedRelevant = false,
	    .countedFullscreen = false,
	    .appId = {},
	    .outputs = {},
	    .data = cb,
	};
	cb->toplevels->insert (toplevel);
	zwlr_foreign_toplevel_handle_v1_add_listener (handle, &toplevelHandleListener, toplevel);
    }

    void handleFinished (void* data, struct zwlr_foreign_toplevel_manager_v1* manager) {
	zwlr_foreign_toplevel_manager_v1_destroy (manager);
    }

    zwlr_foreign_toplevel_manager_v1_listener toplevelManagerListener = {
	.toplevel = handleToplevel,
	.finished = handleFinished,
    };

    void outputHandleGeometry (
	void*, struct wl_output*, int32_t, int32_t, int32_t, int32_t, int32_t, const char*, const char*, int32_t
    ) { }

    void outputHandleMode (void*, struct wl_output*, uint32_t, int32_t, int32_t, int32_t) { }

    void outputHandleDone (void*, struct wl_output*) { }

    void outputHandleScale (void*, struct wl_output*, int32_t) { }

    void outputHandleDescription (void*, struct wl_output*, const char*) { }

}; // anonymous namespace

void outputHandleName (void* data, struct wl_output* output, const char* name) {
    const auto detector = static_cast<WaylandFullScreenDetector*> (data);
    if (const auto it = detector->m_outputs.find (output); it != detector->m_outputs.end () && name) {
	it->second.name = name;
    }
}

constexpr struct wl_output_listener outputListener = {
    .geometry = outputHandleGeometry,
    .mode = outputHandleMode,
    .done = outputHandleDone,
    .scale = outputHandleScale,
    .name = outputHandleName,
    .description = outputHandleDescription,
};

void handleGlobal (void* data, struct wl_registry* registry, uint32_t name, const char* interface, uint32_t version) {
    const auto detector = static_cast<WaylandFullScreenDetector*> (data);
    if (strcmp (interface, zwlr_foreign_toplevel_manager_v1_interface.name) == 0) {
	// bound after the outputs so the compositor can tell which output each toplevel is on
	detector->m_toplevelManagerName = name;
    } else if (strcmp (interface, wl_output_interface.name) == 0) {
	// version 4 adds the output name, which is how outputs are matched with the viewports
	const auto output = static_cast<wl_output*> (
	    wl_registry_bind (registry, name, &wl_output_interface, std::min<uint32_t> (version, 4))
	);
	detector->m_outputs.emplace (output, WaylandFullscreenDetectorOutput { .globalName = name, .name = {} });
	wl_output_add_listener (output, &outputListener, detector);
    }
}

void handleGlobalRemoved (void* data, struct wl_registry* registry, uint32_t id) {
    const auto detector = static_cast<WaylandFullScreenDetector*> (data);
    for (auto it = detector->m_outputs.begin (); it != detector->m_outputs.end (); ++it) {
	if (it->second.globalName != id) {
	    continue;
	}

	for (const auto toplevel : detector->m_toplevels) {
	    toplevel->outputs.erase (it->first);
	}

	// release (version 3+) also frees the compositor's side, destroy only drops the proxy
	if (wl_output_get_version (it->first) >= WL_OUTPUT_RELEASE_SINCE_VERSION) {
	    wl_output_release (it->first);
	} else {
	    wl_output_destroy (it->first);
	}

	detector->m_outputs.erase (it);
	return;
    }
}

constexpr struct wl_registry_listener registryListener = {
    .global = handleGlobal,
    .global_remove = handleGlobalRemoved,
};

WaylandFullScreenDetector::WaylandFullScreenDetector (Application::ApplicationContext& appContext) :
    FullScreenDetector (appContext), m_callbackData { .detector = this,
						      .fullscreenCount = &m_fullscreenCount,
						      .fullscreenWindowCount = &m_fullscreenWindowCount,
						      .toplevels = &m_toplevels } {
    m_display = wl_display_connect (nullptr);
    if (!m_display) {
	sLog.exception ("Failed to query wayland display");
    }

    const char* hyprlandSignature = std::getenv ("HYPRLAND_INSTANCE_SIGNATURE");
    const char* runtimeDir = std::getenv ("XDG_RUNTIME_DIR");
    if (hyprlandSignature && runtimeDir) {
	m_hyprlandSocketPath = std::string (runtimeDir) + "/hypr/" + hyprlandSignature + "/.socket.sock";
    }

    const auto registry = wl_display_get_registry (m_display);
    wl_registry_add_listener (registry, &registryListener, this);
    wl_display_roundtrip (m_display); // load list of globals
    if (m_toplevelManagerName != 0) {
	m_toplevelManager = static_cast<zwlr_foreign_toplevel_manager_v1*> (
	    wl_registry_bind (registry, m_toplevelManagerName, &zwlr_foreign_toplevel_manager_v1_interface, 3)
	);
	if (m_toplevelManager) {
	    zwlr_foreign_toplevel_manager_v1_add_listener (
		m_toplevelManager, &toplevelManagerListener, &m_callbackData
	    );
	}
    }
    if (!m_toplevelManager) {
	sLog.out ("Fullscreen detection not supported by your Wayland compositor");
    } else {
	wl_display_roundtrip (m_display); // load toplevel details
    }
}

WaylandFullScreenDetector::~WaylandFullScreenDetector () {
    if (m_display) {
	wl_display_disconnect (m_display);
    }
}

bool WaylandFullScreenDetector::anythingFullscreen () const {
    if (!m_toplevelManager) {
	return false;
    }
    // the state changes at human speed (windows opening and closing), but this is checked every
    // rendered frame, so a roundtrip per call is wasted compositor I/O on the render thread;
    // refresh at the same cadence the pause poll uses (250ms)
    constexpr auto REFRESH_INTERVAL = std::chrono::milliseconds (250);
    const auto now = std::chrono::steady_clock::now ();

    if (now - m_lastRefresh >= REFRESH_INTERVAL) {
	wl_display_roundtrip (m_display);
	const auto& settings = this->getApplicationContext ().settings.render;
	if (settings.pauseOnAnyWindow && !m_hyprlandSocketPath.empty ()) {
	    const bool includeFullscreenOutputs
		= settings.pauseOnAnyWindowTiledOnly && !settings.pauseOnFullscreenOnlyWhenActive;
	    const auto state = queryHyprlandFocusedWindow (
		m_hyprlandSocketPath, settings.fullscreenPauseIgnoreAppIds, includeFullscreenOutputs
	    );
	    m_focusedWindowHidden = m_fullscreenCount > 0 && state.hidden;
	    m_focusedWindowFloatingIgnored
		= m_fullscreenCount > 0
		&& shouldIgnoreFloatingFocusedWindow (
		      settings.pauseOnAnyWindow, settings.pauseOnAnyWindowTiledOnly, state.floating, state.fullscreen
		);
	    m_hyprlandFullscreenOutputs = state.fullscreenOutputs;
	} else {
	    m_focusedWindowHidden = false;
	    m_focusedWindowFloatingIgnored = false;
	    m_hyprlandFullscreenOutputs.clear ();
	}
	m_lastRefresh = now;
    }

    return shouldPauseWayland (
	m_fullscreenCount > 0, m_fullscreenWindowCount > 0 || !m_hyprlandFullscreenOutputs.empty (),
	m_focusedWindowHidden, m_focusedWindowFloatingIgnored
    );
}

bool WaylandFullScreenDetector::canTellOutputsApart () const { return true; }

bool WaylandFullScreenDetector::isFullscreenOn (const std::string& output) const {
    if (!m_toplevelManager) {
	return false;
    }

    const bool pauseOnAnyWindow = this->getApplicationContext ().settings.render.pauseOnAnyWindow;
    const bool anyRelevant
	= pauseOnAnyWindow && m_fullscreenCount > 0 && !m_focusedWindowHidden && !m_focusedWindowFloatingIgnored;
    if (m_fullscreenWindowCount == 0 && m_hyprlandFullscreenOutputs.empty () && !anyRelevant) {
	return false;
    }
    if (m_hyprlandFullscreenOutputs.contains ("") || m_hyprlandFullscreenOutputs.contains (output)) {
	return true;
    }

    for (const auto toplevel : m_toplevels) {
	if (!toplevelPausesOutput (
		toplevel->countedRelevant, toplevel->countedFullscreen, pauseOnAnyWindow, m_focusedWindowHidden,
		m_focusedWindowFloatingIgnored
	    )) {
	    continue;
	}

	// no idea where it is, so pause everything
	if (toplevel->outputs.empty ()) {
	    return true;
	}

	for (const auto handle : toplevel->outputs) {
	    const auto it = m_outputs.find (handle);
	    // without a name (wl_output older than version 4) there's no way to match it, so pause everything
	    if (it == m_outputs.end () || it->second.name.empty () || it->second.name == output) {
		return true;
	    }
	}
    }

    return false;
}

void WaylandFullScreenDetector::reset () { }

__attribute__ ((constructor)) void registerWaylandFullscreenDetector () {
    sVideoFactories.registerFullscreenDetector (
	"wayland", [] (ApplicationContext& context, VideoDriver& driver) -> std::unique_ptr<FullScreenDetector> {
	    return std::make_unique<WaylandFullScreenDetector> (context);
	}
    );
}

} // namespace WallpaperEngine::Render::Drivers::Detectors
