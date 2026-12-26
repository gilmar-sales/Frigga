#include "Editor/Viewport/PlayWindowOutput.hpp"
#include "EditorStartup.hpp"
#include "EditorApplication.hpp"
#include "Editor/Theme/EditorTheme.hpp"
#include "HomeLayer.hpp"
#include "SplashLayer.hpp"
#include "StartupSplash.hpp"
#include "Editor/Selection/AnimationMaskContext.hpp"
#include "Editor/Selection/MaterialSelectionContext.hpp"
#include "Panels/ArchetypesLayer.hpp"
#include "Panels/EditorLayer.hpp"
#include "Panels/TerrainPanel.hpp"
#include "Panels/GameplayLayer.hpp"
#include "Panels/HierarchyLayer.hpp"
#include "Panels/InputMapLayer.hpp"
#include "Panels/LogsLayer.hpp"
#include "Panels/ModulesLayer.hpp"
#include "Panels/PipelinesLayer.hpp"
#include "Panels/PreferencesLayer.hpp"
#include "Panels/ProfilerLayer.hpp"
#include "Panels/ProjectSettingsLayer.hpp"
#include "Panels/ResourcesLayer.hpp"
#include "Panels/ScenesLayer.hpp"
#include "PlayWindowApplication.hpp"
#include "Preferences/EditorPreferences.hpp"
#include "Preferences/PreferencesStore.hpp"
#include "Project/ProjectFile.hpp"
#include "ProjectSession.hpp"
#include "PublishCli.hpp"
#include "Editor/Selection/SelectionContext.hpp"
#include "Editor/Ui/AssetLibrary.hpp"
#include "Workflows/AnimationWorkflow.hpp"
#include "Workflows/AudioWorkflow.hpp"
#include "Workflows/EcsWorkflow.hpp"
#include "Workflows/GamePlayWorkflow.hpp"
#include "Workflows/ShadingWorkflow.hpp"

#include <Frigga/Animation/GpuAnimBudget.hpp>
#include <Frigga/Diagnostics/RuntimeDiagnostics.hpp>
#include <Frigga/Frigga.hpp>
#include <Frigga/Graphics/GraphicsConfigIO.hpp>
#include <Frigga/Graphics/GraphicsFeatures.hpp>

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <string_view>

namespace
{
    void ApplyGraphicsPreferences(fra::EngineOptionsBuilder &builder,
                                  const GraphicsPreferences &graphics)
    {
        const auto clampQuality = [](int value) { return std::clamp(value, 0, 4); };
        // Startup / edit session uses the Editor viewport profile.
        const auto &viewport = graphics.editorViewport;
        const auto shadowQuality =
            static_cast<fra::ShadowQuality>(clampQuality(viewport.shadowQuality));
        const auto ssaoQuality = static_cast<fra::SsaoQuality>(clampQuality(viewport.ssaoQuality));
        const auto bloomQuality =
            static_cast<fra::BloomQuality>(clampQuality(viewport.bloomQuality));
        const auto deferredDebugView = static_cast<fra::DeferredDebugView>(
            std::clamp(graphics.deferredDebugView, 0, kDeferredDebugViewMax));

        // Engine settings first: window setters return WindowOptionsBuilder&, which has no
        // SetShaderRoot.
        builder.SetShaderRoot(graphics.shaderRoot)
            .SetShaderSourceRoot(graphics.shaderSourceRoot)
            .SetShaderHotReload(graphics.shaderHotReload)
            .SetTitle("Frigga")
            .SetWidth(graphics.width)
            .SetHeight(graphics.height)
            .SetFullscreen(graphics.fullscreen)
            .SetVSync(graphics.vSync)
            .SetFrameCount(graphics.frameCount)
            .SetClearColor(fra::Vec4{
                static_cast<float>(graphics.clearColorR), static_cast<float>(graphics.clearColorG),
                static_cast<float>(graphics.clearColorB), static_cast<float>(graphics.clearColorA)})
            .SetDrawDistance(static_cast<float>(graphics.drawDistance))
            .SetMaxLights(graphics.maxLights)
            .SetIblIntensity(static_cast<float>(graphics.iblIntensity))
            .SetExposure(static_cast<float>(graphics.exposure))
            .SetAmbient(fra::Vec3(static_cast<float>(graphics.ambientColorR),
                                  static_cast<float>(graphics.ambientColorG),
                                  static_cast<float>(graphics.ambientColorB)),
                        static_cast<float>(graphics.ambientIntensity))
            .SetEnvironmentMapPath(graphics.environmentMapPath)
            .SetShadowQuality(shadowQuality)
            .SetSsaoQuality(ssaoQuality)
            .SetBloomQuality(bloomQuality)
            .SetSsaoRadius(static_cast<float>(graphics.ssaoRadius))
            .SetSsaoBias(static_cast<float>(graphics.ssaoBias))
            .SetSsaoPower(static_cast<float>(graphics.ssaoPower))
            .SetSsaoIntensity(static_cast<float>(graphics.ssaoIntensity))
            .SetDeferredDebugView(deferredDebugView)
            .WithReverseZ(graphics.reverseZ)
            .SetAnimationQuality(
                static_cast<fra::AnimationQuality>(clampQuality(graphics.animationQuality)))
            .SetEnableFxaa(graphics.fxaa)
            .SetUpscaler(static_cast<fra::UpscalerKind>(std::clamp(graphics.upscaler, 0, 2)))
            .SetUpscalerQuality(
                static_cast<fra::UpscalerQuality>(std::clamp(graphics.upscalerQuality, 0, 6)))
            .SetSharpness(static_cast<float>(graphics.sharpness))
            .SetSsaoResolutionDivisor(static_cast<std::uint32_t>(graphics.ssaoResolutionDivisor))
            .SetBloomResolutionDivisor(
                static_cast<std::uint32_t>(graphics.bloomResolutionDivisor))
            .SetBloomThreshold(static_cast<float>(graphics.bloomThreshold))
            .SetBloomStrength(static_cast<float>(graphics.bloomStrength))
            .SetBloomExtractScale(static_cast<float>(graphics.bloomExtractScale))
            .SetEnableMotionBlur(graphics.motionBlur)
            .SetMotionBlurShutter(static_cast<float>(graphics.motionBlurShutter))
            .SetMotionBlurMaxPixels(static_cast<float>(graphics.motionBlurMaxPixels))
            .SetShadowMinVisibility(static_cast<float>(graphics.shadowMinVisibility))
            .SetDepthPrecision(
                static_cast<fra::DepthPrecision>(std::clamp(graphics.depthPrecision, 0, 2)))
            .SetMeshLodPixelRef(static_cast<float>(graphics.meshLodPixelRef))
            .SetMeshLodStep(static_cast<float>(graphics.meshLodStep))
            .SetAnimBakeHz(static_cast<float>(graphics.animBakeHz))
            .SetSkyMode(static_cast<fra::SkyMode>(std::clamp(graphics.skyMode, 0, 1)))
            .SetSkyIntensity(static_cast<float>(graphics.skyIntensity))
            .SetSkyColors(
                fra::Vec3(static_cast<float>(graphics.skyZenithR),
                          static_cast<float>(graphics.skyZenithG),
                          static_cast<float>(graphics.skyZenithB)),
                fra::Vec3(static_cast<float>(graphics.skyHorizonR),
                          static_cast<float>(graphics.skyHorizonG),
                          static_cast<float>(graphics.skyHorizonB)),
                fra::Vec3(static_cast<float>(graphics.skyGroundR),
                          static_cast<float>(graphics.skyGroundG),
                          static_cast<float>(graphics.skyGroundB)))
            .SetSkySun(fra::Vec3(static_cast<float>(graphics.sunDirX),
                                 static_cast<float>(graphics.sunDirY),
                                 static_cast<float>(graphics.sunDirZ)),
                       static_cast<float>(graphics.sunIntensity))
            .SetEnableShadows(graphics.enableShadows)
            .SetEnableSsao(graphics.enableSsao)
            .SetEnableBloom(graphics.enableBloom)
            .SetEnableFog(graphics.enableFog)
            .SetEnableVolumetricFog(graphics.enableVolumetricFog)
            .SetEnableSsr(graphics.enableSsr)
            .SetAutoExposure(graphics.autoExposure)
            .SetAutoExposureRange(static_cast<float>(graphics.autoExposureMinEv),
                                  static_cast<float>(graphics.autoExposureMaxEv))
            .SetAutoExposureSpeeds(static_cast<float>(graphics.autoExposureSpeedUp),
                                   static_cast<float>(graphics.autoExposureSpeedDown))
            .SetAutoExposureCompensation(static_cast<float>(graphics.autoExposureCompensationEv))
            .SetBloomScatter(static_cast<float>(graphics.bloomScatter))
            .SetFogSettings(fg::GraphicsFeatures::FogOf(graphics))
            .SetVolumetricFogSettings(fg::GraphicsFeatures::VolumetricFogOf(graphics))
            .SetSsrSettings(fg::GraphicsFeatures::SsrOf(graphics))
            .SetVsmSettings(fg::GraphicsFeatures::VsmOf(graphics))
            .SetBorderless(graphics.windowBorderless)
            .SetMaximized(graphics.windowMaximized)
            .SetResizable(graphics.windowResizable)
            .SetHighPixelDensity(graphics.windowHighPixelDensity)
            .SetAnimLodEnabled(graphics.animLod)
            .SetQuantizeGpuAnimJoints(graphics.animQuantizeJoints)
            .SetGpuAnimSkeletonCapacity(static_cast<std::uint32_t>(graphics.gpuAnimSkeletonCapacity))
            .SetGpuAnimClipCapacity(fg::kDefaultGpuAnimClipCapacity)
            .SetGpuAnimBakeBytes(fg::kDefaultGpuAnimBakeBytes);
    }
} // namespace

int main(int argc, char *argv[])
{
    if(publish::IsPublishCommand(argc, argv))
    {
        return publish::RunPublishCli(argc, argv);
    }

    const auto startup = EditorStartup::Parse(argc, argv);
    // The play window is a second process: separate crash and log files so it never shares
    // (and truncates) the Editor's.
    const char *crashFile = std::getenv("FRIGGA_CRASH_FILE");
    fg::CrashReporter::Install(
        crashFile != nullptr ? crashFile
                             : (startup.playWindow ? "frigga-play-crash.log" : "frigga-crash.log"));
    fg::CrashReporter::SetContext("application",
                                  startup.playWindow ? "Frigga Play Window" : "Frigga Editor");
    const char *logFile    = std::getenv("FRIGGA_LOG_FILE");
    const char *defaultLog = startup.playWindow ? "frigga-play.log" : "frigga.log";
    fg::CrashReporter::SetContext("log_file", logFile != nullptr ? logFile : defaultLog);
    fg::CrashReporter::AddBreadcrumb(startup.playWindow ? "Play window startup" : "Editor startup");

    // Up before anything slow; the play window is the game, so it opens without it.
    const auto splash = startup.playWindow ? nullptr : skr::MakeArc<StartupSplash>();

    const auto startupPreferences = PreferencesStore::Load();

    // The play window runs the game, so it takes the project's window and ECS settings.
    std::optional<ProjectDescriptor> playProject;
    std::optional<fg::GraphicsConfig> playGraphics;
    if(startup.playWindow && startup.project)
    {
        playProject = ProjectFile::Load(*startup.project);
        fg::GraphicsConfig graphics;
        if(fg::LoadGraphicsConfigFile(startup.project->parent_path() / fg::kGraphicsConfigFileName,
                                      graphics))
        {
            playGraphics = std::move(graphics);
        }
    }

    auto appBuilder =
        skr::ApplicationBuilder()
            .WithConfiguration([](skr::ConfigurationBuilder &configurationBuilder) {
                PreferencesStore::Configure(configurationBuilder);
            })
            .WithExtension<skr::LoggingExtension>([&startup](skr::LoggingExtension &logging) {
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
                logging.AddFileSink(logFile != nullptr
                                        ? logFile
                                        : (startup.playWindow ? "frigga-play.log" : "frigga.log"));
                if(jsonFile != nullptr && *jsonFile != '\0')
                {
                    logging.AddJsonSink(jsonFile);
                }
            })
            .WithExtension<fg::FriggaExtension>()
            .WithExtension<fra::FreyaExtension>([&](fra::FreyaExtension &freya) {
                freya.WithOptions([&](fra::EngineOptionsBuilder &builder) {
                    ApplyGraphicsPreferences(builder, startupPreferences->graphics);
                    if(playGraphics)
                    {
                        fg::ApplyGraphicsConfig(builder, *playGraphics);
                    }
                    if(playProject)
                    {
                        builder.SetTitle(playProject->branding.displayName);
                    }
                    // Revealed once it has something to show.
                    if(splash && splash->Visible())
                    {
                        builder.SetHidden(true);
                    }
                });
            })
            .WithExtension<fr::FreyrExtension>([&](fr::FreyrExtension &freyr) {
                freyr.WithOptions([&](fr::FreyrOptionsBuilder &builder) {
                    builder
                        .WithArchetypeChunkCapacity(
                            playProject ? playProject->ecs.archetypeChunkCapacity
                                        : startupPreferences->ecs.archetypeChunkCapacity)
                        .WithThreadCount(playProject ? playProject->ecs.threadCount
                                                     : startupPreferences->ecs.threadCount);
                });
            });

    appBuilder.GetServiceCollection()
        ->AddSingleton<EditorPreferences>(
            [startupPreferences](skr::ServiceProvider &) { return startupPreferences; })
        .AddSingleton<fg::PlayWindowOutput>()
        .AddSingleton<EditorStartup>([startup](skr::ServiceProvider &) {
            return skr::MakeArc<EditorStartup>(startup);
        })
        .AddSingleton<SelectionContext>()
        // One undo stack for the Hierarchy and the Editor viewport.
        .AddSingleton<CommandHistory>()
        .AddSingleton<diagnostics::FrameStatsHistory>()
        .AddSingleton<diagnostics::TraceSlot>()
        .AddSingleton<TerrainPanel>()
        .AddSingleton<MaterialSelectionContext>()
        .AddSingleton<AnimationMaskContext>()
        .AddSingleton<publish::IProcessRunner, publish::SystemProcessRunner>()
        .AddSingleton<publish::IAssetService, publish::DefaultAssetService>()
        .AddTransient<skr::Logger<publish::Pipeline>>()
        .AddTransient<publish::PipelineFactory>()
        .AddSingleton<ProjectSession>()
        .AddTransient<skr::Logger<EditorMcpService>>()
        .AddTransient<HomeLayer>()
        .AddTransient<SplashLayer>()
        .AddTransient<MainLayer>()
        .AddTransient<GameplayLayer>()
        .AddTransient<EditorLayer>()
        .AddScoped<ResourcesLayer>()
        .AddTransient<ScenesLayer>()
        .AddTransient<ModulesLayer>()
        .AddTransient<LogsLayer>()
        .AddTransient<ProfilerLayer>()
        .AddTransient<ArchetypesLayer>()
        .AddTransient<PipelinesLayer>()
        .AddTransient<skr::Logger<DeleteEntitiesCommand>>()
        .AddScoped<HierarchyLayer>()
        .AddSingleton<AssetLibrary>()
        .AddTransient<PreferencesLayer>()
        .AddTransient<ProjectSettingsLayer>()
        .AddTransient<InputMapLayer>()
        .AddTransient<GamePlayWorkflow>()
        .AddTransient<AnimationWorkflow>()
        .AddTransient<AudioWorkflow>()
        .AddTransient<ShadingWorkflow>()
        .AddTransient<EcsWorkflow>();

    if(startup.playWindow)
    {
        // Standalone game window: same services, but no Editor layers, MCP service or theme.
        auto playApp = appBuilder.Build<PlayWindowApplication>();
        playApp->Run();
        playApp->EndPlaySession();
        return 0;
    }

    appBuilder.GetServiceCollection()->AddSingleton<StartupSplash>(
        [splash](skr::ServiceProvider &) { return splash; });
    auto app = appBuilder.Build<EditorApplication>();

    ApplyTheme(static_cast<EditorTheme>(startupPreferences->appearance.themeIndex));

    app->Run();

    return 0;
}
