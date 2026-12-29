#pragma once

#include "PlaybackRecorder.h"
#include <array>
#include <chrono>
#include <cstdint>
#include <pulse/pulseaudio.h>
#include <string>

namespace WallpaperEngine::Audio::Drivers::Recorders {
class PulseAudioPlaybackRecorder final : public PlaybackRecorder {
public:
    PulseAudioPlaybackRecorder ();
    ~PulseAudioPlaybackRecorder () override;

    void update () override;

private:
    struct CaptureBuffer {
	/** Interleaved stereo frames are split into left/right windows for the FFT */
	std::array<float, AUDIO_SPECTRUM_FRAME_SIZE> pendingLeft {};
	std::array<float, AUDIO_SPECTRUM_FRAME_SIZE> pendingRight {};
	std::array<float, AUDIO_SPECTRUM_FRAME_SIZE> readyLeft {};
	std::array<float, AUDIO_SPECTRUM_FRAME_SIZE> readyRight {};
	/** Partial frame carried between reads when a chunk does not align to a sample frame */
	std::array<uint8_t, AUDIO_SPECTRUM_CHANNELS * sizeof (float)> partialFrame {};
	size_t partialFrameBytes = 0;
	size_t pendingFrames = 0;
	bool fullFrameReady = false;
    };

    static void contextStateCallback (pa_context* context, void* userdata);
    static void contextSubscribeCallback (
	pa_context* context, pa_subscription_event_type_t type, uint32_t index, void* userdata
    );
    static void serverInfoCallback (pa_context* context, const pa_server_info* info, void* userdata);
    static void streamStateCallback (pa_stream* stream, void* userdata);
    static void streamReadCallback (pa_stream* stream, size_t nbytes, void* userdata);

    void connect ();
    void disconnect ();
    void connectionFailed ();
    [[nodiscard]] bool isConnected () const;
    void pushFrame (float left, float right);
    void clearSpectrum ();

    pa_mainloop* m_mainloop = nullptr;
    pa_mainloop_api* m_mainloopApi = nullptr;
    pa_context* m_context = nullptr;
    pa_stream* m_captureStream = nullptr;
    std::string m_monitorName;

    CaptureBuffer m_capture;
    AudioSpectrumAnalyser m_analyser;
    float m_destination16[2][16] = {};
    float m_destination32[2][32] = {};
    float m_destination64[2][64] = {};

    std::chrono::steady_clock::time_point m_lastUpdate;
    std::chrono::steady_clock::time_point m_connectStarted;
    std::chrono::steady_clock::time_point m_nextConnectAttempt;
    bool m_unreachable = false;
    bool m_contextFailed = false;
};
} // namespace WallpaperEngine::Audio::Drivers::Recorders
