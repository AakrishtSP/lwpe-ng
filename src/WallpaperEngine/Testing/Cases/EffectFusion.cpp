#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/Objects/Effects/EffectFusion.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"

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

TEST_CASE ("EffectFusion: localcontrast digest sequence accepts exact chain") {
    std::vector<std::pair<uint64_t, uint64_t>> digests = {
	{ LOCALCONTRAST_DOWNSAMPLE4_VERT_DIGEST, LOCALCONTRAST_DOWNSAMPLE4_FRAG_DIGEST },
	{ LOCALCONTRAST_GAUSSIAN_VERT_DIGEST, LOCALCONTRAST_GAUSSIAN_FRAG_DIGEST },
	{ LOCALCONTRAST_GAUSSIAN_VERT_DIGEST, LOCALCONTRAST_GAUSSIAN_FRAG_DIGEST },
	{ LOCALCONTRAST_COMBINE_VERT_DIGEST, LOCALCONTRAST_COMBINE_FRAG_DIGEST },
    };
    CHECK (isLocalContrastPassSequence (digests));
}

TEST_CASE ("EffectFusion: localcontrast digest sequence rejects wrong order or size") {
    std::vector<std::pair<uint64_t, uint64_t>> wrong = {
	{ LOCALCONTRAST_GAUSSIAN_VERT_DIGEST, LOCALCONTRAST_GAUSSIAN_FRAG_DIGEST },
	{ LOCALCONTRAST_DOWNSAMPLE4_VERT_DIGEST, LOCALCONTRAST_DOWNSAMPLE4_FRAG_DIGEST },
	{ LOCALCONTRAST_GAUSSIAN_VERT_DIGEST, LOCALCONTRAST_GAUSSIAN_FRAG_DIGEST },
	{ LOCALCONTRAST_COMBINE_VERT_DIGEST, LOCALCONTRAST_COMBINE_FRAG_DIGEST },
    };
    CHECK_FALSE (isLocalContrastPassSequence (wrong));
    std::vector<std::pair<uint64_t, uint64_t>> shortChain = {
	{ LOCALCONTRAST_DOWNSAMPLE4_VERT_DIGEST, LOCALCONTRAST_DOWNSAMPLE4_FRAG_DIGEST },
	{ LOCALCONTRAST_GAUSSIAN_VERT_DIGEST, LOCALCONTRAST_GAUSSIAN_FRAG_DIGEST },
    };
    CHECK_FALSE (isLocalContrastPassSequence (shortChain));
}

TEST_CASE ("EffectFusion: static constant eligibility") {
    using WallpaperEngine::Data::Model::ShaderConstantMap;
    using WallpaperEngine::Data::Model::UserSetting;
    ShaderConstantMap empty;
    CHECK (allConstantsStatic (empty, empty));

    ShaderConstantMap material;
    auto staticSetting = std::make_unique<UserSetting> ();
    staticSetting->property = nullptr;
    staticSetting->value = std::make_unique<WallpaperEngine::Data::Model::DynamicValue> ();
    material.emplace ("k", std::move (staticSetting));

    ShaderConstantMap overrideMap;
    CHECK (allConstantsStatic (material, overrideMap));

    ShaderConstantMap scriptSourceMap;
    auto scriptSetting = std::make_unique<UserSetting> ();
    scriptSetting->property = nullptr;
    scriptSetting->value = std::make_unique<WallpaperEngine::Data::Model::DynamicValue> ();
    scriptSetting->value->setScriptSource ("return 1;");
    scriptSourceMap.emplace ("k", std::move (scriptSetting));
    CHECK_FALSE (allConstantsStatic (scriptSourceMap, empty));
}

TEST_CASE ("EffectFusion: localcontrast rejects external binds") {
    using WallpaperEngine::Data::Model::TextureMap;
    CHECK (localContrastPassBindsValid (0, TextureMap { { 0, "previous" } }));
    CHECK_FALSE (localContrastPassBindsValid (0, TextureMap { { 0, "_rt_imageLayerComposite_999_a" } }));
    CHECK_FALSE (localContrastPassBindsValid (0, TextureMap { { 1, "masks/foo" } }));
    CHECK_FALSE (localContrastPassBindsValid (3, TextureMap { { 0, "_rt_QuarterCompoBuffer1" } }));
}

TEST_CASE ("EffectFusion: localcontrast pass bind layout") {
    using WallpaperEngine::Data::Model::TextureMap;
    std::vector<TextureMap> binds = {
	{ { 0, "previous" } },
	{ { 0, "_rt_QuarterCompoBuffer1" } },
	{ { 0, "_rt_QuarterCompoBuffer2" } },
	{ { 0, "_rt_QuarterCompoBuffer1" }, { 2, "previous" } },
    };
    CHECK (localContrastBindsValid (binds));

    std::vector<TextureMap> bad = binds;
    bad[3] = { { 0, "_rt_QuarterCompoBuffer1" }, { 2, "_rt_imageLayerComposite_999_a" } };
    CHECK_FALSE (localContrastBindsValid (bad));
}

TEST_CASE ("EffectFusion: godray digest sequence accepts exact chain") {
    std::vector<std::pair<uint64_t, uint64_t>> digests = {
	{ GODRAYS_DOWNSAMPLE2_VERT_DIGEST, GODRAYS_DOWNSAMPLE2_FRAG_DIGEST },
	{ GODRAYS_CAST_VERT_DIGEST, GODRAYS_CAST_FRAG_DIGEST },
	{ GODRAYS_GAUSSIAN_VERT_DIGEST, GODRAYS_GAUSSIAN_FRAG_DIGEST },
	{ GODRAYS_GAUSSIAN_VERT_DIGEST, GODRAYS_GAUSSIAN_FRAG_DIGEST },
	{ GODRAYS_COMBINE_VERT_DIGEST, GODRAYS_COMBINE_FRAG_DIGEST },
    };
    CHECK (isGodrayPassSequence (digests));
    std::swap (digests[1], digests[2]);
    CHECK_FALSE (isGodrayPassSequence (digests));
    digests.pop_back ();
    CHECK_FALSE (isGodrayPassSequence (digests));
}

TEST_CASE ("EffectFusion: godray pass binds layout") {
    using WallpaperEngine::Data::Model::TextureMap;
    CHECK (godrayPassBindsValid (0, TextureMap { { 0, "previous" } }));
    CHECK (godrayPassBindsValid (1, TextureMap { { 0, "_rt_HalfCompoBuffer1" } }));
    CHECK (godrayPassBindsValid (2, TextureMap { { 0, "_rt_HalfCompoBuffer2" } }));
    CHECK (godrayPassBindsValid (3, TextureMap { { 0, "_rt_HalfCompoBuffer1" } }));
    CHECK (godrayPassBindsValid (4, TextureMap { { 0, "_rt_HalfCompoBuffer2" }, { 1, "previous" } }));
    CHECK_FALSE (godrayPassBindsValid (0, TextureMap { { 0, "_rt_HalfCompoBuffer1" } }));
    CHECK_FALSE (godrayPassBindsValid (4, TextureMap { { 0, "_rt_imageLayerComposite_9_a" } }));
}

TEST_CASE ("EffectFusion: static float constant extraction") {
    using WallpaperEngine::Data::Model::DynamicValue;
    using WallpaperEngine::Data::Model::ShaderConstantMap;
    using WallpaperEngine::Data::Model::UserSetting;

    ShaderConstantMap empty;
    ShaderConstantMap material;
    auto staticF = std::make_unique<UserSetting> ();
    staticF->value = std::make_unique<DynamicValue> (0.02f);
    material.emplace ("rayintensity", std::move (staticF));
    float value = 0.0f;
    CHECK (readStaticFloatConstant (empty, material, "rayintensity", value));
    CHECK (value == 0.02f);

    ShaderConstantMap intMap;
    auto staticI = std::make_unique<UserSetting> ();
    staticI->value = std::make_unique<DynamicValue> (2);
    intMap.emplace ("rayintensity", std::move (staticI));
    CHECK (readStaticFloatConstant (empty, intMap, "rayintensity", value));
    CHECK (value == 2.0f);

    ShaderConstantMap scriptMap;
    auto scripted = std::make_unique<UserSetting> ();
    scripted->value = std::make_unique<DynamicValue> (0.02f);
    scripted->value->setScriptSource ("return 0.5;");
    scriptMap.emplace ("rayintensity", std::move (scripted));
    CHECK_FALSE (readStaticFloatConstant (empty, scriptMap, "rayintensity", value));

    ShaderConstantMap wrongType;
    auto vec = std::make_unique<UserSetting> ();
    vec->value = std::make_unique<DynamicValue> (glm::vec2 (0.0f, 1.0f));
    wrongType.emplace ("rayintensity", std::move (vec));
    CHECK_FALSE (readStaticFloatConstant (empty, wrongType, "rayintensity", value));
    CHECK_FALSE (readStaticFloatConstant (empty, empty, "rayintensity", value));
}
