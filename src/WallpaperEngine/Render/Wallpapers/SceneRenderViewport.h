#pragma once

#include <cmath>

#include "WallpaperEngine/Render/WallpaperState.h"

namespace WallpaperEngine::Render::Wallpapers {
/**
 * Pixel size of a scene's render targets and the part of the authored scene camera that is visible.
 * Scenes are authored for a fixed coordinate space (usually 3840x2160); rendering at the output's
 * physical pixel size keeps the GPU work proportional to the screen while the projection crops
 * (fill) or keeps the authored width/height (fit, stretch).
 */
struct SceneRenderViewport {
    int renderWidth;
    int renderHeight;
    float visibleWidth;
    float visibleHeight;
};

inline SceneRenderViewport computeSceneRenderViewport (
    const int sceneWidth, const int sceneHeight, const int viewportWidth, const int viewportHeight,
    const WallpaperState::TextureUVsScaling scalingMode
) {
    SceneRenderViewport result {
	.renderWidth = sceneWidth,
	.renderHeight = sceneHeight,
	.visibleWidth = static_cast<float> (sceneWidth),
	.visibleHeight = static_cast<float> (sceneHeight),
    };

    if (sceneWidth <= 0 || sceneHeight <= 0 || viewportWidth <= 0 || viewportHeight <= 0) {
	return result;
    }

    const double sceneAspect = static_cast<double> (sceneWidth) / sceneHeight;
    const double outputAspect = static_cast<double> (viewportWidth) / viewportHeight;

    if (scalingMode == WallpaperState::TextureUVsScaling::ZoomFitUVs) {
	if (outputAspect > sceneAspect) {
	    result.renderWidth = static_cast<int> (std::lround (viewportHeight * sceneAspect));
	    result.renderHeight = viewportHeight;
	} else {
	    result.renderWidth = viewportWidth;
	    result.renderHeight = static_cast<int> (std::lround (viewportWidth / sceneAspect));
	}
	return result;
    }

    result.renderWidth = viewportWidth;
    result.renderHeight = viewportHeight;

    if (scalingMode == WallpaperState::TextureUVsScaling::ZoomFillUVs
	|| scalingMode == WallpaperState::TextureUVsScaling::DefaultUVs) {
	if (outputAspect > sceneAspect) {
	    // wider output: show full width and crop the top/bottom of the scene
	    result.visibleWidth = static_cast<float> (sceneWidth);
	    result.visibleHeight = static_cast<float> (sceneWidth / outputAspect);
	} else {
	    // narrower output: show full height and crop the left/right of the scene
	    result.visibleWidth = static_cast<float> (sceneHeight * outputAspect);
	    result.visibleHeight = static_cast<float> (sceneHeight);
	}
    }

    return result;
}
} // namespace WallpaperEngine::Render::Wallpapers
