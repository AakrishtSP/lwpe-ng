#include "CImage.h"
#include "BasePassCache.h"
#include "Effects/EffectBounds.h"
#include "Effects/EffectFusion.h"
#include "EffectFilter.h"
#include "CompositeSize.h"
#include "PuppetUv.h"

#include "CRenderable.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <iterator>
#include <optional>
#include <sstream>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/rotate_vector.hpp>
#undef GLM_ENABLE_EXPERIMENTAL

#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/Material.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Data/Parsers/MaterialParser.h"
#include "WallpaperEngine/Data/Utils/BinaryReader.h"
#include "WallpaperEngine/Data/Utils/MemoryStream.h"
#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render::Objects;
using namespace WallpaperEngine::Render::Objects::Effects;
using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Data::Builders;
using namespace WallpaperEngine::Data::Utils;

namespace {
struct FusableShake {
    const ImageEffect* effect = nullptr;
    std::string flowTexture;
    std::string timeTexture;
    float speed = 1.0f;
    float strength = 0.1f;
    float frictionX = 1.0f;
    float frictionY = 1.0f;
    float boundsX = 0.0f;
    float boundsY = 1.0f;
};

float shakeConstant (const ImageEffectPassOverride& override, const char* name, float fallback) {
    const auto it = override.constants.find (name);
    if (it == override.constants.end () || it->second == nullptr || it->second->value == nullptr) {
	return fallback;
    }
    try {
	return it->second->value->getFloat ();
    } catch (const std::exception&) {
	return fallback;
    }
}

glm::vec2 shakeVec2 (const ImageEffectPassOverride& override, const char* name, const glm::vec2& fallback) {
    const auto it = override.constants.find (name);
    if (it == override.constants.end () || it->second == nullptr || it->second->value == nullptr) {
	return fallback;
    }
    try {
	return it->second->value->getVec2 ();
    } catch (const std::exception&) {
	return fallback;
    }
}

bool extractFusableShake (const ImageEffect& effect, FusableShake& out) {
    if (effect.effect == nullptr || !effect.effect->fbos.empty () || effect.effect->passes.size () != 1
	|| effect.passOverrides.size () != 1 || effect.passOverrides.front () == nullptr) {
	return false;
    }
    const auto* effectPass = effect.effect->passes.front ().get ();
    if (effectPass == nullptr || !effectPass->material.has_value () || effectPass->target.has_value ()
	|| !effectPass->binds.empty () || effectPass->material.value ()->passes.size () != 1) {
	return false;
    }
    const auto* materialPass = effectPass->material.value ()->passes.front ().get ();
    if (materialPass == nullptr || materialPass->shader != "effects/shake" || !materialPass->combos.empty ()
	|| !materialPass->constants.empty () || !materialPass->textures.empty ()
	|| !materialPass->usertextures.empty ()) {
	return false;
    }
    const auto& override = *effect.passOverrides.front ();
    if (!override.combos.empty () || !override.usertextures.empty () || override.shaderOverride.has_value ()) {
	return false;
    }
    const auto flow = override.textures.find (1);
    if (flow == override.textures.end () || flow->second.empty ()) {
	return false;
    }
    for (const auto& [index, _] : override.textures) {
	if (index != 1 && index != 2) {
	    return false;
	}
    }
    out = FusableShake {};
    out.effect = &effect;
    out.flowTexture = flow->second;
    if (const auto timeIt = override.textures.find (2); timeIt != override.textures.end ()) {
	out.timeTexture = timeIt->second;
    }
    out.speed = shakeConstant (override, "speed", out.speed);
    out.strength = shakeConstant (override, "strength", out.strength);
    const auto friction = shakeVec2 (override, "friction", { out.frictionX, out.frictionY });
    out.frictionX = friction.x;
    out.frictionY = friction.y;
    const auto bounds = shakeVec2 (override, "bounds", { out.boundsX, out.boundsY });
    out.boundsX = bounds.x;
    out.boundsY = bounds.y;
    return out.boundsY > out.boundsX && out.frictionX > 0.0f && out.frictionY > 0.0f;
}

bool isGodraysEffect (const ImageEffect& effect) {
    if (effect.effect == nullptr) {
	return false;
    }
    for (const auto& effectPass : effect.effect->passes) {
	if (effectPass == nullptr || !effectPass->material.has_value ()) {
	    continue;
	}
	for (const auto& materialPass : effectPass->material.value ()->passes) {
	    if (materialPass != nullptr && EffectFilter::isGodraysShader (materialPass->shader)) {
		return true;
	    }
	}
    }
    return false;
}

bool isMagentaNeonTint (const glm::vec3& color) { return color.r > 0.55f && color.g < 0.25f && color.b > 0.45f; }

using FusionEffect = WallpaperEngine::Render::Objects::EffectFusion::Effect;
using FusionKind = WallpaperEngine::Render::Objects::EffectFusion::Kind;
using FusionConstant = WallpaperEngine::Render::Objects::EffectFusion::Constant;

const WallpaperEngine::Data::Model::UserSetting* findConstantSetting (
    const Effects::CPass* pass, const std::string& key
) {
    const auto& override = pass->getOverride ();
    const auto oit = override.constants.find (key);
    if (oit != override.constants.end () && oit->second != nullptr) return oit->second.get ();
    const auto& materialPass = pass->getPass ();
    const auto mit = materialPass.constants.find (key);
    if (mit != materialPass.constants.end () && mit->second != nullptr) return mit->second.get ();
    return nullptr;
}

bool resolveFloatConstant (const WallpaperEngine::Data::Model::UserSetting* setting, FusionConstant& c) {
    if (setting == nullptr || setting->value == nullptr) return false;
    const auto type = setting->value->getType ();
    if (type == WallpaperEngine::Data::Model::DynamicValue::Float) {
	c.dynamic = true;
	c.value = setting->value.get ();
	c.f = setting->value->getFloat ();
	return true;
    }
    if (type == WallpaperEngine::Data::Model::DynamicValue::Int) {
	// Only bake static integer literals; dynamic int-backed values keep original passes.
	if (setting->property != nullptr) return false;
	if (setting->value->getScriptSource ().has_value ()) return false;
	c.dynamic = false;
	c.value = nullptr;
	c.f = static_cast<float> (setting->value->getInt ());
	return true;
    }
    return false;
}

bool extractFusableBuiltIn (const Effects::CPass* pass, FusionEffect& out) {
    if (pass == nullptr) return false;
    const auto* shader = pass->getShader ();
    if (shader == nullptr) return false;
    const uint64_t vertDigest = shader->getVertex ().getFileDigest ();
    const uint64_t fragDigest = shader->getFragment ().getFileDigest ();
    const auto kind = WallpaperEngine::Render::Objects::EffectFusion::classifyBuiltIn (vertDigest, fragDigest);
    if (!kind.has_value ()) return false;

    if (pass->getTarget ().has_value ()) return false;
    if (pass->getBlendingMode () != BlendingMode_Normal) return false;
    if (pass->hasBinds ()) return false;
    if (pass->hasGeometryCallback ()) return false;
    if (pass->hasPreviousInput ()) return false;

    const auto& materialPass = pass->getPass ();
    if (!materialPass.textures.empty () || !materialPass.usertextures.empty ()) return false;

    const auto& override = pass->getOverride ();
    if (override.shaderOverride.has_value ()) return false;

    out = FusionEffect {};
    out.kind = kind.value ();

    if (kind.value () == FusionKind::Tint) {
	// combos
	for (const auto& [key, _] : override.combos) {
	    if (key != "BLENDMODE" && key != "MASK") return false;
	}
	for (const auto& [key, _] : materialPass.combos) {
	    if (key != "BLENDMODE" && key != "MASK") return false;
	}
	const int blendMode = pass->getComboValue ("BLENDMODE");
	const int maskCombo = pass->getComboValue ("MASK");
	if (blendMode != 30) return false;
	if (maskCombo != 0 && maskCombo != 1) return false;

	// textures
	for (const auto& [index, _] : override.textures) {
	    if (index != 1) return false;
	}
	for (const auto& [index, _] : materialPass.textures) {
	    if (index != 1) return false;
	}
	const bool hasMask = (override.textures.find (1) != override.textures.end ())
	    || (materialPass.textures.find (1) != materialPass.textures.end ());
	if (hasMask != (maskCombo == 1)) return false;

	out.blendMode = blendMode;
	out.mask = (maskCombo == 1);
	if (hasMask) out.maskTexture = override.textures.count (1) ? override.textures.at (1) : materialPass.textures.at (1);

	// constants: alpha, color
	for (const auto& key : { std::string ("alpha"), std::string ("color") }) {
	    const auto* setting = findConstantSetting (pass, key);
	    FusionConstant c {};
	    c.uniform = key == "alpha" ? "BlendAlpha" : "TintColor";
	    if (key == "alpha") {
		c.type = 0;
		if (setting != nullptr) {
		    if (!resolveFloatConstant (setting, c)) return false;
		} else {
		    c.dynamic = false;
		    c.f = 1.0f;
		}
	    } else {
		c.type = 2;
		if (setting != nullptr) {
		    if (setting->value == nullptr || setting->value->getType () != WallpaperEngine::Data::Model::DynamicValue::Vec3) return false;
		    c.dynamic = true;
		    c.value = setting->value.get ();
		    c.v3 = setting->value->getVec3 ();
		} else {
		    c.dynamic = false;
		    c.v3 = glm::vec3 (1.0f, 0.0f, 0.0f);
		}
	    }
	    out.constants.push_back (c);
	}
    } else if (kind.value () == FusionKind::Scroll) {
	// combos must be empty
	if (!override.combos.empty () || !materialPass.combos.empty ()) return false;
	// textures must be empty
	if (!override.textures.empty () || !materialPass.textures.empty () || !override.usertextures.empty ()
	    || !materialPass.usertextures.empty ()) {
	    return false;
	}
	// constants
	const std::vector<std::pair<std::string, int>> keys = { { "speedx", 0 }, { "speedy", 0 }, { "repeat", 1 } };
	for (const auto& [key, type] : keys) {
	    const auto* setting = findConstantSetting (pass, key);
	    FusionConstant c {};
	    if (key == "speedx") c.uniform = "ScrollX";
	    else if (key == "speedy") c.uniform = "ScrollY";
	    else c.uniform = "Scale";
	    c.type = type;
	    if (setting != nullptr) {
		if (setting->value == nullptr) return false;
		if (type == 0) {
		    if (!resolveFloatConstant (setting, c)) return false;
		} else {
		    if (setting->value->getType () != WallpaperEngine::Data::Model::DynamicValue::Vec2) return false;
		    c.dynamic = true;
		    c.value = setting->value.get ();
		    c.v2 = setting->value->getVec2 ();
		}
	    } else {
		c.dynamic = false;
		if (key == "speedx" || key == "speedy") c.f = 0.2f;
		else c.v2 = glm::vec2 (1.0f, 1.0f);
	    }
	    out.constants.push_back (c);
	}
    } else if (kind.value () == FusionKind::Pulse) {
	// combos
	for (const auto& [key, _] : override.combos) {
	    if (key != "AUDIOPROCESSING" && key != "BLENDMODE" && key != "PULSEALPHA" && key != "PULSECOLOR"
		&& key != "MASK") {
		return false;
	    }
	}
	for (const auto& [key, _] : materialPass.combos) {
	    if (key != "AUDIOPROCESSING" && key != "BLENDMODE" && key != "PULSEALPHA" && key != "PULSECOLOR"
		&& key != "MASK") {
		return false;
	    }
	}
	const int audio = pass->getComboValue ("AUDIOPROCESSING");
	const int blendMode = pass->getComboValue ("BLENDMODE");
	const int pulseAlpha = pass->getComboValue ("PULSEALPHA");
	const int pulseColor = pass->getComboValue ("PULSECOLOR");
	const int maskCombo = pass->getComboValue ("MASK");
	if (audio != 0) return false;
	if (blendMode != 9) return false;
	if (pulseColor != 1) return false;
	if (pulseAlpha != 0 && pulseAlpha != 1) return false;
	if (maskCombo != 0 && maskCombo != 1) return false;

	// textures
	for (const auto& [index, _] : override.textures) {
	    if (index != 1 && index != 2) return false;
	}
	for (const auto& [index, _] : materialPass.textures) {
	    if (index != 1 && index != 2) return false;
	}
	const bool hasNoise = (override.textures.find (1) != override.textures.end ())
	    || (materialPass.textures.find (1) != materialPass.textures.end ());
	const bool hasMask = (override.textures.find (2) != override.textures.end ())
	    || (materialPass.textures.find (2) != materialPass.textures.end ());
	if (hasMask != (maskCombo == 1)) return false;

	out.blendMode = blendMode;
	out.pulseAlpha = pulseAlpha;
	out.pulseColor = pulseColor;
	out.audioProcessing = audio;
	out.mask = (maskCombo == 1);
	out.noiseTexture = hasNoise ? (override.textures.count (1) ? override.textures.at (1) : materialPass.textures.at (1))
				    : std::string ("util/noise");
	if (hasMask) out.maskTexture = override.textures.count (2) ? override.textures.at (2) : materialPass.textures.at (2);

	// constants
	const std::vector<std::pair<std::string, int>> keys = {
	    { "speed", 0 }, { "phase", 0 }, { "amount", 0 }, { "bounds", 1 }, { "noisespeed", 0 },
	    { "noiseamount", 0 }, { "power", 0 }, { "tintlow", 2 }, { "tinthigh", 2 }
	};
	const std::map<std::string, std::string> uniformNames = {
	    { "speed", "PulseSpeed" },   { "phase", "PulsePhase" },	  { "amount", "PulseAmount" },
	    { "bounds", "PulseThresholds" }, { "noisespeed", "NoiseSpeed" }, { "noiseamount", "NoiseAmount" },
	    { "power", "Power" },	  { "tintlow", "TintColor1" },	  { "tinthigh", "TintColor2" }
	};
	const std::map<std::string, float> floatDefaults = {
	    { "speed", 3.0f }, { "phase", 0.0f }, { "amount", 1.0f }, { "noisespeed", 0.5f },
	    { "noiseamount", 0.0f }, { "power", 1.0f }
	};
	for (const auto& [key, type] : keys) {
	    const auto* setting = findConstantSetting (pass, key);
	    FusionConstant c {};
	    c.uniform = uniformNames.at (key);
	    c.type = type;
	    if (setting != nullptr) {
		if (setting->value == nullptr) return false;
		if (type == 0) {
		    if (!resolveFloatConstant (setting, c)) return false;
		} else if (type == 1) {
		    if (setting->value->getType () != WallpaperEngine::Data::Model::DynamicValue::Vec2) return false;
		    c.dynamic = true;
		    c.value = setting->value.get ();
		    c.v2 = setting->value->getVec2 ();
		} else {
		    if (setting->value->getType () != WallpaperEngine::Data::Model::DynamicValue::Vec3) return false;
		    c.dynamic = true;
		    c.value = setting->value.get ();
		    c.v3 = setting->value->getVec3 ();
		}
	    } else {
		c.dynamic = false;
		if (type == 0) {
		    auto it = floatDefaults.find (key);
		    c.f = (it != floatDefaults.end ()) ? it->second : 0.0f;
		} else if (type == 1) {
		    c.v2 = glm::vec2 (0.0f, 1.0f);
		} else {
		    c.v3 = glm::vec3 (1.0f, 1.0f, 1.0f);
		}
	    }
	    out.constants.push_back (c);
	}
    }

    if (!WallpaperEngine::Render::Objects::EffectFusion::validateEffect (out)) return false;
    return true;
}

std::optional<glm::vec3> findMagentaCompositeTint (const Image& image, const std::vector<int>& skippedEffectIds) {
    for (const auto& effect : image.effects) {
	if (std::find (skippedEffectIds.begin (), skippedEffectIds.end (), static_cast<int> (effect->id))
	    != skippedEffectIds.end ()) {
	    continue;
	}
	if (!effect->visible->value->getBool ()) {
	    continue;
	}

	for (const auto& passOverride : effect->passOverrides) {
	    const auto compositeCombo = passOverride->combos.find ("COMPOSITE");
	    if (compositeCombo == passOverride->combos.end () || compositeCombo->second != 2) {
		continue;
	    }

	    const auto compositeColor = passOverride->constants.find ("compositecolor");
	    if (compositeColor == passOverride->constants.end () || compositeColor->second == nullptr
		|| compositeColor->second->value == nullptr) {
		continue;
	    }

	    const auto tint = compositeColor->second->value->getVec3 ();
	    if (isMagentaNeonTint (tint)) {
		return tint;
	    }
	}
    }

    return std::nullopt;
}

struct PuppetMeshBlock {
    size_t headerOffset = 0;
    uint32_t vertexBytes = 0;
    uint32_t indexBytes = 0;
};

std::optional<PuppetMeshBlock> findPuppetMeshBlock (
    const BinaryReader& reader, size_t markerSize, size_t mdlsOffset, size_t meshHeaderSize, size_t vertexStride
) {
    for (size_t offset = markerSize; offset + meshHeaderSize + sizeof (uint32_t) < mdlsOffset; offset++) {
	reader.base ().seekg (static_cast<std::streamoff> (offset + sizeof (uint32_t)), std::ios::beg);
	const uint32_t candidateVertexBytes = reader.nextUInt32 ();
	const size_t verticesOffset = offset + meshHeaderSize;
	const size_t indexLengthOffset = verticesOffset + candidateVertexBytes;

	if (candidateVertexBytes == 0 || candidateVertexBytes % vertexStride != 0
	    || indexLengthOffset + sizeof (uint32_t) > mdlsOffset) {
	    continue;
	}

	reader.base ().seekg (static_cast<std::streamoff> (indexLengthOffset), std::ios::beg);
	const uint32_t candidateIndexBytes = reader.nextUInt32 ();
	const size_t indicesOffset = indexLengthOffset + sizeof (uint32_t);
	if (candidateIndexBytes == 0 || candidateIndexBytes % (sizeof (uint16_t) * 3) != 0
	    || indicesOffset + candidateIndexBytes > mdlsOffset) {
	    continue;
	}

	return PuppetMeshBlock { .headerOffset = offset,
				 .vertexBytes = candidateVertexBytes,
				 .indexBytes = candidateIndexBytes };
    }

    return std::nullopt;
}
}

CImage::CImage (Wallpapers::CScene& scene, const Image& image) :
    CObject (scene, image), CRenderable (scene, image, *image.model->material), ScriptableObject (scene, image),
    m_sceneSpacePosition (GL_NONE), m_copySpacePosition (GL_NONE), m_passSpacePosition (GL_NONE),
    m_texcoordCopy (GL_NONE), m_texcoordPass (GL_NONE), m_modelViewProjectionScreen (),
    m_modelViewProjectionPass (glm::mat4 (1.0)), m_modelViewProjectionCopy (), m_modelViewProjectionScreenInverse (),
    m_modelViewProjectionPassInverse (glm::inverse (m_modelViewProjectionPass)), m_modelViewProjectionCopyInverse (),
    m_modelMatrix (), m_viewProjectionMatrix (), m_image (image), m_animatedAlpha (image.alpha->value->getFloat ()),
    m_pos (), m_initialized (false) {
    // register any properties in use on this object
    this->registerProperty ("origin", *image.origin->value);
    this->registerProperty ("scale", *image.scale->value);
    this->registerProperty ("angles", *image.angles->value);
    this->registerProperty ("visible", *image.visible->value);
    this->registerProperty ("alpha", *image.alpha->value);
    this->registerProperty ("color", *image.color->value);
    this->registerProperty ("parallaxDepth", *image.parallaxDepth->value);

    // get scene width and height to calculate positions
    auto scene_width = static_cast<float> (scene.getWidth ());
    auto scene_height = static_cast<float> (scene.getHeight ());

    const auto transform = this->resolveTransform (this->getImage ());
    glm::vec3 origin = transform.origin;
    glm::vec2 size = this->getSize ();
    glm::vec3 scale = transform.scale;

    this->detectTexture ();

    // detect texture (if any)
    if (this->m_texture == nullptr) {
	if (this->m_image.model->solidlayer && size.x == 0.0f && size.y == 0.0f) {
	    size.x = scene_width;
	    size.y = scene_height;
	}
	// if (this->m_image->isSolid ()) // layer receives cursor events:
	// https://docs.wallpaperengine.io/en/scene/scenescript/reference/event/cursor.html same applies to effects
	// TODO: create a dummy texture of correct size, fbo constructors should be enough, but this should be properly
	// handled
	this->m_texture = std::make_shared<CFBO> (
	    "", TextureFormat_ARGB8888, TextureFlags_NoFlags, 1, size.x, size.y, size.x, size.y
	);
    }

    // If the wallpaper doesn't specify a size, fall back to the texture or model dimensions
    if ((size.x == 0.0f || size.y == 0.0f) && this->m_texture != nullptr) {
	size.x = static_cast<float> (this->m_texture->getRealWidth ());
	size.y = static_cast<float> (this->m_texture->getRealHeight ());
    } else if (
	(size.x == 0.0f || size.y == 0.0f) && this->getImage ().model->width.has_value ()
	&& this->getImage ().model->height.has_value ()
    ) {
	size.x = static_cast<float> (this->getImage ().model->width.value ());
	size.y = static_cast<float> (this->getImage ().model->height.value ());
    }

    // fullscreen layers should use the whole projection's size
    // TODO: WHAT SHOULD AUTOSIZE DO?
    if (this->getImage ().model->fullscreen) {
	size = { scene_width, scene_height };
	origin = { scene_width / 2, scene_height / 2, 0 };

	// TODO: CHANGE ALIGNMENT TOO?
    }
    // load the puppet mesh early: the canvas may need to grow to fit the animated mesh,
    // which affects the quad, the FBO sizes and the local projections below
    this->m_hasPuppetMesh = this->loadPuppetMesh (size);
    if (this->m_hasPuppetMesh) {
	size = this->m_puppetSize;
    }
    this->m_size = size;

    glm::vec2 scaledSize = size * glm::vec2 (scale);

    // calculate the center and shift from there
    this->m_pos.x = origin.x - (scaledSize.x / 2);
    this->m_pos.w = origin.y + (scaledSize.y / 2);
    this->m_pos.z = origin.x + (scaledSize.x / 2);
    this->m_pos.y = origin.y - (scaledSize.y / 2);

    if (this->getImage ().alignment.find ("top") != std::string::npos) {
	this->m_pos.y -= scaledSize.y / 2;
	this->m_pos.w -= scaledSize.y / 2;
    } else if (this->getImage ().alignment.find ("bottom") != std::string::npos) {
	this->m_pos.y += scaledSize.y / 2;
	this->m_pos.w += scaledSize.y / 2;
    }

    if (this->getImage ().alignment.find ("left") != std::string::npos) {
	this->m_pos.x += scaledSize.x / 2;
	this->m_pos.z += scaledSize.x / 2;
    } else if (this->getImage ().alignment.find ("right") != std::string::npos) {
	this->m_pos.x -= scaledSize.x / 2;
	this->m_pos.z -= scaledSize.x / 2;
    }

    // wallpaper engine
    this->m_pos.x -= scene_width / 2;
    this->m_pos.y = scene_height / 2 - this->m_pos.y;
    this->m_pos.z -= scene_width / 2;
    this->m_pos.w = scene_height / 2 - this->m_pos.w;
    if (this->m_hasPuppetMesh) {
	this->updatePuppetScenePositionBuffer ();
    }

    // register both FBOs into the scene
    std::ostringstream nameA, nameB;

    // TODO: determine when _rt_imageLayerComposite and _rt_imageLayerAlbedo is used
    nameA << "_rt_imageLayerComposite_" << this->getImage ().id << "_a";
    nameB << "_rt_imageLayerComposite_" << this->getImage ().id << "_b";

    // Puppet effects are rendered in the source texture's UV space (masks are painted on the
    // source atlas, not on the warped canvas), then the mesh samples the processed texture.
    const bool puppetTextureSpacePredicted = this->m_hasPuppetMesh && this->getTexture () != nullptr
	&& !this->getTexture ()->isAnimated () && !this->getImage ().effects.empty ()
	&& this->getImage ().colorBlendMode->value->getInt () == 0;
    if (puppetTextureSpacePredicted) {
	this->m_puppetTextureSize = { static_cast<float> (this->getTexture ()->getRealWidth ()),
				      static_cast<float> (this->getTexture ()->getRealHeight ()) };
    }
    // Composite at the rendered pixel density (the scene renders at the output resolution; the
    // authored image size is in scene units, which can be thousands of pixels larger)
    const auto& camera = scene.getCamera ();
    const glm::vec2 compositeSize = computeImageCompositeSize (
	puppetTextureSpacePredicted ? this->m_puppetTextureSize : size, scale, scene.getRenderWidth (),
	scene.getRenderHeight (), camera.getVisibleWidth (), camera.getVisibleHeight ()
    );
    this->m_compositeSize = compositeSize;

    this->m_currentMainFBO = this->m_mainFBO = scene.create (
	nameA.str (), TextureFormat_ARGB8888, this->m_texture->getFlags (), 1, { compositeSize.x, compositeSize.y },
	{ compositeSize.x, compositeSize.y }
    );
    this->m_currentSubFBO = this->m_subFBO = scene.create (
	nameB.str (), TextureFormat_ARGB8888, this->m_texture->getFlags (), 1, { compositeSize.x, compositeSize.y },
	{ compositeSize.x, compositeSize.y }
    );

    // build a list of vertices, these might need some change later (or maybe invert the camera)
    GLfloat sceneSpacePosition[] = { this->m_pos.x, this->m_pos.y, 0.0f, this->m_pos.x, this->m_pos.w, 0.0f,
				     this->m_pos.z, this->m_pos.y, 0.0f, this->m_pos.z, this->m_pos.y, 0.0f,
				     this->m_pos.x, this->m_pos.w, 0.0f, this->m_pos.z, this->m_pos.w, 0.0f };

    float width = 1.0f;
    float height = 1.0f;

    if (this->getTexture ()->isAnimated ()) {
	// animated images use different coordinates as they're essentially a texture atlas
	width = static_cast<float> (this->getTexture ()->getRealWidth ())
	    / static_cast<float> (this->getTexture ()->getTextureWidth (0));
	height = static_cast<float> (this->getTexture ()->getRealHeight ())
	    / static_cast<float> (this->getTexture ()->getTextureHeight (0));
    }
    // calculate the correct texCoord limits for the texture based on the texture screen size and real size
    else if (
	this->getTexture () != nullptr
	&& (this->getTexture ()->getTextureWidth (0) != this->getTexture ()->getRealWidth ()
	    || this->getTexture ()->getTextureHeight (0) != this->getTexture ()->getRealHeight ())
    ) {
	// Account for padding in non-power-of-two textures: clamp UVs to the real content
	width = static_cast<float> (this->getTexture ()->getRealWidth ())
	    / static_cast<float> (this->getTexture ()->getTextureWidth (0));
	height = static_cast<float> (this->getTexture ()->getRealHeight ())
	    / static_cast<float> (this->getTexture ()->getTextureHeight (0));
    }

    // TODO: RECALCULATE THESE POSITIONS FOR PASSTHROUGH SO THEY TAKE THE RIGHT PART OF THE TEXTURE
    float x = 0.0f;
    float y = 0.0f;

    if (this->getTexture ()->isAnimated ()) {
	// animations should be copied completely
	x = 0.0f;
	y = 0.0f;
	width = 1.0f;
	height = 1.0f;
    }

    GLfloat realWidth = size.x;
    GLfloat realHeight = size.y;
    GLfloat realX = 0.0;
    GLfloat realY = 0.0;

    if (this->getImage ().model->passthrough) {
	// Passthrough shaders fill the destination FBO from texcoords and sample the scene using positions.
	// Keep the destination quad full-screen in local FBO space, but pass scene-space positions through.
	x = 0.0f;
	y = 0.0f;
	width = 1.0f;
	height = 1.0f;
	realX = this->m_pos.x;
	realY = this->m_pos.w;
	realWidth = this->m_pos.z;
	realHeight = this->m_pos.y;

	if (this->getImage ().model->fullscreen) {
	    realX = -1.0;
	    realY = -1.0;
	    realWidth = 1.0;
	    realHeight = 1.0;
	}
    }

    GLfloat texcoordCopy[] = { x, height, x, y, width, height, width, height, x, y, width, y };

    GLfloat copySpacePosition[] = { realX,     realHeight, 0.0f, realX, realY, 0.0f, realWidth, realHeight, 0.0f,
				    realWidth, realHeight, 0.0f, realX, realY, 0.0f, realWidth, realY,      0.0f };

    GLfloat texcoordPass[] = { 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f };

    GLfloat passSpacePosition[]
	= { -1.0, 1.0, 0.0f, -1.0, -1.0, 0.0f, 1.0, 1.0, 0.0f, 1.0, 1.0, 0.0f, -1.0, -1.0, 0.0f, 1.0, -1.0, 0.0f };

    // bind vertex list to the openGL buffers
    glGenBuffers (1, &this->m_sceneSpacePosition);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_sceneSpacePosition);
    glBufferData (GL_ARRAY_BUFFER, sizeof (sceneSpacePosition), sceneSpacePosition, GL_STATIC_DRAW);

    glGenBuffers (1, &this->m_copySpacePosition);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_copySpacePosition);
    glBufferData (GL_ARRAY_BUFFER, sizeof (copySpacePosition), copySpacePosition, GL_STATIC_DRAW);

    // bind pass' vertex list to the openGL buffers
    glGenBuffers (1, &this->m_passSpacePosition);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_passSpacePosition);
    glBufferData (GL_ARRAY_BUFFER, sizeof (passSpacePosition), passSpacePosition, GL_STATIC_DRAW);

    glGenBuffers (1, &this->m_texcoordCopy);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_texcoordCopy);
    glBufferData (GL_ARRAY_BUFFER, sizeof (texcoordCopy), texcoordCopy, GL_STATIC_DRAW);

    glGenBuffers (1, &this->m_texcoordPass);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_texcoordPass);
    glBufferData (GL_ARRAY_BUFFER, sizeof (texcoordPass), texcoordPass, GL_STATIC_DRAW);

    // compute the center of the image in scene space for rotation
    this->m_sceneCenter
	= glm::vec3 ((this->m_pos.x + this->m_pos.z) / 2.0f, (this->m_pos.y + this->m_pos.w) / 2.0f, 0.0f);

    this->m_modelViewProjectionScreen
	= this->getScene ().getCamera ().getProjection () * this->getScene ().getCamera ().getLookAt ();

    if (this->getImage ().model->passthrough) {
	this->m_modelViewProjectionCopy = this->m_modelViewProjectionScreen;
    } else {
	this->m_modelViewProjectionCopy = glm::ortho<float> (0.0, size.x, 0.0, size.y);
    }
    this->m_modelViewProjectionCopyInverse = glm::inverse (this->m_modelViewProjectionCopy);
    this->m_modelMatrix = glm::ortho<float> (0.0, size.x, 0.0, size.y);
    this->m_viewProjectionMatrix = glm::mat4 (1.0);

    // ensure the input texture is marked as used
    // this makes video playback start if it's not already
    this->m_texture->incrementUsageCount ();
}

CImage::~CImage () {
    this->m_texture->decrementUsageCount ();

    // delete passes first as they depend on the image's data
    for (auto* pass : this->m_passes) {
	delete pass;
    }

    this->m_passes.clear ();

    // free any gl resources
    glDeleteBuffers (1, &this->m_sceneSpacePosition);
    glDeleteBuffers (1, &this->m_copySpacePosition);
    glDeleteBuffers (1, &this->m_passSpacePosition);
    glDeleteBuffers (1, &this->m_texcoordCopy);
    glDeleteBuffers (1, &this->m_texcoordPass);
    if (this->m_puppetScenePosition != GL_NONE) {
	glDeleteBuffers (1, &this->m_puppetScenePosition);
    }
    if (this->m_puppetSpacePosition != GL_NONE) {
	glDeleteBuffers (1, &this->m_puppetSpacePosition);
    }
    if (this->m_puppetTexCoord != GL_NONE) {
	glDeleteBuffers (1, &this->m_puppetTexCoord);
    }
    if (this->m_puppetWarpTexCoord != GL_NONE) {
	glDeleteBuffers (1, &this->m_puppetWarpTexCoord);
    }
    if (this->m_puppetIndices != GL_NONE) {
	glDeleteBuffers (1, &this->m_puppetIndices);
    }
}

bool CImage::loadPuppetMesh (const glm::vec2& size) {
    if (!this->getImage ().model->puppet.has_value ()) {
	return false;
    }

    try {
	const auto stream = this->getScene ().getScene ().project.assetLocator->read (*this->getImage ().model->puppet);
	std::vector<char> data { std::istreambuf_iterator<char> (*stream), std::istreambuf_iterator<char> () };

	constexpr size_t markerSize = 9;
	constexpr size_t meshHeaderSize = sizeof (uint32_t) * 2;
	constexpr size_t positionOffset = 0;

	const std::string puppetVersion
	    = data.size () >= markerSize ? std::string (data.data (), strlen ("MDLV0021")) : "";

	if (puppetVersion.rfind ("MDLV", 0) != 0) {
	    sLog.error ("Unsupported puppet model header ", puppetVersion, " in ", *this->getImage ().model->puppet);
	    return false;
	}

	const size_t mdlsOffset = [&data] () -> size_t {
	    for (size_t offset = markerSize; offset + strlen ("MDLS") < data.size (); offset++) {
		if (std::memcmp (data.data () + offset, "MDLS", strlen ("MDLS")) == 0) {
		    return offset;
		}
	    }
	    return data.size ();
	}();

	auto meshBuffer = std::make_unique<char[]> (data.size ());
	std::copy (data.begin (), data.end (), meshBuffer.get ());
	const BinaryReader reader (std::make_shared<MemoryStream> (std::move (meshBuffer), data.size ()));

	// The vertex layout isn't tied to one version number: MDLV0013/0016 use 52-byte vertices,
	// MDLV0017/0019/0021/0023 80-byte ones, and models with format bit 0x10000 carry an extra
	// float after the position (84 bytes). Take the first layout whose vertices look sane
	// (bone weights adding up to 1, texture coordinates near the atlas).
	struct VertexLayout {
	    size_t stride, boneIndex, boneWeight, uv;
	};
	constexpr VertexLayout layouts[] = { { 80, 40, 56, 72 }, { 84, 44, 60, 76 }, { 52, 12, 28, 44 } };
	const auto readFloatAt = [&data] (const size_t offset) {
	    float value;
	    std::memcpy (&value, data.data () + offset, sizeof (value));
	    return value;
	};
	const auto plausible = [&readFloatAt] (const PuppetMeshBlock& block, const VertexLayout& layout) {
	    for (size_t offset = block.headerOffset + meshHeaderSize;
		 offset + layout.stride <= block.headerOffset + meshHeaderSize + block.vertexBytes;
		 offset += layout.stride) {
		float weights = 0.0f;
		for (int component = 0; component < 4; component++) {
		    weights += readFloatAt (offset + layout.boneWeight + component * sizeof (float));
		}
		const float u = readFloatAt (offset + layout.uv);
		const float v = readFloatAt (offset + layout.uv + sizeof (float));
		// texture coordinates may reach a bit past the atlas edge, so only reject wild values
		if (!(std::abs (weights - 1.0f) < 0.01f) || !(u >= -1.0f && u <= 2.0f) || !(v >= -1.0f && v <= 2.0f)) {
		    return false;
		}
	    }
	    return true;
	};

	std::optional<PuppetMeshBlock> meshBlock;
	VertexLayout layout {};
	for (const auto& candidate : layouts) {
	    meshBlock = findPuppetMeshBlock (reader, markerSize, mdlsOffset, meshHeaderSize, candidate.stride);
	    if (meshBlock.has_value () && plausible (*meshBlock, candidate)) {
		layout = candidate;
		break;
	    }
	    meshBlock.reset ();
	}
	if (!meshBlock.has_value ()) {
	    sLog.error (
		"Could not find a usable mesh block in ", *this->getImage ().model->puppet, " (", puppetVersion, ")"
	    );
	    return false;
	}
	const size_t vertexStride = layout.stride;
	const size_t boneIndexOffset = layout.boneIndex;
	const size_t boneWeightOffset = layout.boneWeight;
	const size_t uvOffset = layout.uv;

	const size_t vertexCount = meshBlock->vertexBytes / vertexStride;
	const size_t verticesOffset = meshBlock->headerOffset + meshHeaderSize;
	const size_t indicesOffset = verticesOffset + meshBlock->vertexBytes + sizeof (uint32_t);
	const size_t indexCount = meshBlock->indexBytes / sizeof (uint16_t);
	std::vector<GLfloat> texcoords;
	std::vector<GLfloat> warpTexcoords;
	std::vector<GLushort> indices;

	// Puppet UVs are normalized to the real texture content, not the padded GL texture dimensions.
	float uvScaleX = 1.0f;
	float uvScaleY = 1.0f;
	if (const auto texture = this->getTexture (); texture != nullptr && !texture->isAnimated ()
	    && texture->getTextureWidth (0) > 0 && texture->getTextureHeight (0) > 0) {
	    uvScaleX = puppetUvScale (texture->getRealWidth (), texture->getTextureWidth (0));
	    uvScaleY = puppetUvScale (texture->getRealHeight (), texture->getTextureHeight (0));
	}

	this->m_puppetRawPositions.clear ();
	this->m_puppetRawPositions.reserve (vertexCount * 3);
	this->m_puppetVertexBones.clear ();
	this->m_puppetVertexBones.reserve (vertexCount);
	this->m_puppetVertexWeights.clear ();
	this->m_puppetVertexWeights.reserve (vertexCount);
	texcoords.reserve (vertexCount * 2);
	indices.reserve (indexCount);

	for (size_t index = 0; index < vertexCount; index++) {
	    const size_t vertexOffset = verticesOffset + index * vertexStride;
	    reader.base ().seekg (static_cast<std::streamoff> (vertexOffset + positionOffset), std::ios::beg);
	    const float x = reader.nextFloat ();
	    const float y = reader.nextFloat ();
	    const float z = reader.nextFloat ();
	    reader.base ().seekg (static_cast<std::streamoff> (vertexOffset + boneIndexOffset), std::ios::beg);
	    glm::uvec4 bones;
	    for (int component = 0; component < 4; component++) {
		bones[component] = reader.nextUInt32 ();
	    }
	    reader.base ().seekg (static_cast<std::streamoff> (vertexOffset + boneWeightOffset), std::ios::beg);
	    glm::vec4 weights;
	    for (int component = 0; component < 4; component++) {
		weights[component] = reader.nextFloat ();
	    }
	    reader.base ().seekg (static_cast<std::streamoff> (vertexOffset + uvOffset), std::ios::beg);
	    const float u = reader.nextFloat ();
	    const float v = reader.nextFloat ();

	    this->m_puppetRawPositions.push_back (x);
	    this->m_puppetRawPositions.push_back (y);
	    this->m_puppetRawPositions.push_back (z);
	    this->m_puppetVertexBones.push_back (bones);
	    this->m_puppetVertexWeights.push_back (weights);
	    texcoords.push_back (u * uvScaleX);
	    texcoords.push_back (v * uvScaleY);
	    warpTexcoords.push_back (u);
	    warpTexcoords.push_back (v);
	}

	reader.base ().seekg (static_cast<std::streamoff> (indicesOffset), std::ios::beg);
	for (size_t index = 0; index < indexCount; index++) {
	    uint16_t value = 0;
	    reader.next (reinterpret_cast<char*> (&value), sizeof (value));
	    if (value >= vertexCount) {
		sLog.error ("Invalid puppet mesh index ", value, " in ", *this->getImage ().model->puppet);
		return false;
	    }
	    indices.push_back (value);
	}

	if (!this->loadPuppetAnimationData (data, mdlsOffset)) {
	    // no animation data means the mesh can only be rendered in its bind pose
	    this->m_puppetBones.clear ();
	    this->m_puppetAnimations.clear ();
	}

	// autosize: the canvas may need to grow so the animated mesh never clips
	this->m_puppetSize = this->computePuppetCanvasSize (size);
	this->updatePuppetPositionBuffer (this->m_puppetSize, this->m_puppetRawPositions);

	glGenBuffers (1, &this->m_puppetTexCoord);
	glBindBuffer (GL_ARRAY_BUFFER, this->m_puppetTexCoord);
	glBufferData (GL_ARRAY_BUFFER, texcoords.size () * sizeof (GLfloat), texcoords.data (), GL_STATIC_DRAW);

	glGenBuffers (1, &this->m_puppetWarpTexCoord);
	glBindBuffer (GL_ARRAY_BUFFER, this->m_puppetWarpTexCoord);
	glBufferData (GL_ARRAY_BUFFER, warpTexcoords.size () * sizeof (GLfloat), warpTexcoords.data (), GL_STATIC_DRAW);

	glGenBuffers (1, &this->m_puppetIndices);
	glBindBuffer (GL_ELEMENT_ARRAY_BUFFER, this->m_puppetIndices);
	glBufferData (GL_ELEMENT_ARRAY_BUFFER, indices.size () * sizeof (GLushort), indices.data (), GL_STATIC_DRAW);

	this->m_puppetIndexCount = static_cast<GLsizei> (indices.size ());
	sLog.out (
	    "Loaded puppet mesh ", *this->getImage ().model->puppet, " version=", puppetVersion,
	    " vertices=", vertexCount, " indices=", this->m_puppetIndexCount
	);

	return true;
    } catch (const std::exception& ex) {
	sLog.error ("Could not load puppet mesh ", *this->getImage ().model->puppet, ": ", ex.what ());
	return false;
    }
}

bool CImage::loadPuppetAnimationData (const std::vector<char>& data, const size_t mdlsOffset) {
    constexpr size_t markerSize = 9;

    this->m_puppetBones.clear ();
    this->m_puppetAnimations.clear ();

    if (mdlsOffset + markerSize > data.size ()) {
	return false;
    }

    // MDLS0001–0004 share the bone record layout; newer versions only fill in the settings string

    size_t cursor = mdlsOffset + markerSize;
    const auto ensure = [&data, &cursor] (const size_t bytes) {
	if (cursor + bytes > data.size ()) {
	    throw std::runtime_error ("puppet skeleton data out of bounds");
	}
    };
    const auto readUInt32 = [&data, &cursor, &ensure] () {
	ensure (sizeof (uint32_t));
	uint32_t value;
	std::memcpy (&value, data.data () + cursor, sizeof (value));
	cursor += sizeof (value);
	return value;
    };
    const auto readFloat = [&data, &cursor, &ensure] () {
	ensure (sizeof (float));
	float value;
	std::memcpy (&value, data.data () + cursor, sizeof (value));
	cursor += sizeof (value);
	return value;
    };
    const auto readString = [&data, &cursor, &ensure] () {
	std::string value;
	while (true) {
	    ensure (1);
	    const char character = data[cursor++];
	    if (character == 0) {
		return value;
	    }
	    value += character;
	}
    };

    // An animation header: id, a zero word, name, then the play mode. Between two animations newer
    // files store extra curves (e.g. shape weights) of varying size, so search for the next header.
    const auto findAnimationHeader = [&data] (const size_t from) -> size_t {
	for (size_t offset = from; offset + 12 < data.size (); offset++) {
	    uint32_t zero;
	    std::memcpy (&zero, data.data () + offset + 4, sizeof (zero));
	    if (zero != 0 || data[offset + 8] == 0) {
		continue;
	    }
	    const auto* nameEnd = static_cast<const char*> (
		std::memchr (data.data () + offset + 8, 0, std::min<size_t> (256, data.size () - offset - 8))
	    );
	    if (nameEnd == nullptr) {
		continue;
	    }
	    const size_t modeOffset = nameEnd - data.data () + 1;
	    for (const char* mode : { "loop", "mirror", "single" }) {
		const size_t length = strlen (mode) + 1;
		if (modeOffset + length <= data.size () && std::memcmp (data.data () + modeOffset, mode, length) == 0) {
		    return offset;
		}
	    }
	}
	return data.size ();
    };

    try {
	readUInt32 (); // offset of the next section
	const uint32_t boneCount = readUInt32 ();
	if (boneCount == 0 || boneCount > 256) {
	    return false;
	}

	std::vector<glm::mat4> bindWorld (boneCount);
	for (uint32_t index = 0; index < boneCount; index++) {
	    readString (); // bone name, usually empty
	    readUInt32 (); // flags
	    const auto parent = static_cast<int32_t> (readUInt32 ());
	    const uint32_t matrixSize = readUInt32 ();
	    if (matrixSize != sizeof (float) * 16 || parent < -1 || parent >= static_cast<int32_t> (index)) {
		return false;
	    }

	    glm::mat4 local;
	    ensure (matrixSize);
	    std::memcpy (glm::value_ptr (local), data.data () + cursor, matrixSize);
	    cursor += matrixSize;
	    readString (); // per-bone settings: JSON (IK, physics) since MDLS0003, empty before

	    bindWorld[index] = parent >= 0 ? bindWorld[parent] * local : local;
	    this->m_puppetBones.push_back ({ .parent = parent, .inverseBindWorld = glm::inverse (bindWorld[index]) });
	}

	// animation data follows the skeleton in its own section
	const size_t mdlaOffset = [&data, cursor] () -> size_t {
	    for (size_t offset = cursor; offset + strlen ("MDLA") < data.size (); offset++) {
		if (std::memcmp (data.data () + offset, "MDLA", strlen ("MDLA")) == 0) {
		    return offset;
		}
	    }
	    return data.size ();
	}();
	if (mdlaOffset + markerSize > data.size ()) {
	    return false;
	}

	cursor = mdlaOffset + markerSize;
	readUInt32 (); // offset of the next section
	const uint32_t animationCount = readUInt32 ();
	if (animationCount > 64) {
	    return false;
	}

	for (uint32_t index = 0; index < animationCount; index++) {
	    PuppetAnimation animation;
	    animation.id = readUInt32 ();
	    readUInt32 (); // unknown
	    animation.name = readString ();
	    const std::string mode = readString ();
	    animation.loop = mode == "loop";
	    animation.mirror = mode == "mirror";
	    animation.fps = readFloat ();
	    if (animation.fps <= 0.0f) {
		animation.fps = 30.0f;
	    }
	    readUInt32 (); // last frame number
	    readUInt32 (); // unknown
	    const uint32_t trackCount = readUInt32 ();
	    if (trackCount != boneCount) {
		return false;
	    }

	    animation.tracks.reserve (trackCount);
	    for (uint32_t track = 0; track < trackCount; track++) {
		readUInt32 (); // unknown
		const uint32_t trackBytes = readUInt32 ();
		constexpr uint32_t frameSize = sizeof (float) * 9;
		if (trackBytes % frameSize != 0) {
		    return false;
		}

		std::vector<PuppetAnimationFrame> frames (trackBytes / frameSize);
		for (auto& frame : frames) {
		    for (int component = 0; component < 3; component++) {
			frame.position[component] = readFloat ();
		    }
		    for (int component = 0; component < 3; component++) {
			frame.rotation[component] = readFloat ();
		    }
		    for (int component = 0; component < 3; component++) {
			frame.scale[component] = readFloat ();
		    }
		}

		animation.tracks.push_back (std::move (frames));
	    }

	    // all tracks must carry the same number of samples for interpolation
	    bool consistent = true;
	    for (const auto& track : animation.tracks) {
		if (track.size () != animation.tracks.front ().size ()) {
		    consistent = false;
		    break;
		}
	    }
	    if (consistent && !animation.tracks.empty () && !animation.tracks.front ().empty ()) {
		this->m_puppetAnimations.push_back (std::move (animation));
	    }

	    if (index + 1 < animationCount) {
		cursor = findAnimationHeader (cursor);
		if (cursor >= data.size ()) {
		    break;
		}
	    }
	}
    } catch (const std::exception& ex) {
	sLog.error ("Could not load puppet animation ", *this->getImage ().model->puppet, ": ", ex.what ());
	return false;
    }

    return !this->m_puppetAnimations.empty ();
}

void CImage::updatePuppetAnimation () {
    if (this->m_puppetAnimations.empty () || this->m_puppetBones.empty () || this->m_puppetVertexBones.empty ()) {
	return;
    }

    const size_t boneCount = this->m_puppetBones.size ();
    const auto usable = [boneCount] (const PuppetAnimation& animation) {
	return animation.tracks.size () == boneCount && !animation.tracks.front ().empty ();
    };

    // Wallpaper Engine plays every visible animation layer at once: normal layers blend towards
    // their pose by the layer's weight, additive ones add their motion on top (e.g. blinking on
    // top of breathing). Motion is measured against each animation's first frame, which uses the
    // same angle and scale conventions as the keyframes (decomposing the bind matrices doesn't:
    // mirrored bones would turn into 180° rotations). The pose starts from the first frame of
    // the first playing animation, which normally equals the bind pose.
    std::vector<PuppetAnimationFrame> pose;

    bool animated = false;
    for (const auto& layer : this->getImage ().animationLayers) {
	if (!layer->visible->value->getBool ()) {
	    continue;
	}

	const auto animationId = static_cast<uint32_t> (layer->animation->value->getInt ());
	const auto match = std::find_if (
	    this->m_puppetAnimations.begin (), this->m_puppetAnimations.end (),
	    [animationId] (const PuppetAnimation& cur) { return cur.id == animationId; }
	);
	if (match == this->m_puppetAnimations.end () || !usable (*match)) {
	    continue;
	}

	if (pose.empty ()) {
	    pose.resize (boneCount);
	    for (size_t bone = 0; bone < boneCount; bone++) {
		pose[bone] = match->tracks[bone].front ();
	    }
	}

	const float weight = std::clamp (layer->blend->value->getFloat (), 0.0f, 1.0f);
	const float framePosition = this->puppetFramePosition (*match, layer->rate->value->getFloat ());
	for (size_t bone = 0; bone < boneCount; bone++) {
	    const auto sample = this->samplePuppetPose (*match, framePosition, bone);
	    if (layer->additive) {
		const auto& rest = match->tracks[bone].front ();
		pose[bone].position += (sample.position - rest.position) * weight;
		pose[bone].rotation += (sample.rotation - rest.rotation) * weight;
		pose[bone].scale += (sample.scale - rest.scale) * weight;
	    } else {
		pose[bone].position = glm::mix (pose[bone].position, sample.position, weight);
		pose[bone].rotation = glm::mix (pose[bone].rotation, sample.rotation, weight);
		pose[bone].scale = glm::mix (pose[bone].scale, sample.scale, weight);
	    }
	}
	animated = true;
    }

    // no usable layer: play the first animation, as before
    if (!animated) {
	const auto& animation = this->m_puppetAnimations.front ();
	if (!usable (animation)) {
	    return;
	}
	const float framePosition = this->puppetFramePosition (animation, 1.0f);
	pose.resize (boneCount);
	for (size_t bone = 0; bone < boneCount; bone++) {
	    pose[bone] = this->samplePuppetPose (animation, framePosition, bone);
	}
    }

    std::vector<glm::mat4> skin (boneCount);
    this->puppetSkinFromPose (pose, skin);

    this->m_puppetSkinnedPositions.resize (this->m_puppetRawPositions.size ());
    const size_t vertexCount = this->m_puppetRawPositions.size () / 3;
    for (size_t index = 0; index < vertexCount; index++) {
	const glm::vec4 base (
	    this->m_puppetRawPositions[index * 3], this->m_puppetRawPositions[index * 3 + 1],
	    this->m_puppetRawPositions[index * 3 + 2], 1.0f
	);
	glm::vec3 result (0.0f);
	float totalWeight = 0.0f;
	for (int component = 0; component < 4; component++) {
	    const float weight = this->m_puppetVertexWeights[index][component];
	    const uint32_t bone = this->m_puppetVertexBones[index][component];
	    if (weight <= 0.0f || bone >= boneCount) {
		continue;
	    }

	    result += weight * glm::vec3 (skin[bone] * base);
	    totalWeight += weight;
	}

	if (totalWeight <= 0.0f) {
	    result = glm::vec3 (base);
	} else {
	    result /= totalWeight;
	}

	this->m_puppetSkinnedPositions[index * 3] = result.x;
	this->m_puppetSkinnedPositions[index * 3 + 1] = result.y;
	// flatten depth: 3D bone rotations otherwise push vertices out of the
	// FBO ortho projection's [-1, 1] clip range, cutting the mesh
	this->m_puppetSkinnedPositions[index * 3 + 2] = 0.0f;
    }

    this->updatePuppetPositionBuffer (this->m_puppetSize, this->m_puppetSkinnedPositions);
}

float CImage::puppetFramePosition (const PuppetAnimation& animation, const float rate) const {
    const auto span = static_cast<float> (animation.tracks.front ().size () - 1);
    float framePosition = this->getScene ().getTime () * animation.fps * rate;
    if (span <= 0.0f) {
	return 0.0f;
    }
    if (animation.loop) {
	framePosition = std::fmod (framePosition, span);
	return framePosition < 0.0f ? framePosition + span : framePosition;
    }
    if (animation.mirror) {
	framePosition = std::fmod (std::abs (framePosition), span * 2.0f);
	return framePosition > span ? span * 2.0f - framePosition : framePosition;
    }
    return std::clamp (framePosition, 0.0f, span);
}

CImage::PuppetAnimationFrame
CImage::samplePuppetPose (const PuppetAnimation& animation, const float framePosition, const size_t bone) const {
    const size_t sampleCount = animation.tracks[bone].size ();
    const auto frame = std::min (static_cast<size_t> (framePosition), sampleCount - 1);
    const size_t nextFrame = std::min (frame + 1, sampleCount - 1);
    const float blend = framePosition - static_cast<float> (frame);
    const auto& from = animation.tracks[bone][frame];
    const auto& to = animation.tracks[bone][nextFrame];
    return { .position = glm::mix (from.position, to.position, blend),
	     .rotation = glm::mix (from.rotation, to.rotation, blend),
	     .scale = glm::mix (from.scale, to.scale, blend) };
}

void CImage::puppetSkinFromPose (const std::vector<PuppetAnimationFrame>& pose, std::vector<glm::mat4>& skin) const {
    const size_t boneCount = this->m_puppetBones.size ();
    std::vector<glm::mat4> world (boneCount);
    for (size_t index = 0; index < boneCount; index++) {
	// keyframes live in the same space as the bind matrices (frame 0 usually reproduces the
	// bind pose exactly), so the rotations must not be mirrored here; the y flip for drawing
	// happens later for the whole mesh
	glm::mat4 local = glm::translate (glm::mat4 (1.0f), pose[index].position);
	local = glm::rotate (local, pose[index].rotation.z, glm::vec3 (0.0f, 0.0f, 1.0f));
	local = glm::rotate (local, pose[index].rotation.y, glm::vec3 (0.0f, 1.0f, 0.0f));
	local = glm::rotate (local, pose[index].rotation.x, glm::vec3 (1.0f, 0.0f, 0.0f));
	local = glm::scale (local, pose[index].scale);

	const int parent = this->m_puppetBones[index].parent;
	world[index] = parent >= 0 ? world[parent] * local : local;
	skin[index] = world[index] * this->m_puppetBones[index].inverseBindWorld;
    }
}

void CImage::evaluatePuppetSkin (
    const PuppetAnimation& animation, const float framePosition, std::vector<glm::mat4>& skin
) const {
    const size_t boneCount = this->m_puppetBones.size ();
    std::vector<PuppetAnimationFrame> pose (boneCount);
    for (size_t bone = 0; bone < boneCount; bone++) {
	pose[bone] = this->samplePuppetPose (animation, framePosition, bone);
    }
    this->puppetSkinFromPose (pose, skin);
}

glm::vec2 CImage::computePuppetCanvasSize (const glm::vec2& size) const {
    // autosize: measure the mesh across every animation frame and grow the canvas
    // symmetrically so the animated puppet never clips at the FBO edges
    float maxAbsX = size.x / 2.0f;
    float maxAbsY = size.y / 2.0f;

    const size_t vertexCount = this->m_puppetRawPositions.size () / 3;
    const size_t boneCount = this->m_puppetBones.size ();

    std::vector<glm::mat4> skin (boneCount);
    const auto skinned = [&] (size_t index) {
	const glm::vec4 base (
	    this->m_puppetRawPositions[index * 3], this->m_puppetRawPositions[index * 3 + 1],
	    this->m_puppetRawPositions[index * 3 + 2], 1.0f
	);
	glm::vec3 result (0.0f);
	float totalWeight = 0.0f;
	for (int component = 0; component < 4; component++) {
	    const float weight = this->m_puppetVertexWeights[index][component];
	    const uint32_t bone = this->m_puppetVertexBones[index][component];
	    if (weight <= 0.0f || bone >= boneCount) {
		continue;
	    }

	    result += weight * glm::vec3 (skin[bone] * base);
	    totalWeight += weight;
	}
	return totalWeight <= 0.0f ? glm::vec2 (base) : glm::vec2 (result / totalWeight);
    };
    const auto usable = [boneCount] (const PuppetAnimation& animation) {
	return animation.tracks.size () == boneCount && !animation.tracks.front ().empty ();
    };

    for (const auto& animation : this->m_puppetAnimations) {
	if (!usable (animation)) {
	    continue;
	}

	const size_t sampleCount = animation.tracks.front ().size ();
	for (size_t frame = 0; frame < sampleCount; frame++) {
	    this->evaluatePuppetSkin (animation, static_cast<float> (frame), skin);

	    for (size_t index = 0; index < vertexCount; index++) {
		const glm::vec2 result = skinned (index);
		maxAbsX = std::max (maxAbsX, std::abs (result.x));
		maxAbsY = std::max (maxAbsY, std::abs (result.y));
	    }
	}
    }

    // updatePuppetAnimation stacks every animation layer, so their motions add up past what any
    // single animation reaches. Bound each vertex by its starting position plus, per layer, the
    // furthest that layer alone moves it in each direction (scripts can toggle layers, so all count).
    std::vector<PuppetAnimationFrame> rest;
    std::vector<std::pair<const PuppetAnimation*, const ImageAnimationLayer*>> layers;
    for (const auto& layer : this->getImage ().animationLayers) {
	const auto animationId = static_cast<uint32_t> (layer->animation->value->getInt ());
	const auto match = std::find_if (
	    this->m_puppetAnimations.begin (), this->m_puppetAnimations.end (),
	    [animationId] (const PuppetAnimation& cur) { return cur.id == animationId; }
	);
	if (match == this->m_puppetAnimations.end () || !usable (*match)) {
	    continue;
	}
	if (rest.empty ()) {
	    for (size_t bone = 0; bone < boneCount; bone++) {
		rest.push_back (match->tracks[bone].front ());
	    }
	}
	layers.emplace_back (&*match, layer.get ());
    }

    if (layers.size () < 2) {
	return { std::ceil (maxAbsX) * 2.0f, std::ceil (maxAbsY) * 2.0f };
    }

    this->puppetSkinFromPose (rest, skin);
    std::vector<glm::vec2> start (vertexCount), low (vertexCount, glm::vec2 (0.0f)), high (vertexCount, glm::vec2 (0.0f));
    for (size_t index = 0; index < vertexCount; index++) {
	start[index] = skinned (index);
    }

    for (const auto& [animation, layer] : layers) {
	const float weight = std::clamp (layer->blend->value->getFloat (), 0.0f, 1.0f);
	std::vector<glm::vec2> layerLow (vertexCount, glm::vec2 (0.0f)), layerHigh (vertexCount, glm::vec2 (0.0f));
	for (size_t frame = 0; frame < animation->tracks.front ().size (); frame++) {
	    auto pose = rest;
	    for (size_t bone = 0; bone < boneCount; bone++) {
		const auto& sample = animation->tracks[bone][std::min (frame, animation->tracks[bone].size () - 1)];
		const auto& first = animation->tracks[bone].front ();
		if (layer->additive) {
		    pose[bone].position += (sample.position - first.position) * weight;
		    pose[bone].rotation += (sample.rotation - first.rotation) * weight;
		    pose[bone].scale += (sample.scale - first.scale) * weight;
		} else {
		    pose[bone].position = glm::mix (pose[bone].position, sample.position, weight);
		    pose[bone].rotation = glm::mix (pose[bone].rotation, sample.rotation, weight);
		    pose[bone].scale = glm::mix (pose[bone].scale, sample.scale, weight);
		}
	    }
	    this->puppetSkinFromPose (pose, skin);
	    for (size_t index = 0; index < vertexCount; index++) {
		const glm::vec2 offset = skinned (index) - start[index];
		layerLow[index] = glm::min (layerLow[index], offset);
		layerHigh[index] = glm::max (layerHigh[index], offset);
	    }
	}
	for (size_t index = 0; index < vertexCount; index++) {
	    low[index] += layerLow[index];
	    high[index] += layerHigh[index];
	}
    }

    for (size_t index = 0; index < vertexCount; index++) {
	const glm::vec2 lowest = start[index] + low[index];
	const glm::vec2 highest = start[index] + high[index];
	maxAbsX = std::max ({ maxAbsX, std::abs (lowest.x), std::abs (highest.x) });
	maxAbsY = std::max ({ maxAbsY, std::abs (lowest.y), std::abs (highest.y) });
    }

    return { std::ceil (maxAbsX) * 2.0f, std::ceil (maxAbsY) * 2.0f };
}

void CImage::updatePuppetPositionBuffer (const glm::vec2& size, const std::vector<GLfloat>& rawPositions) {
    if (rawPositions.empty ()) {
	return;
    }

    std::vector<GLfloat> positions;
    positions.reserve (rawPositions.size ());
    for (size_t index = 0; index + 2 < rawPositions.size (); index += 3) {
	positions.push_back (size.x / 2.0f + rawPositions[index]);
	positions.push_back (size.y / 2.0f - rawPositions[index + 1]);
	positions.push_back (rawPositions[index + 2]);
    }

    if (this->m_puppetSpacePosition == GL_NONE) {
	glGenBuffers (1, &this->m_puppetSpacePosition);
    }
    glBindBuffer (GL_ARRAY_BUFFER, this->m_puppetSpacePosition);
    glBufferData (GL_ARRAY_BUFFER, positions.size () * sizeof (GLfloat), positions.data (), GL_DYNAMIC_DRAW);

    this->m_puppetCanvasPositions = std::move (positions);
    this->updatePuppetScenePositionBuffer ();
}

void CImage::updatePuppetScenePositionBuffer () {
    if (this->m_puppetCanvasPositions.empty () || this->m_size.x <= 0.0f || this->m_size.y <= 0.0f) {
	return;
    }

    // map the canvas (0..size, top at y = 0) onto the layer's quad: x runs from m_pos.x to m_pos.z,
    // y from the top edge m_pos.w to the bottom edge m_pos.y, whatever direction the scene's y axis has
    const float scaleX = (this->m_pos.z - this->m_pos.x) / this->m_size.x;
    const float scaleY = (this->m_pos.y - this->m_pos.w) / this->m_size.y;
    std::vector<GLfloat> scene;
    scene.reserve (this->m_puppetCanvasPositions.size ());
    for (size_t index = 0; index + 2 < this->m_puppetCanvasPositions.size (); index += 3) {
	scene.push_back (this->m_pos.x + this->m_puppetCanvasPositions[index] * scaleX);
	scene.push_back (this->m_pos.w + this->m_puppetCanvasPositions[index + 1] * scaleY);
	scene.push_back (0.0f);
    }

    if (this->m_puppetScenePosition == GL_NONE) {
	glGenBuffers (1, &this->m_puppetScenePosition);
    }
    glBindBuffer (GL_ARRAY_BUFFER, this->m_puppetScenePosition);
    glBufferData (GL_ARRAY_BUFFER, scene.size () * sizeof (GLfloat), scene.data (), GL_DYNAMIC_DRAW);
}

void CImage::setupPuppetGeometryCallback (Effects::CPass* pass) const {
    pass->setGeometryCallback (
	[this, pass] () {
	    const GLint position = glGetAttribLocation (pass->getProgramID (), "a_Position");
	    const GLint texCoord = glGetAttribLocation (pass->getProgramID (), "a_TexCoord");

	    if (position >= 0) {
		glEnableVertexAttribArray (position);
		// a layer without effects draws its first pass straight into the scene with the scene
		// projection, so it needs scene-space positions instead of canvas ones
		glBindBuffer (
		    GL_ARRAY_BUFFER,
		    this->m_puppetDrawsToScene ? this->m_puppetScenePosition : this->m_puppetSpacePosition
		);
		glVertexAttribPointer (position, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
	    }

	    if (texCoord >= 0) {
		glEnableVertexAttribArray (texCoord);
		glBindBuffer (
		    GL_ARRAY_BUFFER,
		    pass == this->m_puppetWarpPass ? this->m_puppetWarpTexCoord : this->m_puppetTexCoord
		);
		glVertexAttribPointer (texCoord, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
	    }
	},
	[this] () {
	    GLint currentFramebuffer = 0;
	    glGetIntegerv (GL_DRAW_FRAMEBUFFER_BINDING, &currentFramebuffer);
	    if (currentFramebuffer != static_cast<GLint> (this->getScene ().getFBO ()->getFramebuffer ())) {
		GLfloat previousClearColor[4] = {};
		glGetFloatv (GL_COLOR_CLEAR_VALUE, previousClearColor);
		glClearColor (0.0f, 0.0f, 0.0f, 0.0f);
		glClear (GL_COLOR_BUFFER_BIT);
		glClearColor (
		    previousClearColor[0], previousClearColor[1], previousClearColor[2], previousClearColor[3]
		);
	    }
	    // The puppet mesh is flat, and updatePuppetPositionBuffer flips Y to go from
	    // MDL space (Y up) to copy space, which reverses the triangle winding. With the
	    // material's "cullmode": "normal" every triangle then counts as back facing and
	    // the whole layer vanishes (e.g. workshop 3521337568). Culling a 2D mesh never
	    // removes anything that should be hidden, so disable it for this draw only.
	    const GLboolean cullWasEnabled = glIsEnabled (GL_CULL_FACE);
	    glDisable (GL_CULL_FACE);
	    glBindBuffer (GL_ELEMENT_ARRAY_BUFFER, this->m_puppetIndices);
	    glDrawElements (GL_TRIANGLES, this->m_puppetIndexCount, GL_UNSIGNED_SHORT, nullptr);
	    if (cullWasEnabled) {
		glEnable (GL_CULL_FACE);
	    }
	},
	[pass] () {
	    const GLint position = glGetAttribLocation (pass->getProgramID (), "a_Position");
	    const GLint texCoord = glGetAttribLocation (pass->getProgramID (), "a_TexCoord");

	    if (position >= 0) {
		glDisableVertexAttribArray (position);
	    }

	    if (texCoord >= 0) {
		glDisableVertexAttribArray (texCoord);
	    }
	}
    );
}

void CImage::setup () {
    // do not double-init stuff, that's bad!
    if (this->m_initialized) {
	return;
    }

    // TODO: CHECK ORDER OF THINGS, 2419444134'S ID 27 DEPENDS ON 104'S COMPOSITE_A WHEN OUR LAST RENDER IS ON
    // COMPOSITE_B
    // TODO: SUPPORT PASSTHROUGH (IT'S A SHADER)
    if (this->m_image.model->passthrough) {
	// passthrough images without effects are bad, do not draw them
	if (this->m_image.effects.empty ()) {
	    return;
	}

	// Some have attempted to declare effects with visible set to false.
	bool allEffectsInvisible = true;
	for (const auto& cur : this->m_image.effects) {
	    if (cur->visible->value->getBool ()) {
		allEffectsInvisible = false;
		break;
	    }
	}

	if (allEffectsInvisible) {
	    return;
	}
    }

    const auto& appSettings = this->getScene ().getContext ().getApp ().getContext ().settings;
    const auto& debug = appSettings.render.debug;
    const bool disableGodrays = appSettings.general.disableGodrays;
    const bool noEffectFusion = appSettings.general.noEffectFusion;

    // Texture-space puppet effects overwrite transparent atlas pixels too; zero their hidden RGB
    // so compressed/zero framebuffer memory stays compressible through the effect chain.
    const bool zeroPuppetTransparentRgb = this->m_hasPuppetMesh && this->getTexture () != nullptr
	&& !this->getTexture ()->isAnimated () && !this->getImage ().effects.empty ()
	&& this->getImage ().colorBlendMode->value->getInt () == 0;

    // copy pass to the composite layer
    for (const auto& cur : this->getImage ().model->material->passes) {
	this->m_passes.push_back (new CPass (
	    *this, std::make_shared<FBOProvider> (this), *cur, std::nullopt, std::nullopt, std::nullopt,
	    zeroPuppetTransparentRgb
	));
    }

    // prepare the passes list
    if (!debug.baseOnly && !this->getImage ().effects.empty ()) {
	GLint maxTextureUnits = 0;
	glGetIntegerv (GL_MAX_TEXTURE_IMAGE_UNITS, &maxTextureUnits);
	// Keep the fused shader well under the per-stage sampler limit while covering long shake chains.
	const int maxFusedShakeTextures = std::max (0, std::min (23, static_cast<int> (maxTextureUnits) - 1));
	int fusedShakeSerial = 0;

	auto emitEffect = [&] (const ImageEffect& effect) {
	    const auto fboProvider = std::make_shared<FBOProvider> (this);

	    // create all the fbos for this effect
	    for (const auto& fbo : effect.effect->fbos) {
		fboProvider->create (*fbo, this->m_texture->getFlags (), this->m_compositeSize);
	    }

	    auto curEffect = effect.effect->passes.begin ();
	    auto endEffect = effect.effect->passes.end ();
	    auto curOverride = effect.passOverrides.begin ();
	    auto endOverride = effect.passOverrides.end ();

	    for (; curEffect != endEffect; ++curEffect) {
		if (!(*curEffect)->material.has_value ()) {
		    if (!(*curEffect)->command.has_value ()) {
			sLog.error ("Pass without material and command not supported");
			continue;
		    }

		    if (!(*curEffect)->source.has_value ()) {
			sLog.error ("Pass without material and source not supported");
			continue;
		    }

		    if (!(*curEffect)->target.has_value ()) {
			sLog.error ("Pass without material and target not supported");
			continue;
		    }

		    if ((*curEffect)->command != Command_Copy) {
			sLog.error ("Only copy command is supported for pass without material");
			continue;
		    }

		    auto virtualPass
			= std::make_unique<MaterialPass> (MaterialPass { .blending = BlendingMode_Normal,
									 .cullmode = CullingMode_Disable,
									 .depthtest = DepthtestMode_Disabled,
									 .depthwrite = DepthwriteMode_Disabled,
									 .shader = "commands/copy",
									 .textures = { { 0, *(*curEffect)->source } },
									 .combos = {},
									 .constants = {} });

		    const auto& config = *this->m_virtualPassess.emplace_back (std::move (virtualPass));

		    // build a pass for a copy shader
		    this->m_passes.push_back (new CPass (
			*this, fboProvider, config, std::nullopt, std::nullopt, (*curEffect)->target.value ()
		    ));
		} else {
		    for (auto& pass : (*curEffect)->material.value ()->passes) {
			const auto override = curOverride != endOverride
			    ? **curOverride
			    : std::optional<std::reference_wrapper<const ImageEffectPassOverride>> (std::nullopt);
			const auto target = (*curEffect)->target.has_value ()
			    ? *(*curEffect)->target
			    : std::optional<std::reference_wrapper<std::string>> (std::nullopt);

			this->m_passes.push_back (
			    new CPass (*this, fboProvider, *pass, override, (*curEffect)->binds, target)
			);
		    }

		    if (curOverride != endOverride) {
			++curOverride;
		    }
		}
	    }
	};

	auto emitFusedShakes = [&] (const std::vector<FusableShake>& run) {
	    if (run.size () < 2 || maxFusedShakeTextures <= 0) {
		for (const auto& shake : run) {
		    emitEffect (*shake.effect);
		}
		return;
	    }

	    size_t pos = 0;
	    while (pos < run.size ()) {
		std::map<std::string, int> textureIndex;
		std::vector<FusableShake> batch;
		size_t next = pos;
		for (; next < run.size (); ++next) {
		    const auto& shake = run[next];
		    int added = 0;
		    if (!textureIndex.contains (shake.flowTexture)) {
			++added;
		    }
		    if (!shake.timeTexture.empty () && !textureIndex.contains (shake.timeTexture)) {
			++added;
		    }
		    if (static_cast<int> (textureIndex.size ()) + added > maxFusedShakeTextures) {
			break;
		    }
		    textureIndex.emplace (shake.flowTexture, 0);
		    if (!shake.timeTexture.empty ()) {
			textureIndex.emplace (shake.timeTexture, 0);
		    }
		    batch.push_back (shake);
		}
		if (batch.size () < 2) {
		    for (const auto& shake : batch) {
			emitEffect (*shake.effect);
		    }
		    pos = next;
		    continue;
		}

		TextureMap passTextures;
		int nextTexture = 1;
		for (auto& [name, index] : textureIndex) {
		    index = nextTexture;
		    passTextures[nextTexture] = name;
		    ++nextTexture;
		}

		const std::string shaderName = "effects/lwefusedshake_" + std::to_string (this->getId ()) + "_"
		    + std::to_string (fusedShakeSerial++);
		const std::string vertexSource
		    = "in vec3 a_Position;\n"
		      "in vec2 a_TexCoord;\n"
		      "uniform mat4 g_ModelViewProjectionMatrix;\n"
		      "out vec2 v_TexCoord;\n"
		      "void main () {\n"
		      "    v_TexCoord = a_TexCoord;\n"
		      "    gl_Position = g_ModelViewProjectionMatrix * vec4 (a_Position, 1.0);\n"
		      "}\n";

		std::ostringstream fragment;
		fragment << std::setprecision (9);
		fragment << "uniform sampler2D g_Texture0;\n";
		const int maxIndex = nextTexture - 1;
		for (int index = 1; index <= maxIndex; ++index) {
		    fragment << "uniform sampler2D g_Texture" << index << ";\n";
		}
		for (int index = 1; index <= maxIndex; ++index) {
		    fragment << "uniform vec4 g_Texture" << index << "Resolution;\n";
		}
		fragment << "uniform float g_Time;\n";
		fragment << "in vec2 v_TexCoord;\n";
		fragment << "void main () {\n";
		fragment << "    vec2 uv = v_TexCoord;\n";
		for (int index = static_cast<int> (batch.size ()) - 1; index >= 0; --index) {
		    const auto& shake = batch[static_cast<size_t> (index)];
		    const int flowIndex = textureIndex.at (shake.flowTexture);
		    fragment << "    {\n";
		    fragment << "        vec2 maskCoord = uv * vec2 (g_Texture" << flowIndex
			     << "Resolution.z / g_Texture" << flowIndex << "Resolution.x, g_Texture" << flowIndex
			     << "Resolution.w / g_Texture" << flowIndex << "Resolution.y);\n";
		    fragment << "        float phase = ";
		    if (!shake.timeTexture.empty ()) {
			const int timeIndex = textureIndex.at (shake.timeTexture);
			fragment << "texture (g_Texture" << timeIndex << ", maskCoord).r * 6.28318530718;\n";
		    } else {
			fragment << "0.0;\n";
		    }
		    fragment << "        vec2 flow = (texture (g_Texture" << flowIndex
			     << ", maskCoord).rg - vec2 (0.498)) * 2.0;\n";
		    fragment << "        float time = " << shake.speed << " * g_Time + phase;\n";
		    fragment
			<< "        float offset = sin (fract (time / 6.28318530718) * 6.28318530718);\n";
		    fragment << "        offset = offset * 0.498 + 0.5;\n";
		    fragment << "        float base = step (0.0, cos (time));\n";
		    fragment << "        offset = mix (1.0 - pow (1.0 - offset, " << shake.frictionX
			     << "), pow (offset, " << shake.frictionY << "), base);\n";
		    fragment << "        offset = clamp ((offset - " << shake.boundsX << ") * "
			     << (1.0f / (shake.boundsY - shake.boundsX)) << ", 0.0, 1.0);\n";
		    fragment << "        offset = offset * 2.0 - 1.0;\n";
		    fragment << "        uv += offset * " << (shake.strength * shake.strength) << " * flow;\n";
		    fragment << "    }\n";
		}
		fragment << "    gl_FragColor = texture (g_Texture0, uv);\n";
		fragment << "}\n";

		const auto& assetLocator = this->getScene ().getScene ().project.assetLocator;
		assetLocator->addVirtualFile ("shaders/" + shaderName + ".vert", vertexSource);
		assetLocator->addVirtualFile ("shaders/" + shaderName + ".frag", fragment.str ());

		auto virtualPass = std::make_unique<MaterialPass> (MaterialPass {
		    .blending = BlendingMode_Normal,
		    .cullmode = CullingMode_Disable,
		    .depthtest = DepthtestMode_Disabled,
		    .depthwrite = DepthwriteMode_Disabled,
		    .shader = shaderName,
		    .textures = passTextures,
		    .usertextures = {},
		    .combos = {},
		    .constants = {},
		});
		const auto& config = *this->m_virtualPassess.emplace_back (std::move (virtualPass));
		this->m_passes.push_back (new CPass (
		    *this, std::make_shared<FBOProvider> (this), config, std::nullopt, std::nullopt, std::nullopt
		));
		pos = next;
	    }
	};

	std::vector<FusableShake> pendingShakes;
	auto flushPendingShakes = [&] {
	    if (pendingShakes.empty ()) {
		return;
	    }
	    emitFusedShakes (pendingShakes);
	    pendingShakes.clear ();
	};

	// generate the effects used by this material
	for (const auto& cur : this->m_image.effects) {
	    if (std::find (debug.skipEffects.begin (), debug.skipEffects.end (), static_cast<int> (cur->id))
		!= debug.skipEffects.end ()) {
		continue;
	    }

	    // do not add non-visible effects, this might need some adjustements tho as some effects might not be
	    // visible but affect the output of the image...
	    if (!cur->visible->value->getBool ()) {
		continue;
	    }

	    if (disableGodrays && isGodraysEffect (*cur)) {
		continue;
	    }

	    FusableShake shake;
	    if (maxFusedShakeTextures > 0 && extractFusableShake (*cur, shake)) {
		pendingShakes.push_back (std::move (shake));
		continue;
	    }

	    flushPendingShakes ();
	    emitEffect (*cur);
	}
	flushPendingShakes ();
    }

    if (!debug.baseOnly) {
	const auto magentaCompositeTint = findMagentaCompositeTint (this->m_image, debug.skipEffects);
	if (magentaCompositeTint.has_value ()) {
	    auto tintOverride = std::make_unique<ImageEffectPassOverride> (ImageEffectPassOverride {
		.id = -1,
		.combos = {
		    { "BLENDMODE", 30 },
		},
		.constants = {},
		.textures = {},
	    });
	    tintOverride->constants.emplace ("color", UserSettingBuilder::fromValue (magentaCompositeTint.value ()));
	    tintOverride->constants.emplace ("alpha", UserSettingBuilder::fromValue (1.0f));

	    this->m_materials.compatibilityMaterials.emplace_back (
		MaterialParser::load (this->getScene ().getScene ().project, "materials/effects/tint.json")
	    );
	    this->m_materials.compatibilityOverrides.emplace_back (std::move (tintOverride));

	    this->m_passes.push_back (new CPass (
		*this, std::make_shared<FBOProvider> (this),
		**this->m_materials.compatibilityMaterials.back ()->passes.begin (),
		*this->m_materials.compatibilityOverrides.back (), std::nullopt, std::nullopt
	    ));
	}
    }

    // extra render pass if there's any blending to be done
    if (!debug.baseOnly && this->m_image.colorBlendMode->value->getInt () > 0) {
	this->m_materials.colorBlending.material
	    = MaterialParser::load (this->getScene ().getScene ().project, "materials/util/effectpassthrough.json");
	this->m_materials.colorBlending.override = std::make_unique<ImageEffectPassOverride> (ImageEffectPassOverride {
            .id = -1,
            .combos = {
                {"BLENDMODE", this->m_image.colorBlendMode->value->getInt()},
            },
            .constants = {},
            // Screen sample must come from a scene snapshot: binding _rt_FullFrameBuffer while
            // rendering the final pass into that same FBO creates a feedback loop.
            .textures = {
                { 4, "_rt_LweSceneSnapshot" },
            },
        });

	this->m_passes.push_back (new CPass (
	    *this, std::make_shared<FBOProvider> (this), **this->m_materials.colorBlending.material->passes.begin (),
	    *this->m_materials.colorBlending.override, std::nullopt, std::nullopt
	));
    }

    this->m_puppetTextureSpace = this->m_hasPuppetMesh && this->m_passes.size () > 1
	&& this->m_image.colorBlendMode->value->getInt () == 0 && this->getTexture () != nullptr
	&& !this->getTexture ()->isAnimated ();

    if (this->m_puppetTextureSpace) {
	if (this->m_puppetTextureSize.x <= 0.0f || this->m_puppetTextureSize.y <= 0.0f) {
	    this->m_puppetTextureSize = { static_cast<float> (this->getTexture ()->getRealWidth ()),
					  static_cast<float> (this->getTexture ()->getRealHeight ()) };
	}
	this->m_materials.puppetWarpMaterial
	    = MaterialParser::load (this->getScene ().getScene ().project, "materials/util/lwepuppetwarp.json");
	this->m_puppetWarpPass = new CPass (
	    *this, std::make_shared<FBOProvider> (this), **this->m_materials.puppetWarpMaterial->passes.begin (),
	    std::nullopt, std::nullopt, std::nullopt
	);
	this->m_passes.push_back (this->m_puppetWarpPass);
    }

    if (!debug.baseOnly && !noEffectFusion && !this->isDependency () && !this->m_hasPuppetMesh) {
	int fusedEffectSerial = 0;
	const size_t passCount = this->m_passes.size ();
	const size_t fusableLimit = (passCount == 0) ? 0 : (passCount - 1);
	std::vector<Effects::CPass*> rebuilt;
	if (!this->m_passes.empty ()) {
	    rebuilt.push_back (this->m_passes.front ());
	}
	size_t i = (passCount == 0) ? 0 : 1;
	while (i < fusableLimit) {
	    FusionEffect candidate;
	    if (extractFusableBuiltIn (this->m_passes[i], candidate)) {
		std::vector<FusionEffect> runEffects;
		std::vector<Effects::CPass*> runPasses;
		size_t j = i;
		while (j < fusableLimit && extractFusableBuiltIn (this->m_passes[j], candidate)) {
		    FusionEffect desc;
		    if (!extractFusableBuiltIn (this->m_passes[j], desc)) break;
		    runEffects.push_back (std::move (desc));
		    runPasses.push_back (this->m_passes[j]);
		    ++j;
		}
		if (runEffects.size () >= 2) {
		    WallpaperEngine::Render::Objects::EffectFusion::Output fusedOutput;
		    WallpaperEngine::Render::Objects::EffectFusion::compose (runEffects, fusedOutput);

		    const std::string shaderName = "effects/lwefusion_" + std::to_string (this->getId ()) + "_"
			+ std::to_string (fusedEffectSerial++);

		    const auto& assetLocator = this->getScene ().getScene ().project.assetLocator;
		    assetLocator->addVirtualFile ("shaders/" + shaderName + ".vert", fusedOutput.vertex);
		    assetLocator->addVirtualFile ("shaders/" + shaderName + ".frag", fusedOutput.fragment);

		    auto virtualPass = std::make_unique<MaterialPass> (MaterialPass {
			.blending = BlendingMode_Normal,
			.cullmode = CullingMode_Disable,
			.depthtest = DepthtestMode_Disabled,
			.depthwrite = DepthwriteMode_Disabled,
			.shader = shaderName,
			.textures = fusedOutput.textures,
			.usertextures = {},
			.combos = {},
			.constants = {},
		    });
		    const auto& config = *this->m_virtualPassess.emplace_back (std::move (virtualPass));
		    auto* fusedPass = new Effects::CPass (
			*this, std::make_shared<FBOProvider> (this), config, std::nullopt, std::nullopt, std::nullopt
		    );
		    for (const auto& binding : fusedOutput.dynamicBindings) {
			if (binding.dynamic && binding.value != nullptr) {
			    if (binding.type == 0) {
				fusedPass->addUniform (binding.uniform, &binding.value->getFloat ());
			    } else if (binding.type == 1) {
				fusedPass->addUniform (binding.uniform, &binding.value->getVec2 ());
			    } else if (binding.type == 2) {
				fusedPass->addUniform (binding.uniform, &binding.value->getVec3 ());
			    }
			}
		    }
		    for (auto* oldPass : runPasses) {
			delete oldPass;
		    }
		    rebuilt.push_back (fusedPass);
		    i = j;
		    continue;
		}
		// not enough to fuse; keep originals
		for (size_t k = i; k < j; ++k) {
		    rebuilt.push_back (this->m_passes[k]);
		}
		i = j;
		continue;
	    }
	    rebuilt.push_back (this->m_passes[i]);
	    ++i;
	}
	for (; i < passCount; ++i) {
	    rebuilt.push_back (this->m_passes[i]);
	}
	this->m_passes.swap (rebuilt);
    }

    // Fast path: drop built-in godray groups whose static ray intensity is negligible.
    if (!debug.baseOnly && !appSettings.general.noGodrayFastPath && !this->isDependency ()
	&& !this->m_hasPuppetMesh && this->m_passes.size () >= 5) {
	std::vector<Effects::CPass*> rebuilt;
	bool removed = false;
	for (size_t i = 0; i < this->m_passes.size ();) {
	    bool skip = false;
	    if (i + 5 <= this->m_passes.size ()) {
		std::vector<std::pair<uint64_t, uint64_t>> digests;
		bool shadersOk = true;
		for (size_t k = 0; k < 5; ++k) {
		    const auto* shader = this->m_passes[i + k]->getShader ();
		    if (shader == nullptr) {
			shadersOk = false;
			break;
		    }
		    digests.emplace_back (
			shader->getVertex ().getFileDigest (), shader->getFragment ().getFileDigest ()
		    );
		}
		if (shadersOk && WallpaperEngine::Render::Objects::EffectFusion::isGodrayPassSequence (digests)) {
		    bool eligible = true;
		    static const char* expectedTargets[4]
			= { "_rt_HalfCompoBuffer1", "_rt_HalfCompoBuffer2", "_rt_HalfCompoBuffer1",
			    "_rt_HalfCompoBuffer2" };
		    for (size_t k = 0; k < 5 && eligible; ++k) {
			auto* pass = this->m_passes[i + k];
			if (pass->getBlendingMode () != BlendingMode_Normal || pass->hasGeometryCallback ()
			    || !WallpaperEngine::Render::Objects::EffectFusion::godrayPassBindsValid (
				static_cast<int> (k), pass->getBinds ()
			    )) {
			    eligible = false;
			} else if (k < 4) {
			    if (!pass->getTarget ().has_value ()
				|| pass->getTarget ().value ().get () != expectedTargets[k]) {
				eligible = false;
			    }
			} else if (pass->getTarget ().has_value ()) {
			    eligible = false;
			}
		    }
		    if (eligible) {
			if (this->m_passes[i + 2]->getComboValue ("VERTICAL") != 0
			    || this->m_passes[i + 3]->getComboValue ("VERTICAL") != 1) {
			    eligible = false;
			}
		    }
		    if (eligible) {
			auto* combine = this->m_passes[i + 4];
			if (combine->getComboValue ("BLENDMODE") != 9
			    || combine->getComboValue ("COPYBG") != 0) {
			    eligible = false;
			}
		    }
		    if (eligible) {
			auto* cast = this->m_passes[i + 1];
			float intensity = 0.0f;
			if (!WallpaperEngine::Render::Objects::EffectFusion::readStaticFloatConstant (
				cast->getPass ().constants, cast->getOverride ().constants, "rayintensity", intensity
			    )
			    || intensity > 0.02f) {
			    eligible = false;
			}
		    }
		    if (eligible) {
			skip = true;
			for (size_t k = 0; k < 5; ++k) {
			    delete this->m_passes[i + k];
			}
		    }
		}
	    }
	    if (skip) {
		i += 5;
		removed = true;
	    } else {
		rebuilt.push_back (this->m_passes[i]);
		++i;
	    }
	}
	if (removed) {
	    this->m_passes.swap (rebuilt);
	}
    }

    // if there's more than one pass the blendmode has to be moved from the beginning to the end
    if (this->m_passes.size () > 1) {
	const auto first = this->m_passes.begin ();
	const auto last = this->m_passes.rbegin ();

	(*last)->setBlendingMode ((*first)->getBlendingMode ());
	(*first)->setBlendingMode (BlendingMode_Normal);
    }

    CRenderable::setup ();

    this->setupPasses ();

    std::vector<const void*> passDestinations;
    passDestinations.reserve (this->m_passes.size ());
    for (const auto* pass : this->m_passes) {
	passDestinations.push_back (pass->getDestination ());
    }

    // Cache the base material pass for images with effects when the base pass only samples its
    // own texture and has no dynamic inputs (video frame changes invalidate via content version),
    // and no later effect pass ping-pongs back into the base pass's FBO.
    if (!this->m_hasPuppetMesh && this->m_passes.size () >= 2 && !this->getImage ().effects.empty ()) {
	const auto* basePass = this->m_passes[0];
	const auto& materialPass = basePass->getPass ();
	const auto texture = this->getTexture ();

	if (texture != nullptr && !basePass->usesPointLights () && materialPass.textures.size () <= 1
	    && materialPass.usertextures.empty ()
	    && (texture->isVideo ()
		|| (!texture->isAnimated () && std::dynamic_pointer_cast<const CFBO> (texture) == nullptr))
	    && basePassCacheSafe (passDestinations)) {
	    this->m_basePassCacheable = true;
	}
    }

    // Safe static-effect cache: skip the built-in localcontrast chain while the base pass is cached.
    if (!debug.baseOnly && !appSettings.general.noStaticEffectCache && !this->isDependency ()
	&& !this->m_hasPuppetMesh && this->m_basePassCacheable && this->m_passes.size () >= 5) {
	bool eligible = true;
	std::vector<std::pair<uint64_t, uint64_t>> digests;
	for (size_t i = 1; i <= 4; ++i) {
	    const auto* shader = this->m_passes[i]->getShader ();
	    if (shader == nullptr) {
		eligible = false;
		break;
	    }
	    digests.emplace_back (shader->getVertex ().getFileDigest (), shader->getFragment ().getFileDigest ());
	}
	if (eligible) {
	    eligible = WallpaperEngine::Render::Objects::EffectFusion::isLocalContrastPassSequence (digests);
	}
	if (eligible) {
	    if (!this->m_passes[1]->getTarget ().has_value () || !this->m_passes[2]->getTarget ().has_value ()
		|| !this->m_passes[3]->getTarget ().has_value () || this->m_passes[4]->getTarget ().has_value ()) {
		eligible = false;
	    }
	}
	if (eligible) {
	    for (size_t i = 1; i <= 4; ++i) {
		auto* pass = this->m_passes[i];
		if (pass->getBlendingMode () != BlendingMode_Normal || pass->hasGeometryCallback ()) {
		    eligible = false;
		    break;
		}
		if (!WallpaperEngine::Render::Objects::EffectFusion::localContrastPassBindsValid (
			static_cast<int> (i - 1), pass->getBinds ()
		    )) {
		    eligible = false;
		    break;
		}
		if (!WallpaperEngine::Render::Objects::EffectFusion::allConstantsStatic (
			pass->getPass ().constants, pass->getOverride ().constants
		    )) {
		    eligible = false;
		    break;
		}
	    }
	}
	if (eligible) {
	    std::vector<const void*> cachedDests;
	    for (size_t i = 0; i <= 4; ++i) {
		cachedDests.push_back (this->m_passes[i]->getDestination ());
	    }
	    for (size_t i = 5; i < this->m_passes.size (); ++i) {
		if (std::find (cachedDests.begin (), cachedDests.end (), this->m_passes[i]->getDestination ())
		    != cachedDests.end ()) {
		    eligible = false;
		    break;
		}
	    }
	}
	if (eligible) {
	    for (size_t i = 1; i <= 4; ++i) {
		this->m_cachedStaticPasses.push_back (this->m_passes[i]);
	    }
	}
    }

    this->m_initialized = true;
}
void CImage::setupPasses () {
    // do a pass on everything and setup proper inputs and values
    std::shared_ptr<const CFBO> drawTo = this->m_currentMainFBO;
    std::shared_ptr<const TextureProvider> asInput = this->getTexture ();
    GLuint texcoord = this->getTexCoordCopy ();

    auto cur = this->m_passes.begin ();
    auto end = this->m_passes.end ();
    bool first = true;
    bool inTargetEffectSequence = false;
    std::shared_ptr<const TextureProvider> effectInput = nullptr;

    for (; cur != end; ++cur) {
	// TODO: PROPERLY CHECK EFFECT'S VISIBILITY AND TAKE IT INTO ACCOUNT
	// TODO: THIS REQUIRES ON-THE-FLY EVALUATION OF EFFECTS VISIBILITY TO FIGURE OUT
	// TODO: WHICH ONE IS THE LAST + A FEW OTHER THINGS
	Effects::CPass* pass = *cur;
	const bool isPuppetWarp = pass == this->m_puppetWarpPass;
	std::shared_ptr<const CFBO> prevDrawTo = drawTo;
	bool writesToTarget = false;
	const bool isFirstPass = first;
	const bool directPuppetGeometry = isFirstPass && this->m_hasPuppetMesh && !this->m_puppetTextureSpace;
	GLuint spacePosition = (isFirstPass)
	    ? (directPuppetGeometry ? this->m_puppetSpacePosition : this->getCopySpacePosition ())
	    : this->getPassSpacePosition ();
	const glm::mat4* projection
	    = (isFirstPass) ? &this->m_modelViewProjectionCopy : &this->m_modelViewProjectionPass;
	const glm::mat4* inverseProjection
	    = (isFirstPass) ? &this->m_modelViewProjectionCopyInverse : &this->m_modelViewProjectionPassInverse;
	first = false;

	if (directPuppetGeometry) {
	    pass->setBlendingMode (BlendingMode_Translucent);
	    this->setupPuppetGeometryCallback (pass);
	}

	pass->setModelMatrix (&this->m_modelMatrix);
	pass->setViewProjectionMatrix (&this->m_viewProjectionMatrix);

	writesToTarget = this->configurePassTarget (pass, drawTo, asInput, effectInput, inTargetEffectSequence);
	// determine if it's the last element in the list as this is a screen-copy-like process
	// TODO: PROPERLY CHECK IF ALL OF THIS IS ALL THAT'S NEEDED
	if (isPuppetWarp) {
	    drawTo = this->getScene ().getFBO ();
	    projection = &this->m_modelViewProjectionScreen;
	    inverseProjection = &this->m_modelViewProjectionScreenInverse;
	    this->m_puppetDrawsToScene = true;
	} else if (!writesToTarget && this->shouldRenderFinalPass (std::next (cur) == end)) {
	    spacePosition = this->getSceneSpacePosition ();
	    drawTo = this->getScene ().getFBO ();
	    projection = &this->m_modelViewProjectionScreen;
	    inverseProjection = &this->m_modelViewProjectionScreenInverse;
	    if (directPuppetGeometry) {
		this->m_puppetDrawsToScene = true;
	    }
	}

	if (isPuppetWarp) {
	    this->setupPuppetGeometryCallback (pass);
	}

	pass->setDestination (drawTo);
	pass->setInput (asInput);
	pass->setPreviousInput (inTargetEffectSequence ? effectInput : nullptr);
	pass->setPosition (spacePosition);
	pass->setTexCoord (texcoord);
	pass->setModelViewProjectionMatrix (projection);
	pass->setModelViewProjectionMatrixInverse (inverseProjection);

	texcoord = this->getTexCoordPass ();

	if (writesToTarget) {
	    asInput = drawTo;
	    drawTo = prevDrawTo;
	} else {
	    drawTo = prevDrawTo;
	    this->pinpongFramebuffer (&drawTo, &asInput);
	    inTargetEffectSequence = false;
	    effectInput = nullptr;
	}
    }
}

bool CImage::isDependency () const {
    for (const auto& object : this->getScene ().getScene ().objects) {
	if (object->id != this->getId ()
	    && std::ranges::find (object->dependencies, this->getId ()) != object->dependencies.end ()) {
	    return true;
	}
    }

    return false;
}

bool CImage::shouldRenderFinalPass (bool isLastPass) const {
    if (!isLastPass || !this->getImage ().visible->value->getBool ()) {
	return false;
    }

    const auto& debug = this->getScene ().getContext ().getApp ().getContext ().settings.render.debug;
    return !(debug.noSolidFinal && this->getImage ().model->solidlayer);
}

bool CImage::configurePassTarget (
    Effects::CPass* pass, std::shared_ptr<const CFBO>& drawTo, const std::shared_ptr<const TextureProvider>& asInput,
    std::shared_ptr<const TextureProvider>& effectInput, bool& inTargetEffectSequence
) {
    if (!pass->getTarget ().has_value ()) {
	return false;
    }

    const std::string target = pass->getTarget ().value ();
    std::shared_ptr<const CFBO> resolved = pass->getFBOProvider ()->find (target);
    if (resolved == nullptr) {
	resolved = this->getScene ().findFBO (target);
    }
    if (resolved == nullptr) {
	sLog.error (
	    "Pass target FBO '", target, "' could not be resolved for object ", pass->getRenderable ().getId (),
	    " shader=", pass->getPass ().shader
	);
	return false;
    }

    if (!inTargetEffectSequence) {
	effectInput = asInput;
	inTargetEffectSequence = true;
    }
    drawTo = resolved;
    return true;
}

void CImage::pinpongFramebuffer (std::shared_ptr<const CFBO>* drawTo, std::shared_ptr<const TextureProvider>* asInput) {
    // temporarily store FBOs used
    std::shared_ptr<const CFBO> currentMainFBO = this->m_currentMainFBO;
    std::shared_ptr<const CFBO> currentSubFBO = this->m_currentSubFBO;

    if (drawTo != nullptr) {
	*drawTo = currentSubFBO;
    }
    if (asInput != nullptr) {
	*asInput = currentMainFBO;
    }

    // swap the FBOs
    this->m_currentMainFBO = currentSubFBO;
    this->m_currentSubFBO = currentMainFBO;
}

bool CImage::renderBounded (Effects::CPass* pass, const bool buffersEqual) {
    const auto& appSettings = this->getScene ().getContext ().getApp ().getContext ().settings;
    const bool passLog = appSettings.render.debug.passLog;

    if (pass == nullptr || pass->getTarget ().has_value () || this->m_mainFBO == nullptr || this->m_subFBO == nullptr) {
	if (passLog) {
	    sLog.out ("Effect bounds object=", this->getId (), " shader=",
		      pass != nullptr ? pass->getPass ().shader : std::string ("<none>"), " full fallback (ineligible)");
	}
	return false;
    }

    const auto written = pass->getDestination ();
    const auto inputShared = pass->getInput ();
    const auto* input = dynamic_cast<const CFBO*> (inputShared.get ());

    if (written == nullptr || input == nullptr || written == input) {
	if (passLog) {
	    sLog.out ("Effect bounds object=", this->getId (), " shader=", pass->getPass ().shader,
		      " full fallback (no io pair)");
	}
	return false;
    }

    const bool pairWritten
	= (written == this->m_mainFBO.get () && input == this->m_subFBO.get ())
	|| (written == this->m_subFBO.get () && input == this->m_mainFBO.get ());

    if (!pairWritten || written->getRealWidth () != input->getRealWidth ()
	|| written->getRealHeight () != input->getRealHeight () || written->getFormat () != input->getFormat ()) {
	if (passLog) {
	    sLog.out ("Effect bounds object=", this->getId (), " shader=", pass->getPass ().shader,
		      " full fallback (io mismatch)");
	}
	return false;
    }

    const auto width = static_cast<int> (written->getRealWidth ());
    const auto height = static_cast<int> (written->getRealHeight ());
    const auto* regions = pass->effectRegions ({ width, height });

    if (regions == nullptr
	|| (regions->size () == 1 && regions->front ().width >= width && regions->front ().height >= height)) {
	if (passLog) {
	    sLog.out ("Effect bounds object=", this->getId (), " shader=", pass->getPass ().shader,
		      " full fallback (", regions == nullptr ? "no rule/mask" : "full rect", ")");
	}
	return false;
    }

    if (passLog) {
	sLog.out (
	    "Effect bounds object=", this->getId (), " shader=", pass->getPass ().shader, " ",
	    regions->size () == 0 ? std::string ("empty mask, skip") : std::to_string (regions->size ()) + " rectangles",
	    " of ", width, "x", height
	);
    }

    if (EffectBounds::fullCopyNeeded (buffersEqual)) {
	glCopyImageSubData (
	    input->getTextureID (0), GL_TEXTURE_2D, 0, 0, 0, 0, written->getTextureID (0), GL_TEXTURE_2D, 0, 0, 0, 0,
	    width, height, 1
	);
    }

    // a mask without a single non-zero texel leaves the picture as it is
    if (regions->empty ()) {
	return true;
    }

    pass->render (regions);

    for (const auto& rect : EffectBounds::copyBackRects (*regions)) {
	glCopyImageSubData (
	    written->getTextureID (0), GL_TEXTURE_2D, 0, rect.x, rect.y, 0, input->getTextureID (0), GL_TEXTURE_2D, 0,
	    rect.x, rect.y, 0, rect.width, rect.height, 1
	);
    }

    return true;
}

void CImage::render () {
    // do not try to render something that did not initialize successfully
    if (!this->m_initialized) {
	return;
    }

    if (this->m_image.alphaAnimation.has_value ()) {
	this->m_animatedAlpha = std::clamp (
	    this->m_image.alphaAnimation->sample (this->getScene ().getTime ()), 0.0f, 1.0f
	);
    }
    // refresh g_Color4's backing storage; effect passes hold a pointer to it for per-frame updates
    (void) this->getColor4 ();

    // hidden layers still render into their composite FBO when another layer depends on them;
    // shouldRenderFinalPass keeps them off the screen. A hidden parent hides the whole group.
    if (!this->isVisibleInHierarchy (false)) {
	return;
    }

    if (!this->getImage ().visible->value->getBool () && !this->isDependency ()) {
	return;
    }

    glColorMask (true, true, true, true);

    // Zero-area layers (e.g. quiet SceneScript audio bars) have nothing to draw
    const auto visibilityTransform = this->resolveTransform (this->getImage ());
    if (visibilityTransform.scale.x == 0.0f || visibilityTransform.scale.y == 0.0f) {
	return;
    }

    // Always update screen transform (handles rotation + parallax dynamically)
    this->updateScreenSpacePosition ();

    if (this->m_hasPuppetMesh) {
	this->updatePuppetAnimation ();
    }

#if !NDEBUG
    std::string str = "Image ";

    if (this->getScene ().getScene ().camera.bloom.enabled->value->getBool () && this->getId () == -1) {
	str += "bloom";
    } else {
	str += this->getImage ().name + " (" + std::to_string (this->getId ()) + ", "
	    + this->getImage ().model->material->filename + ")";
    }

    glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, str.c_str ());
#endif /* DEBUG */

    if (this->m_materials.colorBlending.material != nullptr) {
	this->getScene ().captureSceneSnapshot ();
    }

    bool skipBasePass = false;
    if (this->m_basePassCacheable && this->m_basePassCached && this->m_passes[0] != nullptr) {
	const auto texture = this->getTexture ();
	const uint64_t version = texture != nullptr ? texture->getContentVersion () : 0;

	const bool changed = this->m_passes[0]->hasUniformStateChanged ();
	if (version == this->m_cachedBaseTextureVersion && !changed) {
	    skipBasePass = true;
	}
    }

    auto cur = this->m_passes.begin ();
    const auto& appSettings = this->getScene ().getContext ().getApp ().getContext ().settings;
    const bool boundedEffects = appSettings.general.effectBounds && !this->m_hasPuppetMesh
	&& !this->getImage ().model->passthrough && (GLEW_VERSION_4_3 || GLEW_ARB_copy_image);

    bool previousBounded = false;

    for (const auto end = this->m_passes.end (); cur != end; ++cur) {
	if (std::next (cur) == end) {
	    glColorMask (true, true, true, false);
	}

	if (skipBasePass && cur == this->m_passes.begin ()) {
	    // skipped base pass is the first pass; leaves buffers unequal
	    previousBounded = false;
	    continue;
	}

        auto* pass = *cur;

	if (skipBasePass && std::find (this->m_cachedStaticPasses.begin (), this->m_cachedStaticPasses.end (), pass)
		!= this->m_cachedStaticPasses.end ()) {
	    // Static localcontrast outputs are already in their FBOs; leave them intact.
	    previousBounded = false;
	    continue;
	}
        if (pass->usesPointLights ()) {
            glm::mat4 model = this->m_lightSceneModel;
            const GLuint position = pass->getPosition ();
            const bool passthrough = this->getImage ().model->passthrough;
            if (position == this->m_passSpacePosition
                || (position == this->m_copySpacePosition && passthrough && this->getImage ().model->fullscreen)) {
                model = glm::translate (model, glm::vec3 (glm::vec2 (this->m_sceneCenter), 0.0f));
                model = glm::scale (model, {
                    (this->m_pos.z - this->m_pos.x) / 2.0f, (this->m_pos.y - this->m_pos.w) / 2.0f, 1.0f
                });
            } else if (position != this->m_sceneSpacePosition && !passthrough) {
                model = glm::translate (model, { this->m_pos.x, this->m_pos.w, 0.0f });
                model = glm::scale (model, {
                    (this->m_pos.z - this->m_pos.x) / this->m_size.x,
                    (this->m_pos.y - this->m_pos.w) / this->m_size.y, 1.0f
                });
            }
            pass->setImageLightTransform (model);
        }
	bool drewBounded = false;

        if (boundedEffects && this->renderBounded (pass, previousBounded)) {
	    drewBounded = true;
	} else {
            pass->render ();
        }

	// only a bounded pass leaves the pair holding the same picture
	previousBounded = drewBounded;

	if (this->m_basePassCacheable && pass == this->m_passes[0]) {
	    this->m_basePassCached = true;
	    const auto texture = this->getTexture ();
	    this->m_cachedBaseTextureVersion = texture != nullptr ? texture->getContentVersion () : 0;
	}
    }

#if !NDEBUG
    glPopDebugGroup ();
#endif /* DEBUG */
}

const float& CImage::getBrightness () const { return this->m_image.brightness->value->getFloat (); }

const float& CImage::getUserAlpha () const { return this->m_image.alpha->value->getFloat (); }

const float& CImage::getAlpha () const {
    if (this->m_image.alphaAnimation.has_value ()) {
	return this->m_animatedAlpha;
    }

    return this->m_image.alpha->value->getFloat ();
}

const glm::vec3& CImage::getColor () const { return this->m_image.color->value->getVec3 (); }

const glm::vec4& CImage::getColor4 () const {
    // Shaders like genericimage4 take the layer opacity from g_Color4.a (not g_Alpha), so the alpha
    // has to be part of it; otherwise e.g. an alpha=0 dimming layer covers the whole scene in black.
    this->m_color4 = glm::vec4 (this->m_image.color->value->getVec3 (), this->getAlpha ());
    return this->m_color4;
}

const glm::vec3& CImage::getCompositeColor () const { return this->m_image.color->value->getVec3 (); }

glm::vec2 CImage::resolveGeometrySize (float sceneWidth, float sceneHeight, glm::vec3& origin) const {
    // puppet canvases are expanded to fit the animated mesh (see loadPuppetMesh)
    if (this->m_hasPuppetMesh && this->m_puppetSize.x > 0.0f && this->m_puppetSize.y > 0.0f) {
	return this->m_puppetSize;
    }

    glm::vec2 size = this->getSize ();

    if ((size.x == 0.0f || size.y == 0.0f) && this->m_texture != nullptr) {
	size.x = static_cast<float> (this->m_texture->getRealWidth ());
	size.y = static_cast<float> (this->m_texture->getRealHeight ());
    } else if (
	(size.x == 0.0f || size.y == 0.0f) && this->getImage ().model->width.has_value ()
	&& this->getImage ().model->height.has_value ()
    ) {
	size.x = static_cast<float> (this->getImage ().model->width.value ());
	size.y = static_cast<float> (this->getImage ().model->height.value ());
    }

    if (this->getImage ().model->fullscreen) {
	size = { sceneWidth, sceneHeight };
	origin = { sceneWidth / 2.0f, sceneHeight / 2.0f, 0.0f };
    }

    return size;
}

void CImage::updateScenePosition (
    const glm::vec3& origin_in, const glm::vec2& size, const glm::vec3& scale, float sceneWidth, float sceneHeight
) {
    glm::vec3 origin = origin_in;

    // note: model cropoffset is deliberately NOT applied anywhere — it's editor metadata;
    // object origins already refer to the cropped canvas center (verified against WE)

    const glm::vec2 scaledSize = size * glm::vec2 (scale);
    this->m_pos.x = origin.x - (scaledSize.x / 2.0f);
    this->m_pos.w = origin.y + (scaledSize.y / 2.0f);
    this->m_pos.z = origin.x + (scaledSize.x / 2.0f);
    this->m_pos.y = origin.y - (scaledSize.y / 2.0f);

    if (this->getImage ().alignment.find ("top") != std::string::npos) {
	this->m_pos.y -= scaledSize.y / 2.0f;
	this->m_pos.w -= scaledSize.y / 2.0f;
    } else if (this->getImage ().alignment.find ("bottom") != std::string::npos) {
	this->m_pos.y += scaledSize.y / 2.0f;
	this->m_pos.w += scaledSize.y / 2.0f;
    }

    if (this->getImage ().alignment.find ("left") != std::string::npos) {
	this->m_pos.x += scaledSize.x / 2.0f;
	this->m_pos.z += scaledSize.x / 2.0f;
    } else if (this->getImage ().alignment.find ("right") != std::string::npos) {
	this->m_pos.x -= scaledSize.x / 2.0f;
	this->m_pos.z -= scaledSize.x / 2.0f;
    }

    this->m_pos.x -= sceneWidth / 2.0f;
    this->m_pos.y = sceneHeight / 2.0f - this->m_pos.y;
    this->m_pos.z -= sceneWidth / 2.0f;
    this->m_pos.w = sceneHeight / 2.0f - this->m_pos.w;
}

void CImage::uploadGeometryBuffers (const glm::vec2& size) {
    GLfloat sceneSpacePosition[] = { this->m_pos.x, this->m_pos.y, 0.0f, this->m_pos.x, this->m_pos.w, 0.0f,
				     this->m_pos.z, this->m_pos.y, 0.0f, this->m_pos.z, this->m_pos.y, 0.0f,
				     this->m_pos.x, this->m_pos.w, 0.0f, this->m_pos.z, this->m_pos.w, 0.0f };

    float width = 1.0f;
    float height = 1.0f;
    if (this->getTexture () != nullptr && !this->getTexture ()->isAnimated ()
	&& (this->getTexture ()->getTextureWidth (0) != this->getTexture ()->getRealWidth ()
	    || this->getTexture ()->getTextureHeight (0) != this->getTexture ()->getRealHeight ())) {
	width = static_cast<float> (this->getTexture ()->getRealWidth ())
	    / static_cast<float> (this->getTexture ()->getTextureWidth (0));
	height = static_cast<float> (this->getTexture ()->getRealHeight ())
	    / static_cast<float> (this->getTexture ()->getTextureHeight (0));
    }

    const glm::vec2 copySize = this->m_puppetTextureSpace ? this->m_puppetTextureSize : size;
    float x = 0.0f;
    float y = 0.0f;
    GLfloat realWidth = copySize.x;
    GLfloat realHeight = copySize.y;
    GLfloat realX = 0.0f;
    GLfloat realY = 0.0f;

    if (this->getImage ().model->passthrough) {
	width = 1.0f;
	height = 1.0f;
	realX = this->m_pos.x;
	realY = this->m_pos.w;
	realWidth = this->m_pos.z;
	realHeight = this->m_pos.y;

	if (this->getImage ().model->fullscreen) {
	    realX = -1.0f;
	    realY = -1.0f;
	    realWidth = 1.0f;
	    realHeight = 1.0f;
	}
    }

    GLfloat texcoordCopy[] = { x, height, x, y, width, height, width, height, x, y, width, y };
    GLfloat copySpacePosition[] = { realX,     realHeight, 0.0f, realX, realY, 0.0f, realWidth, realHeight, 0.0f,
				    realWidth, realHeight, 0.0f, realX, realY, 0.0f, realWidth, realY,      0.0f };

    glBindBuffer (GL_ARRAY_BUFFER, this->m_sceneSpacePosition);
    glBufferData (GL_ARRAY_BUFFER, sizeof (sceneSpacePosition), sceneSpacePosition, GL_DYNAMIC_DRAW);

    // For normal (non-passthrough) layers the copy-space quad and texcoords only depend on the
    // layer size, not on its transform; only update those buffers when the size changes.
    const bool updateCopyBuffers = this->getImage ().model->passthrough || !this->m_geometryBuffersInitialized
	|| copySize != this->m_lastGeometryBufferSize;

    if (updateCopyBuffers) {
	glBindBuffer (GL_ARRAY_BUFFER, this->m_copySpacePosition);
	glBufferData (GL_ARRAY_BUFFER, sizeof (copySpacePosition), copySpacePosition, GL_DYNAMIC_DRAW);
	glBindBuffer (GL_ARRAY_BUFFER, this->m_texcoordCopy);
	glBufferData (GL_ARRAY_BUFFER, sizeof (texcoordCopy), texcoordCopy, GL_DYNAMIC_DRAW);
	this->m_geometryBuffersInitialized = true;
	this->m_lastGeometryBufferSize = copySize;
    }

    this->m_sceneCenter
	= glm::vec3 ((this->m_pos.x + this->m_pos.z) / 2.0f, (this->m_pos.y + this->m_pos.w) / 2.0f, 0.0f);
    if (updateCopyBuffers) {
	this->m_modelViewProjectionCopy = this->getImage ().model->passthrough
	    ? this->m_modelViewProjectionScreen
	    : glm::ortho<float> (0.0, copySize.x, 0.0, copySize.y);
	this->m_modelViewProjectionCopyInverse = glm::inverse (this->m_modelViewProjectionCopy);
	this->m_modelMatrix = glm::ortho<float> (0.0, copySize.x, 0.0, copySize.y);
    }
}

CImage::ResolvedTransform CImage::updateGeometryBuffers () {
    auto sceneWidth = static_cast<float> (this->getScene ().getWidth ());
    auto sceneHeight = static_cast<float> (this->getScene ().getHeight ());
    const auto transform = this->resolveTransform (this->getImage ());
    glm::vec3 origin = transform.origin;
    const glm::vec3 scale = transform.scale;
    const glm::vec2 size = this->resolveGeometrySize (sceneWidth, sceneHeight, origin);
    const glm::vec2 previousSize = this->m_size;
    this->m_size = size;
    if (this->m_hasPuppetMesh && size != previousSize) {
	this->m_puppetSize = size;
	this->updatePuppetPositionBuffer (size, this->m_puppetRawPositions);
    }

    this->updateScenePosition (origin, size, scale, sceneWidth, sceneHeight);

    const auto texture = this->getTexture ();
    const GLuint textureID = texture != nullptr ? texture->getTextureID (0) : GL_NONE;
    const glm::uvec2 textureSize = texture != nullptr
	? glm::uvec2 (texture->getTextureWidth (0), texture->getTextureHeight (0))
	: glm::uvec2 { 0, 0 };
    const bool geometryUnchanged
	= this->m_geometryCached && !this->m_hasPuppetMesh && origin == this->m_cachedOrigin
	&& scale == this->m_cachedScale && size == this->m_cachedSize && sceneWidth == this->m_cachedSceneWidth
	&& sceneHeight == this->m_cachedSceneHeight && textureID == this->m_cachedTextureID
	&& textureSize == this->m_cachedTextureSize;

    if (!geometryUnchanged) {
	this->uploadGeometryBuffers (size);
	this->m_geometryCached = true;
	this->m_cachedOrigin = origin;
	this->m_cachedScale = scale;
	this->m_cachedSize = size;
	this->m_cachedSceneWidth = sceneWidth;
	this->m_cachedSceneHeight = sceneHeight;
	this->m_cachedTextureID = textureID;
	this->m_cachedTextureSize = textureSize;
    }
    if (this->m_hasPuppetMesh) {
	this->updatePuppetScenePositionBuffer ();
    }
    return transform;
}

void CImage::updateScreenSpacePosition () {
    const auto transform = this->updateGeometryBuffers ();

    // Build rotation from angles (already in radians from scene.json — see CParticle.cpp:2119)
    // Negate X and Z rotations to account for Y-flipped coordinate system (CParticle.cpp:2120)
    const float angle = transform.angle;
    // X/Y rotations (e.g. a -pi X flip used for reflections) mirror the quad
    const glm::vec3 ownAngles = this->getImage ().angles->value->getVec3 ();
    glm::mat4 rotModel = glm::mat4 (1.0f);
    if (angle != 0.0f || ownAngles.x != 0.0f || ownAngles.y != 0.0f) {
	rotModel = glm::translate (rotModel, this->m_sceneCenter);
	rotModel = glm::rotate (rotModel, -angle, glm::vec3 (0.0f, 0.0f, 1.0f));
	// on the ortho camera X/Y rotation of a flat layer is a cos() scale; a real rotation leaves the near plane
	rotModel = glm::scale (rotModel, glm::vec3 (std::cos (ownAngles.y), std::cos (ownAngles.x), 1.0f));
	rotModel = glm::translate (rotModel, -this->m_sceneCenter);
    }

    glm::mat4 mvp
	= this->getScene ().getCamera ().getProjection () * this->getScene ().getCamera ().getLookAt () * rotModel;

    // Apply parallax displacement if enabled
    if (this->getScene ().getScene ().camera.parallax.enabled
	&& !this->getScene ().getContext ().getApp ().getContext ().settings.mouse.disableparallax) {
	const glm::vec2 depth = this->getImage ().parallaxDepth->value->getVec2 ();
	const glm::vec2* displacement = this->getScene ().getParallaxDisplacement ();
	// Scale each axis by its own scene dimension, including on wide scenes.
	const float sceneWidth = static_cast<float> (this->getScene ().getWidth ());
	const float sceneHeight = static_cast<float> (this->getScene ().getHeight ());
	// CScene already applies the global amount to displacement. Depth is a multiplier:
	// adding the amount here moves zero-depth layers and over-amplifies shallow backgrounds.
	const float x = depth.x * displacement->x * sceneWidth;
	const float y = depth.y * displacement->y * sceneHeight;
	mvp = glm::translate (mvp, { x, y, 0.0f });
    }

    this->m_lightSceneModel = glm::translate (rotModel, { 0.0f, 0.0f, transform.origin.z });
    this->m_modelViewProjectionScreen = mvp;
    this->m_modelViewProjectionScreenInverse = glm::inverse (mvp);
    if (this->getImage ().model->passthrough) {
	this->m_modelViewProjectionCopy = this->m_modelViewProjectionScreen;
	this->m_modelViewProjectionCopyInverse = this->m_modelViewProjectionScreenInverse;
    }
}

const Image& CImage::getImage () const { return this->m_image; }

glm::vec2 CImage::getSize () const {
    if (this->m_size.x > 0.0f && this->m_size.y > 0.0f) {
	return this->m_size;
    }
    if (this->m_texture == nullptr) {
	return this->getImage ().size;
    }

    return { this->m_texture->getRealWidth (), this->m_texture->getRealHeight () };
}

GLuint CImage::getSceneSpacePosition () const { return this->m_sceneSpacePosition; }

GLuint CImage::getCopySpacePosition () const { return this->m_copySpacePosition; }

GLuint CImage::getPassSpacePosition () const { return this->m_passSpacePosition; }

GLuint CImage::getTexCoordCopy () const { return this->m_texcoordCopy; }

GLuint CImage::getTexCoordPass () const { return this->m_texcoordPass; }
