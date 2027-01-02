#include "WallpaperEngine/Render/Objects/CImage.h"
#include "WallpaperEngine/Render/Objects/CParticle.h"
#include "WallpaperEngine/Render/Objects/ParticleFilter.h"
#include "WallpaperEngine/Render/Objects/CSound.h"
#include "WallpaperEngine/Render/Objects/CText.h"
#include <cmath>

#include "WallpaperEngine/Render/CTexture.h"
#include "WallpaperEngine/Render/WallpaperState.h"
#include "WallpaperEngine/Data/Model/PointLight.h"

#include "CScene.h"
#include "SceneRenderViewport.h"
#include "WallpaperEngine/Logging/Log.h"

#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/Data/Parsers/ObjectParser.h"
#include "WallpaperEngine/Scripting/ScriptableObject.h"

#include <cmath>
#include <filesystem>
#include <ranges>

extern float g_Time;
extern float g_TimeLast;

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Data::Model;
using namespace WallpaperEngine::Data::Parsers;
using namespace WallpaperEngine::Render::Wallpapers;

CScene::CScene (
    const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
    const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode
) : CWallpaper (wallpaper, context, audioContext, scalingMode, clampMode) {
    // caller should check this, if not a std::bad_cast is good to throw
    auto scene = wallpaper.as<Scene> ();

    // setup scripting engine
    this->m_scriptEngine = std::make_unique<Scripting::ScriptEngine> (*this, context.getMediaSource ());
    // setup the scene camera
    this->m_camera = std::make_unique<Camera> (*this, scene->camera);

    float width = scene->camera.projection.width;
    float height = scene->camera.projection.height;

    // detect size if the orthogonal project is auto
    if (scene->camera.projection.isAuto) {
	glm::vec2 maxExtent = { 0.0f, 0.0f };

	for (const auto& object : scene->objects) {
	    if (!object->is<Image> ()) {
		continue;
	    }

	    const auto* image = object->as<Image> ();
	    if (!image->origin || !image->origin->value) {
		continue;
	    }

	    const glm::vec3 origin = image->origin->value->getVec3 ();
	    const glm::vec2 halfSize = image->size / 2.0f;

	    maxExtent.x = glm::max (maxExtent.x, glm::abs (origin.x) + halfSize.x);
	    maxExtent.y = glm::max (maxExtent.y, glm::abs (origin.y) + halfSize.y);
	}

	if (maxExtent.x > 0.0f && maxExtent.y > 0.0f) {
	    width = maxExtent.x * 2.0f;
	    height = maxExtent.y * 2.0f;
	} else {
	    width = this->getContext ().getOutput ().getFullWidth ();
	    height = this->getContext ().getOutput ().getFullHeight ();
	    sLog.debug ("Auto projection: falling back to screen resolution ", width, "x", height);
	}
    }

    this->m_parallaxDisplacement = { 0, 0 };

    // Render the scene at the output's physical pixel size and crop/stretch the authored scene
    // camera projection to that aspect, instead of always rendering the authored 4K FBO and
    // letting the compositor scale it down. Keep getWidth/getHeight as the authored scene
    // coordinate space so object coordinates, scripts and particle origins stay unchanged.
    SceneRenderViewport renderViewport {
	.renderWidth = static_cast<int> (width),
	.renderHeight = static_cast<int> (height),
	.visibleWidth = width,
	.visibleHeight = height,
    };

    const auto& viewports = this->getContext ().getOutput ().getViewports ();
    if (viewports.size () == 1) {
	const auto& viewport = viewports.begin ()->second->viewport;
	renderViewport = computeSceneRenderViewport (
	    static_cast<int> (width), static_cast<int> (height), viewport.z, viewport.w,
	    this->getState ().getTextureUVsScaling ()
	);
    }

    this->m_renderWidth = renderViewport.renderWidth;
    this->m_renderHeight = renderViewport.renderHeight;

    this->m_camera->setOrthogonalProjection (
	width, height, renderViewport.visibleWidth, renderViewport.visibleHeight
    );

    // setup framebuffers here as they're required for the scene setup
    this->setupFramebuffers ();

    const uint32_t sceneWidth = this->m_camera->getWidth ();
    const uint32_t sceneHeight = this->m_camera->getHeight ();
    const uint32_t targetWidth = static_cast<uint32_t> (m_renderWidth);
    const uint32_t targetHeight = static_cast<uint32_t> (m_renderHeight);

    this->m_sceneSnapshot = this->create (
	"_rt_LweSceneSnapshot", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0, { targetWidth, targetHeight },
	{ targetWidth, targetHeight }
    );
    this->_rt_shadowAtlas = this->create (
	"_rt_shadowAtlas", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0, { targetWidth, targetHeight },
	{ targetWidth, targetHeight }
    );
    this->alias ("_alias_lightCookie", "_rt_shadowAtlas");

    // the Dec 2026 asset shaders (genericparticle, genericimage4, billboard4, ...) declare a
    // sampler defaulting to _rt_FullDepthBuffer no matter if the combo that uses it is enabled,
    // so every particle pass errors on a missing FBO without it. There is no scene depth to put
    // in it: cleared to white so samplers read "far away" and layers render at full opacity,
    // which is what pre-Dec-2026 assets did. shortcut: no real depth pre-pass, upgrade if a
    // wallpaper ever needs true soft-particle depth fading
    const auto fullDepthBuffer = this->create (
	"_rt_FullDepthBuffer", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0, { targetWidth, targetHeight },
	{ targetWidth, targetHeight }
    );
    fullDepthBuffer->setInitialColor (glm::vec4 (1.0f));

    // set clear color
    const glm::vec3 clearColor = scene->colors.clear->value->getVec3 ();

    glClearColor (clearColor.r, clearColor.g, clearColor.b, 1.0f);

    // create all objects based off their dependencies
    for (const auto& object : scene->objects) {
	this->createObject (*object);
    }

    // copy over objects by render order
    for (const auto& object : scene->objects) {
	this->addObjectToRenderOrder (*object);
    }

    // create extra framebuffers for the bloom effect
    this->_rt_4FrameBuffer = this->create (
	"_rt_4FrameBuffer", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0, { targetWidth / 4, targetHeight / 4 },
	{ targetWidth / 4, targetHeight / 4 }
    );
    this->_rt_8FrameBuffer = this->create (
	"_rt_8FrameBuffer", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0, { targetWidth / 8, targetHeight / 8 },
	{ targetWidth / 8, targetHeight / 8 }
    );
    this->_rt_Bloom = this->create (
	"_rt_Bloom", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0, { targetWidth / 8, targetHeight / 8 },
	{ targetWidth / 8, targetHeight / 8 }
    );

    //
    // Had to get a little creative with the effects to achieve the same bloom effect without any custom code
    // this custom image loads some effect files from the virtual container to achieve the same bloom effect
    // this approach requires of two extra draw calls due to the way the effect works in official WPE
    // (it renders directly to the screen, whereas here we never do that from a scene)
    //

    const auto bloomOrigin = glm::vec3 { sceneWidth / 2, sceneHeight / 2, 0.0f };
    const auto bloomSize = glm::vec2 { sceneWidth, sceneHeight };

    const JSON bloom
	= { { "image", "models/wpenginelinux.json" },
	    { "name", "bloomimagewpenginelinux" },
	    { "visible", true },
	    { "scale", "1.0 1.0 1.0" },
	    { "angles", "0.0 0.0 0.0" },
	    { "origin",
	      std::to_string (bloomOrigin.x) + " " + std::to_string (bloomOrigin.y) + " "
		  + std::to_string (bloomOrigin.z) },
	    { "size", std::to_string (bloomSize.x) + " " + std::to_string (bloomSize.y) },
	    { "id", -1 },
	    { "effects",
	      JSON::array (
		  { { { "file", "effects/wpenginelinux/bloomeffect.json" },
		      { "id", 15242000 },
		      { "name", "" },
		      { "passes",
			JSON::array (
			    { { { "constantshadervalues",
				  { { "bloomstrength", this->getScene ().camera.bloom.strength->value->getFloat () },
				    { "bloomthreshold",
				      this->getScene ().camera.bloom.threshold->value->getFloat () } } } },
			      { { "constantshadervalues",
				  { { "bloomstrength", this->getScene ().camera.bloom.strength->value->getFloat () },
				    { "bloomthreshold",
				      this->getScene ().camera.bloom.threshold->value->getFloat () } } } },
			      { { "constantshadervalues",
				  { { "bloomstrength", this->getScene ().camera.bloom.strength->value->getFloat () },
				    { "bloomthreshold",
				      this->getScene ().camera.bloom.threshold->value->getFloat () } } } } }
			) } } }
	      ) } };

    // create image for bloom passes
    if (scene->camera.bloom.enabled->value->getBool ()) {
	this->m_bloomObjectData = ObjectParser::parse (bloom, scene->project);
	this->m_bloomObject = this->createObject (*this->m_bloomObjectData);

	this->m_objectsByRenderOrder.push_back (this->m_bloomObject);
    }
}

CScene::~CScene () {
    // bloom object is in the objects list, so no need to explicitly delete it
    this->m_bloomObject = nullptr;

    for (const auto& val : this->m_objects | std::views::values) {
	delete val;
    }

    this->m_objectsByRenderOrder.clear ();
    this->m_objects.clear ();
}

Render::CObject* CScene::createObject (const Object& object) {
    Render::CObject* renderObject = nullptr;

    // ensure the item is not loaded already
    if (const auto current = this->m_objects.find (object.id); current != this->m_objects.end ()) {
	return current->second;
    }

    // check dependencies too!
    for (const auto& cur : object.dependencies) {
	// self-dependency is a possibility...
	if (cur == object.id) {
	    continue;
	}

	const auto dep
	    = std::ranges::find_if (this->getScene ().objects, [&cur] (const auto& o) { return o->id == cur; });

	if (dep != this->getScene ().objects.end ()) {
	    this->createObject (**dep);
	}
    }

    // check if the item has any parent and also create it first
    if (object.parent.has_value ()) {
	int parentId = object.parent.value ();

	const auto dep = std::ranges::find_if (this->getScene ().objects, [&parentId] (const auto& o) {
	    return o->id == parentId;
	});

	if (dep == this->getScene ().objects.end ()) {
	    sLog.exception ("Cannot find parent ", parentId, " for object ", object.id);
	}

	this->createObject (**dep);
    }

    renderObject = this->dispatchObjectType (object);

    if (renderObject != nullptr) {
	this->m_objects.emplace (renderObject->getId (), renderObject);
    }

    return renderObject;
}

Render::CObject* CScene::dispatchObjectType (const Object& object) {
    Render::CObject* renderObject = nullptr;

    if (object.is<Image> ()) {
	renderObject = new Objects::CImage (*this, *object.as<Image> ());
    } else if (object.is<Sound> ()) {
	renderObject = new Objects::CSound (*this, *object.as<Sound> ());
    } else if (object.is<Text> ()) {
	renderObject = new Objects::CText (*this, *object.as<Text> ());
    } else if (object.is<Particle> ()) {
	const auto& particleData = *object.as<Particle> ();

	const auto& generalSettings = this->getContext ().getApp ().getContext ().settings.general;
	if (generalSettings.disableParticles) {
	    sLog.debug ("Ignoring particle system (disabled in settings): ", particleData.name);
	    return nullptr;
	}

	if (particleData.material == nullptr || particleData.material->material == nullptr) {
	    sLog.error ("Ignoring particle system without a material: ", particleData.name);
	    return nullptr;
	}

	const Objects::ParticleFilter::DisabledFilters particleFilters {
	    .smoke = generalSettings.disableSmokeParticles,
	    .weather = generalSettings.disableWeatherParticles,
	    .ambient = generalSettings.disableAmbientParticles,
	};
	if (Objects::ParticleFilter::shouldSkip (
		particleData.name, particleData.particleFile, particleData.material->filename, particleFilters
	    )) {
	    sLog.debug ("Ignoring particle system (filtered in settings): ", particleData.name);
	    return nullptr;
	}

	renderObject = new Objects::CParticle (*this, particleData);
    } else if (object.is<PointLight> ()) {
        // Lights contribute through the scene shaders and have no geometry of their own.
        renderObject = new CObject (*this, object);
    } else {
	sLog.error ("Unknown object type, creating placeholder, empty object: ", object.id);
	renderObject = new Scripting::ScriptableObject (*this, object);
    }

    try {
	renderObject->setup ();
    } catch (const std::exception& e) {
	sLog.error ("Failed to setup object ", object.id, ": ", e.what ());
	delete renderObject;
	renderObject = nullptr;
    }

    return renderObject;
}

void CScene::addObjectToRenderOrder (const Object& object) {
    const auto obj = this->m_objects.find (object.id);

    // ignores not created objects like particle systems
    if (obj == this->m_objects.end ()) {
	return;
    }

    // take into account any dependency first
    for (const auto& dep : object.dependencies) {
	// self-dependency is possible
	if (dep == object.id) {
	    continue;
	}

	// add the dependency to the list if it's created
	auto depIt = std::ranges::find_if (this->getScene ().objects, [&dep] (const auto& o) { return o->id == dep; });

	if (depIt != this->getScene ().objects.end ()) {
	    this->addObjectToRenderOrder (**depIt);
	} else {
	    sLog.error ("Cannot find dependency ", dep, " for object ", object.id);
	}
    }

    // ensure we're added only once to the render list
    const auto renderIt = std::ranges::find_if (this->m_objectsByRenderOrder, [&object] (const auto& o) {
	return o->getId () == object.id;
    });

    if (renderIt == this->m_objectsByRenderOrder.end ()) {
	this->m_objectsByRenderOrder.emplace_back (obj->second);
    }
}

ScriptEngine& CScene::getScriptEngine () const { return *this->m_scriptEngine; }
Camera& CScene::getCamera () const { return *this->m_camera; }

void CScene::setPause (const bool newState) {
    const bool updateVideo = VideoPlayback::MPV::VideoPacing::shouldUpdateTexturePause (
	newState, this->getContext ().getApp ().allOutputsPaused ()
    );
    for (const auto& cur : this->m_objectsByRenderOrder) {
	if (cur->is<Objects::CSound> ()) {
	    cur->as<Objects::CSound> ()->setPause (newState);
	} else if (updateVideo && cur->is<Objects::CImage> ()) {
	    const auto texture = cur->as<Objects::CImage> ()->getTexture ();
	    if (const auto* video = dynamic_cast<const CTexture*> (texture.get ())) {
		video->setVideoPaused (newState);
	    }
	}
    }
}

int CScene::getObjectRenderIndex (const CObject* object) const {
    const auto it = std::ranges::find (this->m_objectsByRenderOrder, object);

    if (it == this->m_objectsByRenderOrder.end ()) {
	return -1;
    }

    return static_cast<int> (std::distance (this->m_objectsByRenderOrder.begin (), it));
}

void CScene::sortObjectRenderOrder (CObject* object, int index) {
    const auto it = std::ranges::find (this->m_objectsByRenderOrder, object);

    if (it == this->m_objectsByRenderOrder.end ()) {
	return;
    }

    this->m_objectsByRenderOrder.erase (it);
    index = std::clamp (index, 0, static_cast<int> (this->m_objectsByRenderOrder.size ()));
    this->m_objectsByRenderOrder.insert (this->m_objectsByRenderOrder.begin () + index, object);
}

Scripting::ScriptableObject* CScene::createScriptedLayer (const std::string& modelPath) {
    std::string resolved = modelPath;

    try {
	this->getAssetLocator ().readString (resolved);
    } catch (const std::exception&) {
	// Workshop packages rewrite model paths under models/workshop/<id>/, while scripts keep
	// referring to the author's models/<name> path. Resolve by matching an existing model.
	const auto basename = std::filesystem::path (resolved).filename ();

	for (const auto& object : this->getScene ().objects) {
	    if (!object->is<Image> ()) {
		continue;
	    }

	    const auto& filename = object->as<Image> ()->model->filename;

	    if (std::filesystem::path (filename).filename () == basename) {
		resolved = filename;
		break;
	    }
	}
    }

    try {
	Data::JSON::JSON desc = Data::JSON::JSON::object ();
	desc["id"] = this->m_nextScriptedObjectId++;
	desc["name"] = "script_layer";
	desc["image"] = resolved;
	desc["visible"] = true;

	this->m_scriptedObjects.push_back (ObjectParser::parse (desc, this->getScene ().project));

	auto* renderObject = this->createObject (*this->m_scriptedObjects.back ());

	if (renderObject == nullptr) {
	    return nullptr;
	}

	this->m_objectsByRenderOrder.push_back (renderObject);
	return dynamic_cast<Scripting::ScriptableObject*> (renderObject);
    } catch (const std::exception& e) {
	sLog.error ("Cannot create script layer from ", resolved, ": ", e.what ());
	return nullptr;
    }
}

void CScene::invalidateRefractSnapshot () { this->m_refractSnapshotValid = false; }

std::shared_ptr<CFBO> CScene::getRefractSnapshot () {
    const auto sceneFBO = this->getFBO ();
    const float w = sceneFBO->getRealWidth ();
    const float h = sceneFBO->getRealHeight ();

    if (!this->m_refractSnapshot || this->m_refractSnapshot->getRealWidth () != w
	|| this->m_refractSnapshot->getRealHeight () != h) {
	this->m_refractSnapshot = this->create (
	    "_rt_LweRefractSnapshot", TextureFormat_ARGB8888, TextureFlags_ClampUVs, 1.0f, { w, h }, { w, h }
	);
	this->m_refractSnapshotValid = false;
    }

    return this->m_refractSnapshot;
}

void CScene::captureRefractSnapshot () {
    const auto snapshot = this->getRefractSnapshot ();

    if (this->m_refractSnapshotValid) {
	return;
    }

    const auto sceneFBO = this->getFBO ();
    const GLint w = static_cast<GLint> (sceneFBO->getRealWidth ());
    const GLint h = static_cast<GLint> (sceneFBO->getRealHeight ());
    glBindFramebuffer (GL_READ_FRAMEBUFFER, sceneFBO->getFramebuffer ());
    glBindFramebuffer (GL_DRAW_FRAMEBUFFER, snapshot->getFramebuffer ());
    glBlitFramebuffer (0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    this->m_refractSnapshotValid = true;
}

void CScene::captureSceneSnapshot () {
    if (this->m_sceneSnapshot == nullptr) {
	return;
    }

    const auto sceneFBO = this->getFBO ();
    const GLint sw = static_cast<GLint> (sceneFBO->getRealWidth ());
    const GLint sh = static_cast<GLint> (sceneFBO->getRealHeight ());
    const GLint dw = static_cast<GLint> (this->m_sceneSnapshot->getRealWidth ());
    const GLint dh = static_cast<GLint> (this->m_sceneSnapshot->getRealHeight ());

    glBindFramebuffer (GL_READ_FRAMEBUFFER, sceneFBO->getFramebuffer ());
    glBindFramebuffer (GL_DRAW_FRAMEBUFFER, this->m_sceneSnapshot->getFramebuffer ());
    glBlitFramebuffer (0, 0, sw, sh, 0, 0, dw, dh, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer (GL_FRAMEBUFFER, sceneFBO->getFramebuffer ());
}

void CScene::renderFrame (const glm::ivec4& viewport) {
    // ensure the virtual mouse position is up to date
    this->updateMouse (viewport);

    // update the parallax position if required
    if (this->getScene ().camera.parallax.enabled->value->getBool ()
	&& !this->getContext ().getApp ().getContext ().settings.mouse.disableparallax) {
	const float influence = this->getScene ().camera.parallax.mouseInfluence->value->getFloat ();
	const float amount = this->getScene ().camera.parallax.amount->value->getFloat ();
	// "cameraparallaxdelay" is a smoothing time in seconds (bigger = laggier), as in
	// Wallpaper Engine; follow exponentially so the speed doesn't depend on the frame rate.
	const float smoothing = this->getScene ().camera.parallax.delay->value->getFloat ();
	const float dt = static_cast<float> (g_Time - g_TimeLast);
	const float delay = smoothing <= 0.0f ? 1.0f : glm::clamp (1.0f - std::exp (-dt / smoothing), 0.0f, 1.0f);

	const glm::vec2 centeredMouse = this->m_mousePosition - glm::vec2 (0.5f, 0.5f);
	this->m_parallaxDisplacement
	    = glm::mix (this->m_parallaxDisplacement, (centeredMouse * amount) * influence, delay);
    }

    // run a tick in the javascript logic
    this->getScriptEngine ().tick ();

    // update main textures for images
    for (const auto& cur : this->m_objectsByRenderOrder) {
	if (!cur->is<Objects::CImage> ()) {
	    continue;
	}

	const Objects::CImage* image = cur->as<Objects::CImage> ();

#if !NDEBUG
	const std::string message = "Updating texture " + image->getImage ().model->filename;

	glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, message.c_str ());
#endif

	image->getTexture ()->update ();

#if !NDEBUG
	glPopDebugGroup ();
#endif
    }

    // bind the vertex array
    glBindVertexArray (this->m_vaoBuffer);
    // use the scene's framebuffer by default
    glBindFramebuffer (GL_FRAMEBUFFER, this->getWallpaperFramebuffer ());
    // ensure we render over the whole framebuffer
    glViewport (0, 0, this->m_sceneFBO->getRealWidth (), this->m_sceneFBO->getRealHeight ());

    glClear (GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    for (const auto& cur : this->m_objectsByRenderOrder) {
	const auto& debug = this->getContext ().getApp ().getContext ().settings.render.debug;
	if (debug.objectFilter.has_value () && cur->getId () != debug.objectFilter.value ()) {
	    continue;
	}
	if (std::ranges::find (debug.skipObjects, cur->getId ()) != debug.skipObjects.end ()) {
	    continue;
	}

	this->invalidateRefractSnapshot ();
	cur->render ();
    }
}

void CScene::updateMouse (const glm::ivec4& viewport) {
    // update virtual mouse position first
    const glm::dvec2 position = this->getContext ().getInputContext ().getMouseInput ().position ();

    // rollover the position to the last
    this->m_mousePositionLast = this->m_mousePosition;

    // calculate the current position of the mouse in viewport space [0, 1]
    double mouseX = glm::clamp ((position.x - viewport.x) / viewport.z, 0.0, 1.0);
    // Normalize Y coordinate (OpenGL convention: 0=bottom, 1=top)
    // Particle code expects this convention: 0=bottom results in negative Y (down), 1=top results in positive Y (up)
    double normalizedMouseY = glm::clamp ((position.y - viewport.y) / viewport.w, 0.0, 1.0);

    // Account for UV cropping when using fill/fit scaling modes
    // The scene may be rendered larger than viewport and cropped via UVs
    const auto uvs = this->getState ().getTextureUVs ();

    // Map mouse position from viewport space to scene UV space
    // UVs define what portion of the scene texture is visible
    this->m_mousePositionNormalized.x = uvs.ustart + mouseX * (uvs.uend - uvs.ustart);
    this->m_mousePositionNormalized.y = uvs.vstart + normalizedMouseY * (uvs.vend - uvs.vstart);

    // Invert previous normalization of Y to match what the shader expects
    double mouseY = 1.0 - normalizedMouseY;

    this->m_mousePosition.x = this->m_mousePositionNormalized.x;
    this->m_mousePosition.y = uvs.vstart + mouseY * (uvs.vend - uvs.vstart);
}

const Scene& CScene::getScene () const { return *this->getWallpaperData ().as<Scene> (); }

int CScene::getWidth () const { return this->m_camera->getWidth (); }

int CScene::getHeight () const { return this->m_camera->getHeight (); }

int CScene::getRenderWidth () const { return this->m_renderWidth; }

int CScene::getRenderHeight () const { return this->m_renderHeight; }

float CScene::getTime () const { return g_Time; }

float CScene::getDeltaTime () const { return g_Time - g_TimeLast; }

float CScene::getFps () const {
    const float dt = g_Time - g_TimeLast;
    // Guard against the first frame (where g_TimeLast is 0 so dt == g_Time)
    // and division by zero on the very first call.
    if (dt <= 1e-6f) {
	return 60.0f;
    }
    return 1.0f / dt;
}

const glm::vec2* CScene::getMousePosition () const { return &this->m_mousePosition; }

const glm::vec2* CScene::getMousePositionLast () const { return &this->m_mousePositionLast; }

const glm::vec2* CScene::getMousePositionNormalized () const { return &this->m_mousePositionNormalized; }

const glm::vec2* CScene::getParallaxDisplacement () const { return &this->m_parallaxDisplacement; }

const std::vector<CObject*>& CScene::getObjectsByRenderOrder () const { return this->m_objectsByRenderOrder; }

const CObject* CScene::getObject (int id) const {
    const auto object = this->m_objects.find (id);
    return object == this->m_objects.end () ? nullptr : object->second;
}
