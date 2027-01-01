#pragma once

#include <cstdlib>
#include <filesystem>
#include <string>

// Where a program keeps its settings: name is its folder on Windows and macOS, and unixName on
// Linux. The environment variable overrides it, for tests.
inline std::string configDirectory(const char* name, const char* unixName, const char* variable) {
    namespace fs = std::filesystem;
    if (const char* custom = std::getenv(variable); custom && *custom) return custom;
#ifdef _WIN32
    if (const char* appData = std::getenv("APPDATA")) return (fs::path(appData) / name).string();
#elif defined(__APPLE__)
    if (const char* home = std::getenv("HOME")) return (fs::path(home) / "Library" / "Application Support" / name).string();
#else
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) return (fs::path(xdg) / unixName).string();
    if (const char* home = std::getenv("HOME")) return (fs::path(home) / ".config" / unixName).string();
#endif
    (void)name;
    return std::string(".") + unixName;
}
