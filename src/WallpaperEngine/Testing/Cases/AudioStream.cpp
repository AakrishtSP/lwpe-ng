#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstring>
#include <future>
#include <sstream>

#include "WallpaperEngine/Audio/Drivers/SDLAudioDriver.h"

using namespace WallpaperEngine;

namespace {
class StereoDriver final : public Audio::Drivers::AudioDriver {
public:
    using AudioDriver::AudioDriver;
    bool prepared = false;
    void ensureOutput () override { prepared = true; }
    int addStream (Audio::AudioStream*) override { return 0; }
    void removeStream (int) override { }
    AVSampleFormat getFormat () const override { return AV_SAMPLE_FMT_S16; }
    int getChannels () const override { return 2; }
    int getSampleRate () const override { return 48000; }
};
struct AudioFixture {
    char name[5] = "lwpe";
    char* argv[2] = { name, nullptr };
    Application::ApplicationContext app { 1, argv };
    Render::Drivers::Detectors::FullScreenDetector fullscreen { app };
    Audio::Drivers::Detectors::AudioPlayingDetector detector { app, fullscreen };
    Audio::Drivers::Recorders::PlaybackRecorder recorder;
    StereoDriver driver { app, detector, recorder };
    Audio::AudioContext audio { driver };

    AudioFixture () { app.state.general.keepRunning = true; }
};
}

TEST_CASE_METHOD (AudioFixture, "Audio stream closes custom input on shutdown and failed opens") {
    using namespace std::string_literals;
    // One channel of silent 48 kHz, 16-bit PCM.
    const auto wav = "RIFF\x64\0\0\0WAVEfmt \x10\0\0\0\1\0\1\0\x80\xbb\0\0"
		     "\0\x77\1\0\2\0\x10\0data\x40\0\0\0"s
	+ std::string (64, '\0');
    auto input = std::make_shared<std::istringstream> (wav);
    {
	Audio::AudioStream stream (audio, input);
	CHECK (stream.isInitialized ());
	CHECK (driver.prepared);
    }
    CHECK (input.use_count () == 1);
    REQUIRE_THROWS (Audio::AudioStream (audio, std::make_shared<std::istringstream> ("invalid")));
}

TEST_CASE_METHOD (AudioFixture, "Wallpapers without sound streams leave the SDL output unopened") {
    app.settings.audio.enabled = true;
    Audio::Drivers::SDLAudioDriver device (app, detector, recorder);
    CHECK (device.getSpec ().freq == 0);
}

static AVCodecContext* pcmDecoder () {
    const auto codec = avcodec_find_decoder (AV_CODEC_ID_PCM_S16LE);
    REQUIRE (codec);
    auto* context = avcodec_alloc_context3 (codec);
    REQUIRE (context);
    context->sample_rate = 48000;
#if FF_API_OLD_CHANNEL_LAYOUT
    context->channels = 1;
    context->channel_layout = AV_CH_LAYOUT_MONO;
#else
    av_channel_layout_default (&context->ch_layout, 1);
#endif
    REQUIRE (avcodec_open2 (context, codec, nullptr) == 0);
    return context;
}

TEST_CASE_METHOD (AudioFixture, "A full audio queue sleeps until consumption or stop") {
    using namespace std::chrono_literals;
    const bool consume = GENERATE (true, false);
    Audio::AudioStream stream (audio, pcmDecoder ());
    AVPacket* packet = av_packet_alloc ();
    REQUIRE (packet);
    REQUIRE (av_new_packet (packet, MAX_QUEUE_SIZE) == 0);
    stream.queuePacket (packet);
    av_packet_free (&packet);
    auto reader = std::async (std::launch::async, [&] { return stream.waitForQueueSpace (); });
    CHECK (reader.wait_for (20ms) == std::future_status::timeout);
    if (consume) {
	CHECK (stream.dequeuePacket ());
    } else {
	stream.stop ();
    }
    if (reader.wait_for (1s) != std::future_status::ready) {
	stream.stop ();
	FAIL ("Audio reader was not woken");
    }
    CHECK (reader.get () == consume);
}

TEST_CASE_METHOD (AudioFixture, "Audio stream respects output capacity and releases queued packets on stop") {
    AVBufferRef* witness = nullptr;
    {
	Audio::AudioStream stream (audio, pcmDecoder ());
	AVPacket* packet = av_packet_alloc ();
	REQUIRE (packet);
	for (int i = 0; i < 3; ++i) {
	    REQUIRE (av_new_packet (packet, 64) == 0);
	    std::memset (packet->data, 1, packet->size);
	    if (i == 2) {
		witness = av_buffer_ref (packet->buf);
	    }
	    stream.queuePacket (packet);
	}
	av_packet_free (&packet);
	stream.markFinished ();
	uint8_t output[129] {};
	CHECK (stream.decodeFrame (output, sizeof (output)) == 128);
	CHECK (output[126] != 0);
	CHECK (output[128] == 0);
	CHECK (stream.getQueuePacketCount () == 1);
    }
    REQUIRE (witness);
    CHECK (av_buffer_get_ref_count (witness) == 1);
    av_buffer_unref (&witness);
}
