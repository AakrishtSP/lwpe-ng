#include "PlaybackRecorder.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace WallpaperEngine::Audio::Drivers::Recorders {
namespace {
    // audible range covered by the bands; low-end starts above DC (bin 0 is constant offset)
    constexpr float MIN_FREQUENCY = 20.0f;
    constexpr float MAX_FREQUENCY = 16000.0f;
    constexpr float TwoPi = 6.28318530717958647692f;

    /**
     * Maps the FFT of one channel to the given number of bands. Frequencies are
     * spaced logarithmically so bass and treble get comparable visual weight, and each
     * band samples the strongest FFT bin inside its range.
     */
    template <size_t Bands> void computeBands (const kiss_fft_cpx* fft, float (&out)[Bands]) {
	constexpr int MaxBin = AUDIO_SPECTRUM_FRAME_SIZE / 2;
	constexpr float BinWidth
	    = static_cast<float> (AUDIO_SPECTRUM_SAMPLE_RATE) / static_cast<float> (AUDIO_SPECTRUM_FRAME_SIZE);
	constexpr float Range = MAX_FREQUENCY / MIN_FREQUENCY;
	// Hann coherent-gain compensation: a sine of amplitude A gives |X| = A*N/4 windowed
	constexpr float PowerScale = 4.0f;

	for (size_t band = 0; band < Bands; ++band) {
	    const float lowFreq = MIN_FREQUENCY * std::pow (Range, static_cast<float> (band) / Bands);
	    const float highFreq = MIN_FREQUENCY * std::pow (Range, static_cast<float> (band + 1) / Bands);

	    int firstBin = std::max (1, static_cast<int> (std::floor (lowFreq / BinWidth)));
	    int lastBin = std::max (firstBin, static_cast<int> (std::floor (highFreq / BinWidth)));
	    lastBin = std::min (lastBin, MaxBin - 1);
	    firstBin = std::min (firstBin, lastBin);

	    float maxPower = 0.0f;
	    for (int bin = firstBin; bin <= lastBin; ++bin) {
		const float re = fft[bin].r;
		const float im = fft[bin].i;
		maxPower = std::max (maxPower, re * re + im * im);
	    }

	    float value = 0.0f;
	    if (maxPower > 0.0f) {
		const float db = 0.35f * std::log10 (maxPower * PowerScale);
		// boost higher bands, matching Wallpaper Engine's visual response
		const float weight
		    = 2.0f - std::exp (0.5f - static_cast<float> (band) / static_cast<float> (Bands - 1));
		value = std::clamp (db * weight, 0.0f, 1.0f);
	    }

	    out[band] = value;
	}
    }
} // namespace

AudioSpectrumAnalyser::AudioSpectrumAnalyser () {
    this->m_config = kiss_fftr_alloc (AUDIO_SPECTRUM_FRAME_SIZE, 0, nullptr, nullptr);
}

AudioSpectrumAnalyser::~AudioSpectrumAnalyser () { free (this->m_config); }

void AudioSpectrumAnalyser::analyse (
    const float* left, const float* right, float out16[2][16], float out32[2][32], float out64[2][64]
) {
    if (left == nullptr || right == nullptr || this->m_config == nullptr) {
	return;
    }

    // Hann window to keep tones from leaking into neighbouring bands
    for (int i = 0; i < AUDIO_SPECTRUM_FRAME_SIZE; ++i) {
	const float window = 0.5f * (1.0f - std::cos (TwoPi * i / AUDIO_SPECTRUM_FRAME_SIZE));
	this->m_inputLeft[i] = left[i] * window;
	this->m_inputRight[i] = right[i] * window;
    }

    kiss_fftr (this->m_config, this->m_inputLeft, this->m_fftLeft);
    kiss_fftr (this->m_config, this->m_inputRight, this->m_fftRight);

    for (int channel = 0; channel < 2; ++channel) {
	const kiss_fft_cpx* fft = channel == 0 ? this->m_fftLeft : this->m_fftRight;
	computeBands (fft, out16[channel]);
	computeBands (fft, out32[channel]);
	computeBands (fft, out64[channel]);
    }
}

void PlaybackRecorder::update () { }
} // namespace WallpaperEngine::Audio::Drivers::Recorders
