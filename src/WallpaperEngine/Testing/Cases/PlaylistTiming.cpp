#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Application/ApplicationContext.h"

using WallpaperEngine::Application::ApplicationContext;

TEST_CASE ("Playlist delay honours the requested time unit") {
    CHECK (ApplicationContext::playlistDelaySeconds (15, "seconds") == 15);
    CHECK (ApplicationContext::playlistDelaySeconds (15, "sec") == 15);
    CHECK (ApplicationContext::playlistDelaySeconds (15, "S") == 15);
    CHECK (ApplicationContext::playlistDelaySeconds (15, "minutes") == 15 * 60);
    CHECK (ApplicationContext::playlistDelaySeconds (15, "m") == 15 * 60);
    CHECK (ApplicationContext::playlistDelaySeconds (2, "hours") == 2 * 3600);
    CHECK (ApplicationContext::playlistDelaySeconds (2, "h") == 2 * 3600);
}

TEST_CASE ("Playlist delay defaults to minutes and never becomes zero") {
    CHECK (ApplicationContext::playlistDelaySeconds (15, "") == 15 * 60);
    CHECK (ApplicationContext::playlistDelaySeconds (15, "fortnights") == 15 * 60);
    CHECK (ApplicationContext::playlistDelaySeconds (0, "seconds") == 1);
    CHECK (ApplicationContext::playlistDelaySeconds (0, "minutes") == 1);
}
