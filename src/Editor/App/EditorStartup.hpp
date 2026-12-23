#pragma once

#include <filesystem>
#include <optional>
#include <string_view>

/// Command-line choices for an interactive Editor session.
struct EditorStartup
{
    /// `--project <frigga.project or its directory>`: opened on the first frame.
    std::optional<std::filesystem::path> project;

    static EditorStartup Parse(int argc, char *argv[])
    {
        EditorStartup startup;
        for(int i = 1; i + 1 < argc; ++i)
        {
            if(std::string_view(argv[i]) == "--project")
            {
                auto path = std::filesystem::absolute(argv[++i]);
                if(std::filesystem::is_directory(path))
                {
                    path /= "frigga.project";
                }
                startup.project = std::move(path);
            }
        }
        return startup;
    }
};
