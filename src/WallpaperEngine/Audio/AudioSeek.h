#pragma once

#include <istream>
#include <libavutil/avutil.h>
#include <libavformat/avio.h>

namespace WallpaperEngine::Audio {
/**
 * FFmpeg can combine AVSEEK_FORCE with a SEEK_* value. The callback has to mask it off before switching.
 */
inline int normalizeSeekWhence (const int whence) {
    return whence & ~AVSEEK_FORCE;
}

// FFmpeg expects the absolute position after a seek, including relative seeks.
inline int64_t seekAudio (std::istream& input, int64_t offset, int whence) {
    // reset error state
    input.clear ();

    if (whence & AVSEEK_SIZE) {
	const auto current = input.tellg ();
	input.seekg (0, std::ios_base::end);
	const auto end = input.tellg ();
	input.seekg (current, std::ios_base::beg);
	return end;
    }

    switch (normalizeSeekWhence (whence)) {
	case SEEK_CUR:
	    input.seekg (offset, std::ios_base::cur);
	    break;
	case SEEK_SET:
	    input.seekg (offset, std::ios_base::beg);
	    break;
	case SEEK_END:
	    input.seekg (offset, std::ios_base::end);
	    break;
	default:
	    return AVERROR (EINVAL);
    }

    return input.tellg ();
}
}
