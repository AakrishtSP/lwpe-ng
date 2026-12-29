#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Audio/Drivers/Recorders/PlaybackRecorder.h"
#include "WallpaperEngine/Audio/Drivers/Recorders/PulseAudioPlaybackRecorder.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>

using WallpaperEngine::Audio::Drivers::Recorders::AudioSpectrumAnalyser;
using WallpaperEngine::Audio::Drivers::Recorders::PulseAudioPlaybackRecorder;
using namespace WallpaperEngine::Audio::Drivers::Recorders;

namespace {
constexpr float TwoPi = 6.28318530717958647692f;

std::array<float, AUDIO_SPECTRUM_FRAME_SIZE> makeSine (float frequency, float amplitude) {
    std::array<float, AUDIO_SPECTRUM_FRAME_SIZE> samples {};

    for (int i = 0; i < AUDIO_SPECTRUM_FRAME_SIZE; ++i) {
	samples[i] = amplitude
	    * std::sin (TwoPi * frequency * static_cast<float> (i) / AUDIO_SPECTRUM_SAMPLE_RATE);
    }

    return samples;
}

template <size_t Bands> bool allInRange (const float (&values)[2][Bands]) {
    for (int channel = 0; channel < 2; ++channel) {
	for (size_t band = 0; band < Bands; ++band) {
	    if (!(values[channel][band] >= 0.0f && values[channel][band] <= 1.0f)) {
		return false;
	    }
	}
    }

    return true;
}

template <size_t Bands> float maxBand (const float (&values)[2][Bands], int channel, size_t first, size_t last) {
    float result = 0.0f;

    for (size_t band = first; band <= last && band < Bands; ++band) {
	result = std::max (result, values[channel][band]);
    }

    return result;
}
} // namespace

TEST_CASE ("PulseAudioPlaybackRecorder doesn't block when no server is running") {
    const char* previous = std::getenv ("PULSE_SERVER");
    const bool hadPrevious = previous != nullptr;
    const std::string previousValue = hadPrevious ? previous : "";
    setenv ("PULSE_SERVER", "unix:/tmp/lwe-no-pulse-server/native", 1);

    const auto start = std::chrono::steady_clock::now ();
    auto recorder = std::make_unique<PulseAudioPlaybackRecorder> ();
    const auto constructTime = std::chrono::steady_clock::now () - start;

    CHECK (constructTime < std::chrono::milliseconds (500));

    for (int frame = 0; frame < 20; ++frame) {
	const auto updateStart = std::chrono::steady_clock::now ();
	recorder->update ();
	const auto updateTime = std::chrono::steady_clock::now () - updateStart;
	REQUIRE (updateTime < std::chrono::milliseconds (100));
    }

    CHECK (maxBand (recorder->audio64, 0, 0, 63) == 0.0f);
    CHECK (maxBand (recorder->audio64, 1, 0, 63) == 0.0f);

    recorder.reset ();

    if (hadPrevious) {
	setenv ("PULSE_SERVER", previousValue.c_str (), 1);
    } else {
	unsetenv ("PULSE_SERVER");
    }
}

TEST_CASE ("Audio spectrum: silence produces an empty spectrum") {
    AudioSpectrumAnalyser analyser;
    std::array<float, AUDIO_SPECTRUM_FRAME_SIZE> silence {};
    float out16[2][16] = {};
    float out32[2][32] = {};
    float out64[2][64] = {};

    analyser.analyse (silence.data (), silence.data (), out16, out32, out64);

    CHECK (allInRange (out16));
    CHECK (allInRange (out32));
    CHECK (allInRange (out64));

    for (size_t band = 0; band < 64; ++band) {
	CHECK (out64[0][band] == 0.0f);
	CHECK (out64[1][band] == 0.0f);
    }
}

TEST_CASE ("Audio spectrum: stereo channels stay separate") {
    AudioSpectrumAnalyser analyser;
    const auto tone = makeSine (1000.0f, 0.1f);
    const std::array<float, AUDIO_SPECTRUM_FRAME_SIZE> silence {};
    float out16[2][16] = {};
    float out32[2][32] = {};
    float out64[2][64] = {};

    analyser.analyse (tone.data (), silence.data (), out16, out32, out64);

    // 1000 Hz falls around 58.5% of the logarithmic band range: band 37 of 64
    CHECK (maxBand (out64, 0, 35, 40) > 0.5f);
    CHECK (maxBand (out64, 1, 0, 63) == 0.0f);
    CHECK (maxBand (out16, 0, 8, 11) > 0.5f);
    CHECK (maxBand (out32, 0, 17, 21) > 0.5f);
    CHECK (allInRange (out16));
    CHECK (allInRange (out32));
    CHECK (allInRange (out64));
}

TEST_CASE ("Audio spectrum: low and high frequencies land in their expected bands") {
    AudioSpectrumAnalyser analyser;
    const std::array<float, AUDIO_SPECTRUM_FRAME_SIZE> silence {};
    float out16[2][16] = {};
    float out32[2][32] = {};
    float out64[2][64] = {};

    const auto bass = makeSine (100.0f, 0.1f);
    analyser.analyse (bass.data (), silence.data (), out16, out32, out64);
    CHECK (maxBand (out64, 0, 0, 20) > 0.2f);
    CHECK (maxBand (out64, 0, 45, 63) == 0.0f);

    const auto treble = makeSine (8000.0f, 0.1f);
    analyser.analyse (treble.data (), silence.data (), out16, out32, out64);
    CHECK (maxBand (out64, 0, 52, 63) > 0.2f);
    CHECK (maxBand (out64, 0, 0, 30) == 0.0f);
}

TEST_CASE ("Audio spectrum: quiet signals are clamped to zero and loud signals to one") {
    AudioSpectrumAnalyser analyser;
    const std::array<float, AUDIO_SPECTRUM_FRAME_SIZE> silence {};
    float out16[2][16] = {};
    float out32[2][32] = {};
    float out64[2][64] = {};

    const auto quiet = makeSine (440.0f, 1e-5f);
    analyser.analyse (quiet.data (), quiet.data (), out16, out32, out64);
    CHECK (maxBand (out64, 0, 0, 63) == 0.0f);
    CHECK (maxBand (out64, 1, 0, 63) == 0.0f);

    const auto loud = makeSine (440.0f, 1.0f);
    analyser.analyse (loud.data (), loud.data (), out16, out32, out64);
    CHECK (maxBand (out64, 0, 0, 63) == 1.0f);
    CHECK (maxBand (out64, 1, 0, 63) == 1.0f);
    CHECK (allInRange (out16));
    CHECK (allInRange (out32));
    CHECK (allInRange (out64));
}
