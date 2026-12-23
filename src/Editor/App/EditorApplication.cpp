#include "EditorApplication.hpp"

#include "Editor/Viewport/EditorViewportHost.hpp"
#include "Editor/Ui/MaterialPicker.hpp"
#include "Editor/Theme/UiScale.hpp"
#include "Editor/Theme/BootstrapIconsFont.hpp"
#include "Editor/Theme/EditorTheme.hpp"

namespace
{
    float ElapsedMs(std::chrono::steady_clock::time_point start)
    {
        return std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start)
            .count();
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
      mFrameStats(serviceProvider->GetService<diagnostics::FrameStatsHistory>())
{
    mStartupProject = serviceProvider->GetService<EditorStartup>()->project;

    PushLayer(mScope->GetServiceProvider()->GetService<HomeLayer>());
    PushLayer(mScope->GetServiceProvider()->GetService<MainLayer>());
    PushLayer(mScope->GetServiceProvider()->GetService<MaterialPicker>());
    PushLayer(mScope->GetServiceProvider()->GetService<PreferencesLayer>());
    PushLayer(mScope->GetServiceProvider()->GetService<InputMapLayer>());

    EditorUiScale::Sync(mWindow->GetScale());

    ImGuiIO &io = ImGui::GetIO();
    io.Fonts->AddFontFromFileTTF("Resources/Fonts/OpenSans.ttf", 18);

    static const ImWchar icons_ranges[] = {ICON_MIN_BTSP, ICON_MAX_BTSP, 0};
    ImFontConfig icons_config;
    icons_config.MergeMode  = true;
    icons_config.PixelSnapH = true;
    io.Fonts->AddFontFromFileTTF("Resources/Fonts/BootstrapIconsFont.ttf", 16, &icons_config,
                                 icons_ranges);

    // Edit mode at startup: only Render (animation preview + draw) ticks.
    syncPlayPipelines();
    std::string mcpError;
    if(!mMcp.Start(mcpError))
    {
        std::fprintf(stderr, "Unable to start Editor MCP service: %s\n", mcpError.c_str());
    }
}

void EditorApplication::syncPlayPipelines()
{
    if(!mSystemManager || !mSimulation)
    {
        return;
    }

    const bool playing = mSimulation->IsPlaying();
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

void EditorApplication::Update()
{
    recordFrameStats();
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
    EditorUiScale::Sync(mWindow->GetScale());

    // Apply Play/Stop queued on the previous GUI frame before viewport claims so
    // Editor vs Gameplay exclusivity matches the new mode immediately.
    if(mSimulation)
    {
        mSimulation->FlushPending();
        syncPlayPipelines();
    }

    auto &flags = ImGui::GetIO().ConfigFlags;
    if(mSimulation && mSimulation->IsPlaying())
    {
        flags |= ImGuiConfigFlags_NoKeyboard;
    }
    else
    {
        flags &= ~ImGuiConfigFlags_NoKeyboard;
    }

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
