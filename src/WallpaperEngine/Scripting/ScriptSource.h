#pragma once

#include <cctype>
#include <string>

namespace WallpaperEngine::Scripting {
/**
 * Removes ES module `export` keywords and `'use strict'` directives so workshop
 * script bodies can be evaluated as plain script inside the layer IIFE. Some
 * Workshop scripts separate `export` from the declaration with a non-breaking
 * space (U+00A0), which the previous literal string replace missed.
 */
inline std::string stripEsModuleSyntax (std::string body) {
    const auto isIdentifierChar = [] (unsigned char c) {
	return std::isalnum (c) || c == '_' || c == '$' || c >= 0x80;
    };
    const auto skipSpace = [&] (size_t pos) {
	while (pos < body.size ()) {
	    const unsigned char c = static_cast<unsigned char> (body[pos]);

	    if (std::isspace (c)) {
		++pos;
		continue;
	    }
	    if (c == 0xC2 && pos + 1 < body.size () && static_cast<unsigned char> (body[pos + 1]) == 0xA0) {
		pos += 2;
		continue;
	    }
	    if (c == 0xE2 && pos + 2 < body.size () && static_cast<unsigned char> (body[pos + 1]) == 0x80
		&& static_cast<unsigned char> (body[pos + 2]) >= 0x80
		&& static_cast<unsigned char> (body[pos + 2]) <= 0x8A) {
		pos += 3;
		continue;
	    }
	    if (c == 0xE2 && pos + 2 < body.size () && static_cast<unsigned char> (body[pos + 1]) == 0x80
		&& static_cast<unsigned char> (body[pos + 2]) == 0xAF) {
		pos += 3;
		continue;
	    }
	    if (c == 0xE3 && pos + 2 < body.size () && static_cast<unsigned char> (body[pos + 1]) == 0x80
		&& static_cast<unsigned char> (body[pos + 2]) == 0x80) {
		pos += 3;
		continue;
	    }
	    break;
	}
	return pos;
    };

    size_t pos = 0;
    while ((pos = body.find ("export", pos)) != std::string::npos) {
	const bool leftBoundary = pos == 0 || !isIdentifierChar (static_cast<unsigned char> (body[pos - 1]));
	const size_t after = pos + 6;
	const size_t next = after < body.size () ? skipSpace (after) : after;
	const bool rightBoundary
	    = after >= body.size () || next > after || body[after] == '{' || body[after] == '*';

	if (!leftBoundary || !rightBoundary) {
	    pos = after;
	    continue;
	}

	body.erase (pos, next - pos);
    }

    for (const char* directive : { "'use strict';", "\"use strict\";" }) {
	const std::string text = directive;
	size_t at = 0;
	while ((at = body.find (text, at)) != std::string::npos) {
	    body.erase (at, text.size ());
	}
    }

    return body;
}
} // namespace WallpaperEngine::Scripting
