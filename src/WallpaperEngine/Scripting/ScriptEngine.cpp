#include "ScriptEngine.h"

#include "Adapters/ScriptableObjectAdapter.h"
#include "Modules/ColorModule.h"
#include "Modules/MathModule.h"
#include "Modules/ScriptModule.h"
#include "ScriptPropertiesObject.h"
#include "ScriptSource.h"
#include "ScriptValue.h"
#include "ScriptableObject.h"
#include "WallpaperEngine/Audio/AudioContext.h"
#include "WallpaperEngine/Audio/Drivers/Recorders/PlaybackRecorder.h"
#include "WallpaperEngine/Data/Utils/ScopeGuard.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/CObject.h"
#include "WallpaperEngine/Render/Objects/CSound.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Scripting/Builtins.generated.h"
#include "quickjs.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstring>
#include <ctime>
#include <future>
#include <optional>
#include <poll.h>
#include <ranges>
#include <signal.h>
#include <spawn.h>
#include <sstream>
#include <string_view>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace WallpaperEngine::Render::Objects {
class CSound;
}
using namespace WallpaperEngine::Scripting;
using namespace WallpaperEngine::Data::Model;

extern char** environ;
extern float g_Time;
extern float g_TimeLast;

void scriptengine_dump (JSContext* ctx, JSValueConst obj) {
    JSPropertyEnum* props;
    uint32_t len;

    if (JS_GetOwnPropertyNames (ctx, &props, &len, obj, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK) < 0) {
	return;
    }

    for (uint32_t i = 0; i < len; ++i) {
	const char* name = JS_AtomToCString (ctx, props[i].atom);

	JSValue val = JS_GetProperty (ctx, obj, props[i].atom);

	const char* value_str = JS_ToCString (ctx, val);

	printf ("%s = %s\n", name, value_str ? value_str : "<non-string>");

	JS_FreeCString (ctx, value_str);
	JS_FreeValue (ctx, val);
	JS_FreeCString (ctx, name);
    }

    js_free (ctx, props);
}

JSModuleDef* scriptengine_module_loader (JSContext* ctx, const char* module, void* opaque) {
    const auto* scriptEngine = static_cast<ScriptEngine*> (opaque);

    const auto& modules = scriptEngine->getModules ();
    const auto it = modules.find (module);

    if (it == modules.end ()) {
	return nullptr;
    }

    return it->second->getDefinition ();
}

JSValue ScriptEngine::dynamicToJs (DynamicValue& value) const {
    switch (value.getType ()) {
	case DynamicValue::Null:
	    return JS_NULL;
	case DynamicValue::String:
	    return JS_NewString (this->m_context, value.getString ().c_str ());
	case DynamicValue::Float:
	    return JS_NewFloat64 (this->m_context, value.getFloat ());
	case DynamicValue::Int:
	    return JS_NewInt32 (this->m_context, value.getInt ());
	case DynamicValue::Boolean:
	    return JS_NewBool (this->m_context, value.getBool ());
	case DynamicValue::Vec2:
	    return this->m_adapters.vec2->instantiate (value);
	case DynamicValue::Vec3:
	    return this->m_adapters.vec3->instantiate (value);
	case DynamicValue::Vec4:
	    return this->m_adapters.vec4->instantiate (value);
	default:
	    return JS_UNDEFINED;
    }
}

JSValue ScriptEngine::dynamicToJsDegrees (DynamicValue& value) const {
    if (value.getType () == DynamicValue::Vec3) {
	DynamicValue degrees (value.getVec3 () * kRadiansToDegrees);
	return this->m_adapters.vec3->instantiate (degrees, true);
    }
    return this->dynamicToJs (value);
}

bool ScriptEngine::updateAngleValue (DynamicValue& target, JSValueConst source) {
    if (!this->m_context || JS_IsException (source)) {
	return false;
    }

    const int tag = JS_VALUE_GET_TAG (source);
    double value = 0.0;

    if (tag == JS_TAG_INT || JS_TAG_IS_FLOAT64 (tag)) {
	JS_ToFloat64 (this->m_context, &value, source);
	target.update (glm::vec3 (static_cast<float> (value) * kDegreesToRadians), DynamicValue::UpdateSource::Script);
	return true;
    }

    if (tag == JS_TAG_OBJECT) {
	JSContext* ctx = this->m_context;
	JSValue x = JS_GetPropertyStr (ctx, source, "x");
	JSValue y = JS_GetPropertyStr (ctx, source, "y");
	JSValue z = JS_GetPropertyStr (ctx, source, "z");
	ScopeGuard guard ([=] {
	    JS_FreeValue (ctx, x);
	    JS_FreeValue (ctx, y);
	    JS_FreeValue (ctx, z);
	});

	const glm::vec3 currentDegrees = target.getVec3 () * kRadiansToDegrees;
	double xVal = currentDegrees.x, yVal = currentDegrees.y, zVal = currentDegrees.z;

	if (JS_IsNumber (x)) {
	    JS_ToFloat64 (ctx, &xVal, x);
	}
	if (JS_IsNumber (y)) {
	    JS_ToFloat64 (ctx, &yVal, y);
	}
	if (JS_IsNumber (z)) {
	    JS_ToFloat64 (ctx, &zVal, z);
	}

	if (!JS_IsNumber (x) && !JS_IsNumber (y) && !JS_IsNumber (z)) {
	    return false;
	}

	target.update (
	    glm::vec3 (
		static_cast<float> (xVal) * kDegreesToRadians, static_cast<float> (yVal) * kDegreesToRadians,
		static_cast<float> (zVal) * kDegreesToRadians
	    ),
	    DynamicValue::UpdateSource::Script
	);
	return true;
    }

    return false;
}

bool ScriptEngine::updateDynamicValue (DynamicValue& target, JSValueConst source) {
    if (!this->m_context || JS_IsException (source)) {
	return false;
    }

    const int tag = JS_VALUE_GET_TAG (source);

    if (tag == JS_TAG_UNDEFINED || tag == JS_TAG_UNINITIALIZED || tag == JS_TAG_NULL) {
	return false;
    }

    if (tag == JS_TAG_BOOL) {
	target.update (JS_VALUE_GET_BOOL (source) != 0, DynamicValue::UpdateSource::Script);
	return true;
    }

    if (tag == JS_TAG_INT) {
	applyScriptNumber (target, static_cast<double> (JS_VALUE_GET_INT (source)));
	return true;
    }

    if (JS_TAG_IS_FLOAT64 (tag)) {
	double value = 0.0;
	JS_ToFloat64 (this->m_context, &value, source);
	applyScriptNumber (target, value);
	return true;
    }

    if (tag == JS_TAG_STRING) {
	const char* str = JS_ToCString (this->m_context, source);
	target.update (str == nullptr ? std::string () : std::string (str), DynamicValue::UpdateSource::Script);
	JS_FreeCString (this->m_context, str);
	return true;
    }

    if (tag == JS_TAG_OBJECT) {
	JSContext* ctx = this->m_context;
	JSValue x = JS_GetPropertyStr (ctx, source, "x");
	JSValue y = JS_GetPropertyStr (ctx, source, "y");
	JSValue z = JS_GetPropertyStr (ctx, source, "z");
	JSValue w = JS_GetPropertyStr (ctx, source, "w");
	ScopeGuard guard ([=] {
	    JS_FreeValue (ctx, x);
	    JS_FreeValue (ctx, y);
	    JS_FreeValue (ctx, z);
	    JS_FreeValue (ctx, w);
	});

	if (!JS_IsNumber (x) || !JS_IsNumber (y)) {
	    return false;
	}

	double xVal = 0.0, yVal = 0.0, zVal = 0.0, wVal = 0.0;

	JS_ToFloat64 (ctx, &xVal, x);
	JS_ToFloat64 (ctx, &yVal, y);

	if (JS_IsNumber (z)) {
	    JS_ToFloat64 (ctx, &zVal, z);
	}

	if (JS_IsNumber (w)) {
	    JS_ToFloat64 (ctx, &wVal, w);
	}

	switch (target.getType ()) {
	    case DynamicValue::Vec2:
		target.update (glm::vec2 (xVal, yVal), DynamicValue::UpdateSource::Script);
		return true;
	    case DynamicValue::Vec4:
		if (!JS_IsNumber (w)) {
		    wVal = target.getVec4 ().w;
		}
		target.update (glm::vec4 (xVal, yVal, zVal, wVal), DynamicValue::UpdateSource::Script);
		return true;
	    case DynamicValue::Float:
		target.update (static_cast<float> (xVal), DynamicValue::UpdateSource::Script);
		return true;
	    case DynamicValue::Int:
		target.update (static_cast<int> (xVal), DynamicValue::UpdateSource::Script);
		return true;
	    case DynamicValue::Boolean:
		target.update (xVal != 0.0, DynamicValue::UpdateSource::Script);
		return true;
	    default:
		if (JS_IsNumber (z)) {
		    if (JS_IsNumber (w)) {
			target.update (glm::vec4 (xVal, yVal, zVal, wVal), DynamicValue::UpdateSource::Script);
		    } else {
			target.update (glm::vec3 (xVal, yVal, zVal), DynamicValue::UpdateSource::Script);
		    }
		} else {
		    target.update (glm::vec2 (xVal, yVal), DynamicValue::UpdateSource::Script);
		}
		return true;
	}
    }

    return false;
}

ScriptEngine::ScriptEngine (Wallpapers::CScene& scene, Media::MediaSource& mediaSource) :
    m_scene (scene), m_mediaSource (mediaSource) {
    this->m_unregisterMediaUpdateCallback
	= mediaSource.addMetadataListener ([this] (const Media::MediaSource::MediaInfo& info) {
	      this->notifyMediaUpdate (info);
	  });

    this->m_unregisterAlbumArtUpdateCallback
	= mediaSource.addAlbumArtListener ([this] (const Media::MediaSource::MediaInfo& info) {
	      // TODO: SEPARATE THESE INTO THEIR OWN UPDATES SO JS ONLY RECEIVES THE MEANINGFUL UPDATES
	      this->notifyMediaUpdate (info);
	  });

    this->m_runtime = JS_NewRuntime ();

    if (!this->m_runtime) {
	sLog.exception ("ScriptEngine: Failed to create JS runtime");
    }

    // debug leaks on termination
    JS_SetDumpFlags (this->m_runtime, JS_DUMP_LEAKS);

    this->m_context = JS_NewContext (this->m_runtime);

    if (!this->m_context) {
	JS_FreeRuntime (this->m_runtime);
	sLog.exception ("ScriptEngine: Failed to create JS context");
    }

    this->m_globalThis = JS_GetGlobalObject (this->m_context);

    this->m_adapters = {
	.vec4 = std::unique_ptr<Adapters::VectorAdapter<4>> (new Adapters::VectorAdapter<4> (*this)),
	.vec3 = std::unique_ptr<Adapters::VectorAdapter<3>> (new Adapters::VectorAdapter<3> (*this)),
	.vec2 = std::unique_ptr<Adapters::VectorAdapter<2>> (new Adapters::VectorAdapter<2> (*this)),
	.object
	= std::unique_ptr<Adapters::ScriptableObjectAdapter> (new Adapters::ScriptableObjectAdapter (*this, "ILayer")),
    };

    this->m_engineObject = std::make_unique<EngineObject> (*this, scene);
    this->m_inputObject = std::make_unique<InputObject> (*this, scene);
    this->m_sceneObject = std::make_unique<SceneObject> (*this, scene);
    this->m_consoleObject = std::make_unique<ConsoleObject> (*this, scene);
    this->m_scriptPropertiesObject = std::make_unique<ScriptPropertiesObject> (*this, scene);

    auto wemath = std::make_unique<Modules::MathModule> (*this);
    auto wecolor = std::make_unique<Modules::ColorModule> (*this);

    this->m_modules.emplace (wemath->getName (), std::move (wemath));
    this->m_modules.emplace (wecolor->getName (), std::move (wecolor));

    JS_SetModuleLoaderFunc (this->m_runtime, nullptr, scriptengine_module_loader, this);
    // setup scene objects and other things
    this->installBuiltins ();
    // add engine to the global
    JS_DefinePropertyValueStr (
	this->m_context, this->m_globalThis, "engine", this->m_engineObject->getInstance (), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_context, this->m_globalThis, "input", this->m_inputObject->getInstance (), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_context, this->m_globalThis, "thisScene", this->m_sceneObject->getInstance (), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_context, this->m_globalThis, "console", this->m_consoleObject->getInstance (), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_context, this->m_globalThis, "shared", JS_NewObject (this->m_context), JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_context, this->m_globalThis, "Vec2", JS_DupValue (this->m_context, this->m_adapters.vec2->getConstructor ()),
	JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_context, this->m_globalThis, "Vec3", JS_DupValue (this->m_context, this->m_adapters.vec3->getConstructor ()),
	JS_PROP_ENUMERABLE
    );
    JS_DefinePropertyValueStr (
	this->m_context, this->m_globalThis, "Vec4", JS_DupValue (this->m_context, this->m_adapters.vec4->getConstructor ()),
	JS_PROP_ENUMERABLE
    );
}

ScriptEngine::~ScriptEngine () {
    this->m_unregisterMediaUpdateCallback ();
    this->m_unregisterAlbumArtUpdateCallback ();

    for (const auto& registration : this->m_audioBuffers) {
	JS_FreeValue (this->m_context, registration.left);
	JS_FreeValue (this->m_context, registration.right);
	JS_FreeValue (this->m_context, registration.average);
    }
    this->m_audioBuffers.clear ();

    JS_FreeValue (this->m_context, this->m_globalThis);

    this->m_consoleObject.reset ();
    this->m_engineObject.reset ();
    this->m_inputObject.reset ();
    this->m_sceneObject.reset ();
    this->m_scriptPropertiesObject.reset ();
    this->m_modules.clear ();
    this->m_scriptModules.clear ();

    // The vector adapters own JSValues but must stay alive until JS_FreeRuntime runs the
    // finalizers of temporal vector instances, which call back into adapter.free().
    if (this->m_adapters.vec4) {
	this->m_adapters.vec4->releaseJsValues ();
    }
    if (this->m_adapters.vec3) {
	this->m_adapters.vec3->releaseJsValues ();
    }
    if (this->m_adapters.vec2) {
	this->m_adapters.vec2->releaseJsValues ();
    }

    if (this->m_context) {
	JS_FreeContext (this->m_context);
	this->m_context = nullptr;
    }
    if (this->m_runtime) {
	JS_FreeRuntime (this->m_runtime);
	this->m_runtime = nullptr;
    }

    this->m_adapters.vec4.reset ();
    this->m_adapters.vec3.reset ();
    this->m_adapters.vec2.reset ();
    this->m_adapters.object.reset ();
}

/// Helper to check for and log JS exceptions
static void logJSException (JSContext* ctx, const char* context) {
    JSValue exc = JS_GetException (ctx);
    if (!JS_IsNull (exc) && !JS_IsUndefined (exc)) {
	const char* str = JS_ToCString (ctx, exc);
	if (str) {
	    sLog.error ("ScriptEngine [", context, "]: ", str);
	    JS_FreeCString (ctx, str);
	}
    }
    JS_FreeValue (ctx, exc);
}

void ScriptEngine::installBuiltins () {
    if (this->m_builtinsInstalled || !this->m_context) {
	return;
    }

    JSValue result = JS_Eval (
	this->m_context, SCENE_SCRIPT_BUILTINS, strlen (SCENE_SCRIPT_BUILTINS), "<scene-script-builtins>",
	JS_EVAL_TYPE_GLOBAL
    );
    if (JS_IsException (result)) {
	logJSException (this->m_context, "installBuiltins");
    }
    JS_FreeValue (this->m_context, result);
    this->m_builtinsInstalled = true;
}

// ---------------------------------------------------------------------------
// Layer-script API (Phase 2)
// ---------------------------------------------------------------------------

void ScriptEngine::ensureLayerRegistry () {
    if (this->m_layerRegistryReady || !this->m_context) {
	return;
    }
    JSContext* ctx = this->m_context;
    JSValue globalObj = JS_GetGlobalObject (ctx);
    JS_SetPropertyStr (ctx, globalObj, "__textLayers", JS_NewObject (ctx));
    JS_FreeValue (ctx, globalObj);
    this->m_layerRegistryReady = true;
}

ScriptLayerHandle ScriptEngine::createLayerScript (
    const std::string& scriptSource, std::map<std::string, UserSettingUniquePtr>& initialScriptProps,
    const std::string& initialText
) {
    if (!this->m_context) {
	sLog.error ("ScriptEngine: No JS context available");
	return kInvalidLayerHandle;
    }

    this->ensureLayerRegistry ();

    JSContext* ctx = this->m_context;
    JSValue globalObj = JS_GetGlobalObject (ctx);

    // Seed initial scriptProperties and text as temporary globals the IIFE reads.
    JSValue seedProps = JS_NewObject (ctx);

    for (auto& [name, dynVal] : initialScriptProps) {
	JS_SetPropertyStr (ctx, seedProps, name.c_str (), this->dynamicToJs (*dynVal->value));
    }

    JS_SetPropertyStr (ctx, globalObj, "__layerSeedProps", seedProps);
    JS_SetPropertyStr (ctx, globalObj, "__layerSeedText", JS_NewString (ctx, initialText.c_str ()));

    const ScriptLayerHandle id = this->m_nextLayerId++;

    // Same stripping logic as evaluate(): WE scripts come as ES6 modules but
    // QuickJS is easier to drive as plain script evaluation.
    const std::string body = stripEsModuleSyntax (scriptSource);

    // The IIFE gives every layer its own closure for top-level vars and
    // functions, so two layers that both define `function update()` or a
    // top-level `var scriptProperties` don't clobber each other. Lifecycle
    // hooks are captured into globalThis.__textLayers[id] so tick/destroy can
    // reach them later. `typeof init === 'function'` is safe even when
    // `init` was never declared — bare-identifier `typeof` never throws.
    std::ostringstream wrapper;
    wrapper
	<< "(function() {\n"
	<< "  var __id = " << id << ";\n"
	<< "  var __props = Object.assign({}, globalThis.__layerSeedProps || {});\n"
	<< "  var thisLayer = { text: String(globalThis.__layerSeedText || '') };\n"
	<< "  var thisObject = thisLayer;\n"
	<< "  var thisScene = {\n"
	<< "    get time()        { var c = globalThis.__sceneCtx; return c ? c.time : 0; },\n"
	<< "    get currentTime() { var c = globalThis.__sceneCtx; return c ? c.time : 0; },\n"
	<< "    get dt()          { var c = globalThis.__sceneCtx; return c ? c.dt   : 0; },\n"
	<< "    get fps()         { var c = globalThis.__sceneCtx; return c ? c.fps  : 60; },\n"
	<< "  };\n"
	<< "  var scene = thisScene;\n"
	// Minimal WE `engine` shim. Real Wallpaper Engine exposes a broad API
	// (media events, audio buffer, user input); we provide just enough for
	// the common built-in text scripts to run without ReferenceError.
	// `frametime` is the per-frame delta in seconds (what InsertFPS reads).
	<< "  var engine = Object.create(globalThis.engine || null, {\n"
	<< "    frametime: { get: function() { var c = globalThis.__sceneCtx; return c ? c.dt : 0; }, enumerable: true },\n"
	<< "    time:      { get: function() { var c = globalThis.__sceneCtx; return c ? c.time : 0; }, enumerable: true },\n"
	<< "  });\n"
	<< "  function __propDefault(o) {\n"
	<< "    if (o && Object.prototype.hasOwnProperty.call(o, 'value')) return o.value;\n"
	<< "    if (o && o.options && o.options.length) return o.options[0].value;\n"
	<< "    return undefined;\n"
	<< "  }\n"
	<< "  function createScriptProperties() {\n"
	<< "    var builder = {\n"
	<< "      addSlider:   function(o){ if (!(o.name in __props)) __props[o.name] = __propDefault(o); return builder; },\n"
	<< "      addCheckbox: function(o){ if (!(o.name in __props)) __props[o.name] = __propDefault(o); return builder; },\n"
	<< "      addCombo:    function(o){ if (!(o.name in __props)) __props[o.name] = __propDefault(o); return builder; },\n"
	<< "      addColor:    function(o){ if (!(o.name in __props)) __props[o.name] = __propDefault(o); return builder; },\n"
	<< "      addText:     function(o){ if (!(o.name in __props)) __props[o.name] = __propDefault(o); return builder; },\n"
	<< "      finish:      function(){ return __props; }\n"
	<< "    };\n"
	<< "    return builder;\n"
	<< "  }\n"
	<< body
	<< "\n"
	// `_tick` wraps the user's `update()` so both WE text conventions work:
	//   A) `export function update() { thisLayer.text = …; }` (mutates in place)
	//   B) `export function update(value) { …; return value; }` (returns new text)
	// We pass the current text in, and if the return value is a string we
	// adopt it as the new `thisLayer.text`. Non-string / undefined return
	// leaves `thisLayer.text` as whatever the function assigned itself.
	<< "  globalThis.__textLayers[__id] = {\n"
	<< "    thisLayer: thisLayer,\n"
	<< "    thisScene: thisScene,\n"
	<< "    _init:    (typeof init    === 'function') ? init    : null,\n"
	<< "    _destroy: (typeof destroy === 'function') ? destroy : null,\n"
	<< "    _tick:    (typeof update  === 'function')\n"
	<< "              ? function() {\n"
	<< "                  var r = update(thisLayer.text);\n"
	<< "                  if (typeof r === 'string') thisLayer.text = r;\n"
	<< "                }\n"
	<< "              : null,\n"
	<< "    _scriptProperties: (typeof scriptProperties !== 'undefined') ? scriptProperties : __props\n"
	<< "  };\n"
	<< "})();\n";

    const std::string evalScript = wrapper.str ();
    JSValue result = JS_Eval (ctx, evalScript.c_str (), evalScript.size (), "<layer-script>", JS_EVAL_TYPE_GLOBAL);

    // Unset seeds so they don't leak into the next createLayerScript call.
    JS_SetPropertyStr (ctx, globalObj, "__layerSeedProps", JS_UNDEFINED);
    JS_SetPropertyStr (ctx, globalObj, "__layerSeedText", JS_UNDEFINED);
    JS_FreeValue (ctx, globalObj);

    if (JS_IsException (result)) {
	logJSException (ctx, "createLayerScript");
	JS_FreeValue (ctx, result);
	return kInvalidLayerHandle;
    }
    JS_FreeValue (ctx, result);

    this->m_layerInitialized[id] = false;
    return id;
}

void ScriptEngine::tickObjectScript (
    ScriptLayerHandle handle, DynamicValue& value, bool angleDegrees, double time, double deltaTime, double fps
) {
    if (!this->m_context || handle == kInvalidLayerHandle) {
	return;
    }
    JSContext* ctx = this->m_context;
    JSValue globalObj = JS_GetGlobalObject (ctx);

    JSValue sceneCtx = JS_NewObject (ctx);
    JS_SetPropertyStr (ctx, sceneCtx, "time", JS_NewFloat64 (ctx, time));
    JS_SetPropertyStr (ctx, sceneCtx, "dt", JS_NewFloat64 (ctx, deltaTime));
    JS_SetPropertyStr (ctx, sceneCtx, "fps", JS_NewFloat64 (ctx, fps));
    JS_SetPropertyStr (ctx, globalObj, "__sceneCtx", sceneCtx);

    JSValue layers = JS_GetPropertyStr (ctx, globalObj, "__textLayers");
    JSValue layerObj = JS_GetPropertyUint32 (ctx, layers, static_cast<uint32_t> (handle));
    JS_FreeValue (ctx, layers);

    if (JS_IsUndefined (layerObj) || JS_IsNull (layerObj)) {
	JS_FreeValue (ctx, layerObj);
	JS_FreeValue (ctx, globalObj);
	return;
    }

    auto callHook = [&] (const char* prop, const char* tag) {
	JSValue fn = JS_GetPropertyStr (ctx, layerObj, prop);
	if (!JS_IsFunction (ctx, fn)) {
	    JS_FreeValue (ctx, fn);
	    return;
	}

	JSValue arg = angleDegrees ? this->dynamicToJsDegrees (value) : this->dynamicToJs (value);
	JSValue ret = JS_Call (ctx, fn, layerObj, 1, &arg);
	JS_FreeValue (ctx, arg);
	JS_FreeValue (ctx, fn);

	if (JS_IsException (ret)) {
	    logJSException (ctx, tag);
	    JS_FreeValue (ctx, ret);
	    return;
	}
	if (!JS_IsUndefined (ret)) {
	    if (angleDegrees) {
		this->updateAngleValue (value, ret);
	    } else {
		this->updateDynamicValue (value, ret);
	    }
	}
	JS_FreeValue (ctx, ret);
    };

    auto it = this->m_layerInitialized.find (handle);
    if (it != this->m_layerInitialized.end () && !it->second) {
	callHook ("_init", "layer.init");
	it->second = true;
    }
    callHook ("_tick", "layer.update");

    JS_FreeValue (ctx, layerObj);
    JS_FreeValue (ctx, globalObj);
}

void ScriptEngine::tickLayer (ScriptLayerHandle handle, double time, double deltaTime, double fps) {
    if (!this->m_context || handle == kInvalidLayerHandle) {
	return;
    }
    JSContext* ctx = this->m_context;
    JSValue globalObj = JS_GetGlobalObject (ctx);

    JSValue sceneCtx = JS_NewObject (ctx);
    JS_SetPropertyStr (ctx, sceneCtx, "time", JS_NewFloat64 (ctx, time));
    JS_SetPropertyStr (ctx, sceneCtx, "dt", JS_NewFloat64 (ctx, deltaTime));
    JS_SetPropertyStr (ctx, sceneCtx, "fps", JS_NewFloat64 (ctx, fps));
    JS_SetPropertyStr (ctx, globalObj, "__sceneCtx", sceneCtx);

    JSValue layers = JS_GetPropertyStr (ctx, globalObj, "__textLayers");
    JSValue layerObj = JS_GetPropertyUint32 (ctx, layers, static_cast<uint32_t> (handle));
    JS_FreeValue (ctx, layers);

    if (JS_IsUndefined (layerObj) || JS_IsNull (layerObj)) {
	JS_FreeValue (ctx, layerObj);
	JS_FreeValue (ctx, globalObj);
	return;
    }

    auto callHook = [&] (const char* prop, const char* tag) {
	JSValue fn = JS_GetPropertyStr (ctx, layerObj, prop);
	if (JS_IsFunction (ctx, fn)) {
	    JSValue ret = JS_Call (ctx, fn, layerObj, 0, nullptr);
	    if (JS_IsException (ret)) {
		logJSException (ctx, tag);
	    }
	    JS_FreeValue (ctx, ret);
	}
	JS_FreeValue (ctx, fn);
    };

    auto it = this->m_layerInitialized.find (handle);
    if (it != this->m_layerInitialized.end () && !it->second) {
	callHook ("_init", "layer.init");
	it->second = true;
    }
    callHook ("_tick", "layer.update");

    JS_FreeValue (ctx, layerObj);
    JS_FreeValue (ctx, globalObj);
}

std::string ScriptEngine::layerText (ScriptLayerHandle handle) {
    if (!this->m_context || handle == kInvalidLayerHandle) {
	return {};
    }
    JSContext* ctx = this->m_context;
    JSValue globalObj = JS_GetGlobalObject (ctx);
    JSValue layers = JS_GetPropertyStr (ctx, globalObj, "__textLayers");
    JSValue layerObj = JS_GetPropertyUint32 (ctx, layers, static_cast<uint32_t> (handle));

    std::string result;
    if (!JS_IsUndefined (layerObj) && !JS_IsNull (layerObj)) {
	JSValue thisLayer = JS_GetPropertyStr (ctx, layerObj, "thisLayer");
	JSValue textVal = JS_GetPropertyStr (ctx, thisLayer, "text");
	if (!JS_IsUndefined (textVal) && !JS_IsNull (textVal)) {
	    const char* cstr = JS_ToCString (ctx, textVal);
	    if (cstr) {
		result.assign (cstr);
		JS_FreeCString (ctx, cstr);
	    }
	}
	JS_FreeValue (ctx, textVal);
	JS_FreeValue (ctx, thisLayer);
    }

    JS_FreeValue (ctx, layerObj);
    JS_FreeValue (ctx, layers);
    JS_FreeValue (ctx, globalObj);
    return result;
}

void ScriptEngine::destroyLayer (ScriptLayerHandle handle) {
    if (!this->m_context || handle == kInvalidLayerHandle) {
	return;
    }
    JSContext* ctx = this->m_context;
    JSValue globalObj = JS_GetGlobalObject (ctx);
    JSValue layers = JS_GetPropertyStr (ctx, globalObj, "__textLayers");
    JSValue layerObj = JS_GetPropertyUint32 (ctx, layers, static_cast<uint32_t> (handle));

    if (!JS_IsUndefined (layerObj) && !JS_IsNull (layerObj)) {
	JSValue fn = JS_GetPropertyStr (ctx, layerObj, "_destroy");
	if (JS_IsFunction (ctx, fn)) {
	    JSValue ret = JS_Call (ctx, fn, layerObj, 0, nullptr);
	    if (JS_IsException (ret)) {
		logJSException (ctx, "layer.destroy");
	    }
	    JS_FreeValue (ctx, ret);
	}
	JS_FreeValue (ctx, fn);
    }
    JS_FreeValue (ctx, layerObj);
    JS_FreeValue (ctx, layers);
    JS_FreeValue (ctx, globalObj);

    // Remove the entry from globalThis.__textLayers so GC can reclaim its closures.
    const std::string delScript = "delete globalThis.__textLayers[" + std::to_string (handle) + "];";
    JSValue delResult = JS_Eval (ctx, delScript.c_str (), delScript.size (), "<layer-destroy>", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException (delResult)) {
	logJSException (ctx, "layer.destroy.delete");
    }
    JS_FreeValue (ctx, delResult);

    this->m_layerInitialized.erase (handle);
}

JSValue ScriptEngine::call (JSValue module, int argc, JSValue argv[], const char* name) {
    // check if there's an update method and run it
    JSValue function = JS_GetPropertyStr (this->m_context, module, name);
    ScopeGuard guard ([&] () { JS_FreeValue (this->m_context, function); });

    if (!JS_IsFunction (this->m_context, function)) {
	return JS_UNDEFINED;
    }

    return JS_Call (this->m_context, function, module, argc, argv);
}

JSValue ScriptEngine::registerAudioBuffers (const int resolution) {
    if (!this->m_context) {
	return JS_UNDEFINED;
    }

    if (resolution != 16 && resolution != 32 && resolution != 64) {
	JS_ThrowRangeError (this->m_context, "Audio resolution must be 16, 32 or 64");
	return JS_EXCEPTION;
    }

    JSContext* ctx = this->m_context;
    JSValue left = JS_NewArray (ctx);
    JSValue right = JS_NewArray (ctx);
    JSValue average = JS_NewArray (ctx);

    if (JS_IsException (left) || JS_IsException (right) || JS_IsException (average)) {
	JS_FreeValue (ctx, left);
	JS_FreeValue (ctx, right);
	JS_FreeValue (ctx, average);
	return JS_EXCEPTION;
    }

    for (int band = 0; band < resolution; ++band) {
	JS_SetPropertyUint32 (ctx, left, band, JS_NewFloat64 (ctx, 0.0));
	JS_SetPropertyUint32 (ctx, right, band, JS_NewFloat64 (ctx, 0.0));
	JS_SetPropertyUint32 (ctx, average, band, JS_NewFloat64 (ctx, 0.0));
    }

    JSValue result = JS_NewObject (ctx);
    JS_SetPropertyStr (ctx, result, "left", JS_DupValue (ctx, left));
    JS_SetPropertyStr (ctx, result, "right", JS_DupValue (ctx, right));
    JS_SetPropertyStr (ctx, result, "average", JS_DupValue (ctx, average));

    this->m_audioBuffers.push_back (
	AudioBufferRegistration {
	    .left = left,
	    .right = right,
	    .average = average,
	    .resolution = resolution,
	}
    );

    return result;
}

void ScriptEngine::updateAudioBuffers () {
    if (this->m_audioBuffers.empty () || !this->m_context) {
	return;
    }

    const auto& recorder = this->m_scene.getAudioContext ().getRecorder ();
    JSContext* ctx = this->m_context;

    for (const auto& registration : this->m_audioBuffers) {
	const float* left = nullptr;
	const float* right = nullptr;

	switch (registration.resolution) {
	    case 16:
		left = recorder.audio16[0];
		right = recorder.audio16[1];
		break;
	    case 32:
		left = recorder.audio32[0];
		right = recorder.audio32[1];
		break;
	    default:
		left = recorder.audio64[0];
		right = recorder.audio64[1];
		break;
	}

	for (int band = 0; band < registration.resolution; ++band) {
	    JS_SetPropertyUint32 (ctx, registration.left, band, JS_NewFloat64 (ctx, left[band]));
	    JS_SetPropertyUint32 (ctx, registration.right, band, JS_NewFloat64 (ctx, right[band]));
	    JS_SetPropertyUint32 (
		ctx, registration.average, band, JS_NewFloat64 (ctx, 0.5f * (left[band] + right[band]))
	    );
	}
    }
}

ScriptLayerHandle ScriptEngine::createObjectScript (
    const std::string& source, std::map<std::string, UserSettingUniquePtr>& properties, ScriptableObject& object
) {
    if (!this->m_context) {
	return kInvalidLayerHandle;
    }

    this->ensureLayerRegistry ();

    JSContext* ctx = this->m_context;
    JSValue globalObj = JS_GetGlobalObject (ctx);

    JSValue seedProps = JS_NewObject (ctx);
    for (auto& [name, setting] : properties) {
	if (setting == nullptr || setting->value == nullptr) {
	    continue;
	}
	JS_SetPropertyStr (ctx, seedProps, name.c_str (), this->dynamicToJs (*setting->value));
    }
    JS_SetPropertyStr (ctx, globalObj, "__objectSeedProps", seedProps);
    JS_SetPropertyStr (ctx, globalObj, "__objectSeedLayer", this->m_adapters.object->instantiate (object));

    const ScriptLayerHandle id = this->m_nextLayerId++;

    // Same stripping logic as evaluate(): WE scripts come as ES6 modules but
    // QuickJS is easier to drive as plain script evaluation.
    const std::string body = stripEsModuleSyntax (source);

    std::ostringstream wrapper;
    wrapper
	<< "(function() {\n"
	<< "  var __id = " << id << ";\n"
	<< "  var __scriptProps = Object.assign({}, globalThis.__objectSeedProps || {});\n"
	<< "  var __sceneCtx = globalThis.__sceneCtx;\n"
	<< "  var thisLayer = globalThis.__objectSeedLayer;\n"
	<< "  var thisObject = thisLayer;\n"
	<< "  var thisScene = globalThis.thisScene;\n"
	<< "  var scene = thisScene;\n"
	<< "  var engine = Object.create(globalThis.engine || null, {\n"
	<< "    frametime: { get: function() { var c = globalThis.__sceneCtx; return c ? c.dt : 0; }, enumerable: true },\n"
	<< "    time:      { get: function() { var c = globalThis.__sceneCtx; return c ? c.time : 0; }, enumerable: true },\n"
	<< "  });\n"
	<< "  function __propDefault(o) {\n"
	<< "    if (o && Object.prototype.hasOwnProperty.call(o, 'value')) return o.value;\n"
	<< "    if (o && o.options && o.options.length) return o.options[0].value;\n"
	<< "    return undefined;\n"
	<< "  }\n"
	<< "  function createScriptProperties() {\n"
	<< "    var builder = {\n"
	<< "      addSlider:   function(o){ if (!(o.name in __scriptProps)) __scriptProps[o.name] = __propDefault(o); return builder; },\n"
	<< "      addCheckbox: function(o){ if (!(o.name in __scriptProps)) __scriptProps[o.name] = __propDefault(o); return builder; },\n"
	<< "      addCombo:    function(o){ if (!(o.name in __scriptProps)) __scriptProps[o.name] = __propDefault(o); return builder; },\n"
	<< "      addColor:    function(o){ if (!(o.name in __scriptProps)) __scriptProps[o.name] = __propDefault(o); return builder; },\n"
	<< "      addText:     function(o){ if (!(o.name in __scriptProps)) __scriptProps[o.name] = __propDefault(o); return builder; },\n"
	<< "      finish:      function(){ return __scriptProps; }\n"
	<< "    };\n"
	<< "    return builder;\n"
	<< "  }\n"
	<< body
	<< "\n"
	<< "  globalThis.__textLayers[__id] = {\n"
	<< "    thisLayer: thisLayer,\n"
	<< "    thisScene: thisScene,\n"
	<< "    _init:    (typeof init    === 'function') ? function(v){ return init(v); } : null,\n"
	<< "    _destroy: (typeof destroy === 'function') ? function(){ destroy(); } : null,\n"
	<< "    _tick:    (typeof update  === 'function') ? function(v){ return update(v); } : null,\n"
	<< "    mediaPropertiesChanged: (typeof mediaPropertiesChanged === 'function') ? mediaPropertiesChanged : null,\n"
	<< "    mediaPlaybackChanged:   (typeof mediaPlaybackChanged   === 'function') ? mediaPlaybackChanged   : null,\n"
	<< "    mediaTimelineChanged:   (typeof mediaTimelineChanged   === 'function') ? mediaTimelineChanged   : null,\n"
	<< "    mediaThumbnailChanged:  (typeof mediaThumbnailChanged  === 'function') ? mediaThumbnailChanged  : null,\n"
	<< "    _scriptProperties: (typeof scriptProperties !== 'undefined') ? scriptProperties : __scriptProps\n"
	<< "  };\n"
	<< "})();\n";

    const std::string evalScript = wrapper.str ();
    JSValue result = JS_Eval (ctx, evalScript.c_str (), evalScript.size (), "<object-script>", JS_EVAL_TYPE_GLOBAL);

    JS_SetPropertyStr (ctx, globalObj, "__objectSeedProps", JS_UNDEFINED);
    JS_SetPropertyStr (ctx, globalObj, "__objectSeedLayer", JS_UNDEFINED);
    JS_FreeValue (ctx, globalObj);

    if (JS_IsException (result)) {
	logJSException (ctx, "createObjectScript");
	JS_FreeValue (ctx, result);
	return kInvalidLayerHandle;
    }
    JS_FreeValue (ctx, result);

    this->m_layerInitialized[id] = false;
    return id;
}

void ScriptEngine::queueScript (
    const std::string& key, DynamicValue& currentValue, ScriptableObject& object, bool angleDegrees
) {
    const auto source = currentValue.getScriptSource ();

    if (!source.has_value ()) {
	return;
    }

    if (this->m_scriptModules.contains (key)) {
	return;
    }

    const ScriptLayerHandle handle = this->createObjectScript (*source, currentValue.getProperties (), object);
    if (handle == kInvalidLayerHandle) {
	return;
    }

    this->m_scriptModules.emplace (
	key,
	LoadedModule {
	    .value = currentValue,
	    .handle = handle,
	    .angleDegrees = angleDegrees,
	}
    );
}

void ScriptEngine::tick () {
    // refresh live audio spectrum objects scripts may be reading
    this->updateAudioBuffers ();

    // run intervals
    this->m_engineObject->tick ();

    const float deltaTime = g_Time - g_TimeLast;
    const float fps = deltaTime > 0.0f ? 1.0f / deltaTime : 60.0f;

    // run all SceneScript update methods
    for (const auto& module : this->m_scriptModules | std::views::values) {
	this->tickObjectScript (module.handle, module.value, module.angleDegrees, g_Time, deltaTime, fps);
    }
}

void ScriptEngine::notifyMediaUpdate (const Media::MediaSource::MediaInfo& media) {
    JSContext* ctx = this->m_context;

    DynamicValue primaryColorValue (glm::vec3 (0.12f, 0.12f, 0.12f));
    DynamicValue secondaryColorValue (glm::vec3 (0.0f, 0.0f, 0.0f));
    DynamicValue tertiaryColorValue (glm::vec3 (0.25f, 0.25f, 0.25f));
    DynamicValue highContrastColorValue (glm::vec3 (1.0f, 1.0f, 1.0f));

    // TODO: PROCESS THESE COLORS INSTEAD OF HARDCODING THEM
    JSValue primaryColor = this->m_adapters.vec3->instantiate (primaryColorValue, true);
    JSValue secondaryColor = this->m_adapters.vec3->instantiate (secondaryColorValue, true);
    JSValue tertiaryColor = this->m_adapters.vec3->instantiate (tertiaryColorValue, true);
    JSValue highContrastColor = this->m_adapters.vec3->instantiate (highContrastColorValue, true);

    JSValue propertiesEvent = JS_NewObject (ctx);

    // set properties
    JS_SetPropertyStr (ctx, propertiesEvent, "title", JS_NewString (ctx, media.title.c_str ()));
    JS_SetPropertyStr (ctx, propertiesEvent, "artist", JS_NewString (ctx, media.artist.c_str ()));
    JS_SetPropertyStr (ctx, propertiesEvent, "albumTitle", JS_NewString (ctx, media.album.c_str ()));

    JSValue playbackEvent = JS_NewObject (ctx);

    JS_SetPropertyStr (ctx, playbackEvent, "state", JS_NewInt32 (ctx, media.playbackState));

    JSValue mediaTimelineEvent = JS_NewObject (ctx);

    JS_SetPropertyStr (ctx, mediaTimelineEvent, "position", JS_NewFloat64 (ctx, media.position));
    JS_SetPropertyStr (ctx, mediaTimelineEvent, "duration", JS_NewFloat64 (ctx, media.duration));

    JSValue mediaThumbnailEvent = JS_NewObject (ctx);

    JS_SetPropertyStr (ctx, mediaThumbnailEvent, "hasThumbnail", JS_NewBool (ctx, media.url.has_value ()));
    JS_SetPropertyStr (ctx, mediaThumbnailEvent, "primaryColor", primaryColor);
    JS_SetPropertyStr (ctx, mediaThumbnailEvent, "secondaryColor", secondaryColor);
    JS_SetPropertyStr (ctx, mediaThumbnailEvent, "tertiaryColor", tertiaryColor);
    JS_SetPropertyStr (ctx, mediaThumbnailEvent, "highContrastColor", highContrastColor);

    JSValue propertiesArgs[] = { propertiesEvent };
    JSValue playbackArgs[] = { playbackEvent };
    JSValue mediaTimelineArgs[] = { mediaTimelineEvent };
    JSValue mediaThumbnailArgs[] = { mediaThumbnailEvent };

    JSValue layers = JS_GetPropertyStr (ctx, this->m_globalThis, "__textLayers");

    for (const auto& module : this->m_scriptModules | std::views::values) {
	JSValue layerObj = JS_GetPropertyUint32 (ctx, layers, static_cast<uint32_t> (module.handle));
	if (JS_IsUndefined (layerObj) || JS_IsNull (layerObj)) {
	    JS_FreeValue (ctx, layerObj);
	    continue;
	}

	const struct {
	    const char* name;
	    JSValue* args;
	} hooks[] = {
	    { "mediaPropertiesChanged", propertiesArgs },
	    { "mediaPlaybackChanged", playbackArgs },
	    { "mediaTimelineChanged", mediaTimelineArgs },
	    { "mediaThumbnailChanged", mediaThumbnailArgs },
	};

	for (const auto& hook : hooks) {
	    JSValue fn = JS_GetPropertyStr (ctx, layerObj, hook.name);
	    if (JS_IsFunction (ctx, fn)) {
		JSValue result = JS_Call (ctx, fn, layerObj, 1, hook.args);
		if (JS_IsException (result)) {
		    logJSException (ctx, hook.name);
		}
		JS_FreeValue (ctx, result);
	    }
	    JS_FreeValue (ctx, fn);
	}

	JS_FreeValue (ctx, layerObj);
    }

    JS_FreeValue (ctx, layers);

    // free all created objects as we don't keep a ref to them anymore
    JS_FreeValue (ctx, propertiesEvent);
    JS_FreeValue (ctx, playbackEvent);
    JS_FreeValue (ctx, mediaTimelineEvent);
    JS_FreeValue (ctx, mediaThumbnailEvent);
}