#include "EditorApplication.hpp"
#include "Editor/Viewport/FreyaGraphicsRuntime.hpp"
#include <Freya/EngineOptions.hpp>
#include <Frigga/Graphics/GraphicsConfigIO.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>
#include "Editor/Theme/Carbon.hpp"

#include "Editor/Viewport/EditorViewportHost.hpp"
#include "EditorWindowLayout.hpp"

#include <Freya/Advanced.hpp>
#include <Freya/Events/Keyboard.hpp>
#include <Freya/Events/Mouse.hpp>

#include "Editor/Ui/AssetLibrary.hpp"
#include "Editor/Ui/SelectableText.hpp"
#include "Editor/Theme/UiScale.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/Theme/EditorTheme.hpp"

namespace
{
    float ElapsedMs(std::chrono::steady_clock::time_point start)
    {
        return std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start)
            .count();
    }

    template<typename T>
    void Forward(fra::EventManager &from, const skr::Arc<fra::EventManager> &to)
    {
        from.Subscribe<T>([to](const T &event) { to->Send<T>(event); });
    }
} // namespace

EditorApplication::EditorApplication(const skr::Arc<skr::ServiceProvider> &serviceProvider)
    : AbstractApplication(serviceProvider), mRegistry(serviceProvider->GetService<fr::Registry>()),
      mSystemManager(serviceProvider->GetService<fr::SystemManager>()),
      mSimulation(serviceProvider->GetService<fg::SceneSimulationState>()),
      mInput(GetMainServiceProvider()->GetService<fg::Input>()),
      mMcp(GetMainServiceProvider()->GetService<ProjectSession>(),
           GetMainServiceProvider()->GetService<fg::Scene>(), mSimulation, mInput,
           GetMainServiceProvider()->GetService<fra::Renderer>(),
           serviceProvider->GetService<diagnostics::TraceSlot>(),
           serviceProvider->GetService<skr::LoggerOptions>(),
           serviceProvider->GetService<skr::Logger<EditorMcpService>>()),
      mFrameStats(serviceProvider->GetService<diagnostics::FrameStatsHistory>()),
      mPlayWindow(serviceProvider->GetService<fg::PlayWindowOutput>())
{
    mStartupProject = serviceProvider->GetService<EditorStartup>()->project;
    if(mStartupProject)
    {
        mProfileSecondsLeft = serviceProvider->GetService<EditorStartup>()->profileSeconds;
    }
    mStartupSplash  = serviceProvider->GetService<StartupSplash>();
    GetMainServiceProvider()->GetService<ProjectSession>()->SetPlayWindowOpener(
        [this] { return OpenPlayWindow(); });

    PushLayer(mScope->GetServiceProvider()->GetService<HomeLayer>());
    PushLayer(mScope->GetServiceProvider()->GetService<SplashLayer>());
    PushLayer(mScope->GetServiceProvider()->GetService<MainLayer>());
    PushLayer(mScope->GetServiceProvider()->GetService<AssetLibrary>());
    PushLayer(mScope->GetServiceProvider()->GetService<PreferencesLayer>());
    PushLayer(mScope->GetServiceProvider()->GetService<ProjectSettingsLayer>());
    PushLayer(mScope->GetServiceProvider()->GetService<InputMapLayer>());

    mPreferences = serviceProvider->GetService<EditorPreferences>();
    syncUiScale();
    EditorWindowLayout::SyncDisplayScale(*mWindow);

    static const ImWchar icons_ranges[] = {ICON_MIN_FG, ICON_MAX_FG, 0};
    Carbon::LoadFonts("Resources/Fonts/CarbonIcons.ttf", icons_ranges);

    // Edit mode at startup: only Render (animation preview + draw) ticks.
    syncPlayPipelines();
    std::string mcpError;
    if(!mMcp.Start(mcpError))
    {
        std::fprintf(stderr, "Unable to start Editor MCP service: %s\n", mcpError.c_str());
    }
}

void EditorApplication::syncUiScale()
{
    EditorUiScale::SetUserScale(static_cast<float>(mPreferences->appearance.uiScale));
    EditorUiScale::Sync(mWindow->GetScale());
}

void EditorApplication::syncPlayPipelines()
{
    if(!mSystemManager || !mSimulation)
    {
        return;
    }

    const bool playing = mSimulation->IsPlaying();
    // Gameplay changes to materials end with the play session.
    if(mWasPlaying && !playing)
    {
        const auto assets = GetMainServiceProvider()->GetService<fg::AssetRegistry>();
        assets->ResetMaterialParameters();
        assets->DestroyDynamicMaterials();
    }
    mWasPlaying = playing;
    if(const auto simId = mSystemManager->FindPipelineId("Simulation"))
    {
        mSystemManager->SetPipelineEnabled(*simId, playing);
    }
    if(const auto mainId = mSystemManager->FindPipelineId("Main"))
    {
        mSystemManager->SetPipelineEnabled(*mainId, playing);
    }
}

void EditorApplication::RenderScene()
{
    // Freyr defers CreateEntity/AddComponents into archetype task queues.
    // Those only drain via ExecuteTasks (or EnqueueTask while the pool is
    // already running). Update() alone runs systems but does not StartTasks on
    // archetypes — so Name/Transform/Camera data would stay defaulted.
    if(mSimulation)
    {
        mSimulation->FlushPending();
    }
    syncPlayPipelines();
    if(mInput)
    {
        mInput->BeginFrame(mWindow->GetDeltaTime());
    }
    const auto systemsStart = Clock::now();
    mRegistry->ExecuteTasks();
    if(mSimulation)
    {
        mSimulation->AdvanceProfiling(mWindow->GetDeltaTime());
    }
    mRegistry->Update(mWindow->GetDeltaTime());
    mFrameSample.systemsMs = ElapsedMs(systemsStart);
}

void EditorApplication::recordFrameStats()
{
    // Like the wait times collected below, the window's delta time describes the previous frame.
    const auto sample  = std::exchange(mFrameSample, {});
    const bool playing = mSimulation && mSimulation->IsPlaying();
    if(playing && mStatsPlaying)
    {
        auto finished    = sample;
        finished.frameMs = mWindow->GetDeltaTime() * 1000.0f;
        fra::FrameGpuTimingSample gpu;
        if(mRenderer->PollFrameGpuTiming(gpu) && gpu.enabled)
        {
            finished.gpuMs = gpu.totalGpuMs;
        }
        mFrameStats->Record(finished);
    }
    else if(playing)
    {
        // The previous frame belongs to Edit mode or to the switch into Play.
        mFrameStats->Clear();
    }
    mStatsPlaying = playing;
}

void EditorApplication::updateProfileRun()
{
    if(mProfileSecondsLeft <= 0.0f || mStartupProject || !mSimulation || !mWindow)
    {
        return;
    }
    if(mFramesBeforeProfile > 0)
    {
        if(--mFramesBeforeProfile == 0)
        {
            // The layout is loaded by now. A measuring run never writes it back: closing from
            // here saves the panels collapsed.
            ImGui::GetIO().IniFilename = nullptr;
            mSimulation->SetProfileOnPlay(true);
            mSimulation->Play();
        }
        return;
    }
    mProfileSecondsLeft -= mWindow->GetDeltaTime();
    if(mProfileSecondsLeft <= 0.0f)
    {
        mSimulation->Stop();
        mSimulation->FlushPending();
        mWindow->Close();
    }
}

void EditorApplication::syncShaderGraphs()
{
    const auto now = Clock::now();
    if(now < mNextGraphCheck)
        return;
    mNextGraphCheck = now + std::chrono::milliseconds(500);
    const auto services = GetMainServiceProvider();
    const auto root = services->GetService<ProjectSession>()->GetProjectRoot();
    const auto options = services->GetService<fra::EngineOptions>();
    const auto slots = fg::ShaderGraphSlots::Read(
        root ? *root / "Resources" : std::filesystem::path{}, options->shaderRoot);
    if(slots == mShaderGraphs)
        return;
    if(slots.Install(*services->GetService<fra::MaterialTechniqueRegistry>()))
    {
        mShaderGraphs = slots;
        editor::RebuildRenderGraph(mRenderer);
    }
}

void EditorApplication::Update()
{
    syncShaderGraphs();
    recordFrameStats();
    updateProfileRun();
    // By the second frame the first one is on screen, so the window no longer opens black.
    if(mStartupSplash && mWindow && ++mStartupFrames == 2)
    {
        mStartupSplash->Reveal(*mWindow);
        mStartupSplash.reset();
    }
    if(const auto project = std::exchange(mStartupProject, std::nullopt))
    {
        const auto session = GetMainServiceProvider()->GetService<ProjectSession>();
        if(!session->OpenProject(*project))
        {
            std::fprintf(stderr, "Unable to open %s: %s\n", project->string().c_str(),
                         session->GetLastError().c_str());
        }
    }
    mMcp.RecordFrame(mWindow ? mWindow->GetDeltaTime() : 0.0f);
    mMcpPollAccum += mWindow ? mWindow->GetDeltaTime() : 0.0f;
    if(mMcpPollAccum >= 1.0f / 30.0f)
    {
        mMcpPollAccum = 0.0f;
        mMcp.Poll();
    }
    // Poll every frame: monitor moves often skip DISPLAY_SCALE_CHANGED until resize.
    syncUiScale();
    EditorWindowLayout::SyncDisplayScale(*mWindow);

    // Apply Play/Stop queued on the previous GUI frame before viewport claims so
    // Editor vs Gameplay exclusivity matches the new mode immediately.
    if(mSimulation)
    {
        mSimulation->FlushPending();
        syncPlayPipelines();
    }

    auto &flags = ImGui::GetIO().ConfigFlags;
    // Logs stay selectable and copyable from the keyboard while the game runs.
    if(mSimulation && mSimulation->IsPlaying() && !SelectableText::HasKeyboardFocus())
    {
        flags |= ImGuiConfigFlags_NoKeyboard;
    }
    else
    {
        flags &= ~ImGuiConfigFlags_NoKeyboard;
    }

    syncPlayWindow();
    EditorViewportHost::BeginFrame();

    if(mSimulation)
    {
        mSimulation->SetDeferModeChanges(true);
    }
    AbstractApplication::Update();
    mFrameSample.waitMs += ElapsedMs(mWaitStart); // Present
    if(mSimulation)
    {
        mSimulation->SetDeferModeChanges(false);
    }
    // Flush entities created from Hierarchy/menus during onGui this frame.
    mRegistry->ExecuteTasks();
}

void EditorApplication::OnAfterGuiLayout()
{
    // Last request wins: the play window outranks every Editor panel.
    if(mPlayWindow->IsActive() && mPlayViewport)
    {
        const auto size = mPlayWindow->window->GetPixelSize();
        if(size.width > 0 && size.height > 0)
        {
            EditorViewportHost::Request({mPlayViewport.get(), size.width, size.height, true});
        }
    }
    EditorViewportHost::ApplyClaims();
    // BeginFrame follows: it waits for a free frame slot and a swapchain image.
    mWaitStart = Clock::now();
}

void EditorApplication::OnAfterBeginFrame()
{
    mFrameSample.waitMs += ElapsedMs(mWaitStart);
    EditorViewportHost::ReassertActiveClaim();
}

void EditorApplication::OnBeforePresent()
{
    mWaitStart = Clock::now();
}

bool EditorApplication::ShouldBootstrapViewportFallback() const
{
    return !EditorViewportHost::HasActiveClaim();
}

bool EditorApplication::OpenPlayWindow()
{
    if(mPlayWindow->IsActive())
    {
        return true;
    }

    const auto  session = GetMainServiceProvider()->GetService<ProjectSession>();
    const auto &game    = session->ProjectGraphicsConfig();
    const auto  title = session->GetDescriptor().branding.displayName;
    auto window = CreateWindow([&](fra::WindowOptionsBuilder &options) {
        options.SetTitle(title.empty() ? "Frigga Play" : title)
            .SetWidth(game.width)
            .SetHeight(game.height)
            .SetFullscreen(false)
            // The main window may default to hidden (startup splash).
            .SetHidden(false);
    });
    if(!window)
    {
        return false;
    }
    EditorWindowLayout::Maximize(*window);
    // Wind is per renderer; the quality is already set on the shared SceneRenderer.
    GetWindowServices(*window)->GetService<fra::Renderer>()->SetWind(
        fg::MakeFoliageSettings(game).wind);
    mPlayWindow->window = std::move(window);

    // Freya delivers keyboard and mouse events only to the source window's EventManager, while
    // Input, the game HUD and gameplay modules listen on the main window's. Gamepad events
    // already reach every window. The subscriptions die with the play window's scope.
    const auto from = GetWindowServices(*mPlayWindow->window)->GetService<fra::EventManager>();
    const auto to   = GetMainServiceProvider()->GetService<fra::EventManager>();
    Forward<fra::KeyPressedEvent>(*from, to);
    Forward<fra::KeyReleasedEvent>(*from, to);
    Forward<fra::TextInputEvent>(*from, to);
    Forward<fra::TextEditingEvent>(*from, to);
    Forward<fra::MouseMoveEvent>(*from, to);
    Forward<fra::MouseButtonPressedEvent>(*from, to);
    Forward<fra::MouseButtonReleasedEvent>(*from, to);
    Forward<fra::MouseWheelEvent>(*from, to);
    // Input reads the wheel from ImGui, which ignores windows it does not own.
    from->Subscribe<fra::MouseWheelEvent>([input = mInput](const fra::MouseWheelEvent &event) {
        if(input)
        {
            input->InjectMouseScroll(event.y);
        }
    });

    if(!mPlayViewport)
    {
        mPlayViewport = skr::MakeArc<fg::ViewportTarget>(mRenderer);
    }
    return true;
}

void EditorApplication::syncPlayWindow()
{
    if(!mPlayWindow->window)
    {
        return;
    }

    const bool playing = mSimulation && mSimulation->IsPlaying();
    if(mPlayWindow->window->IsRunning() && playing)
    {
        return;
    }
    if(playing)
    {
        mSimulation->Stop();
        mSimulation->FlushPending();
        syncPlayPipelines();
    }
    mPlayWindow->window->Close();
    mPlayWindow->window.reset();
    if(mPlayViewport)
    {
        mPlayViewport->Suspend();
    }
}

void EditorApplication::UpdateSecondaryWindow(const skr::Arc<fra::Window> &window)
{
    // The main frame, with the game in its offscreen output, is already submitted.
    if(!window || window != mPlayWindow->window || !window->IsRunning())
    {
        return;
    }
    (void)fra::Advanced(*GetRenderer(*window)).PresentViewportOf(*mRenderer);
}
