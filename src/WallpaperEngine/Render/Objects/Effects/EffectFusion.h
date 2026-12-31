#pragma once

#include <glm/glm.hpp>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/Material.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"

namespace WallpaperEngine::Render::Objects::EffectFusion {

enum class Kind { Tint, Scroll, Pulse };

struct Constant {
    std::string uniform;
    int type = 0; // 0 float, 1 vec2, 2 vec3
    bool dynamic = false;
    const WallpaperEngine::Data::Model::DynamicValue* value = nullptr;
    float f = 0.0f;
    glm::vec2 v2 {};
    glm::vec3 v3 {};
};

struct Effect {
    Kind kind = Kind::Tint;
    int blendMode = 30;
    bool mask = false;
    int pulseAlpha = 0;
    int pulseColor = 1;
    int audioProcessing = 0;
    std::string noiseTexture;
    std::string maskTexture;
    std::vector<Constant> constants;
};

struct Output {
    std::string vertex;
    std::string fragment;
    WallpaperEngine::Data::Model::TextureMap textures;
    std::vector<Constant> dynamicBindings;
};

constexpr uint64_t TINT_VERT_DIGEST = 0x44a654be156cd064ULL;
constexpr uint64_t TINT_FRAG_DIGEST = 0xca2fda2a889f579fULL;
// Scene 3636445841 ships packaged variants of scroll/pulse shaders in scene.pkg; their math is
// equivalent under the restricted combos supported by fusion.
constexpr uint64_t SCROLL_PACKAGED_VERT_DIGEST = 0x56ef010e7b7ec213ULL;
constexpr uint64_t SCROLL_PACKAGED_FRAG_DIGEST = 0xb50ba9a9beb11feaULL;
constexpr uint64_t SCROLL_VERT_DIGEST = 0x91dd156f7a9607cfULL;
constexpr uint64_t SCROLL_FRAG_DIGEST = 0xb50ba9a9beb11feaULL;
constexpr uint64_t PULSE_PACKAGED_VERT_DIGEST = 0xe5be0e420cc115c3ULL;
constexpr uint64_t PULSE_PACKAGED_FRAG_DIGEST = 0x109cae69b9fb6abeULL;
constexpr uint64_t PULSE_VERT_DIGEST = 0x80e0650cc04cc4d4ULL;
constexpr uint64_t PULSE_FRAG_DIGEST = 0x711303307fff01f9ULL;

// Built-in godrays chain: downsample2 -> cast -> gaussian x -> gaussian y -> combine.
constexpr uint64_t GODRAYS_DOWNSAMPLE2_VERT_DIGEST = 0xbc22265db7b5d3b2ULL;
constexpr uint64_t GODRAYS_DOWNSAMPLE2_FRAG_DIGEST = 0x525f45b088da0f19ULL;
constexpr uint64_t GODRAYS_CAST_VERT_DIGEST = 0xd79fdf7492be2a0bULL;
constexpr uint64_t GODRAYS_CAST_FRAG_DIGEST = 0xc2e638733d385523ULL;
constexpr uint64_t GODRAYS_GAUSSIAN_VERT_DIGEST = 0xf2691bb42ee14182ULL;
constexpr uint64_t GODRAYS_GAUSSIAN_FRAG_DIGEST = 0x63824c9d2fd7a981ULL;
constexpr uint64_t GODRAYS_COMBINE_VERT_DIGEST = 0x0476a6e91b2a5837ULL;
constexpr uint64_t GODRAYS_COMBINE_FRAG_DIGEST = 0x583df2f923506262ULL;

// Built-in localcontrast chain (scene 3636445841): downsample4 -> gaussian -> gaussian (vertical) -> combine.
constexpr uint64_t LOCALCONTRAST_DOWNSAMPLE4_VERT_DIGEST = 0x3a4c26393e0942b5ULL;
constexpr uint64_t LOCALCONTRAST_DOWNSAMPLE4_FRAG_DIGEST = 0x90129640d847dc6cULL;
constexpr uint64_t LOCALCONTRAST_GAUSSIAN_VERT_DIGEST = 0x37e9d85337d0fb40ULL;
constexpr uint64_t LOCALCONTRAST_GAUSSIAN_FRAG_DIGEST = 0x9d0f6bd9fd87c004ULL;
constexpr uint64_t LOCALCONTRAST_COMBINE_VERT_DIGEST = 0x2065db789a921674ULL;
constexpr uint64_t LOCALCONTRAST_COMBINE_FRAG_DIGEST = 0x6b7fbc578df02d9bULL;

std::optional<Kind> classifyBuiltIn (uint64_t vertexDigest, uint64_t fragmentDigest);

bool validateEffect (const Effect& effect);

// True when the four digest pairs are exactly the built-in localcontrast chain in order.
bool isLocalContrastPassSequence (const std::vector<std::pair<uint64_t, uint64_t>>& passDigests);

// True when every constant in both maps is static (no property binding, no script source).
bool allConstantsStatic (
    const WallpaperEngine::Data::Model::ShaderConstantMap& materialConstants,
    const WallpaperEngine::Data::Model::ShaderConstantMap& overrideConstants
);

// True when binds exactly match the expected effect-local layout for localcontrast pass `passIndex` (0..3).
bool localContrastPassBindsValid (int passIndex, const WallpaperEngine::Data::Model::TextureMap& binds);
// True when the four passes' bind maps match the expected localcontrast layout in order.
bool localContrastBindsValid (const std::vector<WallpaperEngine::Data::Model::TextureMap>& binds);

// True when the five digest pairs are exactly the built-in godrays chain in order.
bool isGodrayPassSequence (const std::vector<std::pair<uint64_t, uint64_t>>& passDigests);
// True when binds match the expected effect-local layout for godrays pass `passIndex` (0..4).
bool godrayPassBindsValid (int passIndex, const WallpaperEngine::Data::Model::TextureMap& binds);
// Reads a static Float/Int constant from override (highest priority) or material constants.
bool readStaticFloatConstant (
    const WallpaperEngine::Data::Model::ShaderConstantMap& materialConstants,
    const WallpaperEngine::Data::Model::ShaderConstantMap& overrideConstants, const std::string& key,
    float& value
);

// Compose a fused shader. Mutates effects to assign final uniform names.
void compose (std::vector<Effect>& effects, Output& output);

} // namespace WallpaperEngine::Render::Objects::EffectFusion