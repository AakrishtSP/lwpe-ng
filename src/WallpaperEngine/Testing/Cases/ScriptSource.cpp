#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Scripting/ScriptSource.h"

using WallpaperEngine::Scripting::stripEsModuleSyntax;

TEST_CASE ("Script source strips ES module export keywords") {
    const auto result = stripEsModuleSyntax (
	"'use strict';\nexport var scriptProperties = createScriptProperties().finish();\n"
	"export function update(value) { return value; }\n"
	"const exported = 1;\n"
    );

    CHECK (result.find ("'use strict'") == std::string::npos);
    CHECK (result.find ("export var") == std::string::npos);
    CHECK (result.find ("export function") == std::string::npos);
    CHECK (result.find ("var scriptProperties") != std::string::npos);
    CHECK (result.find ("function update") != std::string::npos);
    CHECK (result.find ("const exported") != std::string::npos);
}

TEST_CASE ("Script source strips export separated by a non-breaking space") {
    // Object 1342 in workshop 3521337568 uses NBSP after export.
    const std::string nbsp = "\xC2\xA0";
    const auto result = stripEsModuleSyntax (
	"export" + nbsp + "var" + nbsp + "scriptProperties" + nbsp + "=" + nbsp + "createScriptProperties();\n"
	"export" + nbsp + "function" + nbsp + "update(value)" + nbsp + "{" + nbsp + "return" + nbsp + "value;" + nbsp
	+ "}\n"
    );

    CHECK (result.find ("export") == std::string::npos);
    CHECK (result.find ("var") != std::string::npos);
    CHECK (result.find ("function") != std::string::npos);
}
