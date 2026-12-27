#pragma once

#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string_view>

/// Command-line choices for an interactive Editor session.
struct EditorStartup
{
    /// `--project <frigga.project or its directory>`: opened on the first frame.
    std::optional<std::filesystem::path> project;
    /// `--play-window`: run the project in a standalone game window (no Editor UI) instead of
    /// the Editor. Requires `--project`.
    bool playWindow = false;
    /// `--profile`: with `--play-window`, record a Freyr Perfetto trace of the play session.
    bool profile = false;
    /// `--profile-seconds <n>`: play the `--project` profiling for n seconds, then write the trace
    /// and close. With `--play-window` in the game window, otherwise in the Editor.
    float profileSeconds = 0.0f;

    static EditorStartup Parse(int argc, char *argv[])
    {
        EditorStartup startup;
        for(int i = 1; i < argc; ++i)
        {
            const std::string_view argument = argv[i];
            if(argument == "--project" && i + 1 < argc)
            {
                auto path = std::filesystem::absolute(argv[++i]);
                if(std::filesystem::is_directory(path))
                {
                    path /= "frigga.project";
                }
                startup.project = std::move(path);
            }
            else if(argument == "--play-window")
            {
                startup.playWindow = true;
            }
            else if(argument == "--profile")
            {
                startup.profile = true;
            }
            else if(argument == "--profile-seconds" && i + 1 < argc)
            {
                startup.profile        = true;
                startup.profileSeconds = std::strtof(argv[++i], nullptr);
            }
        }
        return startup;
    }
};
