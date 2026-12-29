#include "PulseAudioPlaybackRecorder.h"
#include "WallpaperEngine/Logging/Log.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace WallpaperEngine::Audio::Drivers::Recorders {
namespace {
    // how long the server gets to accept a new connection
    constexpr std::chrono::milliseconds CONNECT_TIMEOUT { 2000 };
    // how long to wait before trying to reach the server again
    constexpr std::chrono::seconds RECONNECT_INTERVAL { 5 };
    // upper bound of server events handled at the start of each frame
    constexpr int MAX_EVENTS_PER_FRAME = 128;
    // smoothing time constant (matches the ~0.3/frame movement the old code had at 60 fps)
    constexpr float SMOOTHING_TAU_SECONDS = 0.045f;
    // 10 ms capture fragments and 750 ms worth of server-side buffer
    constexpr size_t FRAGMENT_MS = 10;
    constexpr size_t MAX_BUFFER_MS = 750;

    template <size_t Bands>
    void smoothSpectrum (
	float (&current)[2][Bands], const float (&destination)[2][Bands], const float alpha
    ) {
	for (int channel = 0; channel < 2; ++channel) {
	    for (size_t band = 0; band < Bands; ++band) {
		current[channel][band]
		    += (destination[channel][band] - current[channel][band]) * alpha;
	    }
	}
    }
} // namespace

PulseAudioPlaybackRecorder::PulseAudioPlaybackRecorder () {
    this->m_lastUpdate = std::chrono::steady_clock::now();
    this->m_mainloop = pa_mainloop_new ();
    this->m_mainloopApi = pa_mainloop_get_api (this->m_mainloop);
    this->connect ();
}

PulseAudioPlaybackRecorder::~PulseAudioPlaybackRecorder () {
    this->disconnect ();

    if (this->m_mainloop != nullptr) {
	pa_mainloop_free (this->m_mainloop);
    }
}

bool PulseAudioPlaybackRecorder::isConnected () const {
    return this->m_context != nullptr && pa_context_get_state (this->m_context) == PA_CONTEXT_READY;
}

void PulseAudioPlaybackRecorder::connect () {
    const auto now = std::chrono::steady_clock::now ();

    this->m_connectStarted = now;
    this->m_nextConnectAttempt = now + RECONNECT_INTERVAL;
    this->m_context = pa_context_new (this->m_mainloopApi, "wallpaperengine-audioprocessing");

    if (this->m_context == nullptr) {
	this->connectionFailed ();
	return;
    }

    pa_context_set_state_callback (this->m_context, &PulseAudioPlaybackRecorder::contextStateCallback, this);
    pa_context_set_subscribe_callback (this->m_context, &PulseAudioPlaybackRecorder::contextSubscribeCallback, this);

    if (pa_context_connect (this->m_context, nullptr, PA_CONTEXT_NOFLAGS, nullptr) < 0) {
	this->connectionFailed ();
    }
}

void PulseAudioPlaybackRecorder::disconnect () {
    if (this->m_captureStream != nullptr) {
	pa_stream_disconnect (this->m_captureStream);
	pa_stream_unref (this->m_captureStream);
	this->m_captureStream = nullptr;
    }
    this->m_monitorName.clear ();

    if (this->m_context != nullptr) {
	pa_context_disconnect (this->m_context);
	pa_context_unref (this->m_context);
	this->m_context = nullptr;
    }
}

void PulseAudioPlaybackRecorder::connectionFailed () {
    if (!this->m_unreachable) {
	sLog.error ("Cannot reach the PulseAudio server, audio processing is disabled until it's back");
    }

    this->m_unreachable = true;
    this->disconnect ();
    this->clearSpectrum ();
}

void PulseAudioPlaybackRecorder::clearSpectrum () {
    std::memset (this->m_destination16, 0, sizeof (this->m_destination16));
    std::memset (this->m_destination32, 0, sizeof (this->m_destination32));
    std::memset (this->m_destination64, 0, sizeof (this->m_destination64));
    this->m_capture.pendingFrames = 0;
    this->m_capture.partialFrameBytes = 0;
    this->m_capture.fullFrameReady = false;
}

void PulseAudioPlaybackRecorder::contextStateCallback (pa_context* context, void* userdata) {
    auto* recorder = static_cast<PulseAudioPlaybackRecorder*> (userdata);

    switch (pa_context_get_state (context)) {
	case PA_CONTEXT_READY:
	    {
		pa_operation* subscribe = pa_context_subscribe (
		    context,
		    static_cast<pa_subscription_mask_t> (PA_SUBSCRIPTION_MASK_SINK | PA_SUBSCRIPTION_MASK_SOURCE),
		    nullptr, nullptr
		);
		if (subscribe) {
		    pa_operation_unref (subscribe);
		}

		pa_operation* info
		    = pa_context_get_server_info (context, &PulseAudioPlaybackRecorder::serverInfoCallback, userdata);
		if (info) {
		    pa_operation_unref (info);
		}
		break;
	    }
	case PA_CONTEXT_FAILED:
	case PA_CONTEXT_TERMINATED:
	    recorder->m_contextFailed = true;
	    break;
	default:
	    break;
    }
}

void PulseAudioPlaybackRecorder::contextSubscribeCallback (
    pa_context* context, pa_subscription_event_type_t, uint32_t, void* userdata
) {
    // sink changes mean re-take the capture stream
    pa_operation* info
	= pa_context_get_server_info (context, &PulseAudioPlaybackRecorder::serverInfoCallback, userdata);
    if (info) {
	pa_operation_unref (info);
    }
}

void PulseAudioPlaybackRecorder::serverInfoCallback (
    pa_context* context, const pa_server_info* info, void* userdata
) {
    if (info == nullptr || info->default_sink_name == nullptr) {
	return;
    }

    auto* recorder = static_cast<PulseAudioPlaybackRecorder*> (userdata);
    const std::string monitorName = std::string (info->default_sink_name) + ".monitor";

    // Every sink/source event lands here; keep a healthy stream that already records the
    // default sink's monitor instead of opening another one.
    if (recorder->m_captureStream != nullptr) {
	const pa_stream_state_t state = pa_stream_get_state (recorder->m_captureStream);
	const char* device
	    = state == PA_STREAM_READY ? pa_stream_get_device_name (recorder->m_captureStream) : nullptr;
	const bool current = state == PA_STREAM_READY
	    ? (device != nullptr && monitorName == device)
	    : (state == PA_STREAM_CREATING && recorder->m_monitorName == monitorName);
	if (current) {
	    return;
	}

	// unref alone leaves a connected stream recording on the server: disconnect first.
	pa_stream_disconnect (recorder->m_captureStream);
	pa_stream_unref (recorder->m_captureStream);
	recorder->m_captureStream = nullptr;
	recorder->m_capture.pendingFrames = 0;
	recorder->m_capture.partialFrameBytes = 0;
	recorder->m_capture.fullFrameReady = false;
    }

    pa_sample_spec spec {};
    spec.format = PA_SAMPLE_FLOAT32LE;
    spec.rate = AUDIO_SPECTRUM_SAMPLE_RATE;
    spec.channels = AUDIO_SPECTRUM_CHANNELS;

    recorder->m_captureStream = pa_stream_new (context, "output monitor", &spec, nullptr);
    if (recorder->m_captureStream == nullptr) {
	sLog.error ("Failed to create input stream for recording");
	return;
    }
    recorder->m_monitorName = monitorName;

    pa_stream_set_state_callback (
	recorder->m_captureStream, &PulseAudioPlaybackRecorder::streamStateCallback, userdata
    );
    pa_stream_set_read_callback (
	recorder->m_captureStream, &PulseAudioPlaybackRecorder::streamReadCallback, userdata
    );

    pa_buffer_attr attr {};
    const size_t bytesPerSec = pa_bytes_per_second (&spec);
    const uint32_t fragsize = static_cast<uint32_t> (bytesPerSec * FRAGMENT_MS / 1000);
    // PulseAudio expects -1 for attributes it should choose itself
    attr.maxlength = fragsize + static_cast<uint32_t> (bytesPerSec * MAX_BUFFER_MS / 1000);
    attr.tlength = static_cast<uint32_t> (-1);
    attr.prebuf = static_cast<uint32_t> (-1);
    attr.minreq = static_cast<uint32_t> (-1);
    attr.fragsize = fragsize;

    if (pa_stream_connect_record (
	    recorder->m_captureStream, monitorName.c_str (), &attr, PA_STREAM_ADJUST_LATENCY
	)
	!= 0) {
	sLog.error ("Failed to connect to input for recording");
    }
}

void PulseAudioPlaybackRecorder::streamStateCallback (pa_stream* stream, void* userdata) {
    switch (pa_stream_get_state (stream)) {
	case PA_STREAM_FAILED:
	    sLog.error ("Cannot open stream for capture. Audio processing is disabled");
	    break;
	case PA_STREAM_READY:
	    sLog.debug ("Capture stream ready");
	    break;
	default:
	    break;
    }
}

void PulseAudioPlaybackRecorder::streamReadCallback (pa_stream* stream, size_t, void* userdata) {
    auto* recorder = static_cast<PulseAudioPlaybackRecorder*> (userdata);

    // Careful when to pa_stream_peek() and pa_stream_drop()!
    // c.f. https://www.freedesktop.org/software/pulseaudio/doxygen/stream_8h.html#ac2838c449cde56e169224d7fe3d00824
    const void* data = nullptr;
    size_t currentSize = 0;

    if (pa_stream_peek (stream, &data, &currentSize) != 0) {
	sLog.error ("Failed to peek at stream data...");
	return;
    }

    if (data == nullptr && currentSize == 0) {
	return;
    }

    if (data == nullptr) {
	// Hole in the buffer; dropping it also discards any partial frame being assembled
	recorder->m_capture.partialFrameBytes = 0;
	if (pa_stream_drop (stream) != 0) {
	    sLog.error ("Failed to drop a hole while capturing!");
	}
	return;
    }

    const auto* bytes = static_cast<const uint8_t*> (data);
    constexpr size_t FrameBytes = AUDIO_SPECTRUM_CHANNELS * sizeof (float);
    size_t offset = 0;

    while (offset < currentSize) {
	const size_t missing = FrameBytes - recorder->m_capture.partialFrameBytes;
	const size_t take = std::min (missing, currentSize - offset);

	std::memcpy (
	    recorder->m_capture.partialFrame.data () + recorder->m_capture.partialFrameBytes,
	    bytes + offset, take
	);
	recorder->m_capture.partialFrameBytes += take;
	offset += take;

	if (recorder->m_capture.partialFrameBytes == FrameBytes) {
	    float left = 0.0f;
	    float right = 0.0f;

	    std::memcpy (&left, recorder->m_capture.partialFrame.data (), sizeof (float));
	    std::memcpy (
		&right, recorder->m_capture.partialFrame.data () + sizeof (float), sizeof (float)
	    );
	    recorder->pushFrame (left, right);
	    recorder->m_capture.partialFrameBytes = 0;
	}
    }

    if (pa_stream_drop (stream) != 0) {
	sLog.error ("Failed to drop data after peeking");
    }
}

void PulseAudioPlaybackRecorder::pushFrame (const float left, const float right) {
    this->m_capture.pendingLeft[this->m_capture.pendingFrames] = left;
    this->m_capture.pendingRight[this->m_capture.pendingFrames] = right;
    this->m_capture.pendingFrames++;

    if (this->m_capture.pendingFrames == AUDIO_SPECTRUM_FRAME_SIZE) {
	// keep only the newest full window, like the previous skip-to-newest buffering did
	this->m_capture.readyLeft = this->m_capture.pendingLeft;
	this->m_capture.readyRight = this->m_capture.pendingRight;
	this->m_capture.pendingFrames = 0;
	this->m_capture.fullFrameReady = true;
    }
}

void PulseAudioPlaybackRecorder::update () {
    const auto now = std::chrono::steady_clock::now ();

    // Drain every pending server event. A single iterate consumes roughly one packet per
    // rendered frame; with 10 ms fragments more arrive than that, and a backlog would grow
    // the reactivity latency until the server-side buffer saturates.
    for (int event = 0; event < MAX_EVENTS_PER_FRAME; ++event) {
	if (pa_mainloop_iterate (this->m_mainloop, 0, nullptr) <= 0) {
	    break;
	}
    }

    if (this->m_contextFailed) {
	this->m_contextFailed = false;
	this->connectionFailed ();
    }

    if (this->m_context == nullptr) {
	if (now >= this->m_nextConnectAttempt) {
	    this->connect ();
	}
    } else if (!this->isConnected () && now - this->m_connectStarted >= CONNECT_TIMEOUT) {
	this->connectionFailed ();
    }

    if (this->isConnected () && this->m_unreachable) {
	sLog.out ("Reconnected to the PulseAudio server, audio processing resumed");
	this->m_unreachable = false;
    }

    if (this->m_capture.fullFrameReady) {
	this->m_capture.fullFrameReady = false;
	this->m_analyser.analyse (
	    this->m_capture.readyLeft.data (), this->m_capture.readyRight.data (), this->m_destination16,
	    this->m_destination32, this->m_destination64
	);
    }

    const float elapsed
	= std::clamp (std::chrono::duration<float> (now - this->m_lastUpdate).count (), 0.0f, 0.25f);
    this->m_lastUpdate = now;
    const float alpha = 1.0f - std::exp (-elapsed / SMOOTHING_TAU_SECONDS);

    smoothSpectrum (this->audio16, this->m_destination16, alpha);
    smoothSpectrum (this->audio32, this->m_destination32, alpha);
    smoothSpectrum (this->audio64, this->m_destination64, alpha);
}
} // namespace WallpaperEngine::Audio::Drivers::Recorders
