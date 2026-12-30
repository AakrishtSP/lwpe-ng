#pragma once

#include "WallpaperEngine/Render/Camera.h"

#include "WallpaperEngine/Render/CWallpaper.h"
#include "WallpaperEngine/Scripting/ScriptEngine.h"

namespace WallpaperEngine::Render {
class Camera;
class CObject;
}

namespace WallpaperEngine::Scripting {
class ScriptableObject;
}

namespace WallpaperEngine::Render::Wallpapers {
using namespace WallpaperEngine::Data::Model;

class CScene final : public CWallpaper {
public:
    CScene (
	const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
	const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode
    );

    ~CScene () override;

    [[nodiscard]] Scripting::ScriptEngine& getScriptEngine () const;
    [[nodiscard]] Camera& getCamera () const;

    [[nodiscard]] const Scene& getScene () const;

    [[nodiscard]] int getWidth () const override;
    [[nodiscard]] int getHeight () const override;
    [[nodiscard]] int getRenderWidth () const override;
    [[nodiscard]] int getRenderHeight () const override;

    // Time accessors used by dynamic text layers (CText + ScriptEngine).
    // Read from the application-wide g_Time/g_TimeLast globals that other
    // renderers already consume via extern (e.g. CParticle).
    [[nodiscard]] float getTime () const;
    [[nodiscard]] float getDeltaTime () const;
    [[nodiscard]] float getFps () const;

    const glm::vec2* getMousePosition () const;
    const glm::vec2* getMousePositionLast () const;
    const glm::vec2* getMousePositionNormalized () const;
    const glm::vec2* getParallaxDisplacement () const;

    [[nodiscard]] const std::vector<CObject*>& getObjectsByRenderOrder () const;
    [[nodiscard]] const CObject* getObject (int id) const;

    void setPause (bool newState) override;

    /**
     * Shared snapshot of the scene framebuffer used by particle refraction shaders.
     * Valid for one top-level object render; subsequent particle systems reuse it instead of
     * blitting the full scene framebuffer per particle draw.
     */
    void invalidateRefractSnapshot ();
    void captureRefractSnapshot ();
    [[nodiscard]] std::shared_ptr<CFBO> getRefractSnapshot ();
    void captureSceneSnapshot ();

    /**
     * @return Index of the object in the render order, or -1 when it is not part of the scene
     */
    [[nodiscard]] int getObjectRenderIndex (const CObject* object) const;
    /**
     * Moves an object (usually a SceneScript-created layer) to the given render order index
     */
    void sortObjectRenderOrder (CObject* object, int index);
    /**
     * Creates a new layer from a model file for thisScene.createLayer() in SceneScript
     *
     * @return The created object or nullptr if the model could not be created
     */
    Scripting::ScriptableObject* createScriptedLayer (const std::string& modelPath);

protected:
    void renderFrame (const glm::ivec4& viewport) override;
    void updateMouse (const glm::ivec4& viewport);

    friend class CWallpaper;

private:
    Render::CObject* createObject (const Object& object);
    Render::CObject* dispatchObjectType (const Object& object);
    void addObjectToRenderOrder (const Object& object);

    std::unique_ptr<Scripting::ScriptEngine> m_scriptEngine;
    std::unique_ptr<Camera> m_camera;
    ObjectUniquePtr m_bloomObjectData;
    CObject* m_bloomObject = nullptr;
    std::map<int, CObject*> m_objects = {};
    std::vector<CObject*> m_objectsByRenderOrder = {};
    std::vector<ObjectUniquePtr> m_scriptedObjects = {};
    int m_nextScriptedObjectId = 1000000;
    std::vector<DynamicValue*> m_scriptedValues = {};
    glm::vec2 m_mousePosition = {};
    glm::vec2 m_mousePositionLast = {};
    glm::vec2 m_mousePositionNormalized = {};
    glm::vec2 m_parallaxDisplacement = {};
    std::shared_ptr<const CFBO> _rt_4FrameBuffer = nullptr;
    std::shared_ptr<const CFBO> _rt_8FrameBuffer = nullptr;
    std::shared_ptr<const CFBO> _rt_Bloom = nullptr;
    std::shared_ptr<const CFBO> _rt_shadowAtlas = nullptr;
    std::shared_ptr<CFBO> m_refractSnapshot = nullptr;
    bool m_refractSnapshotValid = false;
    std::shared_ptr<CFBO> m_sceneSnapshot = nullptr;
    int m_renderWidth = 0;
    int m_renderHeight = 0;
};
} // namespace WallpaperEngine::Render::Wallpaper
