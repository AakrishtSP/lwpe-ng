#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>

// Ported in spirit from linux-wallpaperengine-kde (GPL-3.0): cache glslang/SPIRV-Cross translations on disk.
namespace WallpaperEngine::Render::Shaders {
class ShaderCache {
public:
    struct Translation {
	std::string vertex;
	std::string fragment;
    };

    explicit ShaderCache (std::filesystem::path directory, uint64_t limitBytes = 128ull * 1024ull * 1024ull);

    static ShaderCache& get ();

    void setEnabled (bool enabled);
    [[nodiscard]] bool enabled () const;

    [[nodiscard]] std::optional<Translation> loadTranslation (const std::string& key);
    void storeTranslation (const std::string& key, const Translation& translation);
    void prune ();

    [[nodiscard]] const std::filesystem::path& directory () const { return this->m_directory; }

private:
    [[nodiscard]] std::filesystem::path entryPath (const std::string& key) const;
    [[nodiscard]] static std::filesystem::path defaultDirectory ();

    std::filesystem::path m_directory;
    uint64_t m_limitBytes = 0;
    std::atomic<bool> m_enabled = true;
    std::mutex m_mutex;
    uint64_t m_bytesWritten = 0;
    bool m_pruned = false;
};
}
