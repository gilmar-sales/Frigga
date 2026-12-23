#pragma once

#include "McpTransport.hpp"

#include "Editor/App/ProjectSession.hpp"
#include "Editor/Diagnostics/LogHistory.hpp"
#include "Editor/Diagnostics/RenderStatsHistory.hpp"
#include "Editor/Diagnostics/TraceSlot.hpp"

#include <Freya/Core/Renderer.hpp>
#include <Frigga/Input/Input.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>
#include <Skirnir/Common/Arc.hpp>
#include <Skirnir/Logging/Logger.hpp>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <future>
#include <mutex>
#include <optional>
#include <queue>
#include <string>
#include <thread>

class EditorMcpService
{
  public:
    EditorMcpService(skr::Arc<ProjectSession> session, skr::Arc<fg::Scene> scene,
                     skr::Arc<fg::SceneSimulationState> simulation, skr::Arc<fg::Input> input,
                     skr::Arc<fra::Renderer> renderer,
                     skr::Arc<diagnostics::TraceSlot> openTrace,
                     const skr::Arc<skr::LoggerOptions> &loggerOptions,
                     skr::Arc<skr::Logger<EditorMcpService>> logger);
    ~EditorMcpService();

    EditorMcpService(const EditorMcpService &) = delete;
    EditorMcpService &operator=(const EditorMcpService &) = delete;

    bool Start(std::string &error);
    void Stop();
    void Poll();
    /// Samples the renderer counters and completes viewport captures; call once per frame.
    void RecordFrame(float deltaTime);

    [[nodiscard]] const std::filesystem::path &EndpointFile() const
    {
        return mEndpointFile;
    }

  private:
    struct Request
    {
        std::string id;
        std::string method;
        std::string params;
        std::promise<std::string> response;
    };

    std::string Dispatch(const Request &request);
    std::string ProjectInspect() const;
    std::string SceneInspect() const;
    std::string InputInspect() const;
    std::string HandleInputReplace(std::string_view params);
    std::string HandleSceneOpen(std::string_view params);
    std::string HandleSceneCreate(std::string_view params);
    std::string HandleSceneSave() const;
    std::string HandleSceneReplaceSnapshot(std::string_view params);
    std::string HandleAssetsValidate() const;
    std::string HandleAssetsList() const;
    std::string HandleAssetsCook(std::string_view params) const;
    std::string HandleLogsRecent(std::string_view request) const;
    std::string HandleRenderStats(std::string_view request);
    std::string HandleRenderDebugView(std::string_view request);
    std::string HandleInputSimulate(std::string_view request);
    /// Answered by a later RecordFrame, once the GPU has finished the captured frame.
    void BeginViewportCapture(const skr::Arc<Request> &request);
    void CompleteViewportCapture();
    /// Answers profiler.* requests; empty while the trace is being parsed on a worker thread.
    std::optional<std::string> HandleProfiler(const Request &request);
    void PollProfilerRequests();
    std::string HandleRuntimeStart(std::string_view request);
    std::string HandleRuntime(std::string_view method);
    std::string HandleEditorInvoke(std::string_view params);
    std::string HandleModulesList() const;
    std::string HandleModulesCreate(std::string_view params);
    std::string HandleModulesBuild(std::string_view params);
    std::string HandleModulesReload();
    std::string HandleModulesSetEnabled(std::string_view params);

    void NetworkLoop(std::intptr_t server);
    void FailPending(std::string_view message);

    skr::Arc<ProjectSession> mSession;
    skr::Arc<fg::Scene> mScene;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<fg::Input> mInput;
    skr::Arc<fra::Renderer> mRenderer;
    /// Trace shown in the Profiler panel. Other files go through mTrace, so that a request never
    /// changes what the user is looking at.
    skr::Arc<diagnostics::TraceSlot> mOpenTrace;
    diagnostics::TraceSlot mTrace;
    std::queue<skr::Arc<Request>> mProfilerRequests;
    skr::Arc<skr::Logger<EditorMcpService>> mLogger;
    skr::Arc<diagnostics::LogHistory> mLogs;
    diagnostics::RenderStatsHistory mRenderStats;
    skr::Arc<Request> mCaptureRequest;
    std::uint32_t mCaptureMaxWidth   = 0;
    std::uint32_t mCaptureFramesLeft = 0;
    std::atomic<bool> mRunning {false};
    std::thread mNetworkThread;
    std::mutex mQueueMutex;
    std::queue<skr::Arc<Request>> mRequests;
    std::filesystem::path mEndpointFile;
    std::string mToken;
};
