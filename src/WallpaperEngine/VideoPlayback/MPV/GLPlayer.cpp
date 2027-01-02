#include "GLPlayer.h"
#include "VideoPacing.h"

#include "WallpaperEngine/Logging/Log.h"

#include <mpv/render_gl.h>
#include <mpv/stream_cb.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

using namespace WallpaperEngine::VideoPlayback::MPV;

// The video player renders every frame into an external FBO and presents the
// result on its own, so libmpv never sees a GL swapchain. Before libmpv 0.42.0
// (mpv PR #17303, "only use fences when swap_buffers is present"),
// ra_gl_ctx_submit_frame creates a GL fence sync object for every rendered
// frame; without a swapchain those fences are never deleted and each one
// retains ~5 KiB of driver-side state, leaking per rendered frame (with video
// wallpapers: several GiB per day). See mpv issues #17217 and #8516, and
// linux-wallpaperengine issue #416.
//
// Returning a FenceSync stub that never creates a sync object disables the
// per-frame fence bookkeeping. Every use of the returned GLsync inside libmpv
// is guarded by an if (fence) check, so this is equivalent to the behaviour
// libmpv 0.42.0 ships.
/**
 * glFenceSync replacement used under libmpv < 0.42.0: never creates a sync
 * object, so per-frame fence bookkeeping becomes a no-op. Returns a null
 * GLsync, which every fence use in libmpv already handles as "no fence".
 */
static GLsync GLAPIENTRY fenceSyncStub (GLenum, GLbitfield) { return nullptr; }

/**
 * mpv_get_proc_address callback for the render context.
 *
 * Returns the fenceSyncStub for the exact name "glFenceSync" and delegates
 * all other procedures to the active render context's driver.
 */
void* get_proc_address (void* ctx, const char* name) {
    if (strcmp (name, "glFenceSync") == 0) {
	return (void*)fenceSyncStub;
    }

    return static_cast<GLPlayer*> (ctx)->getContext ().getDriver ().getProcAddress (name);
}

GLPlayer::GLPlayer (
    RenderContext& context, GLuint outputTexture, const std::filesystem::path& file, const int64_t baseWidth,
    const int64_t baseHeight, const GLuint fbo
) : ContextAware (context), m_outputTexture (outputTexture), m_width (baseWidth), m_height (baseHeight) {
    this->m_fbo = fbo;
    this->m_doWeOwnFramebuffer = this->m_fbo == GL_NONE;

    this->prepareGL ();
    this->setSource (file);
}

GLPlayer::GLPlayer (
    RenderContext& context, const GLuint outputTexture, MemoryStreamProtocolUniquePtr stream, const int64_t baseWidth,
    const int64_t baseHeight, const GLuint fbo
) : ContextAware (context), m_outputTexture (outputTexture), m_width (baseWidth), m_height (baseHeight) {
    this->m_fbo = fbo;
    this->m_doWeOwnFramebuffer = this->m_fbo == GL_NONE;

    this->prepareGL ();
    this->setSource (std::move (stream));
}

GLPlayer::~GLPlayer () {
    // clean up any kept resources
    this->stop ();

    // only clean up framebuffer if we own it
    if (this->m_doWeOwnFramebuffer) {
	// free gl resources too
	glDeleteFramebuffers (1, &this->m_fbo);
    }
}

void GLPlayer::incrementUsageCount () {
    this->m_usageCount++;

    if (this->m_usageCount == 1) {
	this->play ();
    }
}

void GLPlayer::decrementUsageCount () {
    if (this->m_usageCount == 0) {
	sLog.exception ("GLPlayer usage count would underflow");
    }

    this->m_usageCount--;

    if (this->m_usageCount == 0) {
	this->stop ();
    }
}

void GLPlayer::setUntimed () {
    if (this->m_handle) {
	sLog.exception ("Cannot set untimed mode after playback has started");
    }

    this->m_untimed = true;
}

void GLPlayer::clearUntimed () {
    if (this->m_handle) {
	sLog.exception ("Cannot set untimed mode after playback has started");
    }

    this->m_untimed = false;
}

void GLPlayer::setMuted () {
    this->m_muted = true;

    if (this->m_handle) {
	mpv_set_property_string (this->m_handle, "mute", "yes");
    }
}

void GLPlayer::clearMuted () {
    this->m_muted = false;

    if (this->m_handle) {
	mpv_set_property_string (this->m_handle, "mute", "no");
    }
}

void GLPlayer::setVolume (double volume) {
    if (volume == this->m_volume) {
	return;
    }
    this->m_volume = volume;

    if (this->m_handle) {
	mpv_set_property (this->m_handle, "volume", MPV_FORMAT_DOUBLE, &this->m_volume);
    }
}

void GLPlayer::setPlaybackRate (double rate) {
    rate = std::clamp (rate, 0.05, 10.0);
    if (rate == this->m_playbackRate) {
	return;
    }
    this->m_playbackRate = rate;

    if (this->m_handle && !this->m_untimed) {
	mpv_set_property (this->m_handle, "speed", MPV_FORMAT_DOUBLE, &this->m_playbackRate);
    }
}

void GLPlayer::setPaused () {
    if (this->m_paused) {
	return;
    }
    VideoPacing::reset (this->m_pacing);
    this->m_paused = true;

    if (this->m_handle) {
	mpv_set_property_string (this->m_handle, "pause", "yes");
    }
}

void GLPlayer::clearPaused () {
    if (!this->m_paused) {
	return;
    }
    this->m_paused = false;

    if (this->m_handle) {
	mpv_set_property_string (this->m_handle, "pause", "no");
    }
}

void GLPlayer::render () const {
    // rendering should only happen if the texture is in use
    if (this->m_handle == nullptr) {
	return;
    }

    // read all the events available
    while (true) {
	const mpv_event* event = mpv_wait_event (this->m_handle, 0);

	if (event == nullptr || event->event_id == MPV_EVENT_NONE) {
	    break;
	}

	if (event->event_id != MPV_EVENT_VIDEO_RECONFIG) {
	    continue;
	}

	int64_t width, height;

	if (mpv_get_property (this->m_handle, "dwidth", MPV_FORMAT_INT64, &width) < 0) {
	    continue;
	}

	if (mpv_get_property (this->m_handle, "dheight", MPV_FORMAT_INT64, &height) < 0) {
	    continue;
	}

	if (width < 0 || height < 0) {
	    continue;
	}

	this->m_width = width;
	this->m_height = height;

	// Render the video texture at most at the output's pixel size. A 4K60 video
	// rendered into a 4K texture was the dominant per-frame cost on integrated GPUs
	// even when the 2560x1600 screen only needed a 16:9 slice of it.
	double scale = 1.0;
	const int outputWidth = this->getContext ().getOutput ().getFullWidth ();
	const int outputHeight = this->getContext ().getOutput ().getFullHeight ();
	const int maxWidth = std::min (1920, outputWidth > 0 ? outputWidth : 1920);
	const int maxHeight = std::min (1080, outputHeight > 0 ? outputHeight : 1080);
	if (maxWidth > 0 && maxHeight > 0 && width > 0 && height > 0) {
	    scale = std::min (
		{ 1.0, static_cast<double> (maxWidth) / static_cast<double> (width),
		  static_cast<double> (maxHeight) / static_cast<double> (height) }
	    );
	}
	this->m_renderWidth = std::max<int64_t> (1, static_cast<int64_t> (std::lround (width * scale)));
	this->m_renderHeight = std::max<int64_t> (1, static_cast<int64_t> (std::lround (height * scale)));

	// reconfigure the texture
	glBindTexture (GL_TEXTURE_2D, this->m_outputTexture);
	glTexImage2D (
	    GL_TEXTURE_2D, 0, GL_RGBA8, static_cast<GLsizei> (this->m_renderWidth),
	    static_cast<GLsizei> (this->m_renderHeight), 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr
	);
    }

    // render the next
    const int64_t renderWidth = this->m_renderWidth > 0 ? this->m_renderWidth : this->m_width;
    const int64_t renderHeight = this->m_renderHeight > 0 ? this->m_renderHeight : this->m_height;
    glViewport (0, 0, static_cast<GLsizei> (renderWidth), static_cast<GLsizei> (renderHeight));

    mpv_opengl_fbo fbo { static_cast<int> (this->m_fbo), static_cast<int> (renderWidth),
			 static_cast<int> (renderHeight), GL_RGBA8 };

    // no need to flip as it'll be handled by the wallpaper rendering code
    int flip_y = 0;

    // The host loop is paced by the compositor's frame callbacks (vsync). Do not let libmpv
    // block until the frame's target time: with several outputs each owning a player on one
    // thread, that serialises every screen onto the slowest video's frame grid and judders
    // 24fps content on 60Hz outputs.
    int block_for_target_time = 0;

    mpv_render_param params[] = { { MPV_RENDER_PARAM_OPENGL_FBO, &fbo },
				  { MPV_RENDER_PARAM_FLIP_Y, &flip_y },
				  { MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block_for_target_time },
				  { MPV_RENDER_PARAM_INVALID, nullptr } };

    // Remember whether mpv had a decoded frame ready for this render pass; --screenshot uses
    // this to avoid capturing a video wallpaper before its first frame made it into the FBO
    uint64_t updateFlags = mpv_render_context_update (this->m_renderContext);
    bool hasNewFrame = (updateFlags & MPV_RENDER_UPDATE_FRAME) != 0;

    if (!hasNewFrame && this->m_renderedFrame) {
	return;
    }

    double pacingPeriod = 0.0;
    double pacingNow = 0.0;
    if (this->m_untimed && hasNewFrame) {
	if (this->m_videoFps <= 0.0) {
	    double fps = 0.0;
	    if (mpv_get_property (this->m_handle, "container-fps", MPV_FORMAT_DOUBLE, &fps) != 0 || fps <= 1.0
		|| fps > 240.0) {
		fps = 0.0;
		if (mpv_get_property (this->m_handle, "estimated-vf-fps", MPV_FORMAT_DOUBLE, &fps) != 0 || fps <= 1.0
		    || fps > 240.0) {
		    fps = 60.0;
		}
	    }
	    this->m_videoFps = fps;
	}

	pacingPeriod = VideoPacing::framePeriod (this->m_videoFps, this->m_playbackRate);
	pacingNow = std::chrono::duration<double> (std::chrono::steady_clock::now ().time_since_epoch ()).count ();
	VideoPacing::prepare (this->m_pacing, pacingNow, pacingPeriod);

	if (VideoPacing::shouldWait (this->m_pacing, pacingNow, pacingPeriod)) {
	    return;
	}

	if (VideoPacing::shouldSkip (this->m_pacing, pacingNow, pacingPeriod)) {
	    int skip_render = 1;
	    mpv_render_param skipParams[] { { MPV_RENDER_PARAM_SKIP_RENDERING, &skip_render },
					    { MPV_RENDER_PARAM_INVALID, nullptr } };
	    const bool skipped = mpv_render_context_render (this->m_renderContext, skipParams) >= 0;
	    updateFlags = mpv_render_context_update (this->m_renderContext);
	    hasNewFrame = (updateFlags & MPV_RENDER_UPDATE_FRAME) != 0;
	    VideoPacing::onSkipped (this->m_pacing, skipped && hasNewFrame, pacingNow, pacingPeriod);
	    if (!hasNewFrame) {
		return;
	    }
	}
    }

    if (hasNewFrame) {
	this->m_hasFrame = true;
    }

    mpv_render_context_render (this->m_renderContext, params);
    if (this->m_untimed && pacingPeriod > 0.0) {
	VideoPacing::onRendered (this->m_pacing, pacingNow, pacingPeriod);
    }
    this->m_renderedFrame = true;
    ++this->m_frameSerial;
}

bool GLPlayer::hasFrame () const { return this->m_hasFrame; }

uint64_t GLPlayer::getFrameSerial () const { return this->m_frameSerial; }

int GLPlayer::getWidth () const { return this->m_width; }
int GLPlayer::getHeight () const { return this->m_height; }

void GLPlayer::prepareGL () {
    if (!this->m_doWeOwnFramebuffer || this->m_fbo != GL_NONE) {
	return;
    }

    glGenFramebuffers (1, &this->m_fbo);
    glBindFramebuffer (GL_FRAMEBUFFER, this->m_fbo);
    glBindTexture (GL_TEXTURE_2D, this->m_outputTexture);
    // reset texture's contents
    glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, this->m_width, this->m_height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    constexpr GLenum drawBuffers[1] = { GL_COLOR_ATTACHMENT0 };
    glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, this->m_outputTexture, 0);
    glDrawBuffers (1, drawBuffers);

    // ensure first framebuffer is okay
    if (glCheckFramebufferStatus (GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
	sLog.exception ("Framebuffers are not properly set");
    }

    // clear the framebuffer
    glClear (GL_COLOR_BUFFER_BIT);
}

void GLPlayer::init () {
    this->m_handle = mpv_create ();

    if (this->m_handle == nullptr) {
	sLog.exception ("Cannot create mpv context for video texture");
    }

    // setup mpv options for playback
    mpv_set_option_string (this->m_handle, "terminal", "yes");
#if NDEBUG
    mpv_set_option_string (this->m_handle, "msg-level", "all=status,statusline=no");
#else
    mpv_set_option_string (this->m_handle, "msg-level", "all=v");
#endif
    mpv_set_option_string (this->m_handle, "input-cursor", "no");
    mpv_set_option_string (this->m_handle, "cursor-autohide", "no");
    mpv_set_option_string (this->m_handle, "config", "no");
    mpv_set_option_string (this->m_handle, "fbo-format", "rgba8");
    mpv_set_option_string (this->m_handle, "vo", "libmpv");
    // wallpapers never use the clipboard; mpv 0.40's wayland clipboard backend busy-loops on a
    // hung-up selection fd after an image is copied (mpv-player/mpv#16139, fixed in mpv 0.41)
    mpv_set_option_string (this->m_handle, "clipboard-backends", "vo");
    mpv_set_option_string (this->m_handle, "profile", "fast");
    mpv_set_option_string (this->m_handle, "untimed", this->m_untimed ? "yes" : "no");

    std::string hwdec = this->getContext ().getApp ().getContext ().settings.render.hwdec;
    if (hwdec == "auto") {
	const char* renderer = reinterpret_cast<const char*> (glGetString (GL_RENDERER));
	if (renderer != nullptr && (strstr (renderer, "AMD") != nullptr || strstr (renderer, "Radeon") != nullptr)) {
	    // Keep decoding on the same AMD iGPU that is rendering the scene instead of waking
	    // the NVIDIA dGPU through mpv's automatic nvdec selection. Zero-copy VAAPI avoids
	    // downloading and re-uploading every 4K frame through the CPU.
	    hwdec = "vaapi";
	}
    }

    // Copy decoders benefit from scaling before upload; zero-copy VAAPI frames cannot pass
    // through the software scale filter (mpv disables it) and are scaled by the render pass.
    if (hwdec != "vaapi") {
	const int outputWidth = this->getContext ().getOutput ().getFullWidth ();
	const int outputHeight = this->getContext ().getOutput ().getFullHeight ();
	const int maxWidth = std::min (1920, outputWidth > 0 ? outputWidth : 1920);
	const int maxHeight = std::min (1080, outputHeight > 0 ? outputHeight : 1080);
	if (this->m_doWeOwnFramebuffer && (this->m_width > maxWidth || this->m_height > maxHeight) && maxWidth > 0
	    && maxHeight > 0) {
	    const std::string vf = "scale=w=" + std::to_string (maxWidth) + ":h=" + std::to_string (maxHeight)
		+ ":force_original_aspect_ratio=decrease";
	    mpv_set_option_string (this->m_handle, "vf", vf.c_str ());
	}
    }
    // Wallpapers don't use mpv scripts/UI helpers; skip loading them to save threads
    mpv_set_option_string (this->m_handle, "load-scripts", "no");
    mpv_set_option_string (this->m_handle, "ytdl", "no");
    mpv_set_option_string (this->m_handle, "load-console", "no");
    mpv_set_option_string (this->m_handle, "load-stats-overlay", "no");
    mpv_set_option_string (this->m_handle, "load-auto-profiles", "no");
    mpv_set_option_string (this->m_handle, "osc", "no");
    // Keep our own video/audio sinks identifiable for automute
    mpv_set_option_string (this->m_handle, "audio-client-name", "linux-wallpaperengine");
    if (this->m_volume <= 0.0) {
	// Scene video textures and --silent/--volume 0 videos should not open audio output at all
	mpv_set_option_string (this->m_handle, "audio", "no");
    }

    if (mpv_initialize (this->m_handle) < 0) {
	sLog.exception ("Could not initialize mpv context");
    }

    // ensure video is muted and plays in a loop
    mpv_set_property_string (this->m_handle, "hwdec", hwdec.c_str ());
    mpv_set_property_string (this->m_handle, "loop", "inf");
    mpv_set_property (this->m_handle, "volume", MPV_FORMAT_DOUBLE, &this->m_volume);
    this->m_playbackRate = std::clamp (
	static_cast<double> (this->getContext ().getApp ().getContext ().settings.render.playbackRate), 0.05, 10.0
    );
    // Untimed texture videos are paced by our own clock below, so only timed videos use mpv's speed
    if (!this->m_untimed) {
	mpv_set_property (this->m_handle, "speed", MPV_FORMAT_DOUBLE, &this->m_playbackRate);
    }

    // initialize gl context for mpv
    mpv_opengl_init_params gl_init_params { get_proc_address, this };
    void* wlDisplay = this->getContext ().getDriver ().getWaylandDisplay ();
    mpv_render_param params[4] { { MPV_RENDER_PARAM_API_TYPE, const_cast<char*> (MPV_RENDER_API_TYPE_OPENGL) },
				 { MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl_init_params },
				 { MPV_RENDER_PARAM_WL_DISPLAY, wlDisplay },
				 { MPV_RENDER_PARAM_INVALID, nullptr } };
    if (wlDisplay == nullptr) {
	params[2] = params[3];
    }

    if (mpv_render_context_create (&this->m_renderContext, this->m_handle, params) < 0) {
	sLog.exception ("Failed to initialize MPV's GL context");
    }

    // mute the video if required
    mpv_set_property_string (this->m_handle, "mute", this->m_muted ? "yes" : "no");
    // ensure play/pause status is respected too
    mpv_set_property_string (this->m_handle, "pause", this->m_paused ? "yes" : "no");
}

void GLPlayer::setSource (const std::filesystem::path& file) { this->m_file = file; }

void GLPlayer::setSource (MemoryStreamProtocolUniquePtr source) { this->m_stream = std::move (source); }

void GLPlayer::play () {
    if (this->m_handle != nullptr) {
	sLog.exception ("Cannot play the same GLPlayer twice");
    }

    if (!this->m_file.has_value () && !this->m_stream.has_value ()) {
	sLog.exception ("Cannot play a GLPlayer without a source");
    }

    this->init ();

    if (this->m_file.has_value ()) {
	// build the path to the video file
	const char* command[] = { "loadfile", this->m_file.value ().c_str (), nullptr };

	if (mpv_command (this->m_handle, command) < 0) {
	    sLog.exception ("Cannot load video to play");
	}
    } else if (this->m_stream) {
	this->m_stream.value ()->registerReadCallback (this->m_handle);

	// start playing the video
	const char* command[] = { "loadfile", "buffer://", nullptr };

	if (mpv_command (this->m_handle, command) < 0) {
	    sLog.exception ("Cannot load video texture to play");
	}
    }
}

void GLPlayer::stop () {
    // clean up mpv and get it ready to start again at some point
    if (this->m_renderContext) {
	mpv_render_context_free (this->m_renderContext);
	this->m_renderContext = nullptr;
    }

    if (this->m_handle) {
	mpv_terminate_destroy (this->m_handle);
	this->m_handle = nullptr;
    }

    this->m_paused = false;
    this->m_renderedFrame = false;
    this->m_hasFrame = false;
    this->m_frameSerial = 0;
    this->m_playbackRate = 1.0;
    this->m_videoFps = 0.0;
    VideoPacing::reset (this->m_pacing);
    this->m_renderWidth = 0;
    this->m_renderHeight = 0;
}
