#include "RuntimeApplication.hpp"

#include <Frigga/Diagnostics/RuntimeDiagnostics.hpp>
#include <Frigga/Frigga.hpp>
#include <Frigga/Graphics/GraphicsConfigIO.hpp>

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string_view>

namespace
{
    void PrintUsage(const char *executable)
    {
        std::cout << "Usage: " << executable
                  << " [--project <frigga.project>] [--scene <scene.json>]\n";
    }

    bool ParseArguments(int argc, char **argv, std::filesystem::path &projectFile,
                        std::optional<std::filesystem::path> &scene, bool &bakeNavigation)
    {
        for(int i = 1; i < argc; ++i)
        {
            const std::string_view argument = argv[i];
            if(argument == "--help" || argument == "-h")
            {
                PrintUsage(argv[0]);
                return false;
            }
            if(argument == "--bake-navmesh")
            {
                bakeNavigation = true;
                continue;
            }
            if(argument == "--project" || argument == "--scene")
            {
                if(i + 1 >= argc)
                {
                    std::cerr << argument << " requires a path\n";
                    return false;
                }
                const auto value = std::filesystem::path(argv[++i]);
                if(argument == "--project")
                {
                    projectFile = value;
                }
                else
                {
                    scene = value;
                }
                continue;
            }
            std::cerr << "Unknown option: " << argument << '\n';
            PrintUsage(argv[0]);
            return false;
        }
        return true;
    }
} // namespace

int main(int argc, char **argv)
{
    std::filesystem::path projectFile;
    std::optional<std::filesystem::path> sceneOverride;
    bool bakeNavigation = false;
    if(!ParseArguments(argc, argv, projectFile, sceneOverride, bakeNavigation))
    {
        return 0;
    }

    if(projectFile.empty())
    {
        projectFile = std::filesystem::absolute("frigga.project");
    }
    else
    {
        projectFile = std::filesystem::absolute(projectFile);
        if(std::filesystem::is_directory(projectFile))
        {
            projectFile /= "frigga.project";
        }
    }

    const char *crashFile = std::getenv("FRIGGA_CRASH_FILE");
    const auto crashPath  = crashFile != nullptr ? std::filesystem::path(crashFile)
                                                 : projectFile.parent_path() / "frigga-crash.log";
    fg::CrashReporter::Install(crashPath);
    fg::CrashReporter::SetContext("project_file", projectFile.string());
    const char *logFile = std::getenv("FRIGGA_LOG_FILE");
    fg::CrashReporter::SetContext("log_file", logFile != nullptr ? logFile : "frigga-runtime.log");
    fg::CrashReporter::AddBreadcrumb("Loading runtime project");

    RuntimeProject project;
    std::string error;
    if(!RuntimeProject::Load(projectFile, project, error))
    {
        std::cerr << error << '\n';
        return EXIT_FAILURE;
    }
    if(sceneOverride)
    {
        project.scene = *sceneOverride;
    }
    project.bakeNavigation = bakeNavigation;
    fg::CrashReporter::SetContext("project_root", project.root.string());
    fg::CrashReporter::SetContext("startup_scene", project.ScenePath().string());
    fg::CrashReporter::AddBreadcrumb("Runtime project loaded");
    if(!std::filesystem::exists(project.ScenePath()))
    {
        std::cerr << "Startup scene does not exist: " << project.ScenePath() << '\n';
        return EXIT_FAILURE;
    }

    std::error_code ec;
    std::filesystem::current_path(project.root, ec);
    if(ec)
    {
        std::cerr << "Unable to use project directory as working directory: " << ec.message()
                  << '\n';
        return EXIT_FAILURE;
    }

    fg::GraphicsConfig graphics = fg::MakeDefaultGraphicsConfig();
    {
        const auto graphicsPath = project.root / fg::kGraphicsConfigFileName;
        std::string graphicsError;
        if(std::filesystem::exists(graphicsPath))
        {
            if(!fg::LoadGraphicsConfigFile(graphicsPath, graphics, &graphicsError))
            {
                std::cerr << "Failed to load graphics.json (" << graphicsPath.string()
                          << "): " << graphicsError << '\n';
                return EXIT_FAILURE;
            }
        }
        else if(!fg::EnsureGraphicsConfigFile(graphicsPath, graphics, &graphicsError))
        {
            std::cerr << "Failed to create graphics.json (" << graphicsPath.string()
                      << "): " << graphicsError << '\n';
            return EXIT_FAILURE;
        }
    }

    auto appBuilder =
        skr::ApplicationBuilder()
            .WithExtension<skr::LoggingExtension>([](skr::LoggingExtension &logging) {
                const char *logFile  = std::getenv("FRIGGA_LOG_FILE");
                const char *jsonFile = std::getenv("FRIGGA_LOG_JSON");
                const char *console  = std::getenv("FRIGGA_LOG_CONSOLE");
#if defined(_WIN32) && defined(NDEBUG)
                if(console != nullptr && *console != '\0' && std::string_view(console) != "0")
#else
                if(console == nullptr || std::string_view(console) != "0")
#endif
                {
                    logging.AddConsoleSink();
                }
                logging.AddFileSink(logFile != nullptr ? logFile : "frigga-runtime.log");
                if(jsonFile != nullptr && *jsonFile != '\0')
                {
                    logging.AddJsonSink(jsonFile);
                }
            })
            .WithExtension<fg::FriggaExtension>()
            .WithExtension<fra::FreyaExtension>([&](fra::FreyaExtension &freya) {
                freya.WithOptions([&](fra::EngineOptionsBuilder &builder) {
                    fg::ApplyGraphicsConfig(builder, graphics);
                    builder.SetTitle(project.displayName);
                });
            })
            .WithExtension<fr::FreyrExtension>([&](fr::FreyrExtension &freyr) {
                freyr.WithOptions([&](fr::FreyrOptionsBuilder &builder) {
                    builder.WithArchetypeChunkCapacity(project.archetypeChunkCapacity)
                        .WithThreadCount(project.threadCount);
                });
            });

    appBuilder.GetServiceCollection()->AddSingleton<RuntimeProject>(
        [project](skr::ServiceProvider &) { return skr::MakeArc<RuntimeProject>(project); });

    auto app = appBuilder.Build<RuntimeApplication>();
    app->Run();
    return app->ExitCode();
}
