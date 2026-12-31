#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/Objects/Effects/EffectFusion.h"

using namespace WallpaperEngine::Render::Objects::EffectFusion;

TEST_CASE ("EffectFusion: digest classification accepts exact pairs") {
    CHECK (classifyBuiltIn (TINT_VERT_DIGEST, TINT_FRAG_DIGEST) == Kind::Tint);
    CHECK (classifyBuiltIn (SCROLL_VERT_DIGEST, SCROLL_FRAG_DIGEST) == Kind::Scroll);
    CHECK (classifyBuiltIn (SCROLL_PACKAGED_VERT_DIGEST, SCROLL_PACKAGED_FRAG_DIGEST) == Kind::Scroll);
    CHECK (classifyBuiltIn (PULSE_VERT_DIGEST, PULSE_FRAG_DIGEST) == Kind::Pulse);
    CHECK (classifyBuiltIn (PULSE_PACKAGED_VERT_DIGEST, PULSE_PACKAGED_FRAG_DIGEST) == Kind::Pulse);
    CHECK_FALSE (classifyBuiltIn (TINT_VERT_DIGEST, SCROLL_FRAG_DIGEST).has_value ());
    CHECK_FALSE (classifyBuiltIn (0, 0).has_value ());
}

TEST_CASE ("EffectFusion: eligibility rejects unsupported combos") {
    Effect badTint;
    badTint.kind = Kind::Tint;
    badTint.blendMode = 0;
    badTint.constants = { Constant { "BlendAlpha", 0, false, nullptr, 1.0f, {}, {} },
			  Constant { "TintColor", 2, false, nullptr, 0.0f, {}, glm::vec3 (1, 0, 0) } };
    CHECK_FALSE (validateEffect (badTint));

    Effect badPulse;
    badPulse.kind = Kind::Pulse;
    badPulse.audioProcessing = 1;
    badPulse.blendMode = 9;
    badPulse.pulseColor = 1;
    badPulse.constants.assign (9, Constant {});
    CHECK_FALSE (validateEffect (badPulse));

    Effect goodScroll;
    goodScroll.kind = Kind::Scroll;
    goodScroll.constants.assign (3, Constant {});
    CHECK (validateEffect (goodScroll));
}

TEST_CASE ("EffectFusion: texture slot validation") {
    Effect tint;
    tint.kind = Kind::Tint;
    tint.blendMode = 30;
    tint.mask = true;
    tint.maskTexture = "";
    tint.constants.assign (2, Constant {});
    CHECK_FALSE (validateEffect (tint));

    Effect pulse;
    pulse.kind = Kind::Pulse;
    pulse.blendMode = 9;
    pulse.pulseColor = 1;
    pulse.mask = true;
    pulse.maskTexture = "mask.png";
    pulse.noiseTexture = "util/noise";
    pulse.constants.assign (9, Constant {});
    CHECK (validateEffect (pulse));
}

TEST_CASE ("EffectFusion: compose tint->scroll->tint order and UV math") {
    Effect t0;
    t0.kind = Kind::Tint;
    t0.blendMode = 30;
    t0.constants = { Constant { "BlendAlpha", 0, false, nullptr, 0.5f, {}, {} },
		     Constant { "TintColor", 2, false, nullptr, 0.0f, {}, glm::vec3 (1, 1, 1) } };

    Effect sc;
    sc.kind = Kind::Scroll;
    sc.constants = { Constant { "ScrollX", 0, false, nullptr, 0.2f, {}, {} },
		     Constant { "ScrollY", 0, false, nullptr, 0.2f, {}, {} },
		     Constant { "Scale", 1, false, nullptr, 0.0f, glm::vec2 (1, 1), {} } };

    Effect t1;
    t1.kind = Kind::Tint;
    t1.blendMode = 30;
    t1.constants = { Constant { "BlendAlpha", 0, false, nullptr, 1.0f, {}, {} },
		     Constant { "TintColor", 2, false, nullptr, 0.0f, {}, glm::vec3 (1, 0, 0) } };

    std::vector<Effect> effects { t0, sc, t1 };
    Output out;
    compose (effects, out);

    CHECK (out.fragment.find ("fract ((uv + scroll * g_Time)") != std::string::npos);
    CHECK (out.fragment.find ("texture (g_Texture0, finalUv)") != std::string::npos);
    CHECK (out.fragment.find ("albedo = clamp (albedo, 0.0, 1.0);") != std::string::npos);
    CHECK (out.textures.empty ()); // no additional textures
    // dynamic bindings: none because all baked
    CHECK (out.dynamicBindings.empty ());
}

TEST_CASE ("EffectFusion: pulse mask/alpha and texture allocation") {
    Effect p;
    p.kind = Kind::Pulse;
    p.blendMode = 9;
    p.pulseColor = 1;
    p.pulseAlpha = 1;
    p.mask = true;
    p.maskTexture = "mask.png";
    p.noiseTexture = "util/noise";
    // 9 constants
    p.constants.resize (9);
    p.constants[0] = Constant { "PulseSpeed", 0, true, nullptr, 3.0f, {}, {} };
    p.constants[1] = Constant { "PulsePhase", 0, false, nullptr, 0.0f, {}, {} };
    p.constants[2] = Constant { "PulseAmount", 0, false, nullptr, 1.0f, {}, {} };
    p.constants[3] = Constant { "PulseThresholds", 1, false, nullptr, 0.0f, glm::vec2 (0, 1), {} };
    p.constants[4] = Constant { "NoiseSpeed", 0, false, nullptr, 0.5f, {}, {} };
    p.constants[5] = Constant { "NoiseAmount", 0, false, nullptr, 0.0f, {}, {} };
    p.constants[6] = Constant { "Power", 0, false, nullptr, 1.0f, {}, {} };
    p.constants[7] = Constant { "TintColor1", 2, false, nullptr, 0.0f, {}, glm::vec3 (1, 1, 1) };
    p.constants[8] = Constant { "TintColor2", 2, false, nullptr, 0.0f, {}, glm::vec3 (1, 1, 1) };

    // dynamic pointer null -> binding still added? We set dynamic true but value null; compose collects binding regardless.
    std::vector<Effect> effects { p };
    Output out;
    compose (effects, out);

    CHECK (out.fragment.find ("albedo.a *= pulse;") != std::string::npos);
    CHECK (out.fragment.find ("mix (sample, albedo, mask)") != std::string::npos);
    CHECK (out.textures.size () == 2); // noise + mask
    // dynamic binding count 1
    CHECK (out.dynamicBindings.size () == 1);
}