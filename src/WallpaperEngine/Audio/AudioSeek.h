#pragma once

#include <libavutil/avutil.h>
#include <libavformat/avio.h>

namespace WallpaperEngine::Audio {
/**
 * FFmpeg can combine AVSEEK_FORCE with a SEEK_* value. The callback has to mask it off before switching.
 */
inline int normalizeSeekWhence (const int whence) {
    return whence & ~AVSEEK_FORCE;
}
}
