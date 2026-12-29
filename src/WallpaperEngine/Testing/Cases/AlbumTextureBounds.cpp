#include <catch2/catch_test_macros.hpp>

#include "WallpaperEngine/Render/AlbumTexture.h"

using WallpaperEngine::Render::AlbumTexture;

TEST_CASE ("Album art texture size validation rejects invalid and overflowing dimensions") {
    CHECK (AlbumTexture::isValidImageSize (640, 480, 16384));
    CHECK_FALSE (AlbumTexture::isValidImageSize (0, 480, 16384));
    CHECK_FALSE (AlbumTexture::isValidImageSize (640, 0, 16384));
    CHECK_FALSE (AlbumTexture::isValidImageSize (16385, 1, 16384));
    CHECK_FALSE (AlbumTexture::isValidImageSize (1, 16385, 16384));

    // 32-bit byte-count overflow and GLsizei overflow must be rejected before allocation
    CHECK_FALSE (AlbumTexture::isValidImageSize (UINT32_MAX, UINT32_MAX, 0));
    CHECK_FALSE (AlbumTexture::isValidImageSize (65536, 8192, 65536)); // 2 GiB
    CHECK (AlbumTexture::isValidImageSize (32768, 16383, 32768)); // just under INT_MAX bytes
}
