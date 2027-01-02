#pragma once

#ifdef ENABLE_WAYLAND

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/glew.h>
#include <wayland-client.h>
#include <wayland-cursor.h>
#include <wayland-egl.h>

#include "../WaylandOpenGLDriver.h"
#include "OutputViewport.h"
#include <WallpaperEngine/Input/MouseInput.h>
#include <glm/vec2.hpp>
#include <optional>

struct zwlr_layer_shell_v1;
struct zwlr_layer_surface_v1;
struct zxdg_output_v1;
struct zxdg_output_manager_v1;
struct wp_fractional_scale_v1;
struct wp_viewport;

namespace WallpaperEngine::Render::Drivers {
class WaylandOpenGLDriver;

namespace Output {
    class OutputViewport;

    class WaylandOutputViewport final : public OutputViewport {
    public:
	WaylandOutputViewport (WaylandOpenGLDriver* driver, uint32_t waylandName, struct wl_registry* registry);

	/**
	 * @return The wayland driver
	 */
	WaylandOpenGLDriver* getDriver () const;

	wl_output* output = nullptr;
	glm::ivec2 size = {};
	glm::ivec2 position = {};
	uint32_t waylandName;
	int scale = 1;
	bool initialized = false;
	bool rendering = false;

	wl_egl_window* eglWindow = nullptr;
	EGLSurface eglSurface = nullptr;
	wl_surface* surface = nullptr;
	zwlr_layer_surface_v1* layerSurface = nullptr;
	wl_callback* frameCallback = nullptr;
	/** Fractional scale manager object for this surface (nullptr when the compositor has none) */
	wp_fractional_scale_v1* fractionalScale = nullptr;
	/** Viewporter object mapping the buffer to the logical surface size */
	wp_viewport* wpViewport = nullptr;
	/** Preferred scale in 120ths from wp_fractional_scale_v1, 0 until announced */
	uint32_t preferredScale = 0;
	/** Output refresh rate in millihertz from the last wl_output.mode event */
	int refreshMilliHz = 0;
	std::optional<glm::dvec2> mousePos;
	WallpaperEngine::Input::MouseClickStatus leftClick = WallpaperEngine::Input::MouseClickStatus::Released;
	WallpaperEngine::Input::MouseClickStatus rightClick = WallpaperEngine::Input::MouseClickStatus::Released;
	wl_cursor* pointer = nullptr;
	wl_surface* cursorSurface = nullptr;
	bool callbackInitialized = false;
	bool hasXdgLogicalPosition = false;
	zxdg_output_v1* xdgOutput = nullptr;
	wl_cursor_theme* cursorTheme = nullptr;
	/** Set up its layer surface once its name is known (wl_output.done): announced after startup, or closed */
	bool pendingSetup = false;
	/** The compositor removed this output; freed by the event loop once nothing can be using it */
	bool removed = false;
	/** Times its layer surface was set up again since the last wl_output.done (see scheduleSetupRetry) */
	int setupRetries = 0;

	void setupLS ();
	/** Destroys the layer surface and everything drawn through it; the wl_output stays bound */
	void destroyLS ();
	void setupXdgOutput (zxdg_output_manager_v1* manager);

	/**
	 * Activates output's context for drawing
	 */
	void makeCurrent () override;

	/**
	 * Recomputes the buffer size from the logical size and current scale and resizes the surface
	 */
	void updateBufferSize ();

	/**
	 * @return Buffer pixels per logical surface unit (fractional when the compositor reports it)
	 */
	[[nodiscard]] double bufferScaleFactor () const;

	/**
	 * Swaps buffers to present data on the viewport
	 */
	void swapOutput () override;

	/**
	 * Updates the viewport size
	 */
	void resize ();

    private:
	WaylandOpenGLDriver* m_driver = nullptr;
    };
} // namespace Output
} // namespace WallpaperEngine::Render::Drivers
#endif /* ENABLE_WAYLAND */
