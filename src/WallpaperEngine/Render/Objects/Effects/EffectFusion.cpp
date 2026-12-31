#include "EffectFusion.h"
#include <utility>

#include <iomanip>
#include <sstream>

namespace WallpaperEngine::Render::Objects::EffectFusion {

namespace {

std::string floatLiteral (float value) {
    std::ostringstream out;
    out << std::setprecision (9) << value;
    return out.str ();
}

std::string vec2Literal (const glm::vec2& value) {
    std::ostringstream out;
    out << std::setprecision (9) << "vec2 (" << value.x << ", " << value.y << ")";
    return out.str ();
}

std::string vec3Literal (const glm::vec3& value) {
    std::ostringstream out;
    out << std::setprecision (9) << "vec3 (" << value.x << ", " << value.y << ", " << value.z << ")";
    return out.str ();
}

std::string constantExpr (const Constant& c) {
    if (c.dynamic) {
	return c.uniform;
    }
    if (c.type == 1) return vec2Literal (c.v2);
    if (c.type == 2) return vec3Literal (c.v3);
    return floatLiteral (c.f);
}

std::string uniformDecl (const Constant& c) {
    if (c.type == 1) return "uniform vec2 " + c.uniform + ";";
    if (c.type == 2) return "uniform vec3 " + c.uniform + ";";
    return "uniform float " + c.uniform + ";";
}

} // namespace

std::optional<Kind> classifyBuiltIn (uint64_t vertexDigest, uint64_t fragmentDigest) {
    if (vertexDigest == TINT_VERT_DIGEST && fragmentDigest == TINT_FRAG_DIGEST) return Kind::Tint;
    // Scene.pkg packaged scroll variant (equivalent math).
    if (vertexDigest == SCROLL_PACKAGED_VERT_DIGEST && fragmentDigest == SCROLL_PACKAGED_FRAG_DIGEST) return Kind::Scroll;
    if (vertexDigest == SCROLL_VERT_DIGEST && fragmentDigest == SCROLL_FRAG_DIGEST) return Kind::Scroll;
    // Scene.pkg packaged pulse variant (equivalent math under restricted combos).
    if (vertexDigest == PULSE_PACKAGED_VERT_DIGEST && fragmentDigest == PULSE_PACKAGED_FRAG_DIGEST) return Kind::Pulse;
    if (vertexDigest == PULSE_VERT_DIGEST && fragmentDigest == PULSE_FRAG_DIGEST) return Kind::Pulse;
    return std::nullopt;
}


bool isLocalContrastPassSequence (const std::vector<std::pair<uint64_t, uint64_t>>& passDigests) {
    if (passDigests.size () != 4) return false;
    if (passDigests[0].first != LOCALCONTRAST_DOWNSAMPLE4_VERT_DIGEST
	|| passDigests[0].second != LOCALCONTRAST_DOWNSAMPLE4_FRAG_DIGEST) {
	return false;
    }
    if (passDigests[1].first != LOCALCONTRAST_GAUSSIAN_VERT_DIGEST
	|| passDigests[1].second != LOCALCONTRAST_GAUSSIAN_FRAG_DIGEST) {
	return false;
    }
    if (passDigests[2].first != LOCALCONTRAST_GAUSSIAN_VERT_DIGEST
	|| passDigests[2].second != LOCALCONTRAST_GAUSSIAN_FRAG_DIGEST) {
	return false;
    }
    if (passDigests[3].first != LOCALCONTRAST_COMBINE_VERT_DIGEST
	|| passDigests[3].second != LOCALCONTRAST_COMBINE_FRAG_DIGEST) {
	return false;
    }
    return true;
}

bool allConstantsStatic (
    const WallpaperEngine::Data::Model::ShaderConstantMap& materialConstants,
    const WallpaperEngine::Data::Model::ShaderConstantMap& overrideConstants
) {
    auto isStatic = [] (const WallpaperEngine::Data::Model::UserSetting* setting) {
	if (setting == nullptr || setting->value == nullptr) return false;
	if (setting->property != nullptr) return false;
	if (setting->value->getScriptSource ().has_value ()) return false;
	return true;
    };
    for (const auto& [_, setting] : materialConstants) {
	if (!isStatic (setting.get ())) return false;
    }
    for (const auto& [_, setting] : overrideConstants) {
	if (!isStatic (setting.get ())) return false;
    }
    return true;
}

namespace {
bool isAllowedLocalContrastBindName (const std::string& name) {
    return name == "previous" || name == "_rt_QuarterCompoBuffer1" || name == "_rt_QuarterCompoBuffer2";
}

bool localContrastBindsAreLocal (const WallpaperEngine::Data::Model::TextureMap& binds) {
    for (const auto& [_, name] : binds) {
	if (!isAllowedLocalContrastBindName (name)) return false;
    }
    return true;
}
} // namespace

bool localContrastPassBindsValid (int passIndex, const WallpaperEngine::Data::Model::TextureMap& binds) {
    if (!localContrastBindsAreLocal (binds)) return false;
    using WallpaperEngine::Data::Model::TextureMap;
    switch (passIndex) {
	case 0: return binds == TextureMap { { 0, "previous" } };
	case 1: return binds == TextureMap { { 0, "_rt_QuarterCompoBuffer1" } };
	case 2: return binds == TextureMap { { 0, "_rt_QuarterCompoBuffer2" } };
	case 3: return binds == TextureMap { { 0, "_rt_QuarterCompoBuffer1" }, { 2, "previous" } };
	default: return false;
    }
}

bool localContrastBindsValid (const std::vector<WallpaperEngine::Data::Model::TextureMap>& binds) {
    if (binds.size () != 4) return false;
    for (size_t i = 0; i < binds.size (); ++i) {
	if (!localContrastPassBindsValid (static_cast<int> (i), binds[i])) return false;
    }
    return true;
}

bool isGodrayPassSequence (const std::vector<std::pair<uint64_t, uint64_t>>& passDigests) {
    if (passDigests.size () != 5) return false;
    auto match = [&] (size_t index, uint64_t vert, uint64_t frag) {
	return passDigests[index].first == vert && passDigests[index].second == frag;
    };
    return match (0, GODRAYS_DOWNSAMPLE2_VERT_DIGEST, GODRAYS_DOWNSAMPLE2_FRAG_DIGEST)
	&& match (1, GODRAYS_CAST_VERT_DIGEST, GODRAYS_CAST_FRAG_DIGEST)
	&& match (2, GODRAYS_GAUSSIAN_VERT_DIGEST, GODRAYS_GAUSSIAN_FRAG_DIGEST)
	&& match (3, GODRAYS_GAUSSIAN_VERT_DIGEST, GODRAYS_GAUSSIAN_FRAG_DIGEST)
	&& match (4, GODRAYS_COMBINE_VERT_DIGEST, GODRAYS_COMBINE_FRAG_DIGEST);
}

bool godrayPassBindsValid (int passIndex, const WallpaperEngine::Data::Model::TextureMap& binds) {
    using WallpaperEngine::Data::Model::TextureMap;
    switch (passIndex) {
	case 0: return binds == TextureMap { { 0, "previous" } };
	case 1: return binds == TextureMap { { 0, "_rt_HalfCompoBuffer1" } };
	case 2: return binds == TextureMap { { 0, "_rt_HalfCompoBuffer2" } };
	case 3: return binds == TextureMap { { 0, "_rt_HalfCompoBuffer1" } };
	case 4: return binds == TextureMap { { 0, "_rt_HalfCompoBuffer2" }, { 1, "previous" } };
	default: return false;
    }
}

bool readStaticFloatConstant (
    const WallpaperEngine::Data::Model::ShaderConstantMap& materialConstants,
    const WallpaperEngine::Data::Model::ShaderConstantMap& overrideConstants, const std::string& key, float& value
) {
    const WallpaperEngine::Data::Model::UserSetting* setting = nullptr;
    if (const auto it = overrideConstants.find (key); it != overrideConstants.end () && it->second != nullptr) {
	setting = it->second.get ();
    } else if (const auto it = materialConstants.find (key);
	       it != materialConstants.end () && it->second != nullptr) {
	setting = it->second.get ();
    }
    if (setting == nullptr || setting->value == nullptr) return false;
    if (setting->property != nullptr) return false;
    if (setting->value->getScriptSource ().has_value ()) return false;
    const auto type = setting->value->getType ();
    if (type == WallpaperEngine::Data::Model::DynamicValue::Float) {
	value = setting->value->getFloat ();
	return true;
    }
    if (type == WallpaperEngine::Data::Model::DynamicValue::Int) {
	value = static_cast<float> (setting->value->getInt ());
	return true;
    }
    return false;
}

bool validateEffect (const Effect& e) {
    if (e.kind == Kind::Tint) {
	if (e.blendMode != 30) return false;
	if (e.mask) {
	    if (e.maskTexture.empty ()) return false;
	} else {
	    if (!e.maskTexture.empty ()) return false;
	}
	if (e.constants.size () != 2) return false;
	return true;
    }
    if (e.kind == Kind::Scroll) {
	if (!e.maskTexture.empty () || e.mask) return false;
	if (!e.noiseTexture.empty ()) return false;
	if (e.constants.size () != 3) return false;
	return true;
    }
    if (e.kind == Kind::Pulse) {
	if (e.audioProcessing != 0) return false;
	if (e.blendMode != 9) return false;
	if (e.pulseColor != 1) return false;
	if (e.pulseAlpha != 0 && e.pulseAlpha != 1) return false;
	if (e.mask) {
	    if (e.maskTexture.empty ()) return false;
	} else {
	    if (!e.maskTexture.empty ()) return false;
	}
	if (e.constants.size () != 9) return false;
	return true;
    }
    return false;
}

void compose (std::vector<Effect>& effects, Output& output) {
    output = Output {};
    if (effects.empty ()) return;

    // Texture allocation with dedup.
    std::map<std::string, int> textureIndex;
    int nextTexture = 1;
    auto allocate = [&] (const std::string& path) {
	if (path.empty ()) return 0;
	auto it = textureIndex.find (path);
	if (it != textureIndex.end ()) return it->second;
	int idx = nextTexture++;
	textureIndex[path] = idx;
	output.textures[idx] = path;
	return idx;
    };

    // Pulse noise defaults.
    for (auto& e : effects) {
	if (e.kind == Kind::Pulse && e.noiseTexture.empty ()) e.noiseTexture = "util/noise";
    }

    // Collect textures.
    for (auto& e : effects) {
	if (e.kind == Kind::Tint && e.mask) allocate (e.maskTexture);
	if (e.kind == Kind::Pulse) {
	    allocate (e.noiseTexture);
	    if (e.mask) allocate (e.maskTexture);
	}
    }

    // Assign unique uniform names and collect dynamic bindings.
    for (size_t i = 0; i < effects.size (); ++i) {
	auto& e = effects[i];
	std::string prefix;
	if (e.kind == Kind::Tint) prefix = "Tint" + std::to_string (i);
	else if (e.kind == Kind::Scroll) prefix = "Scroll" + std::to_string (i);
	else prefix = "Pulse" + std::to_string (i);

	for (auto& c : e.constants) {
	    // rename uniform to unique
	    std::string base = c.uniform;
	    c.uniform = "g_" + prefix + "_" + base;
	    if (c.dynamic) {
		output.dynamicBindings.push_back (c);
	    }
	}
    }

    // Backward coordinate computation: generate GLSL.
    std::ostringstream frag;
    frag << std::setprecision (9);

    // Uniforms.
    frag << "uniform sampler2D g_Texture0;\n";
    int maxIndex = static_cast<int> (output.textures.size ());
    for (int idx = 1; idx <= maxIndex; ++idx) {
	frag << "uniform sampler2D g_Texture" << idx << ";\n";
    }
    for (int idx = 1; idx <= maxIndex; ++idx) {
	frag << "uniform vec4 g_Texture" << idx << "Resolution;\n";
    }
    frag << "uniform float g_Time;\n";
    for (const auto& c : output.dynamicBindings) {
	frag << uniformDecl (c) << "\n";
    }
    frag << "in vec2 v_TexCoord;\n";

    // Coordinate variables.
    for (size_t i = 0; i < effects.size (); ++i) {
	frag << "vec2 effectCoord" << i << ";\n";
    }

    frag << "void main() {\n";
    frag << "    vec2 uv = v_TexCoord;\n";
    // backward
    for (int i = static_cast<int> (effects.size ()) - 1; i >= 0; --i) {
	frag << "    effectCoord" << i << " = uv;\n";
	if (effects[static_cast<size_t> (i)].kind == Kind::Scroll) {
	    const auto& e = effects[static_cast<size_t> (i)];
	    // find constants: scrollx, scrolly, repeat
	    // We stored constants with original base names? After rename, uniform changed but we need base. We'll search by suffix? 
	    // Instead, constants vector order is fixed by extraction. Need base name mapping. We'll assume order: speedx, speedy, repeat.
	    const auto& cx = e.constants[0];
	    const auto& cy = e.constants[1];
	    const auto& cr = e.constants[2];
	    std::string sx = constantExpr (cx);
	    std::string sy = constantExpr (cy);
	    std::string repeatExpr = constantExpr (cr);
	    frag << "    {\n";
	    frag << "        vec2 scroll = vec2 (" << sx << ", " << sy << ");\n";
	    frag << "        scroll *= abs (scroll);\n";
	    frag << "        uv = fract ((uv + scroll * g_Time) * " << repeatExpr << ");\n";
	    frag << "    }\n";
	}
    }
    frag << "    vec2 finalUv = uv;\n";
    frag << "    vec4 albedo = texture (g_Texture0, finalUv);\n";

    // Forward color ops.
    for (size_t i = 0; i < effects.size (); ++i) {
	const auto& e = effects[i];
	if (e.kind == Kind::Tint) {
	    // constants: alpha, color (order)
	    const auto& ca = e.constants[0];
	    const auto& cc = e.constants[1];
	    int maskIdx = 0;
	    if (e.mask) {
		maskIdx = textureIndex.at (e.maskTexture);
	    }
	    frag << "    {\n";
	    frag << "        float mask = " << constantExpr (ca) << ";\n";
	    if (e.mask) {
		frag << "        vec2 maskCoord = effectCoord" << i << " * vec2 (g_Texture" << maskIdx
		     << "Resolution.z / g_Texture" << maskIdx << "Resolution.x, g_Texture" << maskIdx
		     << "Resolution.w / g_Texture" << maskIdx << "Resolution.y);\n";
		frag << "        mask *= texture (g_Texture" << maskIdx << ", maskCoord).r;\n";
	    }
	    frag << "        albedo.rgb = mix (albedo.rgb, vec3 (max (albedo.r, max (albedo.g, albedo.b)) * "
		     << constantExpr (cc) << "), mask);\n";
	    frag << "        albedo = clamp (albedo, 0.0, 1.0);\n";
	    frag << "    }\n";
	} else if (e.kind == Kind::Pulse) {
	    // constants order: speed, phase, amount, bounds, noisespeed, noiseamount, power, tintlow, tinthigh
	    const auto& cSpeed = e.constants[0];
	    const auto& cPhase = e.constants[1];
	    const auto& cAmount = e.constants[2];
	    const auto& cBounds = e.constants[3];
	    const auto& cNoiseSpeed = e.constants[4];
	    const auto& cNoiseAmount = e.constants[5];
	    const auto& cPower = e.constants[6];
	    const auto& cLow = e.constants[7];
	    const auto& cHigh = e.constants[8];
	    int noiseIdx = textureIndex.at (e.noiseTexture);
	    int maskIdx = 0;
	    if (e.mask) maskIdx = textureIndex.at (e.maskTexture);
	    frag << "    {\n";
	    frag << "        vec4 sample = albedo;\n";
	    frag << "        float pulse = smoothstep (" << constantExpr (cBounds) << ".x, " << constantExpr (cBounds)
		     << ".y, sin (g_Time * " << constantExpr (cSpeed) << " + (" << constantExpr (cPhase)
		     << " - 1.57079632679)) * 0.5 + 0.5) * " << constantExpr (cAmount) << ";\n";
	    frag << "        float noise = texture (g_Texture" << noiseIdx
		     << ", vec2 (g_Time * 0.08333333, g_Time * 0.02777777) * " << constantExpr (cNoiseSpeed)
		     << ").r * " << constantExpr (cNoiseAmount) << ";\n";
	    frag << "        pulse += noise;\n";
	    frag << "        pulse = pow (pulse, " << constantExpr (cPower) << ");\n";
	    frag << "        vec3 low = albedo.rgb * " << constantExpr (cLow) << ";\n";
	    frag << "        vec3 high = albedo.rgb * " << constantExpr (cHigh) << ";\n";
	    frag << "        albedo.rgb = mix (low, min (low + high, vec3 (1.0)), pulse);\n";
	    if (e.pulseAlpha == 1) {
		frag << "        albedo.a *= pulse;\n";
	    }
	    if (e.mask) {
		frag << "        vec2 maskCoord = effectCoord" << i << " * vec2 (g_Texture" << maskIdx
		     << "Resolution.z / g_Texture" << maskIdx << "Resolution.x, g_Texture" << maskIdx
		     << "Resolution.w / g_Texture" << maskIdx << "Resolution.y);\n";
		frag << "        float mask = texture (g_Texture" << maskIdx << ", maskCoord).r;\n";
		frag << "        albedo = mix (sample, albedo, mask);\n";
	    }
	    frag << "        albedo.rgb = max (vec3 (0.0), albedo.rgb);\n";
	    frag << "        albedo = clamp (albedo, 0.0, 1.0);\n";
	    frag << "    }\n";
	}
	// scroll: no color op
    }

    frag << "    gl_FragColor = albedo;\n";
    frag << "}\n";

    output.fragment = frag.str ();

    // Vertex.
    std::ostringstream vert;
    vert << "in vec3 a_Position;\n";
    vert << "in vec2 a_TexCoord;\n";
    vert << "uniform mat4 g_ModelViewProjectionMatrix;\n";
    vert << "out vec2 v_TexCoord;\n";
    vert << "void main () {\n";
    vert << "    v_TexCoord = a_TexCoord;\n";
    vert << "    gl_Position = g_ModelViewProjectionMatrix * vec4 (a_Position, 1.0);\n";
    vert << "}\n";
    output.vertex = vert.str ();
}

} // namespace WallpaperEngine::Render::Objects::EffectFusion