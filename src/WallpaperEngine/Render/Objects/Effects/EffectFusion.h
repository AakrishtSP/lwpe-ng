#pragma once

#include <glm/glm.hpp>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/Material.h"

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

std::optional<Kind> classifyBuiltIn (uint64_t vertexDigest, uint64_t fragmentDigest);

bool validateEffect (const Effect& effect);

// Compose a fused shader. Mutates effects to assign final uniform names.
void compose (std::vector<Effect>& effects, Output& output);

} // namespace WallpaperEngine::Render::Objects::EffectFusion