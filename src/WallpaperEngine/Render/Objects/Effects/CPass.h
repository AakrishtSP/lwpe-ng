#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <glm/gtc/type_ptr.hpp>
#include <utility>
#include <vector>

#include "../../TextureProvider.h"
#include "EffectBounds.h"
#include "WallpaperEngine/Data/Model/Material.h"
#include "WallpaperEngine/Render/CFBO.h"
#include "WallpaperEngine/Render/FBOProvider.h"
#include "WallpaperEngine/Render/Helpers/ContextAware.h"
#include "WallpaperEngine/Render/Shaders/Shader.h"
#include "WallpaperEngine/Render/Shaders/Variables/ShaderVariable.h"

namespace WallpaperEngine::Data::Model {
class PointLight;
}

namespace WallpaperEngine::Render::Objects {
class CRenderable;
}

namespace WallpaperEngine::Render::Objects::Effects {
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Render::Shaders::Variables;
using namespace WallpaperEngine::Data::Model;

class CPass final : public Helpers::ContextAware {
public:
    CPass (
	CRenderable& renderable, std::shared_ptr<const FBOProvider> fboProvider, const MaterialPass& pass,
	std::optional<std::reference_wrapper<const ImageEffectPassOverride>> override,
	std::optional<std::reference_wrapper<const TextureMap>> binds,
	std::optional<std::reference_wrapper<std::string>> target, bool zeroTransparentRgb = false
    );
    ~CPass ();

    static bool needsTextureOverride (int unit, bool activeSampler) { return unit > 0 && activeSampler; }

    static std::string wrapZeroTransparentRgbFragment (std::string fragment);

    void render (const std::vector<EffectBounds::Rect>* scissors = nullptr);

    /** Regions where this pass can change the picture when --effect-bounds applies, or nullptr for full draw. */
    [[nodiscard]] const std::vector<EffectBounds::Rect>* effectRegions (const glm::ivec2& target);

    void setDestination (std::shared_ptr<const CFBO> drawTo);
    void setInput (std::shared_ptr<const TextureProvider> input);
    void setPreviousInput (std::shared_ptr<const TextureProvider> input);
    [[nodiscard]] std::shared_ptr<const TextureProvider> getInput () const;
    void setTexCoord (GLuint texcoord);
    void setPosition (GLuint position);
    void setModelViewProjectionMatrix (const glm::mat4* projection);
    void setModelViewProjectionMatrixInverse (const glm::mat4* projection);
    void setModelMatrix (const glm::mat4* model);
    [[nodiscard]] bool usesPointLights () const;
    [[nodiscard]] bool hasUniformStateChanged () const;
    void setImageLightTransform (const glm::mat4& model);
    void setViewProjectionMatrix (const glm::mat4* viewProjection);
    void setBlendingMode (BlendingMode blendingmode);
    [[nodiscard]] BlendingMode getBlendingMode () const;
    [[nodiscard]] std::shared_ptr<const CFBO> resolveFBO (const std::string& name) const;
    [[nodiscard]] bool isFeedbackTarget (const TextureProvider* texture) const;

    [[nodiscard]] std::shared_ptr<const FBOProvider> getFBOProvider () const;
    [[nodiscard]] const CRenderable& getRenderable () const;
    [[nodiscard]] const MaterialPass& getPass () const;
    [[nodiscard]] const ImageEffectPassOverride& getOverride () const;
    [[nodiscard]] int getComboValue (const std::string& name) const;
    [[nodiscard]] std::optional<std::reference_wrapper<std::string>> getTarget () const;
    [[nodiscard]] bool hasBinds () const;
    [[nodiscard]] const TextureMap& getBinds () const;
    [[nodiscard]] bool hasGeometryCallback () const;
    [[nodiscard]] bool hasPreviousInput () const;
    [[nodiscard]] const CFBO* getDestination () const;
    [[nodiscard]] Render::Shaders::Shader* getShader () const;
    [[nodiscard]] GLuint getProgramID () const;
    [[nodiscard]] GLuint getPosition () const;

    // Custom geometry rendering support (for particles, etc.)
    using GeometryCallback = std::function<void ()>;
    void
    setGeometryCallback (GeometryCallback setupAttribs, GeometryCallback drawGeometry, GeometryCallback cleanupAttribs);

    // Public uniform setters for external callers (pointer-based, updated per-frame)
    void addUniform (const std::string& name, const float* value, int count = 1);
    void addUniform (const std::string& name, const glm::vec2* value);
    void addUniform (const std::string& name, const glm::vec3* value);
    void addUniform (const std::string& name, const glm::vec4* value);
    void addUniform (const std::string& name, const glm::mat4* value);

private:
    class UniformEntry;
    static bool getUniformBytes (const UniformEntry* value, const void*& data, size_t& bytes);

    struct TextureChainEntry {
	std::shared_ptr<const TextureProvider> texture;
	std::shared_ptr<TextureChainEntry> next;
	bool bindOverride = false;
    };

    enum UniformType {
	Float = 0,
	Matrix3 = 1,
	Matrix4 = 2,
	Integer = 3,
	Vector2 = 4,
	Vector3 = 5,
	Vector4 = 6,
	Double = 7
    };

    class UniformEntry {
    public:
	UniformEntry (
	    const GLint id, std::string name, UniformType type, const void* value, int count,
	    std::function<void ()> cleanup = {}
	) :
	    id (id), name (std::move (name)), type (type), value (value), count (count), cleanup (std::move (cleanup)) {
	}
	~UniformEntry () {
	    if (this->cleanup) {
		this->cleanup ();
	    }
	}
	UniformEntry (const UniformEntry&) = delete;
	UniformEntry& operator= (const UniformEntry&) = delete;

	const GLint id;
	std::string name;
	UniformType type;
	const void* value;
	int count;
	std::function<void ()> cleanup;
	// Last value uploaded to the GL program, so unchanged uniforms (most material
	// constants on each SceneScript layer) don't issue redundant glUniform calls every frame.
	mutable std::vector<uint8_t> uploadedValue;
	mutable bool hasUploadedValue = false;
    };

    class ReferenceUniformEntry {
    public:
	ReferenceUniformEntry (const GLint id, std::string name, UniformType type, const void** value) :
	    id (id), name (std::move (name)), type (type), value (value) { }

	const GLint id;
	std::string name;
	UniformType type;
	const void** value;
    };

    class AttribEntry {
    public:
	AttribEntry (const GLint id, std::string name, GLint type, GLint elements, const GLuint* value) :
	    id (id), name (std::move (name)), type (type), elements (elements), value (value) { }

	const GLint id;
	std::string name;
	GLint type;
	GLint elements;
	const GLuint* value;
    };

    struct TextureAnimationState {
	uint32_t currentTexture = 0;
	glm::vec2 translation = { 0.0f, 0.0f };
	glm::vec4 rotation = { 0.0f, 0.0f, 0.0f, 0.0f };
    };

    static GLuint compileShader (const char* shader, GLuint type);
    struct SharedProgram {
	GLuint id = GL_NONE;
	~SharedProgram ();
    };
    static std::shared_ptr<SharedProgram>
    acquireProgram (const std::string& vertex, const std::string& fragment, const std::string& shaderName);
    void setupShaders ();
    void setupShaderVariables ();
    void setupUniforms ();
    void setupTextureUniforms ();
    void setupAttributes ();
    void addAttribute (const std::string& name, GLint type, GLint elements, const GLuint* value);
    void addUniform (ShaderVariable* value);
    void addUniform (const ShaderVariable* value, const DynamicValue* setting);
    void addUniform (const std::string& name, int value);
    void addUniform (const std::string& name, double value);
    void addUniform (const std::string& name, float value);
    void addUniform (const std::string& name, glm::vec2 value);
    void addUniform (const std::string& name, glm::vec3 value);
    void addUniform (const std::string& name, glm::vec4 value);
    void addUniform (const std::string& name, const glm::mat3& value);
    void addUniform (const std::string& name, glm::mat4 value);
    void addUniform (const std::string& name, const int* value, int count = 1);
    void addUniform (const std::string& name, const double* value, int count = 1);
    void addUniform (const std::string& name, const glm::mat3* value);
    void addUniform (const std::string& name, const int** value);
    void addUniform (const std::string& name, const double** value);
    void addUniform (const std::string& name, const float** value);
    void addUniform (const std::string& name, const glm::vec2** value);
    void addUniform (const std::string& name, const glm::vec3** value);
    void addUniform (const std::string& name, const glm::vec4** value);
    void addUniform (const std::string& name, const glm::mat3** value);
    void addUniform (const std::string& name, const glm::mat4** value);
    template <typename T> void addUniform (const std::string& name, UniformType type, T value);
    template <typename T> void addUniform (const std::string& name, UniformType type, T* value, int count = 1);
    template <typename T> void addUniform (const std::string& name, UniformType type, T** value);

    void setupRenderFramebuffer () const;
    [[nodiscard]] const EffectBounds::Rule* regionRule () const;
    [[nodiscard]] std::shared_ptr<const TextureProvider> regionMask (const EffectBounds::Rule& rule) const;
    [[nodiscard]] const EffectBounds::TileMap* scanMaskTexture (const TextureProvider& mask);
    [[nodiscard]] bool getMaterialConstantFloat (const std::string& name, float& value) const;
    void setupRenderTexture ();
    [[nodiscard]] std::shared_ptr<const TextureProvider> resolveTexture0 ();
    [[nodiscard]] TextureAnimationState
    resolveTextureAnimationState (const std::shared_ptr<const TextureProvider>& texture) const;
    void bindTextureUnit (int index, const std::shared_ptr<const TextureProvider>& texture, uint32_t frame) const;
    void bindTextureOverrides () const;
    void setupRenderUniforms ();
    void setupRenderReferenceUniforms ();
    void setupRenderAttributes () const;
    void renderGeometry () const;
    void cleanupRenderSetup ();

    std::shared_ptr<const TextureProvider> resolveTexture (
	std::shared_ptr<const TextureProvider> expected, int index,
	std::shared_ptr<const TextureProvider> previous = nullptr
    );

    CRenderable& m_renderable;
    std::shared_ptr<const FBOProvider> m_fboProvider;
    const MaterialPass& m_pass;
    bool m_zeroTransparentRgb = false;
    const TextureMap& m_binds;
    const ImageEffectPassOverride& m_override;
    std::optional<std::reference_wrapper<std::string>> m_target;
    std::map<int, std::shared_ptr<const CFBO>> m_fbos = {};
    std::map<std::string, int> m_combos = {};
    std::vector<AttribEntry*> m_attribs = {};
    std::map<std::string, UniformEntry*> m_uniforms = {};
    std::map<std::string, ReferenceUniformEntry*> m_referenceUniforms = {};
    BlendingMode m_blendingmode = BlendingMode_Normal;
    const glm::mat4* m_modelViewProjectionMatrix;
    const glm::mat4* m_modelViewProjectionMatrixInverse;
    const glm::mat4* m_modelMatrix;
    const glm::mat4* m_viewProjectionMatrix;

    /**
     * Contains the final map of textures to be used
     */
    std::map<int, std::shared_ptr<TextureChainEntry>> m_textures = {};

    Render::Shaders::Shader* m_shader = nullptr;

    std::shared_ptr<const CFBO> m_drawTo = nullptr;
    std::shared_ptr<const TextureProvider> m_input = nullptr;
    std::shared_ptr<const TextureProvider> m_previousInput = nullptr;
    glm::vec4 m_texture0Resolution = {};

    std::shared_ptr<SharedProgram> m_program;
    GLuint m_programID;
    GLint m_pointLightCountLocation = -1;
    GLint m_pointLightDataLocation = -1;
    std::vector<const PointLight*> m_pointLights;
    GLint m_legacyLightPositionLocation = -1;
    GLint m_legacyLightColorLocation = -1;
    glm::mat4 m_imageLightModel { 1.0f };
    glm::mat4 m_imageLightViewProjection { 1.0f };
    glm::mat3 m_imageLightNormal { 1.0f };
    glm::vec3 m_imageLightEye { 0.0f, 0.0f, 1000.0f };

    void uploadPointLights () const;

    // shader variables used temporary
    GLint g_Texture0Rotation;
    GLint g_Texture0Translation;
    GLuint a_TexCoord;
    GLuint a_Position;
    GLuint m_vao;

    GLuint m_debugTimer = GL_NONE;

    const EffectBounds::Rule* m_boundsRule = nullptr;

    struct MaskScan {
	GLuint texture = GL_NONE;
	uint64_t version = 0;
	EffectBounds::TileMap tiles = {};
    } m_maskScan;

    struct RegionCache {
	GLuint mask = GL_NONE;
	uint64_t maskVersion = 0;
	glm::vec2 maskSize = {};
	float reach = 0.0f;
	glm::ivec2 target = {};
	std::vector<EffectBounds::Rect> rects = {};
    };
    std::optional<RegionCache> m_regionCache;

    // Custom geometry callbacks (for particles, etc.)
    GeometryCallback m_setupAttribsCallback;
    GeometryCallback m_drawGeometryCallback;
    GeometryCallback m_cleanupAttribsCallback;
};
} // namespace WallpaperEngine::Render::Objects::Effects
