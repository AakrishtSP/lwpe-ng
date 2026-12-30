#pragma once

#include <iosfwd>
#include <string>

namespace WallpaperEngine::Application::ShellCompletions {
/** Generate completion script for the engine command (bash, zsh, fish). Empty if unsupported. */
std::string generateEngine (const std::string& shell);

/** Generate completion script for lwpectl (bash, zsh, fish). Empty if unsupported. */
std::string generateControl (const std::string& shell);

/** Print completion script to out; writes an error and returns false for an unsupported shell. */
bool printEngine (const std::string& shell, std::ostream& out, std::ostream& error);
bool printControl (const std::string& shell, std::ostream& out, std::ostream& error);
} // namespace WallpaperEngine::Application::ShellCompletions
