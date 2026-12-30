#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Data/Model/Object.h"

using WallpaperEngine::Data::Model::ScalarAnimation;
using WallpaperEngine::Data::Model::ScalarAnimationKeyframe;

TEST_CASE ("Scalar animation fades and holds its final value") {
    const ScalarAnimation animation = {
	.keyframes = { { .frame = 0.0f, .value = 1.0f }, { .frame = 30.0f, .value = 0.0f } },
	.fps = 30.0f,
	.length = 30.0f,
	.loop = false,
    };

    CHECK (animation.sample (0.0f) == 1.0f);
    CHECK (animation.sample (0.5f) == 0.5f);
    CHECK (animation.sample (1.0f) == 0.0f);
    CHECK (animation.sample (10.0f) == 0.0f);
}

TEST_CASE ("Scalar animation holds before the first keyframe and loops when enabled") {
    const ScalarAnimation animation = {
	.keyframes = { { .frame = 30.0f, .value = 0.0f }, { .frame = 60.0f, .value = 1.0f } },
	.fps = 30.0f,
	.length = 90.0f,
	.loop = true,
    };

    CHECK (animation.sample (0.0f) == 0.0f);
    CHECK (animation.sample (1.5f) == 0.5f);
    // 3 seconds is one full 90-frame cycle at 30 fps
    CHECK (animation.sample (3.0f) == 0.0f);
}
