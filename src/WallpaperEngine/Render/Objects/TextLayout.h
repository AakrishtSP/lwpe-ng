#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <glm/vec2.hpp>

namespace WallpaperEngine::Render::Objects {
/**
 * Decodes UTF-8 into Unicode code points. Wallpaper Engine text scripts can
 * return CJK and other non-ASCII strings; iterating raw bytes rendered each
 * UTF-8 byte as a separate Latin-1 glyph.
 */
inline std::vector<uint32_t> decodeUtf8 (const std::string& text) {
    std::vector<uint32_t> result;
    result.reserve (text.size ());

    size_t i = 0;
    while (i < text.size ()) {
	const unsigned char c = static_cast<unsigned char> (text[i]);
	size_t extra = 0;
	uint32_t cp = 0;

	if (c < 0x80) {
	    cp = c;
	} else if ((c & 0xE0) == 0xC0) {
	    cp = c & 0x1F;
	    extra = 1;
	} else if ((c & 0xF0) == 0xE0) {
	    cp = c & 0x0F;
	    extra = 2;
	} else if ((c & 0xF8) == 0xF0) {
	    cp = c & 0x07;
	    extra = 3;
	} else {
	    result.push_back (0xFFFD);
	    ++i;
	    continue;
	}

	if (i + extra >= text.size ()) {
	    result.push_back (0xFFFD);
	    break;
	}

	bool valid = true;
	for (size_t j = 1; j <= extra; ++j) {
	    const unsigned char next = static_cast<unsigned char> (text[i + j]);
	    if ((next & 0xC0) != 0x80) {
		valid = false;
		break;
	    }
	    cp = (cp << 6) | (next & 0x3F);
	}

	if (!valid) {
	    result.push_back (0xFFFD);
	    ++i;
	    continue;
	}

	result.push_back (cp);
	i += extra + 1;
    }

    return result;
}

/**
 * Computes the top-left corner of the text block relative to the text object's
 * origin. The object's origin is the centre of its `size` box and local +y
 * points down the screen, matching text glyph rasterization.
 */
inline glm::vec2 computeTextOrigin (
    const glm::vec2& content, const glm::vec2& box, const glm::vec2& padding, const std::string& horizontalAlign,
    const std::string& verticalAlign
) {
    glm::vec2 result;

    if (horizontalAlign.find ("left") != std::string::npos) {
	result.x = -box.x * 0.5f + padding.x;
    } else if (horizontalAlign.find ("right") != std::string::npos) {
	result.x = box.x * 0.5f - padding.x - content.x;
    } else {
	result.x = -content.x * 0.5f;
    }

    if (verticalAlign.find ("top") != std::string::npos) {
	result.y = -box.y * 0.5f + padding.y;
    } else if (verticalAlign.find ("bottom") != std::string::npos) {
	result.y = box.y * 0.5f - padding.y - content.y;
    } else {
	result.y = -content.y * 0.5f;
    }

    return result;
}
} // namespace WallpaperEngine::Render::Objects
