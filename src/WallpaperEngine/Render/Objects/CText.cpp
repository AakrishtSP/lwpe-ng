#include "CText.h"
#include "TextLayout.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <vector>

#include <ft2build.h>
#include FT_FREETYPE_H

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "WallpaperEngine/Data/Model/DynamicValue.h"
#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/UserSetting.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/Camera.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Scripting/ScriptEngine.h"

using namespace WallpaperEngine::Render::Objects;

namespace {
// TODO: Phase 2 – load font from wallpaper's materials/fonts/ using AssetLocator
// Phase 1 uses a system font instead of the font shipped by the wallpaper.
// Wallpaper Engine bundles .ttf files in `materials/fonts/`; wiring those in
// is deferred to Phase 2 along with dynamic/scripted text.
const std::vector<std::string> kFontCandidates = {
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/TTF/DejaVuSans.ttf",
    "/usr/share/fonts/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
};

const char* kVertexShader = R"glsl(
#version 330 core
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUV;
uniform mat4 uMVP;
out vec2 vUV;
void main() {
    vUV = aUV;
    gl_Position = uMVP * vec4(aPos, 0.0, 1.0);
}
)glsl";

const char* kFragmentShader = R"glsl(
#version 330 core
in vec2 vUV;
uniform sampler2D uTexture;
uniform vec4 uColor;
out vec4 FragColor;
void main() {
    float coverage = texture(uTexture, vUV).r;
    FragColor = vec4(uColor.rgb, uColor.a * coverage);
}
)glsl";

GLuint compileShader (GLenum type, const char* source) {
    GLuint shader = glCreateShader (type);
    glShaderSource (shader, 1, &source, nullptr);
    glCompileShader (shader);

    GLint status = GL_FALSE;
    glGetShaderiv (shader, GL_COMPILE_STATUS, &status);
    if (status != GL_TRUE) {
	char log[1024];
	glGetShaderInfoLog (shader, sizeof (log), nullptr, log);
	sLog.error ("CText shader compile failed: ", log);
	glDeleteShader (shader);
	return 0;
    }
    return shader;
}
} // namespace

CText::CText (Wallpapers::CScene& scene, const Text& text) :
    CObject (scene, text), ScriptableObject (scene, text), m_text (text) {
    this->registerProperty ("color", *text.color->value);
    this->registerProperty ("alpha", *text.alpha->value);
    this->registerProperty ("origin", *text.origin->value);
    this->registerProperty ("scale", *text.scale->value);
    this->registerProperty ("visible", *text.visible->value);
    this->registerProperty ("pointSize", *text.pointSize->value);
    this->registerProperty ("text", *text.text->value);
    this->registerProperty ("pointSize", *text.pointSize->value);
}

CText::~CText () {
    if (m_vbo != 0) {
	glDeleteBuffers (1, &m_vbo);
    }
    if (m_vao != 0) {
	glDeleteVertexArrays (1, &m_vao);
    }
    if (m_program != 0) {
	glDeleteProgram (m_program);
    }
    if (m_texture != 0) {
	glDeleteTextures (1, &m_texture);
    }
    if (m_ftFace != nullptr) {
	FT_Done_Face (m_ftFace);
    }
    if (m_ftLibrary != nullptr) {
	FT_Done_FreeType (m_ftLibrary);
    }
}

void CText::setup () {
    const bool scripted = m_text.text->value->getScriptSource ().has_value ();
    const auto& text = m_text.text->value->getString ();

    // Nothing to render and no script to produce text later → bail.
    if (text.empty () && !scripted) {
	return;
    }

    if (!initFreeType ()) {
	return;
    }

    if (!loadEmbeddedFont () && !loadSystemFont ()) {
	return;
    }

    m_requestedPixelSize = computeRequestedPixelSize ();
    m_lastPixelSize = computeEffectivePixelSize (m_requestedPixelSize);
    FT_Set_Pixel_Sizes (m_ftFace, 0, static_cast<FT_UInt> (m_lastPixelSize));

    buildShader ();
    // Scripted text may have an empty placeholder; use a single space so the
    // glyph texture has non-zero dimensions until the script produces a value.
    rebuildTextureFrom (text.empty () ? std::string (" ") : text);

    m_valid = m_texture != 0 && m_program != 0 && m_vao != 0;
}

bool CText::initFreeType () {
    if (FT_Init_FreeType (&m_ftLibrary) == 0) {
	return true;
    }
    sLog.error ("CText: FT_Init_FreeType failed for object ", m_text.name);
    return false;
}

bool CText::loadEmbeddedFont () {
    // Wallpapers packed in .pkg don't expose physical paths, so we read the font
    // into memory and use FT_New_Memory_Face. m_fontData must outlive the face.
    // `systemfont_*` references signal "use a system font"; let the fallback handle them.
    if (m_text.font.empty () || m_text.font.rfind ("systemfont_", 0) == 0) {
	return false;
    }

    try {
	auto stream = getAssetLocator ().read (m_text.font);
	stream->seekg (0, std::ios::end);
	const auto size = stream->tellg ();
	stream->seekg (0, std::ios::beg);
	m_fontData.resize (static_cast<size_t> (size));
	stream->read (reinterpret_cast<char*> (m_fontData.data ()), size);

	if (FT_New_Memory_Face (
		m_ftLibrary, m_fontData.data (), static_cast<FT_Long> (m_fontData.size ()), 0, &m_ftFace
	    )
	    == 0) {
	    return true;
	}

	sLog.error ("CText: FT_New_Memory_Face failed for '", m_text.font, "', falling back to system font");
    } catch (const std::exception& e) {
	sLog.error ("CText: cannot read font '", m_text.font, "': ", e.what (), ", falling back to system font");
    }

    m_fontData.clear ();
    return false;
}

bool CText::loadSystemFont () {
    std::string fontPath;
    for (const auto& candidate : kFontCandidates) {
	if (std::filesystem::exists (candidate)) {
	    fontPath = candidate;
	    break;
	}
    }
    if (fontPath.empty ()) {
	sLog.error ("CText: no usable system font found");
	return false;
    }
    if (FT_New_Face (m_ftLibrary, fontPath.c_str (), 0, &m_ftFace) != 0) {
	sLog.error ("CText: FT_New_Face failed for ", fontPath);
	return false;
    }
    return true;
}

namespace {
// Wallpaper Engine sizes text at about four scene pixels per point. Measured from
// the bounding "size" the editor stores for each text object: rendering its text
// with its own font, 12 of 18 objects in 5 workshop scenes match at 3.9-4.3 px per
// point (median 4.07). Sizing glyphs at one pixel per point drew all text about
// four times too small.
constexpr float kScenePixelsPerPoint = 4.0f;
// Upper bound for the glyph pixel size, far above anything real scenes use
constexpr float kMaxPixelSize = 16384.0f;
// Upper bound for one text bitmap's pixel count (16 MiB at one byte per pixel).
// The GL size limit is per side, so on its own it still allows bitmaps of
// several hundred MiB.
constexpr double kMaxTextPixels = 16.0 * 1024.0 * 1024.0;

// How much the text has to shrink to fit both limits (1 when it already fits)
float fitFactor (int width, int height, GLint maxTextureSize) {
    const double side = static_cast<double> (maxTextureSize) / static_cast<double> (std::max (width, height));
    const double area = std::sqrt (kMaxTextPixels / (static_cast<double> (width) * static_cast<double> (height)));
    return static_cast<float> (std::min ({ 1.0, side, area }));
}
} // namespace

float CText::computeRequestedPixelSize () const {
    // Glyphs are rasterized at ~4 pixels per point in the object's local space; the object's
    // own scale (applied through the model matrix in render()) then sets the on-screen size.
    // Rasterizing larger to cancel out small object scales drew scaled-down text at the wrong
    // size, so clocks and dates overlapped.
    const float pixelSize = m_text.pointSize->value->getFloat () * kScenePixelsPerPoint;

    // a negative or NaN point size (e.g. from a script) can't be converted to unsigned
    if (!(pixelSize >= 1.0f)) {
	return 1.0f;
    }
    // +inf would make the cap stretch infinite; treat it as the cap
    if (!std::isfinite (pixelSize)) {
	return kMaxPixelSize;
    }

    return pixelSize;
}

unsigned int CText::computeEffectivePixelSize (float requested) {
    return static_cast<unsigned int> (std::min (requested, kMaxPixelSize));
}

std::vector<CText::TextLine> CText::layoutLines (const std::string& text) const {
    std::vector<TextLine> lines (1);
    FT_GlyphSlot slot = m_ftFace->glyph;

    for (const uint32_t cp : decodeUtf8 (text)) {
	if (cp == '\r') {
	    continue;
	}
	if (cp == '\n') {
	    lines.emplace_back ();
	    continue;
	}

	TextLine& line = lines.back ();
	line.codepoints.push_back (cp);

	if (FT_Load_Char (m_ftFace, static_cast<FT_ULong> (cp), FT_LOAD_RENDER) != 0) {
	    continue;
	}

	line.width += slot->advance.x >> 6;
	line.ascent = std::max (line.ascent, slot->bitmap_top);
	line.descent = std::max (line.descent, static_cast<int> (slot->bitmap.rows) - slot->bitmap_top);
    }

    return lines;
}

CText::TextExtent CText::measureText (const std::string& text) const {
    // Measures the text at the face's current pixel size. Lines are stacked
    // using each line's tight ascent+descent box so single-line layout keeps
    // its previous size.
    const auto lines = this->layoutLines (text);
    int64_t maxWidth = 1;
    int64_t totalHeight = 1;

    for (const auto& line : lines) {
	maxWidth = std::max<int64_t> (maxWidth, line.width);
	totalHeight += std::max (1, line.ascent + line.descent);
    }

    return {
	static_cast<int> (std::clamp<int64_t> (maxWidth, 1, std::numeric_limits<int>::max ())),
	static_cast<int> (std::clamp<int64_t> (totalHeight - 1, 1, std::numeric_limits<int>::max ())),
	lines.empty () ? 0 : lines.front ().ascent,
    };
}

bool CText::shrinkToTextureLimit (const std::string& text, TextExtent& extent, glm::vec2& kept) {
    // A long line at a large point size can exceed the GPU's texture size limit,
    // and glTexImage2D would then fail and leave the text blank, or need a huge
    // bitmap. Rasterize at a smaller pixel size instead; the quad stretches it
    // back to full size.
    // Returns true when the face was left at a reduced size. kept receives the
    // part of the text (0-1 per axis) that still fits after a last-resort clip.
    kept = { 1.0f, 1.0f };
    GLint maxTextureSize = 0;
    glGetIntegerv (GL_MAX_TEXTURE_SIZE, &maxTextureSize);

    if (maxTextureSize <= 0 || fitFactor (extent.width, extent.height, maxTextureSize) >= 1.0f) {
	return false;
    }

    // Glyph metrics don't scale exactly with the pixel size, so shrink again if
    // the first guess still doesn't fit. Clipping is only a last resort.
    unsigned int reducedSize = m_lastPixelSize;
    for (int attempt = 0;
	 attempt < 4 && fitFactor (extent.width, extent.height, maxTextureSize) < 1.0f && reducedSize > 1; attempt++) {
	const float factor = fitFactor (extent.width, extent.height, maxTextureSize);
	reducedSize = std::max (1u, static_cast<unsigned int> (static_cast<float> (reducedSize) * factor));

	if (FT_Set_Pixel_Sizes (m_ftFace, 0, static_cast<FT_UInt> (reducedSize)) != 0) {
	    break;
	}

	extent = measureText (text);
    }

    // Clipping keeps only part of the text, so the quad has to shrink by the
    // same amount or the clipped bitmap would be stretched over the full size.
    kept = { std::min (1.0f, static_cast<float> (maxTextureSize) / static_cast<float> (extent.width)),
	     std::min (1.0f, static_cast<float> (maxTextureSize) / static_cast<float> (extent.height)) };
    extent.width = std::min (extent.width, static_cast<int> (maxTextureSize));
    extent.height = std::min (extent.height, static_cast<int> (maxTextureSize));
    return true;
}

namespace {
// Copies one glyph bitmap into the text bitmap, skipping pixels outside it
void blitGlyph (
    const FT_Bitmap& bmp, int64_t originX, int originY, int width, int height, std::vector<uint8_t>& pixels
) {
    for (unsigned int row = 0; row < bmp.rows; ++row) {
	const int dstY = originY + static_cast<int> (row);
	if (dstY < 0 || dstY >= height) {
	    continue;
	}
	for (unsigned int col = 0; col < bmp.width; ++col) {
	    const int64_t dstX = originX + static_cast<int64_t> (col);
	    if (dstX < 0 || dstX >= width) {
		continue;
	    }
	    pixels[static_cast<size_t> (dstY) * width + static_cast<size_t> (dstX)] = bmp.buffer[row * bmp.pitch + col];
	}
    }
}
} // namespace

std::vector<uint8_t> CText::rasterize (const std::string& text, const TextExtent& extent) const {
    FT_GlyphSlot slot = m_ftFace->glyph;
    std::vector<uint8_t> pixels (static_cast<size_t> (extent.width) * extent.height, 0);
    const auto lines = this->layoutLines (text);

    int64_t y = 0;
    for (const auto& line : lines) {
	const int lineHeight = std::max (1, line.ascent + line.descent);
	const int64_t baseline = y + line.ascent;
	int64_t startX = 0;

	if (m_text.alignment.find ("left") == std::string::npos
	    && m_text.alignment.find ("right") == std::string::npos) {
	    startX = (static_cast<int64_t> (extent.width) - line.width) / 2;
	} else if (m_text.alignment.find ("right") != std::string::npos) {
	    startX = static_cast<int64_t> (extent.width) - line.width;
	}

	int64_t penX = startX;
	for (const uint32_t cp : line.codepoints) {
	    if (FT_Load_Char (m_ftFace, static_cast<FT_ULong> (cp), FT_LOAD_RENDER) != 0) {
		continue;
	    }

	    blitGlyph (
		slot->bitmap, penX + slot->bitmap_left, static_cast<int> (baseline) - slot->bitmap_top, extent.width,
		extent.height, pixels
	    );
	    penX += slot->advance.x >> 6;
	}
	y += lineHeight;
    }

    return pixels;
}

void CText::uploadTexture (int width, int height, const std::vector<uint8_t>& pixels) {
    const bool firstUpload = (m_texture == 0);
    if (firstUpload) {
	glGenTextures (1, &m_texture);
    }
    glBindTexture (GL_TEXTURE_2D, m_texture);
    glPixelStorei (GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D (GL_TEXTURE_2D, 0, GL_RED, width, height, 0, GL_RED, GL_UNSIGNED_BYTE, pixels.data ());
    if (firstUpload) {
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
}

void CText::rebuildTextureFrom (const std::string& text) {
    // Two-pass rasterization: first measure the bounding box, then rasterize
    // every glyph into a single grayscale bitmap. Multi-line text is stacked
    // top to bottom and aligned within the object's size box.
    //
    // Safe to call repeatedly: GL handles (texture, VAO, VBO) are reused when
    // already allocated, so dynamic/scripted text can regenerate the glyph
    // bitmap every time the rendered string changes without leaking.
    TextExtent extent = measureText (text);

    // The quad always gets the full size, so the text covers the same area on
    // screen even when its texture has to be smaller. When the glyph size was
    // capped at kMaxPixelSize, stretch the quad back to the requested size too.
    const float capStretch
	= m_requestedPixelSize > kMaxPixelSize ? m_requestedPixelSize / static_cast<float> (m_lastPixelSize) : 1.0f;
    const glm::vec2 fullSize
	= { static_cast<float> (extent.width) * capStretch, static_cast<float> (extent.height) * capStretch };
    const glm::vec2 anchor = computeTextOrigin (
	fullSize, m_text.size, m_text.padding, m_text.alignment, m_text.verticalalign
    );

    glm::vec2 kept;
    const bool shrunk = shrinkToTextureLimit (text, extent, kept);
    m_quadOffset = anchor;
    m_quadSize = fullSize * kept;
    uploadTexture (extent.width, extent.height, rasterize (text, extent));

    if (shrunk) {
	FT_Set_Pixel_Sizes (m_ftFace, 0, static_cast<FT_UInt> (m_lastPixelSize));
    }

    m_textureSize = { extent.width, extent.height };
    m_lastRenderedText = text;

    uploadQuadVertices ();
}

void CText::buildShader () {
    GLuint vs = compileShader (GL_VERTEX_SHADER, kVertexShader);
    GLuint fs = compileShader (GL_FRAGMENT_SHADER, kFragmentShader);
    if (vs == 0 || fs == 0) {
	if (vs) {
	    glDeleteShader (vs);
	}
	if (fs) {
	    glDeleteShader (fs);
	}
	return;
    }

    m_program = glCreateProgram ();
    glAttachShader (m_program, vs);
    glAttachShader (m_program, fs);
    glLinkProgram (m_program);
    glDeleteShader (vs);
    glDeleteShader (fs);

    GLint status = GL_FALSE;
    glGetProgramiv (m_program, GL_LINK_STATUS, &status);
    if (status != GL_TRUE) {
	char log[1024];
	glGetProgramInfoLog (m_program, sizeof (log), nullptr, log);
	sLog.error ("CText program link failed: ", log);
	glDeleteProgram (m_program);
	m_program = 0;
	return;
    }

    m_uMVP = glGetUniformLocation (m_program, "uMVP");
    m_uColor = glGetUniformLocation (m_program, "uColor");
    m_uTexture = glGetUniformLocation (m_program, "uTexture");
}

void CText::uploadQuadVertices () {
    // The text block's top-left corner is m_quadOffset in object-local space;
    // local +y points down the screen. Alignment inside the object's box is
    // resolved in rebuildTextureFrom.
    const float left = m_quadOffset.x;
    const float top = m_quadOffset.y;
    const float right = left + m_quadSize.x;
    const float bottom = top + m_quadSize.y;
    const float verts[] = {
	// pos        // uv
	left,  top,    0.0f, 0.0f, right, top,    1.0f, 0.0f, right, bottom, 1.0f, 1.0f,
	left,  top,    0.0f, 0.0f, right, bottom, 1.0f, 1.0f, left,  bottom, 0.0f, 1.0f,
    };

    const bool firstUpload = (m_vao == 0);
    if (firstUpload) {
	glGenVertexArrays (1, &m_vao);
	glGenBuffers (1, &m_vbo);
    }
    glBindVertexArray (m_vao);
    glBindBuffer (GL_ARRAY_BUFFER, m_vbo);
    glBufferData (GL_ARRAY_BUFFER, sizeof (verts), verts, GL_DYNAMIC_DRAW);
    if (firstUpload) {
	glEnableVertexAttribArray (0);
	glVertexAttribPointer (0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof (float), reinterpret_cast<void*> (0));
	glEnableVertexAttribArray (1);
	glVertexAttribPointer (
	    1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof (float), reinterpret_cast<void*> (2 * sizeof (float))
	);
    }
    glBindVertexArray (0);
}

void CText::render () {
    if (!m_valid) {
	return;
    }
    if (!this->isVisibleInHierarchy ()) {
	return;
    }

#if !NDEBUG
    std::string str = "Text " + this->getObject ().name + " (" + std::to_string (this->getObject ().id) + ")";
    glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, str.c_str ());
#endif /* DEBUG */
    const std::string& current = m_text.text->value->getString ();
    const std::string renderedText = current.empty () ? std::string (" ") : current;

    // Past the cap the glyph size stays put, but the quad stretch still follows
    // the requested size, so rebuild when either changes.
    const float requested = computeRequestedPixelSize ();
    const unsigned int pixelSize = computeEffectivePixelSize (requested);
    const bool capChanged
	= requested != m_requestedPixelSize && (requested > kMaxPixelSize || m_requestedPixelSize > kMaxPixelSize);
    m_requestedPixelSize = requested;
    if (pixelSize != m_lastPixelSize) {
	m_lastPixelSize = pixelSize;
	FT_Set_Pixel_Sizes (m_ftFace, 0, static_cast<FT_UInt> (m_lastPixelSize));
	rebuildTextureFrom (renderedText);
    } else if (capChanged || renderedText != m_lastRenderedText) {
	rebuildTextureFrom (renderedText);
    }

    const glm::vec4 color = m_text.color->value->getVec4 ();
    const float alpha = m_text.alpha->value->getFloat ();

    // Text objects can be parented to other objects (e.g. clock widgets composed of
    // several text layers); resolve origin/scale/angle through the parent chain.
    const auto transform = this->resolveTransform (m_text);

    // WE uses a Y-down coordinate system (origin at top-left, y increases downward).
    // The final FBO is presented to screen with vflip=true on Wayland/GLFW, which maps
    // GL y- to screen top and GL y+ to screen bottom. This matches CImage's mapping:
    // gl_y = scene_h/2 - origin.y, corrected back by the vflip on presentation.
    const float scene_w = getScene ().getCamera ().getWidth ();
    const float scene_h = getScene ().getCamera ().getHeight ();
    const glm::vec3 gl_origin = {
	transform.origin.x - scene_w * 0.5f,
	scene_h * 0.5f - transform.origin.y,
	transform.origin.z,
    };

    glm::mat4 model = glm::translate (glm::mat4 (1.0f), gl_origin);
    // same rotation direction as CImage (from upstream PR #759)
    model = glm::rotate (model, -transform.angle, glm::vec3 (0.0f, 0.0f, 1.0f));
    model = glm::scale (model, transform.scale);

    const glm::mat4 mvp = getScene ().getCamera ().getProjection () * getScene ().getCamera ().getLookAt () * model;

    glEnable (GL_BLEND);
    glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    glUseProgram (m_program);
    glUniformMatrix4fv (m_uMVP, 1, GL_FALSE, glm::value_ptr (mvp));
    glUniform4f (m_uColor, color.r, color.g, color.b, color.a * alpha);

    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, m_texture);
    glUniform1i (m_uTexture, 0);

    glBindVertexArray (m_vao);
    glDrawArrays (GL_TRIANGLES, 0, 6);
    glBindVertexArray (0);
#if !NDEBUG
    glPopDebugGroup ();
#endif /* DEBUG */
}
