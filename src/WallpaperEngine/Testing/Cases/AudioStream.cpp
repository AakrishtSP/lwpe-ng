#include <catch2/catch_test_macros.hpp>
#include <cstring>
#include <sstream>

#include "WallpaperEngine/Audio/Drivers/AudioDriver.h"

using namespace WallpaperEngine;

namespace {
class StereoDriver final : public Audio::Drivers::AudioDriver {
public:
    using AudioDriver::AudioDriver;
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
    }
    CHECK (input.use_count () == 1);
    REQUIRE_THROWS (Audio::AudioStream (audio, std::make_shared<std::istringstream> ("invalid")));
}

TEST_CASE_METHOD (AudioFixture, "Audio stream respects output capacity and releases queued packets on stop") {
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
    AVBufferRef* witness = nullptr;
    {
	Audio::AudioStream stream (audio, context);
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
