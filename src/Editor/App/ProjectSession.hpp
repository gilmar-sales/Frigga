#pragma once

#include "Editor/Assets/AssetMove.hpp"
#include <cstdint>
#include <functional>

#include "Editor/Project/BuildJob.hpp"
#include "Editor/Project/ProjectDescriptor.hpp"
#include "Editor/Project/ModuleCatalog.hpp"
#include "../Preferences/EditorPreferences.hpp"
#include "../Paths/EditorPaths.hpp"
#include "../Publish/PublishPipeline.hpp"

#include <Frigga/Asset/AssetFwd.hpp>
#include <Frigga/Graphics/GraphicsConfig.hpp>
#include <Frigga/Input/Input.hpp>
#include <Frigga/Module/GameplayModuleHost.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneLoader.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

enum class EditorSessionMode : std::uint8_t
{
    Home = 0,
    Editor,
};

enum class EditorBackgroundTaskState : std::uint8_t
{
    Running = 0,
    Succeeded,
    Failed,
};

/// What the splash screen shows while a project loads.
struct ProjectLoadStatus
{
    std::string projectName;
    std::string detail;
    float progress = 0.0f;
    /// Waiting on the gameplay module build; the editor can be entered before it ends.
    bool building = false;
};

struct EditorBackgroundTask
{
    std::string id;
    std::string title;
    std::string detail;
    EditorBackgroundTaskState state = EditorBackgroundTaskState::Running;
    float progress                  = 0.0f;
    bool determinate                = false;
    std::string logTail;
    /// Number of the first line in `logTail`; grows as older lines (and logs) are dropped.
    std::uint64_t logFirstLine = 0;
};

/// A scene switch the Editor is showing progress for.
struct SceneOpenStatus
{
    std::string sceneName;
    fg::SceneLoadPhase phase = fg::SceneLoadPhase::Preparing;
    float progress           = 0.0f;
    float elapsedSeconds     = 0.0f;
    /// Set once the phase is Failed.
    std::string error;
    /// Items of the phase; see fg::SceneLoadStatus.
    std::size_t done  = 0;
    std::size_t total = 0;
    /// False once the new scene is in place.
    bool canCancel = true;
};

/**
 * Owns the open Frigga project (if any), engine path discovery, module build/load,
 * and Home ↔ Editor mode transitions.
 */
class ProjectSession
{
  public:
    ProjectSession(skr::Arc<fg::Scene> scene, skr::Arc<fg::SceneLoader> sceneLoader,
                   skr::Arc<fg::GameplayModuleHost> moduleHost,
                   skr::Arc<fg::SceneSimulationState> simulation, skr::Arc<fg::Input> input,
                   skr::Arc<fg::AssetRegistry> assets, skr::Arc<fr::Registry> registry,
                   skr::Arc<EditorPreferences> preferences, skr::Arc<fra::Window> window,
                   skr::Arc<skr::Logger<ProjectSession>> logger,
                   skr::Arc<publish::IProcessRunner> processRunner,
                   skr::Arc<publish::IAssetService> assetService,
                   skr::Arc<publish::PipelineFactory> pipelineFactory);
    ~ProjectSession();

    ProjectSession(const ProjectSession &)            = delete;
    ProjectSession &operator=(const ProjectSession &) = delete;

    /// Poll async build completion / trigger module reload. Call from the main thread.
    void Poll();

    [[nodiscard]] EditorSessionMode GetMode() const
    {
        return mMode;
    }
    [[nodiscard]] bool IsInEditor() const
    {
        return mMode == EditorSessionMode::Editor;
    }
    [[nodiscard]] bool HasProject() const
    {
        return mProjectFile.has_value() && !IsLoadingProject();
    }
    [[nodiscard]] std::uint64_t ProjectGeneration() const
    {
        return mProjectGeneration;
    }
    [[nodiscard]] const std::optional<std::filesystem::path> &GetProjectFile() const
    {
        return mProjectFile;
    }
    [[nodiscard]] const ProjectDescriptor &GetDescriptor() const
    {
        return mDescriptor;
    }
    [[nodiscard]] std::string GetStatusMessage() const;
    [[nodiscard]] std::string GetLastError() const;

    [[nodiscard]] bool IsBuilding() const
    {
        return mBuildJob.IsRunning();
    }
    [[nodiscard]] ModuleBuildPhase GetBuildPhase() const;
    /// 0..1 when known from Ninja; otherwise an animated indeterminate value for UI.
    [[nodiscard]] float GetBuildProgress() const;
    [[nodiscard]] bool IsBuildProgressDeterminate() const;

    /// Background jobs for the Rider-style status / notifications strip (currently: module build).
    [[nodiscard]] std::vector<EditorBackgroundTask> GetBackgroundTasks() const;
    [[nodiscard]] bool HasRunningBackgroundTasks() const;

    /// Absolute paths to the Frigga source tree and its build dir (for scaffolds).
    [[nodiscard]] static std::filesystem::path DiscoverFriggaRoot();
    [[nodiscard]] static std::filesystem::path DiscoverFriggaBuild();
    /// Packaged `Sdk/` next to the Editor when present; otherwise the engine source tree.
    [[nodiscard]] static std::filesystem::path DiscoverFriggaSdk();
    [[nodiscard]] static std::filesystem::path ExecutablePath();

    bool CreateProject(const std::filesystem::path &parentDir, std::string name,
                       fg::SceneTemplate sceneTemplate);
    /// Starts loading a project. The work runs in stages driven by AdvanceProjectLoad so the
    /// splash screen can repaint between them; failures are reported through GetLastError.
    bool OpenProject(const std::filesystem::path &projectFile);
    [[nodiscard]] bool IsLoadingProject() const
    {
        return mLoadStage != LoadStage::Idle;
    }
    [[nodiscard]] ProjectLoadStatus GetProjectLoadStatus() const;
    /// Runs the next load stage (blocking), or polls the module build.
    void AdvanceProjectLoad();
    /// Aborts the load and returns to Home. While modules build, use SkipProjectBuildWait.
    void CancelProjectLoad();
    /// Enters the editor now and lets the module build finish in the background.
    void SkipProjectBuildWait();
    /// Deletes the project folder on disk and removes it from recent projects.
    /// Requires a valid frigga.project under the target root. Refuses if that project is open.
    bool DeleteProject(const std::filesystem::path &projectFileOrRoot);
    void CloseToHome();

    [[nodiscard]] std::optional<std::filesystem::path> GetProjectRoot() const;
    [[nodiscard]] std::filesystem::path GetScenesDirectory() const;
    [[nodiscard]] std::filesystem::path GetResourcesDirectory() const;
    /// Absolute paths to `Scenes/*.json` in the open project (sorted by filename).
    [[nodiscard]] std::vector<std::filesystem::path> ListSceneFiles() const;
    /// Opens a scene before returning, blocking the frame. For callers that need the result, such
    /// as MCP; the UI uses RequestOpenScene.
    bool OpenSceneFile(const std::filesystem::path &scenePath);
    /// Starts opening a scene in the background, with progress in GetSceneOpenStatus. False when
    /// it cannot start; see GetLastError.
    bool RequestOpenScene(const std::filesystem::path &scenePath);
    /// Empty when no scene is being opened. A failure stays until DismissSceneOpen.
    [[nodiscard]] std::optional<SceneOpenStatus> GetSceneOpenStatus() const;
    [[nodiscard]] bool IsOpeningScene() const
    {
        return mSceneOpen.has_value();
    }
    /// Keeps the current scene.
    void CancelSceneOpen();
    /// Closes a failed open.
    void DismissSceneOpen();
    /// Creates `Scenes/<name>.json` from a template and opens it. Updates startup scene.
    bool CreateScene(std::string name, fg::SceneTemplate sceneTemplate,
                     bool setAsStartup = true);
    bool SetStartupScene(const std::filesystem::path &scenePath);
    [[nodiscard]] bool IsStartupScene(const std::filesystem::path &scenePath) const;
    [[nodiscard]] bool IsOpenScene(const std::filesystem::path &scenePath) const;
    /// Copies the saved file, without unsaved edits, and returns the copy.
    std::optional<std::filesystem::path> DuplicateScene(const std::filesystem::path &scenePath);
    /// Follows the rename in the open scene and in the startup scene.
    bool RenameScene(const std::filesystem::path &scenePath, std::string_view name);
    /// Refuses the startup scene and the open one.
    bool DeleteScene(const std::filesystem::path &scenePath);

    /// Starts an asynchronous cmake configure+build. Empty @p cmakeTarget builds all modules.
    bool BuildModule(std::string cmakeTarget = {});
    /// Runs the staged publish pipeline (validate, configure, build, install, cook, stage,
    /// finalize) asynchronously. A non-empty destination is only replaced with @p cleanDestination.
    bool PublishGame(const std::filesystem::path &destination,
                     publish::Profile profile = publish::Profile::Shipping,
                     bool cleanDestination    = false);
    bool ReloadModule();
    void UnloadModule();
    void DismissBuildUi();

    bool CreateModule(std::string name);
    bool InstallModuleFrom(const std::filesystem::path &sourceRoot);
    bool ExportModule(std::string_view moduleId);
    bool SetModuleEnabled(std::string_view moduleId, bool enabled);
    /// Removes the module and its sources from the project. Cannot be undone.
    bool DeleteModule(std::string_view moduleId);
    bool SaveDescriptor();
    /// Name the published game shows in its window title. Empty falls back to the project name.
    bool SetGameTitle(std::string title);
    /// Freyr options of the game; the Editor's own world keeps the ones it started with.
    bool SetGameEcsOptions(const ProjectEcsOptions &options);

    /// The open project's graphics.json. Rendering fields are refreshed from the Editor's
    /// working copy when saving; the game window fields are edited here.
    [[nodiscard]] fg::GraphicsConfig &ProjectGraphicsConfig()
    {
        return mProjectGraphics;
    }
    /// False when graphics.json could not be read, so it is never overwritten.
    [[nodiscard]] bool HasProjectGraphics() const
    {
        return mHasProjectGraphics;
    }
    bool SaveProjectGraphics();

    /// Writes the live pipeline/system layout to `{project}/ecs.json`.
    bool SaveEcsLayout();
    /// Load/apply ecs.json after module attach (creates the file on first use).
    void SyncEcsLayout();

    /// Writes the material library to `{project}/Resources/Materials/library.json`. Skipped
    /// until the project's library has loaded, so a failed load cannot overwrite it.
    bool SaveMaterialLibrary();

    /// Renames or moves an asset (paths relative to Resources/). The open scene and the
    /// material library are saved, the references on disk rewritten and both loaded again.
    bool MoveAsset(std::string_view from, std::string_view to, editorassets::MoveReport &report,
                   std::string &error);

    /// Migrates the open project to the current format (or force-rewrites managed files).
    bool MigrateOpenProject(bool force = false);

    /// Opens the current project folder in the preferred code editor (preferences.tools).
    bool OpenInCodeEditor();
    /// Opens any project folder / frigga.project path in the preferred code editor.
    bool OpenInCodeEditor(const std::filesystem::path &projectFileOrRoot);

    /// Loads a project for the standalone play window (headless: no Editor mode, layout or
    /// recent-project side effects). Fails when a gameplay module is not built yet.
    bool OpenForPlayWindow(const std::filesystem::path &projectFile);
    /// Starts `Editor --play-window --project <open project>` as a detached process with its own
    /// window. @p profile adds `--profile` (Freyr Perfetto trace of that session only).
    bool LaunchPlayWindow(bool profile);

    /// Play mode switch. When on, Play (toolbar, Game menu, Ctrl+P) starts the project in a
    /// standalone play window instead of an Editor play session, so the Editor stops rendering
    /// the game. Session-only: not persisted.
    [[nodiscard]] bool GetPlayInNewWindow() const
    {
        return mPlayInNewWindow;
    }
    void SetPlayInNewWindow(bool enabled)
    {
        mPlayInNewWindow = enabled;
    }
    /// Starts play according to the mode. In new-window mode it launches the play window with
    /// profiling taken from "Profile on Play", unless the Editor is already playing. Otherwise it
    /// starts the Editor play session.
    void RequestPlay(fg::SceneSimulationState &simulation);

    /// Installed by the Editor app: opens the play window as a secondary Freya window of the
    /// running process (shares assets and the ECS world). Returns false when it cannot open.
    using PlayWindowOpener = std::function<bool()>;
    void SetPlayWindowOpener(PlayWindowOpener opener)
    {
        mPlayWindowOpener = std::move(opener);
    }

  private:
    /// The next stage AdvanceProjectLoad runs, in order.
    enum class LoadStage : std::uint8_t
    {
        Idle,
        ReadProject,
        Resources,
        Modules,
        Scene,
        Build,
        Finish,
    };

    void failProjectLoad(std::string message);
    void abortProjectLoad();
    bool enterEditor(const std::filesystem::path &projectFile, ProjectDescriptor desc,
                     bool loadModule = true);
    bool migrateProjectFile(const std::filesystem::path &projectFile, ProjectDescriptor &desc,
                            bool force);
    /// Rediscover SDK/root/build when stored hints are missing or invalid; normalize lib names.
    void applyLocalEnginePaths(ProjectDescriptor &desc);
    void touchRecent();
    void loadProjectInputBindings(const std::filesystem::path &projectRoot);
    void loadProjectGraphics(const std::filesystem::path &projectRoot);
    void bindProjectResources(const std::filesystem::path &projectRoot);
    void unbindProjectResources();
    bool canChangeProject();
    int runBuildJob(std::stop_token stop, const std::filesystem::path &root,
                    const std::filesystem::path &buildDir, const std::string &cmakeTarget,
                    const ProjectDescriptor &engine);
    bool startBuildJob(std::function<int(std::stop_token)> work);
    /// Applies a finished job's exit code (taken by Poll) to the phase and status.
    void applyBuildResult(int exitCode);
    bool reloadModule();
    void writeEditorSessionMarker();
    void clearEditorSessionMarker();
    [[nodiscard]] std::filesystem::path moduleLibraryAbsolute() const;
    [[nodiscard]] std::filesystem::path moduleLibraryAbsolute(const ProjectModuleEntry &entry) const;
    [[nodiscard]] bool anyEnabledModuleMissing() const;
    bool tryLoadPendingStartupScene();
    bool loadEnabledModules();
    bool canOpenScene(const std::filesystem::path &scenePath);
    bool canEditSceneFile(const std::filesystem::path &scenePath);
    void pollSceneOpen();
    [[nodiscard]] static std::filesystem::path projectRootFromPath(
        const std::filesystem::path &projectFileOrRoot);

    struct PendingSceneOpen
    {
        std::filesystem::path path;
        std::chrono::steady_clock::time_point start;
        std::string error;
    };

    skr::Arc<fg::Scene> mScene;
    skr::Arc<fg::SceneLoader> mSceneLoader;
    std::optional<PendingSceneOpen> mSceneOpen;
    skr::Arc<fg::GameplayModuleHost> mModuleHost;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<fg::Input> mInput;
    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<EditorPreferences> mPreferences;
    skr::Arc<fra::Window> mWindow;
    skr::Arc<skr::Logger<ProjectSession>> mLogger;
    skr::Arc<publish::IProcessRunner> mProcessRunner;
    skr::Arc<publish::IAssetService> mAssetService;
    skr::Arc<publish::PipelineFactory> mPipelineFactory;
    bool mPlayInNewWindow = false;
    PlayWindowOpener mPlayWindowOpener;

    EditorSessionMode mMode = EditorSessionMode::Home;
    std::optional<std::filesystem::path> mProjectFile;
    std::uint64_t mProjectGeneration = 0;
    bool mMaterialLibraryLoaded = false;
    std::optional<std::filesystem::path> mPendingStartupScene;
    ProjectDescriptor mDescriptor {};
    fg::GraphicsConfig mProjectGraphics {};
    bool mHasProjectGraphics = false;

    LoadStage mLoadStage = LoadStage::Idle;
    std::filesystem::path mLoadProjectFile;
    bool mLoadOpensCodeEditor = false;

    /// Guards mStatusMessage and mLastError only. The job's state has its own mutex in BuildJob.
    /// Lock order when both are held: mMutex first, then the job's mutex.
    mutable std::mutex mMutex;
    std::string mStatusMessage;
    std::string mLastError;

    std::filesystem::path mPublishDestination;
    // Declared last: the worker captures this session, so the job must be destroyed (joined)
    // before any member above. ~ProjectSession stops it explicitly before anything else.
    BuildJob mBuildJob;
};
