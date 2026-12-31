#include "CWallpaper.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"
#include "WallpaperEngine/Render/Wallpapers/CVideo.h"
#include "WallpaperEngine/Render/Wallpapers/CWeb.h"

#include "WallpaperEngine/Assets/AssetLoadException.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Model/Wallpaper.h"
#include "WallpaperEngine/Render/OutputBlit.h"
#include "WallpaperEngine/Render/VisualEffects.h"

#include <cmath>

using namespace WallpaperEngine::Render;

CWallpaper::CWallpaper (
    const Wallpaper& wallpaperData, RenderContext& context, AudioContext& audioContext,
    const WallpaperState::TextureUVsScaling& scalingMode, const uint32_t& clampMode
) :
    ContextAware (context), FBOProvider (nullptr), m_wallpaperData (wallpaperData), m_audioContext (audioContext),
    m_state (scalingMode, clampMode) {
    // generate the VAO to stop opengl from complaining
    glGenVertexArrays (1, &this->m_vaoBuffer);
    glBindVertexArray (this->m_vaoBuffer);

    this->setupShaders ();

    constexpr GLfloat texCoords[] = { 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f, 1.0f };

    // inverted positions so the final texture is rendered properly
    constexpr GLfloat position[] = { -1.0f, 1.0f,  0.0f, 1.0,  1.0f, 0.0f, -1.0f, -1.0f, 0.0f,
				     -1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f,  -1.0f, 0.0f };

    glGenBuffers (1, &this->m_texCoordBuffer);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_texCoordBuffer);
    glBufferData (GL_ARRAY_BUFFER, sizeof (texCoords), texCoords, GL_STATIC_DRAW);

    glGenBuffers (1, &this->m_positionBuffer);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_positionBuffer);
    glBufferData (GL_ARRAY_BUFFER, sizeof (position), position, GL_STATIC_DRAW);
}

CWallpaper::~CWallpaper () {
    // destroy shader programs
    GLuint attachedShaders[2];
    GLsizei attachedCount = 0;

    // destroy shaders (we only attach 2 to each program)
    glGetAttachedShaders (this->m_shader, 2, &attachedCount, attachedShaders);

    for (auto i = 0; i < attachedCount; i++) {
	glDeleteShader (attachedShaders[i]);
    }

    glDeleteProgram (this->m_shader);

    // destroy used buffers
    glDeleteBuffers (1, &this->m_texCoordBuffer);
    glDeleteBuffers (1, &this->m_positionBuffer);
    glDeleteVertexArrays (1, &this->m_vaoBuffer);
}

bool CWallpaper::isReadyForScreenshot () const { return true; }

const AssetLocator& CWallpaper::getAssetLocator () const { return *this->m_wallpaperData.project.assetLocator; }

const Wallpaper& CWallpaper::getWallpaperData () const { return this->m_wallpaperData; }

GLuint CWallpaper::getWallpaperFramebuffer () const { return this->m_sceneFBO->getFramebuffer (); }

GLuint CWallpaper::getWallpaperTexture () const { return this->m_sceneFBO->getTextureID (0); }

void CWallpaper::setupShaders () {
    // reserve shaders in OpenGL
    const GLuint vertexShaderID = glCreateShader (GL_VERTEX_SHADER);

    // give shader's source code to OpenGL to be compiled
    const char* sourcePointer = "#version 330\n"
				"precision highp float;\n"
				"in vec3 a_Position;\n"
				"in vec2 a_TexCoord;\n"
				"out vec2 v_TexCoord;\n"
				"void main () {\n"
				"gl_Position = vec4 (a_Position, 1.0);\n"
				"v_TexCoord = a_TexCoord;\n"
				"}";

    glShaderSource (vertexShaderID, 1, &sourcePointer, nullptr);
    glCompileShader (vertexShaderID);

    GLint result = GL_FALSE;
    int infoLogLength = 0;

    // ensure the vertex shader was correctly compiled
    glGetShaderiv (vertexShaderID, GL_COMPILE_STATUS, &result);
    glGetShaderiv (vertexShaderID, GL_INFO_LOG_LENGTH, &infoLogLength);

    if (infoLogLength > 0) {
	const auto logBuffer = new char[infoLogLength + 1];
	// ensure logBuffer ends with a \0
	memset (logBuffer, 0, infoLogLength + 1);
	// get information about the error
	glGetShaderInfoLog (vertexShaderID, infoLogLength, nullptr, logBuffer);
	// throw an exception about the issue
	const std::string message = logBuffer;
	// free the buffer
	delete[] logBuffer;
	// throw an exception
	sLog.exception (message);
    }

    // reserve shaders in OpenGL
    const GLuint fragmentShaderID = glCreateShader (GL_FRAGMENT_SHADER);

    // Final composite: optional FXAA, color correction and Wallpaper Engine LUT image filters
    const std::string fragmentSource = R"GLSL(#version 330
precision highp float;

uniform sampler2D g_Texture0;
uniform sampler2D g_Lut;
uniform vec2 u_TexelSize;
uniform vec2 u_UVSum;
uniform vec2 u_Flip;
uniform int u_FXAA;
uniform int u_ColorCorrect;
uniform float u_Brightness;
uniform float u_Contrast;
uniform float u_Saturation;
uniform float u_HueShift;
uniform float u_LutStrength;

in vec2 v_TexCoord;
out vec4 out_FragColor;

vec3 hsv2rgb(vec3 c) {
    vec4 K = vec4(1.0, 2.0 / 3.0, 1.0 / 3.0, 3.0);
    vec3 p = abs(fract(c.xxx + K.xyz) * 6.0 - K.www);
    return c.z * mix(K.xxx, clamp(p - K.xxx, 0.0, 1.0), c.y);
}

vec3 rgb2hsv(vec3 RGB) {
    vec4 P = (RGB.g < RGB.b) ? vec4(RGB.bg, -1.0, 2.0 / 3.0) : vec4(RGB.gb, 0.0, -1.0 / 3.0);
    vec4 Q = (RGB.r < P.x) ? vec4(P.xyw, RGB.r) : vec4(RGB.r, P.yzx);
    float C = Q.x - min(Q.w, Q.y);
    float H = abs((Q.w - Q.y) / (6.0 * C + 1e-10) + Q.z);
    vec3 HCV = vec3(H, C, Q.x);
    float S = HCV.y / (HCV.z + 1e-10);
    return vec3(HCV.x, S, HCV.z);
}

vec3 sampleLut(vec3 color) {
    const float N = 32.0;
    color = clamp(color, 0.0, 1.0);
    float blue = color.b * (N - 1.0);
    float b0 = floor(blue);
    float b1 = min(b0 + 1.0, N - 1.0);
    float fraction = blue - b0;
    float x = (color.r * (N - 1.0) + 0.5) / N;
    float y0 = (b0 * N + color.g * (N - 1.0) + 0.5) / (N * N);
    float y1 = (b1 * N + color.g * (N - 1.0) + 0.5) / (N * N);
    vec3 first = texture(g_Lut, vec2(x, y0)).rgb;
    vec3 second = texture(g_Lut, vec2(x, y1)).rgb;
    return mix(first, second, fraction);
}

vec3 applyColorCorrection(vec3 color) {
    color = mix(vec3(0.5), color, u_Contrast);
    vec3 hsv = rgb2hsv(color);
    hsv.z *= u_Brightness;
    hsv.y *= u_Saturation;
    hsv.x = fract(hsv.x + u_HueShift + 1.0);
    color = hsv2rgb(hsv);
    if (u_LutStrength > 0.0) {
        vec3 filtered = sampleLut(color);
        color = mix(color, filtered, u_LutStrength);
    }
    return color;
}

vec3 sampleFXAA(vec2 uv) {
    vec2 clampedUv = clamp(uv, vec2(0.0), vec2(1.0));
    vec3 rgbM = texture(g_Texture0, clampedUv).rgb;
    vec3 rgbNW = texture(g_Texture0, clamp(clampedUv + vec2(-1.0, -1.0) * u_TexelSize, vec2(0.0), vec2(1.0))).rgb;
    vec3 rgbNE = texture(g_Texture0, clamp(clampedUv + vec2(1.0, -1.0) * u_TexelSize, vec2(0.0), vec2(1.0))).rgb;
    vec3 rgbSW = texture(g_Texture0, clamp(clampedUv + vec2(-1.0, 1.0) * u_TexelSize, vec2(0.0), vec2(1.0))).rgb;
    vec3 rgbSE = texture(g_Texture0, clamp(clampedUv + vec2(1.0, 1.0) * u_TexelSize, vec2(0.0), vec2(1.0))).rgb;
    vec3 lumaWeights = vec3(0.299, 0.587, 0.114);
    float lumaM = dot(rgbM, lumaWeights);
    float lumaNW = dot(rgbNW, lumaWeights);
    float lumaNE = dot(rgbNE, lumaWeights);
    float lumaSW = dot(rgbSW, lumaWeights);
    float lumaSE = dot(rgbSE, lumaWeights);
    float lumaMin = min(lumaM, min(min(lumaNW, lumaNE), min(lumaSW, lumaSE)));
    float lumaMax = max(lumaM, max(max(lumaNW, lumaNE), max(lumaSW, lumaSE)));
    vec2 dir;
    dir.x = -((lumaNW + lumaNE) - (lumaSW + lumaSE));
    dir.y = ((lumaNW + lumaSW) - (lumaNE + lumaSE));
    float dirReduce = max((lumaNW + lumaNE + lumaSW + lumaSE) * (0.25 / 8.0), 1.0 / 128.0);
    float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
    dir = clamp(dir * rcpDirMin, vec2(-8.0), vec2(8.0)) * u_TexelSize;
    vec3 rgbA = 0.5 * (
        texture(g_Texture0, clamp(clampedUv + dir * (1.0 / 3.0 - 0.5), vec2(0.0), vec2(1.0))).rgb +
        texture(g_Texture0, clamp(clampedUv + dir * (2.0 / 3.0 - 0.5), vec2(0.0), vec2(1.0))).rgb);
    vec3 rgbB = rgbA * 0.5 + 0.25 * (
        texture(g_Texture0, clamp(clampedUv + dir * -0.5, vec2(0.0), vec2(1.0))).rgb +
        texture(g_Texture0, clamp(clampedUv + dir * 0.5, vec2(0.0), vec2(1.0))).rgb);
    float lumaB = dot(rgbB, lumaWeights);
    return (lumaB < lumaMin || lumaB > lumaMax) ? rgbA : rgbB;
}

void main() {
    vec2 uv = v_TexCoord;
    if (u_Flip.x != 0.0) {
        uv.x = u_UVSum.x - uv.x;
    }
    if (u_Flip.y != 0.0) {
        uv.y = u_UVSum.y - uv.y;
    }
    vec4 center = texture(g_Texture0, uv);
    vec3 color = center.rgb;
    if (u_FXAA != 0) {
        color = sampleFXAA(uv);
    }
    if (u_ColorCorrect != 0) {
        color = applyColorCorrection(color);
    }
    out_FragColor = vec4(color, center.a);
}
)GLSL";
    sourcePointer = fragmentSource.c_str ();

    glShaderSource (fragmentShaderID, 1, &sourcePointer, nullptr);
    glCompileShader (fragmentShaderID);

    result = GL_FALSE;
    infoLogLength = 0;

    // ensure the vertex shader was correctly compiled
    glGetShaderiv (fragmentShaderID, GL_COMPILE_STATUS, &result);
    glGetShaderiv (fragmentShaderID, GL_INFO_LOG_LENGTH, &infoLogLength);

    if (infoLogLength > 0) {
	const auto logBuffer = new char[infoLogLength + 1];
	// ensure logBuffer ends with a \0
	memset (logBuffer, 0, infoLogLength + 1);
	// get information about the error
	glGetShaderInfoLog (fragmentShaderID, infoLogLength, nullptr, logBuffer);
	// throw an exception about the issue
	const std::string message = logBuffer;
	// free the buffer
	delete[] logBuffer;
	// throw an exception
	sLog.exception (message);
    }

    // create the final program
    this->m_shader = glCreateProgram ();
    // link the shaders together
    glAttachShader (this->m_shader, vertexShaderID);
    glAttachShader (this->m_shader, fragmentShaderID);
    glLinkProgram (this->m_shader);
    // check that the shader was properly linked
    result = GL_FALSE;
    infoLogLength = 0;

    glGetProgramiv (this->m_shader, GL_LINK_STATUS, &result);
    glGetProgramiv (this->m_shader, GL_INFO_LOG_LENGTH, &infoLogLength);

    if (infoLogLength > 0) {
	const auto logBuffer = new char[infoLogLength + 1];
	// ensure logBuffer ends with a \0
	memset (logBuffer, 0, infoLogLength + 1);
	// get information about the error
	glGetProgramInfoLog (this->m_shader, infoLogLength, nullptr, logBuffer);
	// throw an exception about the issue
	const std::string message = logBuffer;
	// free the buffer
	delete[] logBuffer;
	// throw an exception
	sLog.exception (message);
    }

    // after being liked shaders can be dettached and deleted
    glDetachShader (this->m_shader, vertexShaderID);
    glDetachShader (this->m_shader, fragmentShaderID);

    glDeleteShader (vertexShaderID);
    glDeleteShader (fragmentShaderID);

    // get textures and uniforms
    this->g_Texture0 = glGetUniformLocation (this->m_shader, "g_Texture0");
    this->g_Lut = glGetUniformLocation (this->m_shader, "g_Lut");
    this->a_Position = glGetAttribLocation (this->m_shader, "a_Position");
    this->a_TexCoord = glGetAttribLocation (this->m_shader, "a_TexCoord");
    this->u_TexelSize = glGetUniformLocation (this->m_shader, "u_TexelSize");
    this->u_UVSum = glGetUniformLocation (this->m_shader, "u_UVSum");
    this->u_Flip = glGetUniformLocation (this->m_shader, "u_Flip");
    this->u_FXAA = glGetUniformLocation (this->m_shader, "u_FXAA");
    this->u_ColorCorrect = glGetUniformLocation (this->m_shader, "u_ColorCorrect");
    this->u_Brightness = glGetUniformLocation (this->m_shader, "u_Brightness");
    this->u_Contrast = glGetUniformLocation (this->m_shader, "u_Contrast");
    this->u_Saturation = glGetUniformLocation (this->m_shader, "u_Saturation");
    this->u_HueShift = glGetUniformLocation (this->m_shader, "u_HueShift");
    this->u_LutStrength = glGetUniformLocation (this->m_shader, "u_LutStrength");
}

void CWallpaper::ensureFilterLut () {
    const auto& filter = this->getContext ().getApp ().getContext ().settings.render.imageFilter;
    if (filter == this->m_loadedFilter) {
	return;
    }
    this->m_loadedFilter = filter;
    this->m_filterLut = nullptr;
    if (filter.empty ()) {
	return;
    }
    try {
	this->m_filterLut = this->getContext ().resolveTexture ("lut/" + filter);
    } catch (const AssetLoadException& error) {
	sLog.error ("Cannot load image filter ", filter, ": ", error.what ());
    } catch (const std::exception& error) {
	sLog.error ("Cannot load image filter ", filter, ": ", error.what ());
    }
}

void CWallpaper::setDestinationFramebuffer (GLuint framebuffer) { this->m_destFramebuffer = framebuffer; }

void CWallpaper::setSpanInfo (const SpanInfo& spanInfo) { this->m_spanInfo = spanInfo; }

const CWallpaper::SpanInfo* CWallpaper::getSpanInfo () const {
    return this->m_spanInfo.has_value () ? &this->m_spanInfo.value () : nullptr;
}

void CWallpaper::updateUVs (const glm::ivec4& viewport, const bool vflip) {
    // update UVs if something has changed, otherwise use old values
    if (this->m_state.hasChanged (viewport, vflip, this->getRenderWidth (), this->getRenderHeight ())) {
	// Update wallpaper state
	this->m_state.updateState (viewport, vflip, this->getRenderWidth (), this->getRenderHeight ());
    }
}

void CWallpaper::render (
    const glm::ivec4& viewport, const bool vflip, const glm::ivec2& globalPosition, const glm::ivec2& logicalSize
) {
    // Get current frame counter from the driver to avoid redundant scene renders
    const uint32_t currentFrame = this->getContext ().getDriver ().getFrameCounter ();
    const bool needsSceneRender = (currentFrame != this->m_lastRenderedFrame);
    const glm::ivec4 sceneViewport = this->m_spanInfo.has_value ()
	? glm::ivec4 { 0, 0, this->m_spanInfo->totalBounds.z, this->m_spanInfo->totalBounds.w }
	: viewport;

#if !NDEBUG
    glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, "Rendering scene");
#endif /* !NDEBUG */
    if (needsSceneRender) {
	if (this->getContext ().getApp ().getContext ().settings.render.debug.passLog) {
	    sLog.out ("Effect bounds frame=", currentFrame);
	}
	this->renderFrame (sceneViewport);
	this->m_lastRenderedFrame = currentFrame;
    }
#if !NDEBUG
    glPopDebugGroup ();
    glPushDebugGroup (GL_DEBUG_SOURCE_APPLICATION, 0, -1, "Rendering scene to output");
#endif /* !NDEBUG */

    float ustart, uend, vstart, vend;

    if (this->m_spanInfo.has_value ()) {
	// Span mode: treat bounding box as virtual viewport, scale wallpaper using
	// the normal scaling rules (fill/fit/stretch/default), then slice per monitor.
	const auto& span = this->m_spanInfo.value ();
	const float spanW = static_cast<float> (span.totalBounds.z);
	const float spanH = static_cast<float> (span.totalBounds.w);
	const float spanX = static_cast<float> (span.totalBounds.x);
	const float spanY = static_cast<float> (span.totalBounds.y);

	// Compute base UVs for the wallpaper scaled to the bounding box
	this->updateUVs (span.totalBounds, vflip);
	auto [baseUstart, baseUend, baseVstart, baseVend] = this->m_state.getTextureUVs ();

	// This viewport's relative position within the bounding box [0..1]
	// Use logicalSize (same coordinate space as globalPosition and totalBounds)
	const float relLeft = (static_cast<float> (globalPosition.x) - spanX) / spanW;
	const float relRight = (static_cast<float> (globalPosition.x + logicalSize.x) - spanX) / spanW;
	const float relTop = (static_cast<float> (globalPosition.y) - spanY) / spanH;
	const float relBottom = (static_cast<float> (globalPosition.y + logicalSize.y) - spanY) / spanH;

	// Interpolate within the base UVs to get this viewport's slice
	const float baseURange = baseUend - baseUstart;
	const float baseVRange = baseVend - baseVstart;

	ustart = baseUstart + relLeft * baseURange;
	uend = baseUstart + relRight * baseURange;
	vstart = baseVstart + relTop * baseVRange;
	vend = baseVstart + relBottom * baseVRange;

	// Log span debug info only on first few frames
	if (this->m_lastRenderedFrame < 5) {
	    sLog.debug (
		"SPAN DEBUG: viewport=", viewport.z, "x", viewport.w, " globalPos=(", globalPosition.x, ",",
		globalPosition.y, ")", " span=(", span.totalBounds.x, ",", span.totalBounds.y, ",", span.totalBounds.z,
		",", span.totalBounds.w, ")", " rel=[", relLeft, ",", relRight, "]x[", relTop, ",", relBottom, "]",
		" baseUV=[", baseUstart, ",", baseUend, "]x[", baseVstart, ",", baseVend, "]", " finalUV=[", ustart,
		",", uend, "]x[", vstart, ",", vend, "]"
	    );
	}
    } else {
	// Normal mode: compute UVs based on viewport dimensions and wallpaper resolution
	updateUVs (viewport, vflip);
	auto uvs = this->m_state.getTextureUVs ();
	ustart = uvs.ustart;
	uend = uvs.uend;
	vstart = uvs.vstart;
	vend = uvs.vend;
    }

    const GLfloat texCoords[] = {
	ustart, vstart, uend, vstart, ustart, vend, ustart, vend, uend, vstart, uend, vend,
    };

    // Fit keeps the whole wallpaper visible with its aspect ratio: draw it into a centered
    // letterboxed rect and clear the bars black. The UVs are 0..1 in this mode, so nothing
    // samples outside the texture (which used to smear the edge rows into the bars)
    glm::ivec4 drawViewport = viewport;
    if (!this->m_spanInfo.has_value ()
	&& this->m_state.getTextureUVsScaling () == WallpaperState::TextureUVsScaling::ZoomFitUVs) {
	const double projectionAspect = static_cast<double> (this->getRenderWidth ()) / this->getRenderHeight ();
	const double viewportAspect = static_cast<double> (viewport.z) / viewport.w;
	int drawWidth = viewport.z;
	int drawHeight = viewport.w;

	if (viewportAspect > projectionAspect) {
	    drawWidth = static_cast<int> (std::lround (viewport.w * projectionAspect));
	} else {
	    drawHeight = static_cast<int> (std::lround (viewport.z / projectionAspect));
	}

	drawViewport = {
	    viewport.x + (viewport.z - drawWidth) / 2,
	    viewport.y + (viewport.w - drawHeight) / 2,
	    drawWidth,
	    drawHeight,
	};
    }

    const auto& renderSettings = this->getContext ().getApp ().getContext ().settings.render;
    if (renderSettings.positionX != 0.0f || renderSettings.positionY != 0.0f) {
	drawViewport
	    = VisualEffects::applyPositionOffset (drawViewport, renderSettings.positionX, renderSettings.positionY);
    }

    const bool hasFilter = !renderSettings.imageFilter.empty ();
    const bool colorEffects = VisualEffects::hasColorAdjustments (
	renderSettings.brightness, renderSettings.contrast, renderSettings.saturation, renderSettings.hueShift,
	renderSettings.imageFilter
    );
    if (hasFilter) {
	this->ensureFilterLut ();
    }
    const bool postProcess = renderSettings.fxaa || colorEffects;

    glBindFramebuffer (GL_FRAMEBUFFER, this->m_destFramebuffer);

    if (drawViewport != viewport) {
	glEnable (GL_SCISSOR_TEST);
	glScissor (viewport.x, viewport.y, viewport.z, viewport.w);
	glClearColor (0.0f, 0.0f, 0.0f, 1.0f);
	glClear (GL_COLOR_BUFFER_BIT);
	glDisable (GL_SCISSOR_TEST);
    }

    glViewport (drawViewport.x, drawViewport.y, drawViewport.z, drawViewport.w);

    // Straight fullscreen copy: a framebuffer blit avoids a shader pass over every pixel
    GLint drawSampleBuffers = 0;
    glGetIntegerv (GL_SAMPLE_BUFFERS, &drawSampleBuffers);
    const bool fullTextureCopy = !this->m_spanInfo.has_value () && drawViewport == viewport && !postProcess
	&& !renderSettings.flipX && !renderSettings.flipY
	&& outputBlitSafe (drawSampleBuffers, ustart, uend, vstart, vend);
    if (fullTextureCopy && this->m_sceneFBO != nullptr) {
	const GLint sw = static_cast<GLint> (this->m_sceneFBO->getRealWidth ());
	const GLint sh = static_cast<GLint> (this->m_sceneFBO->getRealHeight ());
	// Match the shader copy's UV orientation: renderVFlip()=true (Wayland) sets vstart=0/vend=1,
	// which displays the FBO bottom row at the top of the output.
	const bool flipY = vstart == 0.0f && vend == 1.0f;
	glBindFramebuffer (GL_READ_FRAMEBUFFER, this->m_sceneFBO->getFramebuffer ());
	glBindFramebuffer (GL_DRAW_FRAMEBUFFER, this->m_destFramebuffer);
	glBlitFramebuffer (
	    0, flipY ? sh : 0, sw, flipY ? 0 : sh, drawViewport.x, drawViewport.y, drawViewport.x + drawViewport.z,
	    drawViewport.y + drawViewport.w, GL_COLOR_BUFFER_BIT,
	    outputBlitFilter ({ sw, sh }, { drawViewport.z, drawViewport.w })
	);
	glBindFramebuffer (GL_FRAMEBUFFER, this->m_destFramebuffer);
#if !NDEBUG
	glPopDebugGroup ();
#endif /* !NDEBUG */
	return;
    }

    glBindVertexArray (this->m_vaoBuffer);

    glDisable (GL_BLEND);
    glDisable (GL_DEPTH_TEST);
    glDisable (GL_CULL_FACE);
    glUseProgram (this->m_shader);
    // activate scene texture
    glActiveTexture (GL_TEXTURE0);
    glBindTexture (GL_TEXTURE_2D, this->getWallpaperTexture ());
    glUniform1i (this->g_Texture0, 0);

    // optional LUT image filter texture
    const GLuint lutTexture = this->m_filterLut != nullptr ? this->m_filterLut->getTextureID (0) : GL_NONE;
    glActiveTexture (GL_TEXTURE1);
    glBindTexture (GL_TEXTURE_2D, lutTexture);
    glUniform1i (this->g_Lut, 1);

    const float fboWidth = this->m_sceneFBO != nullptr ? static_cast<float> (this->m_sceneFBO->getRealWidth ()) : 1.0f;
    const float fboHeight
	= this->m_sceneFBO != nullptr ? static_cast<float> (this->m_sceneFBO->getRealHeight ()) : 1.0f;
    glUniform2f (this->u_TexelSize, 1.0f / std::max (1.0f, fboWidth), 1.0f / std::max (1.0f, fboHeight));
    glUniform2f (this->u_UVSum, ustart + uend, vstart + vend);
    glUniform2f (this->u_Flip, renderSettings.flipX ? 1.0f : 0.0f, renderSettings.flipY ? 1.0f : 0.0f);
    glUniform1i (this->u_FXAA, renderSettings.fxaa ? 1 : 0);
    glUniform1i (this->u_ColorCorrect, colorEffects ? 1 : 0);
    glUniform1f (this->u_Brightness, renderSettings.brightness);
    glUniform1f (this->u_Contrast, renderSettings.contrast);
    glUniform1f (this->u_Saturation, renderSettings.saturation);
    glUniform1f (this->u_HueShift, renderSettings.hueShift / 360.0f);
    glUniform1f (this->u_LutStrength, lutTexture != GL_NONE ? renderSettings.filterStrength : 0.0f);

    // set uniforms and attribs
    glEnableVertexAttribArray (this->a_TexCoord);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_texCoordBuffer);
    glBufferData (GL_ARRAY_BUFFER, sizeof (texCoords), texCoords, GL_STATIC_DRAW);
    glVertexAttribPointer (this->a_TexCoord, 2, GL_FLOAT, GL_FALSE, 0, nullptr);

    glEnableVertexAttribArray (this->a_Position);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_positionBuffer);
    glVertexAttribPointer (this->a_Position, 3, GL_FLOAT, GL_FALSE, 0, nullptr);

    // write the framebuffer as is to the screen
    glBindBuffer (GL_ARRAY_BUFFER, this->m_texCoordBuffer);
    glDrawArrays (GL_TRIANGLES, 0, 6);
    glActiveTexture (GL_TEXTURE0);

#if !NDEBUG
    glPopDebugGroup ();
#endif /* !NDEBUG */
}

void CWallpaper::setPause (bool newState) { }

void CWallpaper::setupFramebuffers () {
    const uint32_t width = this->getRenderWidth ();
    const uint32_t height = this->getRenderHeight ();
    const uint32_t clamp = this->m_state.getClampingMode ();

    // create framebuffer for the scene
    this->m_sceneFBO = this->create (
	"_rt_FullFrameBuffer", TextureFormat_ARGB8888, clamp, 1.0, { width, height }, { width, height }
    );

    this->alias ("_rt_MipMappedFrameBuffer", "_rt_FullFrameBuffer");
}

AudioContext& CWallpaper::getAudioContext () const { return this->m_audioContext; }

const WallpaperState& CWallpaper::getState () const { return this->m_state; }

std::shared_ptr<const CFBO> CWallpaper::findFBO (const std::string& name) const {
    const auto fbo = this->find (name);

    if (fbo == nullptr) {
	sLog.exception ("Cannot find FBO ", name);
    }

    return fbo;
}

std::shared_ptr<const CFBO> CWallpaper::getFBO () const { return this->m_sceneFBO; }

std::unique_ptr<CWallpaper> CWallpaper::fromWallpaper (
    const Wallpaper& wallpaper, RenderContext& context, AudioContext& audioContext,
    WebBrowser::WebBrowserContext* browserContext, const WallpaperState::TextureUVsScaling& scalingMode,
    const uint32_t& clampMode
) {
    if (wallpaper.is<Scene> ()) {
	return std::make_unique<WallpaperEngine::Render::Wallpapers::CScene> (
	    wallpaper, context, audioContext, scalingMode, clampMode
	);
    }

    if (wallpaper.is<Video> ()) {
	return std::make_unique<WallpaperEngine::Render::Wallpapers::CVideo> (
	    wallpaper, context, audioContext, scalingMode, clampMode
	);
    }

    if (wallpaper.is<Web> ()) {
	return std::make_unique<WallpaperEngine::Render::Wallpapers::CWeb> (
	    wallpaper, context, audioContext, *browserContext, scalingMode, clampMode
	);
    }

    sLog.exception ("Unsupported wallpaper type");
}
