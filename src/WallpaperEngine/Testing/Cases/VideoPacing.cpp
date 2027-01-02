#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/VideoPlayback/MPV/VideoPacing.h"

using namespace WallpaperEngine::VideoPlayback::MPV::VideoPacing;

TEST_CASE ("Video pacing renders every frame at a 60 fps engine cadence") {
    State state;
    double now = 0.0;
    const double period = framePeriod (60.0, 1.0);
    int rendered = 0;
    int skipped = 0;

    for (int frame = 0; frame < 600; frame++) {
	prepare (state, now, period);
	if (!shouldWait (state, now, period)) {
	    if (shouldSkip (state, now, period)) {
		skipped++;
		onSkipped (state, true, now, period);
	    }
	    onRendered (state, now, period);
	    rendered++;
	}
	now += period;
    }

    CHECK (rendered == 600);
    CHECK (skipped == 0);
}

TEST_CASE ("Video pacing caps 60 fps video on a 165 fps engine without dropping frames") {
    State state;
    double now = 0.0;
    const double period = framePeriod (60.0, 1.0);
    int rendered = 0;
    int skipped = 0;

    for (int frame = 0; frame < 1650; frame++) {
	prepare (state, now, period);
	if (!shouldWait (state, now, period)) {
	    if (shouldSkip (state, now, period)) {
		skipped++;
		onSkipped (state, true, now, period);
	    }
	    onRendered (state, now, period);
	    rendered++;
	}
	now += 1.0 / 165.0;
    }

    CHECK (rendered >= 598);
    CHECK (rendered <= 600);
    CHECK (skipped == 0);
}

TEST_CASE ("Video pacing never skips consecutive frames after a decoder stall") {
    State state;
    const double period = framePeriod (60.0, 1.0);
    double now = 0.0;

    prepare (state, now, period);
    onRendered (state, now, period);

    now += period * 2.0;
    prepare (state, now, period);
    REQUIRE (shouldSkip (state, now, period));
    onSkipped (state, false, now, period);

    now += period;
    prepare (state, now, period);
    CHECK_FALSE (shouldSkip (state, now, period));
    CHECK_FALSE (shouldWait (state, now, period));
    onRendered (state, now, period);

    now += period;
    prepare (state, now, period);
    CHECK_FALSE (shouldWait (state, now, period));
    CHECK_FALSE (shouldSkip (state, now, period));
}

TEST_CASE ("A shared scene video pauses only when all outputs stop and resumes on the first visible output") {
    CHECK_FALSE (shouldUpdateTexturePause (true, false));
    CHECK (shouldUpdateTexturePause (true, true));
    CHECK (shouldUpdateTexturePause (false, true));
    CHECK (shouldUpdateTexturePause (false, false));
}
