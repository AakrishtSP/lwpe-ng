#include "ScriptableObject.h"

#include "ScriptEngine.h"
#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Utils/ScopeGuard.h"

#include <ranges>

using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Scripting;

ScriptableObject::ScriptableObject (Wallpapers::CScene& scene, const Object& object) : CObject (scene, object) {
    // register common dynamic values
    this->registerProperty ("origin", *object.origin->value);
    this->registerProperty ("scale", *object.groupScale->value);
    this->registerProperty ("angles", *object.groupAngles->value);
    this->registerProperty ("visible", *object.groupVisible->value);
}

ScriptableObject::~ScriptableObject () = default;

DynamicValue& ScriptableObject::getProperty (const std::string& name) {
    const auto it = this->m_properties.find (name);

    if (it != this->m_properties.end ()) {
	return it->second.value;
    }

    // SceneScript layers can carry script-only properties (alignment, etc.) that have no
    // renderer backing; keep them in a per-object store so reads and writes still work.
    auto& value = this->m_extraProperties[name];
    if (value == nullptr) {
	value = std::make_unique<DynamicValue> ();
    }

    return *value;
}

const std::map<std::string, ScriptableObject::PropertyEntry>& ScriptableObject::getProperties () const {
    return this->m_properties;
}

void ScriptableObject::registerProperty (const std::string& name, DynamicValue& value) {
    const std::string key = name + "_" + std::to_string (this->getId ());

    // Derived objects (CImage, ...) register the properties their renderer actually reads
    // after the base ObjectData ones; the later registration must win for SceneScript writes.
    this->m_properties.erase (name);
    this->m_properties.emplace (name, PropertyEntry { .key = key, .value = value });

    this->getScene ().getScriptEngine ().queueScript (key, value, *this, name == "angles");
}
