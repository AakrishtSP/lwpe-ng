#include "Virtual.h"

#include "WallpaperEngine/Assets/AssetLoadException.h"

#include <cstring>

using namespace WallpaperEngine::FileSystem;
using namespace WallpaperEngine::FileSystem::Adapters;

ReadStreamSharedPtr VirtualAdapter::open (const std::filesystem::path& path) const {
    const auto file = this->files.find (path);

    if (file == this->files.end ()) {
	throw std::filesystem::filesystem_error ("Cannot find file", path, std::error_code ());
    }

    // Every open gets its own cursor; callers may read the same shader/material more than once.
    auto buffer = std::make_unique<char[]> (file->second.size ());
    std::memcpy (buffer.get (), file->second.data (), file->second.size ());
    return std::make_shared<MemoryStream> (std::move (buffer), file->second.size ());
}

bool VirtualAdapter::exists (const std::filesystem::path& path) const { return this->files.contains (path); }

std::filesystem::path VirtualAdapter::physicalPath (const std::filesystem::path& path) const {
    throw std::filesystem::filesystem_error ("Virtual adapter does not support realpath", path, std::error_code ());
}

void VirtualAdapter::add (const std::filesystem::path& path, const char* data) {
    this->files.insert_or_assign (path, std::string (data));
}

void VirtualAdapter::add (const std::filesystem::path& path, const JSON& data) { this->add (path, data.dump ()); }

void VirtualAdapter::add (const std::filesystem::path& path, const std::string& data) {
    this->files.insert_or_assign (path, data);
}

bool VirtualFactory::handlesMountpoint (const std::filesystem::path& path) const { return path.string () == "virtual"; }

AdapterSharedPtr VirtualFactory::create (const std::filesystem::path& path) const {
    return std::make_unique<VirtualAdapter> ();
}
