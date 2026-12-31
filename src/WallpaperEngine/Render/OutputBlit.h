#pragma once

#include <GL/glew.h>
#include <glm/vec2.hpp>

namespace WallpaperEngine::Render {
/**
 * glBlitFramebuffer cannot scale into a multisampled framebuffer (GL_INVALID_OPERATION, nothing is
 * drawn), so only single-sampled outputs can replace the final shader copy with a blit. The UVs have
 * to cover the whole texture, in either vertical orientation.
 */
[[nodiscard]] inline bool outputBlitSafe (
    const GLint drawSampleBuffers, const float ustart, const float uend, const float vstart, const float vend
) {
    return drawSampleBuffers == 0 && ustart == 0.0f && uend == 1.0f
	&& ((vstart == 0.0f && vend == 1.0f) || (vstart == 1.0f && vend == 0.0f));
}

/**
 * Scaled copies are filtered like the shader copy does, 1:1 copies don't need it.
 */
[[nodiscard]] inline GLenum outputBlitFilter (const glm::ivec2& source, const glm::ivec2& destination) {
    return source == destination ? GL_NEAREST : GL_LINEAR;
}
} // namespace WallpaperEngine::Render
