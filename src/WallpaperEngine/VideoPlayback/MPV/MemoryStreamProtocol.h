#pragma once
#include "WallpaperEngine/Data/Utils/MemoryStream.h"

#include <mpv/client.h>

#include <memory>
#include <utility>

namespace WallpaperEngine::VideoPlayback::MPV {
class GLPlayer;
struct MemoryStreamProtocol {
    explicit MemoryStreamProtocol (std::unique_ptr<std::istream> stream, const size_t size) :
	input (std::move (stream)), m_size (size) { }

    std::unique_ptr<std::istream> input;
    explicit MemoryStreamProtocol (std::unique_ptr<char[]> buffer, const size_t size) :
	MemoryStreamProtocol (std::make_unique<Data::Utils::MemoryStream> (std::move (buffer), size), size) { }

    void registerReadCallback (mpv_handle* handle);

    size_t m_size;
};

using MemoryStreamProtocolUniquePtr = std::unique_ptr<MemoryStreamProtocol>;
using MemoryStreamProtocolSharedPtr = std::shared_ptr<MemoryStreamProtocol>;
};
