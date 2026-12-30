#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Scripting/ScriptValue.h"

using WallpaperEngine::Scripting::applyScriptNumber;
using WallpaperEngine::Scripting::kDegreesToRadians;
using WallpaperEngine::Scripting::kRadiansToDegrees;
using WallpaperEngine::Data::Model::DynamicValue;
using Catch::Approx;

TEST_CASE ("Scalar script results preserve vector property types") {
    DynamicValue scale (glm::vec3 (0.5f, 0.25f, 0.75f));
    applyScriptNumber (scale, 1.2);
    CHECK (scale.getType () == DynamicValue::Vec3);
    CHECK (scale.getVec3 ().x == Approx (1.2f));
    CHECK (scale.getVec3 ().y == Approx (1.2f));
    CHECK (scale.getVec3 ().z == Approx (1.2f));

    // The next frame must still receive a Vec3 rather than a bare number.
    applyScriptNumber (scale, 0.8);
    CHECK (scale.getType () == DynamicValue::Vec3);

    DynamicValue vec2 (glm::vec2 (1.0f));
    applyScriptNumber (vec2, 2.0);
    CHECK (vec2.getType () == DynamicValue::Vec2);
    CHECK (vec2.getVec2 ().y == Approx (2.0f));

    DynamicValue vec4 (glm::vec4 (1.0f));
    applyScriptNumber (vec4, 3.0);
    CHECK (vec4.getType () == DynamicValue::Vec4);
    CHECK (vec4.getVec4 ().w == Approx (3.0f));
}

TEST_CASE ("Scalar script results keep scalar property types") {
    DynamicValue floatValue (0.0f);
    applyScriptNumber (floatValue, 2.5);
    CHECK (floatValue.getType () == DynamicValue::Float);
    CHECK (floatValue.getFloat () == Approx (2.5f));

    DynamicValue intValue (0);
    applyScriptNumber (intValue, 4.9);
    CHECK (intValue.getType () == DynamicValue::Int);
    CHECK (intValue.getInt () == 4);

    DynamicValue boolValue (false);
    applyScriptNumber (boolValue, 1.0);
    CHECK (boolValue.getType () == DynamicValue::Boolean);
    CHECK (boolValue.getBool ());
}

TEST_CASE ("SceneScript angles convert between degrees and radians") {
    CHECK (180.0f * kDegreesToRadians == Approx (3.14159265f).margin (1e-5f));
    CHECK (90.0f * kDegreesToRadians == Approx (1.57079633f).margin (1e-5f));
    CHECK (180.0f / kRadiansToDegrees == Approx (3.14159265f).margin (1e-5f));
}
