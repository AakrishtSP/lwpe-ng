#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/Drivers/FramePacing.h"

using WallpaperEngine::Render::Drivers::FramePacing::advanceDeadline;
using Catch::Approx;

TEST_CASE ("Frame pacing keeps the target rate across per-frame loop overhead") {
    constexpr double period = 1.0 / 60.0;
    double deadline = 0.0;
    double now = 0.0;
    int frames = 0;

    // Simulate 1 ms of work before/after the measured render plus 1 ms of render work.
    while (now < 60.0) {
	const double start = now;
	// Render/dispatch happens between start and end; deadline is based on the loop start.
	deadline = advanceDeadline (deadline, start, period);
	now = start + 0.003;
	if (deadline > now) {
	    // Sleep until the deadline.
	    now = deadline;
	}
	now += 0.001; // loop overhead after waking
	frames++;
    }

    CHECK (frames == 3600);
    CHECK (deadline == Approx (60.0).margin (period));
}

TEST_CASE ("Frame pacing resets after a stall instead of bursting frames") {
    constexpr double period = 1.0 / 60.0;
    const double stalled = 5.0;
    CHECK (advanceDeadline (period, stalled, period) == Approx (stalled + period));
}
