#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "WallpaperEngine/Application/ApplicationContext.h"

using WallpaperEngine::Application::ApplicationContext;

namespace {
ApplicationContext makeContext () {
    char arg0[] = "lwpe";
    char* argv[] = { arg0 };
    return ApplicationContext (1, argv);
}
} // namespace

TEST_CASE ("Scene background matching: default and per-screen paths") {
    auto context = makeContext ();
    context.settings.general.defaultBackground = "/tmp/scene-a";
    context.settings.general.screenBackgrounds["eDP-1"] = "/tmp/scene-a";
    context.settings.general.screenBackgrounds["HDMI-A-1"] = "";

    CHECK (context.screensUseBackground ({ "eDP-1", "HDMI-A-1" }, "/tmp/scene-a"));
    CHECK_FALSE (context.screensUseBackground ({ "default" }, "/tmp/scene-b"));
    CHECK (context.screensUseBackground ({ "default" }, "/tmp/scene-a"));

    context.settings.general.screenBackgrounds["HDMI-A-1"] = "/tmp/scene-b";
    CHECK_FALSE (context.screensUseBackground ({ "eDP-1", "HDMI-A-1" }, "/tmp/scene-a"));
    CHECK_FALSE (context.screensUseBackground ({}, "/tmp/scene-a"));
}

TEST_CASE ("Scene background matching: span groups use their own background or default") {
    auto context = makeContext ();
    context.settings.general.defaultBackground = "/tmp/fallback";

    ApplicationContext::SpanGroup group;
    group.screens = { "eDP-1", "HDMI-A-1" };
    group.background = "/tmp/span";
    context.settings.general.spanGroups.push_back (group);

    CHECK (context.screensUseBackground ({ "span:eDP-1" }, "/tmp/span"));
    CHECK_FALSE (context.screensUseBackground ({ "span:eDP-1" }, "/tmp/fallback"));

    context.settings.general.spanGroups[0].background.clear ();
    CHECK (context.screensUseBackground ({ "span:eDP-1" }, "/tmp/fallback"));
}
