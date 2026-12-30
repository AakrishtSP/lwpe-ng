#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Assets/AssetLocator.h"
#include "WallpaperEngine/FileSystem/Container.h"

using namespace WallpaperEngine::Assets;
using namespace WallpaperEngine::FileSystem;

TEST_CASE ("Virtual adapter returns a fresh stream for every open") {
    Container container;
    container.getVFS ().add ("shaders/test.frag", "first");

    CHECK (container.readString ("shaders/test.frag") == "first");
    CHECK (container.readString ("shaders/test.frag") == "first");
}

TEST_CASE ("AssetLocator generated virtual files can be read more than once") {
    AssetLocator locator (std::make_unique<Container> ());
    locator.addVirtualFile ("shaders/effects/generated.frag", "generated source");

    CHECK (locator.fragmentShader ("effects/generated") == "generated source");
    CHECK (locator.fragmentShader ("effects/generated") == "generated source");
}
