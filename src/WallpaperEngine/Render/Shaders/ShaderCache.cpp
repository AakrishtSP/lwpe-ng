#include "ShaderCache.h"

#include "WallpaperEngine/Data/Utils/Fnv1a.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <vector>

#include <unistd.h>

using namespace WallpaperEngine::Render::Shaders;
using namespace WallpaperEngine::Data::Utils;

namespace {
constexpr char MAGIC[8] = { 'L', 'W', 'S', 'C', '0', '0', '0', '2' };
constexpr uint32_t MAX_PAYLOAD = 64u * 1024u * 1024u;

void appendU32 (std::string& out, const uint32_t value) {
    const char bytes[4] = {
	static_cast<char> (value & 0xFF),
	static_cast<char> ((value >> 8) & 0xFF),
	static_cast<char> ((value >> 16) & 0xFF),
	static_cast<char> ((value >> 24) & 0xFF),
    };
    out.append (bytes, sizeof (bytes));
}

bool readU32 (const std::string& data, size_t& offset, uint32_t& value) {
    if (offset + 4 > data.size ()) {
	return false;
    }
    value = static_cast<uint32_t> (static_cast<unsigned char> (data[offset]))
	| (static_cast<uint32_t> (static_cast<unsigned char> (data[offset + 1])) << 8)
	| (static_cast<uint32_t> (static_cast<unsigned char> (data[offset + 2])) << 16)
	| (static_cast<uint32_t> (static_cast<unsigned char> (data[offset + 3])) << 24);
    offset += 4;
    return true;
}
}

std::filesystem::path ShaderCache::defaultDirectory () {
    if (const char* xdg = std::getenv ("XDG_CACHE_HOME"); xdg != nullptr && *xdg != '\0') {
	return std::filesystem::path (xdg) / "lwpe-ng" / "shaders";
    }

    if (const char* home = std::getenv ("HOME"); home != nullptr && *home != '\0') {
	return std::filesystem::path (home) / ".cache" / "lwpe-ng" / "shaders";
    }

    return {};
}

ShaderCache& ShaderCache::get () {
    static ShaderCache instance (defaultDirectory ());
    return instance;
}

ShaderCache::ShaderCache (std::filesystem::path directory, const uint64_t limitBytes) :
    m_directory (std::move (directory)), m_limitBytes (limitBytes) {
    this->m_enabled = !this->m_directory.empty ();
}

void ShaderCache::setEnabled (const bool enabled) { this->m_enabled = enabled && !this->m_directory.empty (); }

bool ShaderCache::enabled () const { return this->m_enabled.load (); }

std::filesystem::path ShaderCache::entryPath (const std::string& key) const {
    return this->m_directory / ("t-" + fnv1aHex (key));
}

std::optional<ShaderCache::Translation> ShaderCache::loadTranslation (const std::string& key) {
    if (!this->enabled ()) {
	return std::nullopt;
    }

    std::ifstream file (this->entryPath (key), std::ios::binary);
    if (!file) {
	return std::nullopt;
    }

    file.seekg (0, std::ios::end);
    const std::streamoff size = file.tellg ();
    file.seekg (0, std::ios::beg);
    if (size < static_cast<std::streamoff> (sizeof (MAGIC) + 8 + 4 + 4) || size > MAX_PAYLOAD + 4096) {
	return std::nullopt;
    }

    std::string data (static_cast<size_t> (size), '\0');
    if (!file.read (data.data (), size)) {
	return std::nullopt;
    }

    if (std::memcmp (data.data (), MAGIC, sizeof (MAGIC)) != 0) {
	return std::nullopt;
    }

    size_t offset = sizeof (MAGIC);
    const uint64_t storedHash = fnv1a (key);
    uint64_t fileHash = 0;
    std::memcpy (&fileHash, data.data () + offset, sizeof (fileHash));
    offset += sizeof (fileHash);
    if (fileHash != storedHash) {
	return std::nullopt;
    }

    uint32_t vertexSize = 0;
    uint32_t fragmentSize = 0;
    if (!readU32 (data, offset, vertexSize) || !readU32 (data, offset, fragmentSize)
	|| vertexSize > MAX_PAYLOAD || fragmentSize > MAX_PAYLOAD
	|| static_cast<uint64_t> (offset) + vertexSize + fragmentSize != data.size ()) {
	return std::nullopt;
    }

    Translation result;
    result.vertex.assign (data, offset, vertexSize);
    offset += vertexSize;
    result.fragment.assign (data, offset, fragmentSize);
    return result;
}

void ShaderCache::storeTranslation (const std::string& key, const Translation& translation) {
    if (!this->enabled () || translation.vertex.size () > MAX_PAYLOAD || translation.fragment.size () > MAX_PAYLOAD) {
	return;
    }

    std::error_code error;
    std::filesystem::create_directories (this->m_directory, error);
    if (error) {
	return;
    }

    std::string data;
    data.reserve (sizeof (MAGIC) + 8 + 4 + 4 + translation.vertex.size () + translation.fragment.size ());
    data.append (MAGIC, sizeof (MAGIC));
    const uint64_t keyHash = fnv1a (key);
    data.append (reinterpret_cast<const char*> (&keyHash), sizeof (keyHash));
    appendU32 (data, static_cast<uint32_t> (translation.vertex.size ()));
    appendU32 (data, static_cast<uint32_t> (translation.fragment.size ()));
    data += translation.vertex;
    data += translation.fragment;

    static std::atomic<uint64_t> serial { 0 };
    const auto temp = std::filesystem::path (this->entryPath (key).string () + ".tmp."
					     + std::to_string (getpid ()) + "."
					     + std::to_string (serial.fetch_add (1, std::memory_order_relaxed)));
    {
	std::ofstream file (temp, std::ios::binary | std::ios::trunc);
	if (!file) {
	    return;
	}
	file.write (data.data (), static_cast<std::streamsize> (data.size ()));
	if (!file) {
	    file.close ();
	    std::filesystem::remove (temp, error);
	    return;
	}
    }

    std::filesystem::rename (temp, this->entryPath (key), error);
    if (error) {
	std::filesystem::remove (temp, error);
	return;
    }

    std::lock_guard lock (this->m_mutex);
    this->m_bytesWritten += data.size ();
    if (!this->m_pruned || this->m_bytesWritten > this->m_limitBytes / 16) {
	this->prune ();
    }
}

void ShaderCache::prune () {
    this->m_pruned = true;
    this->m_bytesWritten = 0;

    if (this->m_directory.empty ()) {
	return;
    }

    struct Entry {
	std::filesystem::path path;
	std::filesystem::file_time_type time;
	uintmax_t size = 0;
    };
    std::vector<Entry> entries;
    uintmax_t total = 0;
    std::error_code error;

    for (auto it = std::filesystem::directory_iterator (this->m_directory, error);
	 !error && it != std::filesystem::directory_iterator (); it.increment (error)) {
	if (!it->is_regular_file (error) || !it->path ().filename ().string ().starts_with ("t-")) {
	    continue;
	}
	const auto size = it->file_size (error);
	const auto time = it->last_write_time (error);
	if (!error) {
	    entries.push_back ({ it->path (), time, size });
	    total += size;
	}
    }

    if (total <= this->m_limitBytes) {
	return;
    }

    std::ranges::sort (entries, {}, &Entry::time);
    for (const auto& entry : entries) {
	if (total <= this->m_limitBytes / 4 * 3) {
	    break;
	}
	if (std::filesystem::remove (entry.path, error)) {
	    total -= entry.size;
	}
    }
}
