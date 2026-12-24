#include "EditorPaths.hpp"

#include <Freya/Platform/Paths.hpp>

#include <cstdlib>
#include <mutex>

namespace
{
    [[nodiscard]] std::filesystem::path FallbackPreferredDir(const char *org, const char *app)
    {
#if defined(_WIN32)
        const char *base = std::getenv("APPDATA");
        if(base && *base)
        {
            return std::filesystem::path(base) / org / app;
        }
#elif defined(__APPLE__)
        const char *home = std::getenv("HOME");
        if(home && *home)
        {
            return std::filesystem::path(home) / "Library" / "Application Support" / org / app;
        }
#else
        if(const char *xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg)
        {
            return std::filesystem::path(xdg) / org / app;
        }
        if(const char *home = std::getenv("HOME"); home && *home)
        {
            return std::filesystem::path(home) / ".local" / "share" / org / app;
        }
#endif
        return std::filesystem::current_path() / ".frigga-editor";
    }

    [[nodiscard]] std::filesystem::path FallbackHomeDir()
    {
        if(const char *home = std::getenv("HOME"); home && *home)
        {
            return std::filesystem::path(home);
        }
#if defined(_WIN32)
        if(const char *profile = std::getenv("USERPROFILE"); profile && *profile)
        {
            return std::filesystem::path(profile);
        }
#endif
        return std::filesystem::current_path();
    }

    std::once_flag g_dirsOnce;
} // namespace

std::filesystem::path EditorPaths::PreferredDir()
{
    auto path = fra::Paths::PrefPath(OrgName, AppName);
    if(path.empty())
    {
        path = FallbackPreferredDir(OrgName, AppName);
    }
    return path.lexically_normal();
}

std::filesystem::path EditorPaths::UserHomeDir()
{
    auto path = fra::Paths::UserFolder(fra::UserFolderKind::Home);
    if(path.empty())
    {
        path = FallbackHomeDir();
    }
    return path.lexically_normal();
}

std::filesystem::path EditorPaths::FriggaHomeDir()
{
    return UserHomeDir() / FriggaHomeFolder;
}

std::filesystem::path EditorPaths::DefaultProjectsDir()
{
    return FriggaHomeDir() / ProjectsFolderName;
}

std::filesystem::path EditorPaths::LegacyProjectsDir()
{
    return UserHomeDir() / LegacyProjectsFolderName;
}

std::filesystem::path EditorPaths::DefaultModulesDir()
{
    return FriggaHomeDir() / ModulesFolderName;
}

std::filesystem::path EditorPaths::PreferencesFile()
{
    return PreferredDir() / PreferencesFileName;
}

void EditorPaths::EnsureDirectories()
{
    std::call_once(g_dirsOnce, [] {
        std::error_code ec;
        std::filesystem::create_directories(PreferredDir(), ec);
        std::filesystem::create_directories(DefaultProjectsDir(), ec);
        std::filesystem::create_directories(DefaultModulesDir(), ec);
    });
}
