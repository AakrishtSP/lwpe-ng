#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "WallpaperEngine/Data/Builders/UserSettingBuilder.h"
#include "WallpaperEngine/Render/Objects/ParticleOverride.h"

using namespace WallpaperEngine::Data::Builders;
using namespace WallpaperEngine::Data::Model;
using WallpaperEngine::Render::Objects::particleInstanceOverrideJson;

TEST_CASE ("Particle child objects inherit parent instance overrides") {
    ParticleInstanceOverride parent {
	.enabled = UserSettingBuilder::fromValue (true),
	.alpha = UserSettingBuilder::fromValue (0.6f),
	.size = UserSettingBuilder::fromValue (0.14f),
	.lifetime = UserSettingBuilder::fromValue (1.0f),
	.rate = UserSettingBuilder::fromValue (0.66f),
	.speed = UserSettingBuilder::fromValue (1.0f),
	.count = UserSettingBuilder::fromValue (1.37f),
	.color = UserSettingBuilder::fromValue (glm::vec3 (1.0f)),
	.colorn = UserSettingBuilder::fromValue (glm::vec3 (1.0f, 0.647f, 0.0f)),
    };

    const auto json = particleInstanceOverrideJson (parent);
    const auto alpha = json.at ("alpha").get<float> ();
    const auto size = json.at ("size").get<float> ();
    const auto rate = json.at ("rate").get<float> ();
    const auto count = json.at ("count").get<float> ();
    const auto colorn = json.at ("colorn").get<std::string> ();
    const bool enabled = json.at ("enabled").get<bool> ();

    CHECK (enabled);
    REQUIRE (alpha == Catch::Approx (0.6f));
    REQUIRE (size == Catch::Approx (0.14f));
    REQUIRE (rate == Catch::Approx (0.66f));
    REQUIRE (count == Catch::Approx (1.37f));
    REQUIRE (colorn == "1.000000 0.647000 0.000000");
}
