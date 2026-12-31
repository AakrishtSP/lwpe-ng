#include <catch2/catch_test_macros.hpp>

#include <string>

#include "WallpaperEngine/Application/ShellCompletions.h"

using namespace WallpaperEngine::Application;

TEST_CASE ("Shell completions: bash, zsh and fish scripts are generated") {
    for (const std::string shell : { "bash", "zsh", "fish" }) {
	const std::string engine = ShellCompletions::generateEngine (shell);
	const std::string control = ShellCompletions::generateControl (shell);

	CHECK_FALSE (engine.empty ());
	if (shell == "fish") {
	    CHECK (engine.find ("complete -c lwpe") != std::string::npos);
	    CHECK (engine.find ("-l config") != std::string::npos);
	    CHECK (engine.find ("-l completions") != std::string::npos);
	} else {
	    CHECK (engine.find ("--config") != std::string::npos);
	    CHECK (engine.find ("--completions") != std::string::npos);
	}
	CHECK_FALSE (control.empty ());
	if (shell == "fish") {
	    CHECK (engine.find ("-l disable-smoke") != std::string::npos);
	    CHECK (engine.find ("-l disable-weather") != std::string::npos);
	    CHECK (engine.find ("-l disable-ambient-particles") != std::string::npos);
	    CHECK (engine.find ("-l disable-godrays") != std::string::npos);
	    CHECK (engine.find ("-l effect-bounds") != std::string::npos);
	    CHECK (engine.find ("-l no-shader-cache") != std::string::npos);
	} else {
	    CHECK (engine.find ("--disable-smoke") != std::string::npos);
	    CHECK (engine.find ("--disable-weather") != std::string::npos);
	    CHECK (engine.find ("--disable-ambient-particles") != std::string::npos);
	    CHECK (engine.find ("--disable-godrays") != std::string::npos);
	    CHECK (engine.find ("--effect-bounds") != std::string::npos);
	    CHECK (engine.find ("--no-shader-cache") != std::string::npos);
	}
	CHECK (control.find ("lwpectl") != std::string::npos);
	CHECK (control.find ("reload") != std::string::npos);
	CHECK (control.find ("save") != std::string::npos);
	CHECK (control.find ("scene") != std::string::npos);
	CHECK (control.find ("flip_x") != std::string::npos);
    }
    CHECK (ShellCompletions::generateEngine ("powershell").empty ());
    CHECK (ShellCompletions::generateControl ("powershell").empty ());
}
