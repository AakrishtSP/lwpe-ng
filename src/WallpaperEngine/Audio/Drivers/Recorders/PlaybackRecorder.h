#pragma once

#include "kiss_fftr.h"

namespace WallpaperEngine::Audio::Drivers::Recorders {
/** Sample rate of the monitor capture stream (matches the desktop's usual mix rate) */
constexpr int AUDIO_SPECTRUM_SAMPLE_RATE = 48000;
/** Capture stream channels (left, right) */
constexpr int AUDIO_SPECTRUM_CHANNELS = 2;
/** Samples per channel in one analysis window */
constexpr int AUDIO_SPECTRUM_FRAME_SIZE = 1024;

/**
 * Computes the 16/32/64-band audio spectrum Wallpaper Engine shaders expect from a
 * stereo window of float samples. Bands are logarithmically spaced across the audible
 * range and values are normalized to [0, 1].
 */
class AudioSpectrumAnalyser {
public:
    AudioSpectrumAnalyser ();
    ~AudioSpectrumAnalyser ();
    AudioSpectrumAnalyser (const AudioSpectrumAnalyser&) = delete;
    AudioSpectrumAnalyser& operator= (const AudioSpectrumAnalyser&) = delete;

    void analyse (
	const float* left, const float* right, float out16[2][16], float out32[2][32], float out64[2][64]
    );

private:
    kiss_fftr_cfg m_config;
    float m_inputLeft[AUDIO_SPECTRUM_FRAME_SIZE] = {};
    float m_inputRight[AUDIO_SPECTRUM_FRAME_SIZE] = {};
    kiss_fft_cpx m_fftLeft[AUDIO_SPECTRUM_FRAME_SIZE / 2 + 1] = {};
    kiss_fft_cpx m_fftRight[AUDIO_SPECTRUM_FRAME_SIZE / 2 + 1] = {};
};

class PlaybackRecorder {
public:
    virtual ~PlaybackRecorder () = default;

    virtual void update ();

    /** Smoothed spectrum bands, [0] = left channel, [1] = right channel */
    float audio16[2][16] = {};
    float audio32[2][32] = {};
    float audio64[2][64] = {};
};
} // namespace WallpaperEngine::Audio::Drivers::Recorders
