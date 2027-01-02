#include "CPass.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <sstream>
#include <unordered_map>
#include <utility>

#include "WallpaperEngine/Render/Helpers/ContextAware.h"

#include "WallpaperEngine/Data/Model/Effect.h"
#include "WallpaperEngine/Data/Model/Material.h"
#include "WallpaperEngine/Data/Model/PointLight.h"
#include "WallpaperEngine/Render/CObject.h"

#include "WallpaperEngine/Render/CFBO.h"
#include "WallpaperEngine/Render/CTexture.h"
#include "WallpaperEngine/Render/Objects/CImage.h"

#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariable.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableFloat.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableInteger.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector2.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector3.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector4.h"

#include "WallpaperEngine/Data/Utils/Fnv1a.h"
#include "WallpaperEngine/Logging/Log.h"

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Render::Objects;

using namespace WallpaperEngine::Render::Shaders::Variables;
using namespace WallpaperEngine::Render::Objects::Effects;

extern float g_Time;
extern float g_Daytime;

const TextureMap DEFAULT_BINDS = {};
const ImageEffectPassOverride DEFAULT_OVERRIDE = {};

namespace {
std::string textureSizeLabel (const std::shared_ptr<const TextureProvider>& texture) {
    if (texture == nullptr) {
	return "<null>";
    }

    return std::to_string (texture->getRealWidth ()) + "x" + std::to_string (texture->getRealHeight ());
}

bool scannableFormat (const TextureFormat format) {
    switch (format) {
	case TextureFormat_ARGB8888:
	case TextureFormat_RGB888:
	case TextureFormat_DXT5:
	case TextureFormat_DXT3:
	case TextureFormat_DXT1:
	case TextureFormat_RG88:
	case TextureFormat_R8:
	case TextureFormat_BC7:
	    return true;
	default:
	    return false;
    }
}
}

CPass::CPass (
    CRenderable& renderable, std::shared_ptr<const FBOProvider> fboProvider, const MaterialPass& pass,
    std::optional<std::reference_wrapper<const ImageEffectPassOverride>> override,
    std::optional<std::reference_wrapper<const TextureMap>> binds,
    std::optional<std::reference_wrapper<std::string>> target, bool zeroTransparentRgb
) :
    Helpers::ContextAware (renderable), m_renderable (renderable), m_fboProvider (std::move (fboProvider)),
    m_pass (pass), m_zeroTransparentRgb (zeroTransparentRgb),
    m_binds (binds.has_value () ? binds.value ().get () : DEFAULT_BINDS),
    m_override (override.has_value () ? override.value ().get () : DEFAULT_OVERRIDE), m_target (target),
    m_blendingmode (pass.blending), m_vao (GL_NONE) {
    this->setupShaders ();
    glGenVertexArrays (1, &m_vao);
}

CPass::~CPass () {
    glDeleteVertexArrays (1, &m_vao);
    this->m_vao = GL_NONE;

    for (AttribEntry* attrib : this->m_attribs) {
	delete attrib;
    }
    this->m_attribs.clear ();

    for (UniformEntry* uniform : this->m_uniforms | std::views::values) {
	delete uniform;
    }
    this->m_uniforms.clear ();

    for (ReferenceUniformEntry* uniform : this->m_referenceUniforms | std::views::values) {
	delete uniform;
    }
    this->m_referenceUniforms.clear ();

    delete this->m_shader;
    this->m_shader = nullptr;

    // release the shared GL program (deleted when the last pass using it is gone)
    this->m_program.reset ();
    this->m_programID = 0;
}

std::shared_ptr<const TextureProvider> CPass::resolveTexture (
    std::shared_ptr<const TextureProvider> expected, int index, std::shared_ptr<const TextureProvider> previous
) {
    if (expected == nullptr) {
	if (const auto it = this->m_fbos.find (index); it != this->m_fbos.end ()) {
	    expected = it->second;
	}
    }

    // first check in the binds and replace it if necessary
    const auto it = this->m_binds.find (index);

    if (it == this->m_binds.end ()) {
	return expected;
    }

    // a bind named "previous" is just another way of telling it to use whatever texture there was already
    if (it->second == "previous") {
	return this->m_previousInput ?: (previous ?: expected);
    }

    // the bind actually has a name, search the FBO in the effect and return it
    return this->resolveFBO (it->second);
}

std::shared_ptr<const CFBO> CPass::resolveFBO (const std::string& name) const {
    auto fbo = this->m_fboProvider->find (name);

    if (fbo == nullptr) {
	sLog.exception ("Tried to resolve and FBO without any luck: ", name);
    }

    return fbo;
}

bool CPass::isFeedbackTarget (const TextureProvider* texture) const {
    return texture != nullptr && this->m_drawTo != nullptr && texture == this->m_drawTo.get ();
}

void CPass::setupRenderFramebuffer () const {
    // set the framebuffer we're drawing to
    glBindFramebuffer (GL_FRAMEBUFFER, this->m_drawTo->getFramebuffer ());

    // set proper viewport based on what we're drawing to
    glViewport (0, 0, this->m_drawTo->getRealWidth (), this->m_drawTo->getRealHeight ());

    // set texture blending
    switch (this->getBlendingMode ()) {
	case BlendingMode_Translucent:
	    glEnable (GL_BLEND);
	    glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	    break;
	case BlendingMode_Additive:
	    glEnable (GL_BLEND);
	    glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE, GL_SRC_ALPHA, GL_ONE);
	    break;
	case BlendingMode_Normal:
	    glEnable (GL_BLEND);
	    glBlendFuncSeparate (GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);
	    break;
	default:
	    glDisable (GL_BLEND);
	    break;
    }

    switch (this->m_pass.depthtest) {
	case DepthtestMode_Enabled:
	    glEnable (GL_DEPTH_TEST);
	    glDepthFunc (GL_LEQUAL);
	    break;
	case DepthtestMode_Disabled:
	default:
	    glDisable (GL_DEPTH_TEST);
	    break;
    }

    switch (this->m_pass.cullmode) {
	case CullingMode_Normal:
	    glEnable (GL_CULL_FACE);
	    break;

	case CullingMode_Disable:
	default:
	    glDisable (GL_CULL_FACE);
	    break;
    }

    switch (this->m_pass.depthwrite) {
	case DepthwriteMode_Enabled:
	    glDepthMask (true);
	    break;

	case DepthwriteMode_Disabled:
	default:
	    glDepthMask (false);
	    break;
    }
}

void CPass::setupRenderTexture () {
    // use the shader we have registered
    glUseProgram (this->m_programID);

    auto texture0 = this->resolveTexture0 ();
    const auto animation = this->resolveTextureAnimationState (texture0);

    this->bindTextureUnit (0, texture0, animation.currentTexture);
    this->bindTextureOverrides ();

    if (texture0 != nullptr) {
	this->m_texture0Resolution = *texture0->getResolution ();
    }

    // used in animations when one of the frames is vertical instead of horizontal
    // rotation with translation = origin and end of the image to display
    if (this->g_Texture0Rotation != -1) {
	glUniform4f (
	    this->g_Texture0Rotation, animation.rotation.x, animation.rotation.y, animation.rotation.z,
	    animation.rotation.w
	);
    }
    // this actually picks the origin point of the image from the atlast
    if (this->g_Texture0Translation != -1) {
	glUniform2f (this->g_Texture0Translation, animation.translation.x, animation.translation.y);
    }
}

std::shared_ptr<const TextureProvider> CPass::resolveTexture0 () {
    auto texture0 = this->resolveTexture (this->m_input, 0, this->m_input);
    const auto it = this->m_textures.find (0);

    if (it == this->m_textures.end ()) {
	return texture0;
    }

    auto chain = it->second;

    do {
	texture0 = chain->texture;

	if (texture0 == nullptr) {
	    if (this->m_previousInput != nullptr && this->m_previousInput->isReady ()) {
		return this->m_previousInput;
	    }

	    if (this->m_input != nullptr && this->m_input->isReady ()) {
		return this->m_input;
	    }
	} else if (!this->isFeedbackTarget (texture0.get ()) && texture0->isReady ()) {
	    return texture0;
	}

	chain = chain->next;
    } while (chain != nullptr);

    // got to the end of the chain, use previous input or current input if available
    if (this->m_previousInput != nullptr && this->m_previousInput->isReady ()) {
	return this->m_previousInput;
    }

    // last resort, doesn't matter if the input is ready or not
    return this->m_input;
}

CPass::TextureAnimationState
CPass::resolveTextureAnimationState (const std::shared_ptr<const TextureProvider>& texture) const {
    TextureAnimationState state;

    if (texture == nullptr || !texture->isAnimated ()) {
	return state;
    }

    double currentRenderTime = fmod (
	static_cast<double> (this->getContext ().getDriver ().getRenderTime ()), this->m_renderable.getAnimationTime ()
    );

    for (const auto& frameCur : texture->getFrames ()) {
	currentRenderTime -= frameCur->frametime;

	if (currentRenderTime > 0.0f) {
	    continue;
	}

	state.currentTexture = frameCur->frameNumber;
	state.translation.x = frameCur->x / texture->getTextureWidth (state.currentTexture);
	state.translation.y = frameCur->y / texture->getTextureHeight (state.currentTexture);

	state.rotation.x = frameCur->width1 / static_cast<float> (texture->getTextureWidth (state.currentTexture));
	state.rotation.y = frameCur->width2 / static_cast<float> (texture->getTextureWidth (state.currentTexture));
	state.rotation.z = frameCur->height2 / static_cast<float> (texture->getTextureHeight (state.currentTexture));
	state.rotation.w = frameCur->height1 / static_cast<float> (texture->getTextureHeight (state.currentTexture));
	break;
    }

    return state;
}

void CPass::bindTextureUnit (int index, const std::shared_ptr<const TextureProvider>& texture, uint32_t frame) const {
    if (texture == nullptr) {
	return;
    }

    glActiveTexture (GL_TEXTURE0 + index);
    glBindTexture (GL_TEXTURE_2D, texture->getTextureID (frame));
}

void CPass::bindTextureOverrides () const {
    for (const auto& [index, head] : this->m_textures) {
	if (!head->bindOverride) {
	    continue;
	}
	auto chain = head.get ();
	// find the expected texture
	auto expectedTexture = chain->texture;

	do {
	    if (expectedTexture == nullptr) {
		if (this->m_previousInput != nullptr && this->m_previousInput->isReady ()) {
		    expectedTexture = this->m_previousInput;
		    break;
		}

		if (this->m_input != nullptr && this->m_input->isReady ()) {
		    expectedTexture = this->m_input;
		    break;
		}
	    } else if (!this->isFeedbackTarget (expectedTexture.get ()) && expectedTexture->isReady ()) {
		break;
	    }

	    chain = chain->next.get ();
	    expectedTexture = chain == nullptr ? nullptr : chain->texture;
	} while (chain != nullptr);

	if (expectedTexture == nullptr && this->m_previousInput != nullptr && this->m_previousInput->isReady ()) {
	    expectedTexture = this->m_previousInput;
	}

	if (expectedTexture == nullptr) {
	    expectedTexture = this->m_input;
	}

	this->bindTextureUnit (index, expectedTexture, 0);
    }
}

void CPass::setupRenderReferenceUniforms () {
    // add reference uniforms
    for (const auto& value : this->m_referenceUniforms | std::views::values) {
	switch (value->type) {
	    case Double:
		glUniform1d (value->id, *static_cast<const double*> (*value->value));
		break;
	    case Float:
		glUniform1f (value->id, *static_cast<const float*> (*value->value));
		break;
	    case Integer:
		glUniform1i (value->id, *static_cast<const int*> (*value->value));
		break;
	    case Vector4:
		glUniform4fv (value->id, 1, glm::value_ptr (*static_cast<const glm::vec4*> (*value->value)));
		break;
	    case Vector3:
		glUniform3fv (value->id, 1, glm::value_ptr (*static_cast<const glm::vec3*> (*value->value)));
		break;
	    case Vector2:
		glUniform2fv (value->id, 1, glm::value_ptr (*static_cast<const glm::vec2*> (*value->value)));
		break;
	    case Matrix4:
		glUniformMatrix4fv (
		    value->id, 1, GL_FALSE, glm::value_ptr (*static_cast<const glm::mat4*> (*value->value))
		);
		break;
	    case Matrix3:
		glUniformMatrix3fv (
		    value->id, 1, GL_FALSE, glm::value_ptr (*static_cast<const glm::mat3*> (*value->value))
		);
		break;
	}
    }
}

bool CPass::usesPointLights () const {
    return !this->m_pointLights.empty ();
}

void CPass::setImageLightTransform (const glm::mat4& model) {
    // A zero-scale layer can still have a pass configured for it.
    this->m_imageLightModel = glm::determinant (model) != 0.0f ? model : glm::mat4 (1.0f);
    const glm::mat4 inverseModel = glm::inverse (this->m_imageLightModel);
    this->m_imageLightViewProjection = *this->m_modelViewProjectionMatrix * inverseModel;
    this->m_imageLightNormal = glm::transpose (glm::mat3 (inverseModel));
}

void CPass::uploadPointLights () const {
    if (!this->usesPointLights ()) {
        return;
    }

    const auto& scene = this->m_renderable.getScene ();
    const glm::vec2 halfSize (scene.getWidth () / 2.0f, scene.getHeight () / 2.0f);
    std::array<glm::vec4, 2 * PointLight::MaxPerPass> data;
    int count = 0;

    for (const auto* light : this->m_pointLights) {
        const float radius = light->radius->value->getFloat ();
        const float intensity = light->intensity->value->getFloat ();
        if (!light->groupVisible->value->getBool () || radius <= 0.0f || intensity <= 0.0f) {
            continue;
        }

        const auto origin = CObject::resolveTransform (scene, *light).origin;
        const glm::vec3 worldPosition (origin.x - halfSize.x, halfSize.y - origin.y, origin.z);
        data[2 * count] = glm::vec4 (worldPosition, radius);
        data[2 * count + 1] = glm::vec4 (light->color->value->getVec3 (), intensity);
        if (++count == PointLight::MaxPerPass) {
            break;
        }
    }

    if (this->m_pointLightCountLocation != -1) {
        glUniform1i (this->m_pointLightCountLocation, count);
        if (count > 0) {
            glUniform4fv (this->m_pointLightDataLocation, 2 * count, glm::value_ptr (data.front ()));
        }
    }

    if (this->m_legacyLightPositionLocation != -1) {
        // The older image shader has four slots and uses inverse-square attenuation.
        // Its fourth RGB value is packed into the alpha channels of the first three.
        std::array<glm::vec3, 4> positions;
        positions.fill (glm::vec3 (0.0f, 0.0f, 10000.0f));
        std::array<glm::vec4, 3> colors;
        colors.fill (glm::vec4 (0.0f));
        for (int i = 0; i < std::min (count, 4); ++i) {
            const auto& positionRadius = data[2 * i];
            const auto& colorIntensity = data[2 * i + 1];
            positions[i] = glm::vec3 (positionRadius);
            const auto color = glm::vec3 (colorIntensity) * colorIntensity.w * positionRadius.w * positionRadius.w;
            if (i < 3) {
                colors[i] = glm::vec4 (color, 0.0f);
            } else {
                colors[0].w = color.r;
                colors[1].w = color.g;
                colors[2].w = color.b;
            }
        }
        glUniform3fv (this->m_legacyLightPositionLocation, positions.size (), glm::value_ptr (positions.front ()));
        glUniform4fv (this->m_legacyLightColorLocation, colors.size (), glm::value_ptr (colors.front ()));
    }
}

bool CPass::getUniformBytes (const UniformEntry* value, const void*& data, size_t& bytes) {
    data = nullptr;
    bytes = 0;
    switch (value->type) {
	case Double:
	    data = value->value;
	    bytes = static_cast<size_t> (value->count) * sizeof (double);
	    break;
	case Float:
	    data = value->value;
	    bytes = static_cast<size_t> (value->count) * sizeof (float);
	    break;
	case Integer:
	    data = value->value;
	    bytes = static_cast<size_t> (value->count) * sizeof (int);
	    break;
	case Vector4:
	    data = value->value;
	    bytes = sizeof (glm::vec4);
	    break;
	case Vector3:
	    data = value->value;
	    bytes = sizeof (glm::vec3);
	    break;
	case Vector2:
	    data = value->value;
	    bytes = sizeof (glm::vec2);
	    break;
	case Matrix4:
	    data = value->value;
	    bytes = sizeof (glm::mat4);
	    break;
	case Matrix3:
	    data = value->value;
	    bytes = sizeof (glm::mat3);
	    break;
    }
    return data != nullptr && bytes != 0;
}

bool CPass::hasUniformStateChanged () const {
    for (const auto& value : this->m_uniforms | std::views::values) {
	if (value->id < 0) {
	    continue;
	}

	const void* data = nullptr;
	size_t bytes = 0;
	if (!getUniformBytes (value, data, bytes)) {
	    continue;
	}

	if (!value->hasUploadedValue || value->uploadedValue.size () != bytes
	    || std::memcmp (value->uploadedValue.data (), data, bytes) != 0) {
	    return true;
	}
    }
    return false;
}

void CPass::setupRenderUniforms () {
    this->uploadPointLights ();
    // add uniforms
    for (const auto& value : this->m_uniforms | std::views::values) {
	const void* data = nullptr;
	size_t bytes = 0;
	if (!getUniformBytes (value, data, bytes)) {
	    continue;
	}

	const bool sharedProgram = this->m_program != nullptr && this->m_program.use_count () > 1;

	if (!sharedProgram && value->hasUploadedValue && value->uploadedValue.size () == bytes
	    && std::memcmp (value->uploadedValue.data (), data, bytes) == 0) {
	    continue;
	}

	switch (value->type) {
	    case Double:
		glUniform1dv (value->id, value->count, static_cast<const double*> (data));
		break;
	    case Float:
		glUniform1fv (value->id, value->count, static_cast<const float*> (data));
		break;
	    case Integer:
		glUniform1iv (value->id, value->count, static_cast<const int*> (data));
		break;
	    // TODO: THESE MIGHT NEED SPECIAL TREATMENT? IDK ONLY SUPPORT 1 FOR NOW
	    case Vector4:
		glUniform4fv (value->id, 1, static_cast<const GLfloat*> (data));
		break;
	    case Vector3:
		glUniform3fv (value->id, 1, static_cast<const GLfloat*> (data));
		break;
	    case Vector2:
		glUniform2fv (value->id, 1, static_cast<const GLfloat*> (data));
		break;
	    case Matrix4:
		glUniformMatrix4fv (value->id, 1, GL_FALSE, static_cast<const GLfloat*> (data));
		break;
	    case Matrix3:
		glUniformMatrix3fv (value->id, 1, GL_FALSE, static_cast<const GLfloat*> (data));
		break;
	}

	value->uploadedValue.assign (static_cast<const uint8_t*> (data), static_cast<const uint8_t*> (data) + bytes);
	value->hasUploadedValue = true;
    }
}

void CPass::setupRenderAttributes () const {
    if (this->m_setupAttribsCallback) {
	this->m_setupAttribsCallback ();
	return;
    }

    for (const auto& cur : this->m_attribs) {
	glEnableVertexAttribArray (cur->id);
	glBindBuffer (GL_ARRAY_BUFFER, *cur->value);
	glVertexAttribPointer (cur->id, cur->elements, cur->type, GL_FALSE, 0, nullptr);

#if !NDEBUG
	glObjectLabel (
	    GL_BUFFER, *cur->value, -1,
	    ("Image " + std::to_string (this->m_renderable.getId ()) + " Pass " + this->m_pass.shader + " " + cur->name)
		.c_str ()
	);
#endif /* DEBUG */
    }
}

void CPass::renderGeometry () const {
    if (this->m_drawGeometryCallback) {
	this->m_drawGeometryCallback ();
	return;
    }

    // start actual rendering now
    glBindBuffer (GL_ARRAY_BUFFER, this->a_Position);
    glDrawArrays (GL_TRIANGLES, 0, 6);
}

void CPass::cleanupRenderSetup () {
    if (this->m_cleanupAttribsCallback) {
	this->m_cleanupAttribsCallback ();
    } else {
	// disable vertex attribs array
	for (const auto& cur : this->m_attribs) {
	    glDisableVertexAttribArray (cur->id);
	}
    }

    // unbind all the used textures
    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, 0);

    for (const auto& [index, head] : this->m_textures) {
	if (!head->bindOverride) {
	    continue;
	}
	glActiveTexture (GL_TEXTURE0 + index);
	glBindTexture (GL_TEXTURE_2D, 0);
    }
}

std::string CPass::wrapZeroTransparentRgbFragment (std::string fragment) {
    const size_t mainPos = fragment.find ("void main");
    if (mainPos == std::string::npos) {
	return fragment;
    }
    fragment.replace (mainPos, strlen ("void main"), "void lweLayerMain");
    fragment += "\nvoid main () {\n"
		"    lweLayerMain ();\n"
		"    out_FragColor.rgb *= step (0.0001, out_FragColor.a);\n"
		"}\n";
    return fragment;
}

void CPass::render (const std::vector<EffectBounds::Rect>* scissors) {
    // set the VAO for now
    glBindVertexArray (this->m_vao);

    const auto& debug = this->getContext ().getApp ().getContext ().settings.render.debug;
    if (debug.passLog) {
	sLog.out (
	    "Render pass object=", this->m_renderable.getId (), " shader=", this->m_pass.shader,
	    " target=", this->m_target.has_value () ? this->m_target.value ().get () : std::string ("<screen/local>"),
	    " drawTo=", this->m_drawTo ? this->m_drawTo->getName () : std::string ("<null>"),
	    " drawSize=", textureSizeLabel (this->m_drawTo), " inputSize=", textureSizeLabel (this->m_input)
	);
	for (const auto* uniformName : { "g_TintColor", "g_CompositeColor", "g_BlendAlpha", "g_CompositeAlpha" }) {
	    const auto uniform = this->m_uniforms.find (uniformName);
	    if (uniform == this->m_uniforms.end ()) {
		continue;
	    }

	    switch (uniform->second->type) {
		case Vector3:
		    {
			const auto* v = static_cast<const glm::vec3*> (uniform->second->value);
			sLog.out ("  uniform ", uniformName, "=", v->x, " ", v->y, " ", v->z);
			break;
		    }
		case Float:
		    {
			const auto* v = static_cast<const float*> (uniform->second->value);
			sLog.out ("  uniform ", uniformName, "=", *v);
			break;
		    }
		default:
		    break;
	    }
	}
    }

    if (this->m_drawTo == nullptr) {
	sLog.error ("Skipping render pass for object ", this->m_renderable.getId (), ": no destination FBO set");
	return;
    }

    if (this->m_input == nullptr) {
	sLog.error ("Skipping render pass for object ", this->m_renderable.getId (), ": no input texture set");
	return;
    }

    this->setupRenderFramebuffer ();
    this->setupRenderTexture ();
    this->setupRenderUniforms ();
    this->setupRenderReferenceUniforms ();
    this->setupRenderAttributes ();

	const bool timing = debug.passLog;
	if (timing) {
	    if (this->m_debugTimer == GL_NONE) {
		glGenQueries (1, &this->m_debugTimer);
	    }
	    glBeginQuery (GL_TIME_ELAPSED, this->m_debugTimer);
	}

    if (scissors != nullptr) {
	glEnable (GL_SCISSOR_TEST);
	for (const auto& rect : *scissors) {
	    if (rect.width <= 0 || rect.height <= 0) {
		continue;
	    }
	    glScissor (rect.x, rect.y, rect.width, rect.height);
	    this->renderGeometry ();
	}
	glDisable (GL_SCISSOR_TEST);
    } else {
	this->renderGeometry ();
    }

    if (timing) {
	glEndQuery (GL_TIME_ELAPSED);
	GLuint64 elapsed = 0;
	glGetQueryObjectui64v (this->m_debugTimer, GL_QUERY_RESULT, &elapsed);
	sLog.out ("  pass gpu time: ", static_cast<double> (elapsed) / 1.0e6, " ms");
    }

    this->cleanupRenderSetup ();
}

std::shared_ptr<const FBOProvider> CPass::getFBOProvider () const { return this->m_fboProvider; }

const CRenderable& CPass::getRenderable () const { return this->m_renderable; }

void CPass::setDestination (std::shared_ptr<const CFBO> drawTo) { this->m_drawTo = std::move (drawTo); }

void CPass::setInput (std::shared_ptr<const TextureProvider> input) { this->m_input = std::move (input); }

std::shared_ptr<const TextureProvider> CPass::getInput () const { return this->m_input; }

int CPass::getComboValue (const std::string& name) const {
    for (const ComboMap* combos : { &this->m_override.combos, &this->m_combos }) {
	if (const auto it = combos->find (name); it != combos->end ()) {
	    return it->second;
	}
    }

    if (this->m_shader != nullptr) {
	for (const auto* unit : { &this->m_shader->getFragment (), &this->m_shader->getVertex () }) {
	    if (const auto it = unit->getDiscoveredCombos ().find (name); it != unit->getDiscoveredCombos ().end ()) {
		return it->second;
	    }
	}
    }

    return 0;
}

bool CPass::getMaterialConstantFloat (const std::string& name, float& value) const {
    for (const auto* constants : { &this->m_override.constants, &this->m_pass.constants }) {
	const auto it = constants->find (name);
	if (it == constants->end () || !it->second || !it->second->value) {
	    continue;
	}
	try {
	    value = it->second->value->getFloat ();
	    return true;
	} catch (const std::exception&) {
	    return false;
	}
    }
    return false;
}

const EffectBounds::Rule* CPass::regionRule () const {
    const auto* rule = this->m_boundsRule;

    if (rule == nullptr || this->m_target.has_value () || this->m_previousInput != nullptr
	|| this->m_drawGeometryCallback != nullptr || this->getBlendingMode () != BlendingMode_Normal) {
	return nullptr;
    }

    if (this->getComboValue ("MASK") == 0
	|| (rule->zeroCombo != nullptr && this->getComboValue (rule->zeroCombo) != 0)) {
	return nullptr;
    }

    return rule;
}

std::shared_ptr<const TextureProvider> CPass::regionMask (const EffectBounds::Rule& rule) const {
    const auto slot = this->m_textures.find (rule.maskSlot);

    if (slot == this->m_textures.end ()) {
	return nullptr;
    }

    std::shared_ptr<const TextureProvider> mask;

    for (auto chain = slot->second; chain != nullptr; chain = chain->next) {
	if (chain->texture == nullptr) {
	    return nullptr;
	}

	if (chain->texture->isReady ()) {
	    mask = chain->texture;
	    break;
	}
    }

    if (mask == nullptr || mask->isAnimated () || dynamic_cast<const CTexture*> (mask.get ()) == nullptr
	|| !scannableFormat (mask->getFormat ())) {
	return nullptr;
    }

    return mask;
}

const EffectBounds::TileMap* CPass::scanMaskTexture (const TextureProvider& mask) {
    const GLuint id = mask.getTextureID (0);

    if (id == GL_NONE) {
	return nullptr;
    }

    if (this->m_maskScan.texture == id && this->m_maskScan.version == mask.getContentVersion ()) {
	return &this->m_maskScan.tiles;
    }

    if (!GLEW_VERSION_4_5 && !GLEW_ARB_direct_state_access) {
	return nullptr;
    }

    GLint width = 0;
    GLint height = 0;
    glGetTextureLevelParameteriv (id, 0, GL_TEXTURE_WIDTH, &width);
    glGetTextureLevelParameteriv (id, 0, GL_TEXTURE_HEIGHT, &height);

    if (width <= 0 || height <= 0) {
	return nullptr;
    }

    std::vector<uint8_t> red (static_cast<size_t> (width) * static_cast<size_t> (height));
    GLint packAlignment = 4;
    glGetIntegerv (GL_PACK_ALIGNMENT, &packAlignment);
    glPixelStorei (GL_PACK_ALIGNMENT, 1);
    glGetTextureImage (id, 0, GL_RED, GL_UNSIGNED_BYTE, static_cast<GLsizei> (red.size ()), red.data ());
    glPixelStorei (GL_PACK_ALIGNMENT, packAlignment);

    this->m_maskScan
	= { .texture = id, .version = mask.getContentVersion (), .tiles = EffectBounds::scanMask (red, width, height) };

    return &this->m_maskScan.tiles;
}

const std::vector<EffectBounds::Rect>* CPass::effectRegions (const glm::ivec2& target) {
    const auto* rule = this->regionRule ();

    if (rule == nullptr) {
	return nullptr;
    }

    const auto mask = this->regionMask (*rule);

    if (mask == nullptr) {
	return nullptr;
    }

    float amplitude = 0.0f;

    if (rule->reach == EffectBounds::Reach::ShakeAmplitude) {
	if (!this->getMaterialConstantFloat ("strength", amplitude)) {
	    return nullptr;
	}
    }

    const auto* tiles = this->scanMaskTexture (*mask);

    if (tiles == nullptr) {
	return nullptr;
    }

    const glm::vec2 maskSize { static_cast<float> (mask->getRealWidth ()),
			       static_cast<float> (mask->getRealHeight ()) };
    const float reach = EffectBounds::reachOf (rule->reach, amplitude);
    const GLuint maskId = mask->getTextureID (0);

    if (!this->m_regionCache.has_value () || this->m_regionCache->mask != maskId
	|| this->m_regionCache->maskVersion != mask->getContentVersion ()
	|| this->m_regionCache->maskSize != maskSize || std::abs (this->m_regionCache->reach - reach) > 1e-9f
	|| this->m_regionCache->target != target) {
	this->m_regionCache = RegionCache {
	    .mask = maskId,
	    .maskVersion = mask->getContentVersion (),
	    .maskSize = maskSize,
	    .reach = reach,
	    .target = target,
	    .rects = EffectBounds::regionsFor (*tiles, maskSize, reach, target),
	};
    }

    return &this->m_regionCache->rects;
}

void CPass::setPreviousInput (std::shared_ptr<const TextureProvider> input) {
    this->m_previousInput = std::move (input);
}

void CPass::setModelViewProjectionMatrix (const glm::mat4* projection) {
    this->m_modelViewProjectionMatrix = projection;
}

void CPass::setModelViewProjectionMatrixInverse (const glm::mat4* projection) {
    this->m_modelViewProjectionMatrixInverse = projection;
}

void CPass::setModelMatrix (const glm::mat4* model) { this->m_modelMatrix = model; }

void CPass::setViewProjectionMatrix (const glm::mat4* viewProjection) { this->m_viewProjectionMatrix = viewProjection; }

void CPass::setBlendingMode (BlendingMode blendingmode) { this->m_blendingmode = blendingmode; }

BlendingMode CPass::getBlendingMode () const { return this->m_blendingmode; }

void CPass::setTexCoord (GLuint texcoord) { this->a_TexCoord = texcoord; }

void CPass::setPosition (GLuint position) { this->a_Position = position; }

const MaterialPass& CPass::getPass () const { return this->m_pass; }
const ImageEffectPassOverride& CPass::getOverride () const { return this->m_override; }
bool CPass::hasBinds () const { return !this->m_binds.empty (); }
const TextureMap& CPass::getBinds () const { return this->m_binds; }
bool CPass::hasGeometryCallback () const { return this->m_setupAttribsCallback != nullptr || this->m_drawGeometryCallback != nullptr; }
bool CPass::hasPreviousInput () const { return this->m_previousInput != nullptr; }

std::optional<std::reference_wrapper<std::string>> CPass::getTarget () const { return this->m_target; }

const CFBO* CPass::getDestination () const { return this->m_drawTo.get (); }

Render::Shaders::Shader* CPass::getShader () const { return this->m_shader; }

GLuint CPass::getProgramID () const { return this->m_programID; }

GLuint CPass::getPosition () const { return this->a_Position; }

void CPass::setGeometryCallback (
    GeometryCallback setupAttribs, GeometryCallback drawGeometry, GeometryCallback cleanupAttribs
) {
    this->m_setupAttribsCallback = std::move (setupAttribs);
    this->m_drawGeometryCallback = std::move (drawGeometry);
    this->m_cleanupAttribsCallback = std::move (cleanupAttribs);
}

GLuint CPass::compileShader (const char* shader, GLuint type) {
    // reserve shaders in OpenGL
    const GLuint shaderID = glCreateShader (type);

    glShaderSource (shaderID, 1, &shader, nullptr);
    glCompileShader (shaderID);

    GLint result = GL_FALSE;
    int infoLogLength = 0;

    // ensure the vertex shader was correctly compiled
    glGetShaderiv (shaderID, GL_COMPILE_STATUS, &result);
    glGetShaderiv (shaderID, GL_INFO_LOG_LENGTH, &infoLogLength);

    if (infoLogLength > 0) {
	const auto logBuffer = new char[infoLogLength + 1];
	// ensure logBuffer ends with a \0
	memset (logBuffer, 0, infoLogLength + 1);
	// get information about the error
	glGetShaderInfoLog (shaderID, infoLogLength, nullptr, logBuffer);
	// throw an exception about the issue
	std::stringstream buffer;
	buffer << logBuffer << std::endl << "Compiled source code:" << std::endl << shader;
	// free the buffer
	delete[] logBuffer;

	if (result == GL_FALSE) {
	    // shader compilation failed completely, throw an exception
	    sLog.exception (buffer.str ());
	} else {
	    // some warning was emitted, log the error and keep chuging along
	    sLog.error (buffer.str ());
	}
    }

    return shaderID;
}

CPass::SharedProgram::~SharedProgram () {
    if (this->id != GL_NONE) {
	glDeleteProgram (this->id);
    }
}

std::shared_ptr<CPass::SharedProgram>
CPass::acquireProgram (const std::string& vertex, const std::string& fragment, const std::string& shaderName) {
    struct Key {
	uint64_t vertexHash;
	uint64_t fragmentHash;
	size_t vertexSize;
	size_t fragmentSize;

	bool operator== (const Key& other) const = default;
    };
    struct KeyHash {
	size_t operator() (const Key& key) const noexcept {
	    uint64_t value = key.vertexHash;
	    value ^= key.fragmentHash + 0x9e3779b97f4a7c15ull + (value << 6) + (value >> 2);
	    value ^= static_cast<uint64_t> (key.vertexSize) * 0xbf58476d1ce4e5b9ull;
	    value ^= static_cast<uint64_t> (key.fragmentSize);
	    return static_cast<size_t> (value ^ (value >> 32));
	}
    };

    static std::unordered_map<Key, std::weak_ptr<SharedProgram>, KeyHash> cache;

    const Key key { fnv1a (vertex), fnv1a (fragment), vertex.size (), fragment.size () };

    if (const auto it = cache.find (key); it != cache.end ()) {
	if (const auto existing = it->second.lock ()) {
	    return existing;
	}
    }

    const GLuint vertexShaderID = compileShader (vertex.c_str (), GL_VERTEX_SHADER);
    const GLuint fragmentShaderID = compileShader (fragment.c_str (), GL_FRAGMENT_SHADER);
    const GLuint programID = glCreateProgram ();

    glAttachShader (programID, vertexShaderID);
    glAttachShader (programID, fragmentShaderID);
    glLinkProgram (programID);

    GLint result = GL_FALSE;
    int infoLogLength = 0;
    glGetProgramiv (programID, GL_LINK_STATUS, &result);
    glGetProgramiv (programID, GL_INFO_LOG_LENGTH, &infoLogLength);

    if (infoLogLength > 0) {
	const auto logBuffer = new char[infoLogLength + 1];
	memset (logBuffer, 0, infoLogLength + 1);
	glGetProgramInfoLog (programID, infoLogLength, nullptr, logBuffer);
	const std::string message = logBuffer;
	delete[] logBuffer;
	if (result == GL_FALSE) {
	    sLog.exception (message);
	}
	sLog.error (message);
    }

#if !NDEBUG
    glObjectLabel (GL_PROGRAM, programID, -1, shaderName.c_str ());
    glObjectLabel (GL_SHADER, vertexShaderID, -1, (shaderName + ".vert").c_str ());
    glObjectLabel (GL_SHADER, fragmentShaderID, -1, (shaderName + ".frag").c_str ());
#endif /* DEBUG */

    glDetachShader (programID, vertexShaderID);
    glDetachShader (programID, fragmentShaderID);
    glDeleteShader (vertexShaderID);
    glDeleteShader (fragmentShaderID);

    auto program = std::make_shared<SharedProgram> ();
    program->id = programID;
    cache.insert_or_assign (key, program);

    if (cache.size () > 256) {
	for (auto it = cache.begin (); it != cache.end ();) {
	    if (it->second.expired ()) {
		it = cache.erase (it);
	    } else {
		++it;
	    }
	}
    }

    return program;
}

void CPass::setupShaders () {
    // ensure the constants are defined
    const auto texture0 = this->m_renderable.getTexture ();

    // copy the combos from the pass
    this->m_combos.insert (this->m_pass.combos.begin (), this->m_pass.combos.end ());

    // TODO: THE VALUES ARE THE SAME AS THE ENUMERATION, SO MAYBE IT HAS TO BE SPECIFIED FOR THE TEXTURE 0 OF ALL
    // ELEMENTS?
    if (texture0 != nullptr) {
	if (texture0->getFormat () == TextureFormat_RG88) {
	    this->m_combos.insert_or_assign ("TEX0FORMAT", 8);
	} else if (texture0->getFormat () == TextureFormat_R8) {
	    this->m_combos.insert_or_assign ("TEX0FORMAT", 9);
	}
    }

    // TODO: REVIEW THE SHADER TEXTURES HERE, THE ONES PASSED ON TO THE SHADER SHOULD NOT BE IN THE LIST
    // TODO: USED TO BUILD THE TEXTURES LATER
    // use the combos copied from the pass so it includes the texture format
    const std::string& shaderName
	= this->m_override.shaderOverride.has_value () ? this->m_override.shaderOverride.value () : this->m_pass.shader;

    TextureMap passTextures = this->m_pass.textures;
    for (const auto& [index, texture] : this->m_pass.usertextures) {
	passTextures.insert_or_assign (index, texture);
    }

    this->m_shader = new Render::Shaders::Shader (
	this->m_renderable.getAssetLocator (), shaderName, this->m_combos, this->m_override.combos, passTextures,
	this->m_override.textures, this->m_override.constants
    );

    if (this->getContext ().getApp ().getContext ().settings.general.effectBounds) {
	this->m_boundsRule = EffectBounds::findRule (
	    this->m_shader->getVertex ().getFileDigest (), this->m_shader->getFragment ().getFileDigest ()
	);
    }

    auto [vertex, fragment]
	= Shaders::GLSLContext::get ().toGlsl (this->m_shader->vertex (), this->m_shader->fragment ());
    if (this->m_zeroTransparentRgb) {
	fragment = wrapZeroTransparentRgbFragment (std::move (fragment));
    }

    this->m_program = acquireProgram (vertex, fragment, shaderName);
    this->m_programID = this->m_program->id;

    // first setup the default values, these will be overwritten by future values
    this->setupShaderVariables ();
    // setup uniforms
    this->setupUniforms ();
    // setup attributes too
    this->setupAttributes ();
    // get information from the program, like uniforms, etc
    // support three textures for now
    this->g_Texture0Rotation = glGetUniformLocation (this->m_programID, "g_Texture0Rotation");
    this->g_Texture0Translation = glGetUniformLocation (this->m_programID, "g_Texture0Translation");
}

void CPass::setupAttributes () {
    this->addAttribute ("a_TexCoord", GL_FLOAT, 2, &this->a_TexCoord);
    this->addAttribute ("a_Position", GL_FLOAT, 3, &this->a_Position);
}

void CPass::setupTextureUniforms () {
    // first set default textures extracted from the shader
    // vertex shader doesn't seem to have texture info
    // but for now just set first vertex's textures
    // and then try with fragment's and override any existing
    for (const auto& [index, textureName] : this->m_shader->getVertex ().getTextures ()) {
	try {
	    auto texture = textureName.find ("_rt_") == 0 || textureName.find ("_alias_") == 0
		? this->resolveFBO (textureName)
		: this->getContext ().resolveTexture (textureName);

	    // create chain entry
	    this->m_textures[index] = std::make_shared<TextureChainEntry> (TextureChainEntry {
		.texture = texture,
		.next = nullptr,
	    });
	} catch (std::runtime_error& ex) {
	    sLog.error ("Cannot resolve texture ", textureName, " for fragment shader ", ex.what ());
	}
    }

    for (const auto& [index, textureName] : this->m_shader->getFragment ().getTextures ()) {
	try {
	    auto texture = textureName.find ("_rt_") == 0 || textureName.find ("_alias_") == 0
		? this->resolveFBO (textureName)
		: this->getContext ().resolveTexture (textureName);

	    const auto it = this->m_textures.find (index);
	    const auto chain = std::make_shared<TextureChainEntry> (TextureChainEntry {
		.texture = texture,
		.next = it != this->m_textures.end () ? it->second : nullptr,
	    });

	    this->m_textures[index] = chain;
	} catch (std::runtime_error& ex) {
	    sLog.error ("Cannot resolve texture ", textureName, " for fragment shader ", ex.what ());
	}
    }

    for (const auto& [index, textureName] : this->m_pass.textures) {
	try {
	    auto texture = textureName.find ("_rt_") == 0 || textureName.find ("_alias_") == 0
		? this->resolveFBO (textureName)
		: this->getContext ().resolveTexture (textureName);

	    const auto it = this->m_textures.find (index);
	    const auto chain = std::make_shared<TextureChainEntry> (TextureChainEntry {
		.texture = texture,
		.next = it != this->m_textures.end () ? it->second : nullptr,
	    });

	    this->m_textures[index] = chain;
	} catch (std::runtime_error& ex) {
	    sLog.error ("Cannot resolve texture ", textureName, " for pass ", ex.what ());
	}
    }

    for (const auto& [index, textureName] : this->m_pass.usertextures) {
	try {
	    auto texture = textureName.find ("_rt_") == 0 || textureName.find ("_alias_") == 0
		? this->resolveFBO (textureName)
		: this->getContext ().resolveTexture (textureName);

	    const auto it = this->m_textures.find (index);
	    const auto chain = std::make_shared<TextureChainEntry> (TextureChainEntry {
		.texture = texture,
		.next = it != this->m_textures.end () ? it->second : nullptr,
	    });

	    this->m_textures[index] = chain;
	} catch (std::runtime_error& ex) {
	    sLog.error ("Cannot resolve user texture ", textureName, " for pass ", ex.what ());
	}
    }

    // override any texture
    for (const auto& [index, textureName] : this->m_override.textures) {
	try {
	    auto texture = textureName.find ("_rt_") == 0 || textureName.find ("_alias_") == 0
		? this->resolveFBO (textureName)
		: this->getContext ().resolveTexture (textureName);

	    const auto it = this->m_textures.find (index);
	    const auto chain = std::make_shared<TextureChainEntry> (TextureChainEntry {
		.texture = texture,
		.next = it != this->m_textures.end () ? it->second : nullptr,
	    });

	    this->m_textures[index] = chain;
	} catch (std::runtime_error& ex) {
	    sLog.error ("Cannot resolve texture ", textureName, " for override ", ex.what ());
	}
    }

    for (const auto& [index, textureName] : this->m_override.usertextures) {
	try {
	    auto texture = textureName.find ("_rt_") == 0 || textureName.find ("_alias_") == 0
		? this->resolveFBO (textureName)
		: this->getContext ().resolveTexture (textureName);

	    const auto it = this->m_textures.find (index);
	    const auto chain = std::make_shared<TextureChainEntry> (TextureChainEntry {
		.texture = texture,
		.next = it != this->m_textures.end () ? it->second : nullptr,
	    });

	    this->m_textures[index] = chain;
	} catch (std::runtime_error& ex) {
	    sLog.error ("Cannot resolve user texture ", textureName, " for override ", ex.what ());
	}
    }

    // binds are set last as they're the most important to be set
    for (const auto& [index, bind] : this->m_binds) {
	const auto texture = bind == "previous" ? nullptr : this->resolveFBO (bind);
	const auto it = this->m_textures.find (index);
	const auto chain = std::make_shared<TextureChainEntry> (TextureChainEntry {
	    .texture = texture,
	    .next = it != this->m_textures.end () ? it->second : nullptr,
	});

	this->m_textures[index] = chain;
    }

    // resolve the main texture
    std::shared_ptr<const TextureProvider> texture = this->resolveTexture (this->m_renderable.getTexture (), 0);
    // register all the texture uniforms with correct values
    int maxTextureUnit = 7;
    for (const auto& [textureIndex, _] : this->m_textures) {
	maxTextureUnit = std::max (maxTextureUnit, textureIndex);
    }
    for (int textureIndex = 0; textureIndex <= maxTextureUnit; textureIndex++) {
	this->addUniform ("g_Texture" + std::to_string (textureIndex), textureIndex);
    }
    this->addUniform ("g_TextureReductionScale", 1.0f);
    this->m_texture0Resolution = *texture->getResolution ();
    this->addUniform ("g_Texture0Resolution", &this->m_texture0Resolution);

    for (const auto& [textureIndex, expectedTexture] : this->m_textures) {
	// Unit zero was resolved with its animation frame. Keep metadata for optimized-out samplers.
	const auto sampler = "g_Texture" + std::to_string (textureIndex);
	expectedTexture->bindOverride = needsTextureOverride (textureIndex, this->m_uniforms.contains (sampler));

	texture = this->resolveTexture (expectedTexture->texture, textureIndex, texture);
	this->addUniform (sampler + "Resolution", texture->getResolution ());
    }

    this->addUniform ("g_Texture0Resolution", &this->m_texture0Resolution);
}

void CPass::setupUniforms () {
    this->setupTextureUniforms ();

    const auto& renderable = this->m_renderable;
    const auto& scene = this->m_renderable.getScene ();
    const auto& sceneData = this->m_renderable.getScene ().getScene ();
    const auto& recorder = this->m_renderable.getScene ().getAudioContext ().getRecorder ();

    this->m_pointLightCountLocation = glGetUniformLocation (this->m_programID, "g_LwePointLightCount");
    this->m_pointLightDataLocation = glGetUniformLocation (this->m_programID, "g_LwePointLightData[0]");
    this->m_legacyLightPositionLocation = glGetUniformLocation (this->m_programID, "g_LightsPosition[0]");
    this->m_legacyLightColorLocation = glGetUniformLocation (this->m_programID, "g_LightsColorPremultiplied[0]");
    if (this->m_pointLightCountLocation != -1 || this->m_legacyLightPositionLocation != -1) {
        for (const auto& object : sceneData.objects) {
            if (object->is<PointLight> ()) {
                this->m_pointLights.push_back (object->as<PointLight> ());
            }
        }
    }

    // lighting variables
    this->addUniform ("g_LightAmbientColor", sceneData.colors.ambient->value->getVec3 ());
    this->addUniform ("g_LightSkylightColor", sceneData.colors.skylight->value->getVec3 ());
    // register variables like brightness and alpha with some default value
    this->addUniform ("g_Brightness", renderable.getBrightness ());
    // An effect can bind its own opacity to g_UserAlpha through a material parameter.
    const auto hasUserAlphaConstant = [this] (const auto& constants) {
        return std::ranges::any_of (constants, [this] (const auto& constant) {
            const auto [vertex, fragment] = this->m_shader->findParameter (constant.first);
            const auto* parameter = vertex != nullptr ? vertex : fragment;
            return parameter != nullptr && parameter->getName () == "g_UserAlpha";
        });
    };
    if (!hasUserAlphaConstant (this->m_override.constants) && !hasUserAlphaConstant (this->m_pass.constants)) {
        this->addUniform ("g_UserAlpha", renderable.getUserAlpha ());
    }
    this->addUniform ("g_Alpha", &renderable.getAlpha ());
    this->addUniform ("g_Color", &renderable.getColor ());
    this->addUniform ("g_Color4", &renderable.getColor4 ());
    if (!this->m_uniforms.contains ("g_CompositeColor")) {
	this->addUniform ("g_CompositeColor", renderable.getCompositeColor ());
    }
    // add some external variables
    this->addUniform ("g_Time", &g_Time);
    this->addUniform ("g_Daytime", &g_Daytime);
    // add model-view-projection matrix
    this->addUniform ("g_ModelViewProjectionMatrixInverse", &this->m_modelViewProjectionMatrixInverse);
    this->addUniform ("g_ModelViewProjectionMatrix", &this->m_modelViewProjectionMatrix);
    this->addUniform ("g_EffectModelViewProjectionMatrix", &this->m_modelViewProjectionMatrix);
    if (this->usesPointLights () && renderable.is<CImage> ()) {
        this->addUniform ("g_ModelMatrix", &this->m_imageLightModel);
        this->addUniform ("g_ViewProjectionMatrix", &this->m_imageLightViewProjection);
        this->addUniform ("g_NormalModelMatrix", &this->m_imageLightNormal);
        this->addUniform ("g_AltModelMatrix", &this->m_imageLightModel);
        this->addUniform ("g_AltViewProjectionMatrix", &this->m_imageLightViewProjection);
        this->addUniform ("g_AltNormalModelMatrix", &this->m_imageLightNormal);
        this->addUniform ("g_EyePosition", &this->m_imageLightEye);
    } else {
        this->addUniform ("g_ModelMatrix", &this->m_modelMatrix);
        this->addUniform ("g_NormalModelMatrix", glm::identity<glm::mat3> ());
        this->addUniform ("g_ViewProjectionMatrix", &this->m_viewProjectionMatrix);
    }
    this->addUniform ("g_EffectModelMatrix", &this->m_modelMatrix);
    this->addUniform ("g_PointerPosition", scene.getMousePosition ());
    this->addUniform ("g_PointerPositionLast", scene.getMousePositionLast ());
    this->addUniform ("g_EffectTextureProjectionMatrix", glm::mat4 (1.0));
    this->addUniform ("g_EffectTextureProjectionMatrixInverse", glm::mat4 (1.0));
    const auto sceneFBO = scene.getFBO ();
    const float targetWidth = static_cast<float> (sceneFBO->getRealWidth ());
    const float targetHeight = static_cast<float> (sceneFBO->getRealHeight ());
    this->addUniform ("g_TexelSize", glm::vec2 (1.0f / targetWidth, 1.0f / targetHeight));
    this->addUniform ("g_TexelSizeHalf", glm::vec2 (0.5f / targetWidth, 0.5f / targetHeight));
    this->addUniform ("g_AudioSpectrum16Left", recorder.audio16[0], 16);
    this->addUniform ("g_AudioSpectrum16Right", recorder.audio16[1], 16);
    this->addUniform ("g_AudioSpectrum32Left", recorder.audio32[0], 32);
    this->addUniform ("g_AudioSpectrum32Right", recorder.audio32[1], 32);
    this->addUniform ("g_AudioSpectrum64Left", recorder.audio64[0], 64);
    this->addUniform ("g_AudioSpectrum64Right", recorder.audio64[1], 64);
}

void CPass::addAttribute (const std::string& name, GLint type, GLint elements, const GLuint* value) {
    const GLint id = glGetAttribLocation (this->m_programID, name.c_str ());

    if (id == -1) {
	return;
    }

    this->m_attribs.emplace_back (new AttribEntry (id, name, type, elements, value));
}

template <typename T> void CPass::addUniform (const std::string& name, UniformType type, T value) {
    GLint id = glGetUniformLocation (this->m_programID, name.c_str ());

    // parameter not found, can be ignored
    if (id == -1) {
	return;
    }

    // free the uniform that's already registered if it's there already
    const auto it = this->m_uniforms.find (name);

    if (it != this->m_uniforms.end ()) {
	delete it->second;
    }

    // build a copy of the value and allocate it somewhere
    T* newValue = new T (value);

    // uniform found, add it to the list
    this->m_uniforms.insert_or_assign (
	name, new UniformEntry (id, name, type, newValue, 1, [newValue] () { delete newValue; })
    );
}

template <typename T> void CPass::addUniform (const std::string& name, UniformType type, T* value, int count) {
    // this version is used to reference to system variables so things like g_Time works fine
    GLint id = glGetUniformLocation (this->m_programID, name.c_str ());

    // parameter not found, can be ignored
    if (id == -1) {
	return;
    }

    // free the uniform that's already registered if it's there already

    if (const auto it = this->m_uniforms.find (name); it != this->m_uniforms.end ()) {
	delete it->second;
    }

    // uniform found, add it to the list
    this->m_uniforms.insert_or_assign (name, new UniformEntry (id, name, type, value, count));
}

template <typename T> void CPass::addUniform (const std::string& name, UniformType type, T** value) {
    // this version is used to reference to system variables so things like g_Time works fine
    const GLint id = glGetUniformLocation (this->m_programID, name.c_str ());

    // parameter not found, can be ignored
    if (id == -1) {
	return;
    }

    // free the uniform that's already registered if it's there already

    if (const auto it = this->m_uniforms.find (name); it != this->m_uniforms.end ()) {
	delete it->second;
    }

    // uniform found, add it to the list
    this->m_referenceUniforms.insert_or_assign (
	name, new ReferenceUniformEntry (id, name, type, reinterpret_cast<const void**> (value))
    );
}

void CPass::setupShaderVariables () {
    for (const auto& cur : this->m_shader->getVertex ().getParameters ()) {
	if (!this->m_uniforms.contains (cur->getName ())) {
	    this->addUniform (cur);
	}
    }

    for (const auto& cur : this->m_shader->getFragment ().getParameters ()) {
	if (!this->m_uniforms.contains (cur->getName ())) {
	    this->addUniform (cur);
	}
    }

    // apply material pass constants (e.g. constantshadervalues from the material JSON)
    for (const auto& [name, value] : this->m_pass.constants) {
	const auto [vertex, fragment] = this->m_shader->findParameter (name);

	if (vertex == nullptr && fragment == nullptr) {
	    continue;
	}

	ShaderVariable* var = vertex == nullptr ? fragment : vertex;
	this->addUniform (var, value->value.get ());
    }

    // apply override constants (highest priority, overrides both defaults and pass constants)
    for (const auto& [name, value] : this->m_override.constants) {
	const auto [vertex, fragment] = this->m_shader->findParameter (name);

	if (vertex == nullptr && fragment == nullptr) {
	    continue;
	}

	ShaderVariable* var = vertex == nullptr ? fragment : vertex;
	this->addUniform (var, value->value.get ());
    }
}

// define some basic methods for the template
void CPass::addUniform (ShaderVariable* value) {
    // no need to re-implement this, call the version that takes a CDynamicValue as second parameter
    // and that handles casting and everything
    this->addUniform (value, value);
}

void CPass::addUniform (const ShaderVariable* value, const DynamicValue* setting) {
    if (value->is<ShaderVariableFloat> ()) {
	this->addUniform (value->getName (), &setting->getFloat ());
    } else if (value->is<ShaderVariableInteger> ()) {
	this->addUniform (value->getName (), &setting->getInt ());
    } else if (value->is<ShaderVariableVector2> ()) {
	this->addUniform (value->getName (), &setting->getVec2 ());
    } else if (value->is<ShaderVariableVector3> ()) {
	this->addUniform (value->getName (), &setting->getVec3 ());
    } else if (value->is<ShaderVariableVector4> ()) {
	this->addUniform (value->getName (), &setting->getVec4 ());
    } else {
	sLog.error ("Cannot convert setting dynamic value  to ", value->getName (), ". Using default value");
    }
}

void CPass::addUniform (const std::string& name, int value) { this->addUniform (name, UniformType::Integer, value); }

void CPass::addUniform (const std::string& name, const int* value, int count) {
    this->addUniform (name, UniformType::Integer, value, count);
}

void CPass::addUniform (const std::string& name, const int** value) {
    this->addUniform (name, UniformType::Integer, value);
}

void CPass::addUniform (const std::string& name, double value) { this->addUniform (name, UniformType::Double, value); }

void CPass::addUniform (const std::string& name, const double* value, int count) {
    this->addUniform (name, UniformType::Double, value, count);
}

void CPass::addUniform (const std::string& name, const double** value) {
    this->addUniform (name, UniformType::Double, value);
}

void CPass::addUniform (const std::string& name, float value) { this->addUniform (name, UniformType::Float, value); }

void CPass::addUniform (const std::string& name, const float* value, int count) {
    this->addUniform (name, UniformType::Float, value, count);
}

void CPass::addUniform (const std::string& name, const float** value) {
    this->addUniform (name, UniformType::Float, value);
}

void CPass::addUniform (const std::string& name, glm::vec2 value) {
    this->addUniform (name, UniformType::Vector2, value);
}

void CPass::addUniform (const std::string& name, const glm::vec2* value) {
    this->addUniform (name, UniformType::Vector2, value, 1);
}

void CPass::addUniform (const std::string& name, const glm::vec2** value) {
    this->addUniform (name, UniformType::Vector2, value, 1);
}

void CPass::addUniform (const std::string& name, glm::vec3 value) {
    this->addUniform (name, UniformType::Vector3, value);
}

void CPass::addUniform (const std::string& name, const glm::vec3* value) {
    this->addUniform (name, UniformType::Vector3, value, 1);
}

void CPass::addUniform (const std::string& name, const glm::vec3** value) {
    this->addUniform (name, UniformType::Vector3, value);
}

void CPass::addUniform (const std::string& name, const glm::vec4 value) {
    this->addUniform (name, UniformType::Vector4, value);
}

void CPass::addUniform (const std::string& name, const glm::vec4* value) {
    this->addUniform (name, UniformType::Vector4, value, 1);
}

void CPass::addUniform (const std::string& name, const glm::vec4** value) {
    this->addUniform (name, UniformType::Vector4, value);
}

void CPass::addUniform (const std::string& name, const glm::mat3& value) {
    this->addUniform (name, UniformType::Matrix3, value);
}

void CPass::addUniform (const std::string& name, const glm::mat3* value) {
    this->addUniform (name, UniformType::Matrix3, value, 1);
}

void CPass::addUniform (const std::string& name, const glm::mat3** value) {
    this->addUniform (name, UniformType::Matrix3, value);
}

void CPass::addUniform (const std::string& name, const glm::mat4 value) {
    this->addUniform (name, UniformType::Matrix4, value);
}

void CPass::addUniform (const std::string& name, const glm::mat4* value) {
    this->addUniform (name, UniformType::Matrix4, value, 1);
}

void CPass::addUniform (const std::string& name, const glm::mat4** value) {
    this->addUniform (name, UniformType::Matrix4, value);
}
