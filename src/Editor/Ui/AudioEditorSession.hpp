#pragma once

#include "Editor/Audio/AudioDocument.hpp"
#include "Editor/History/CommandHistory.hpp"
#include "Editor/Selection/SelectionContext.hpp"
#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/Audio/AudioController.hpp"
#include "Frigga/Audio/IAudioEngine.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Freyr/Freyr.hpp>
#include <Frigga/Core/Layer.hpp>

#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

class AssetLibrary;

/// What the audio event panels share: the banks being edited, the audition voice and the
/// waveform peaks. It draws nothing; as the first layer of the workflow it runs before them.
class AudioEditorSession: public fg::Layer
{
  public:
    AudioEditorSession(skr::Arc<fg::AssetRegistry> assets, skr::Arc<fg::IAudioEngine> engine,
                       skr::Arc<fg::AudioController> controller,
                       skr::Arc<fg::SceneSimulationState> simulation,
                       skr::Arc<SelectionContext> selection, skr::Arc<fr::Registry> registry,
                       skr::Arc<AssetLibrary> library);
    ~AudioEditorSession() override;

    void onGui() override;
    void onUpdate() override;
    void onSuspend() override;

    editoraudio::AudioDocument document;

    /// How the audition plays, edited by the Audition panel.
    struct AuditionSettings
    {
        bool loop    = false;
        bool spatial = false;
        float x      = 0.0f;  ///< Metres to the right of the listener.
        float z      = -5.0f; ///< Negative is in front.
        std::map<std::string, float> parameters;
    };
    AuditionSettings audition;

    /// Clip picked in the browser, shown by the waveform until an event is selected again.
    std::string browsedClip;
    std::string status;

    /// The Mixer panel owns the mixer document; set by the workflow.
    std::function<void(const fg::AudioParameterDef &)> declareParameter;

    /// Editing is off while the game plays.
    [[nodiscard]] bool Editable() const;
    [[nodiscard]] fg::AssetRegistry &Assets()
    {
        return *mAssets;
    }
    [[nodiscard]] AssetLibrary &Library()
    {
        return *mLibrary;
    }
    /// The mixer the engine plays, unsaved changes included.
    [[nodiscard]] const fg::AudioMixerDefinition &Mixer() const;
    [[nodiscard]] std::vector<std::string> BusPaths() const;
    [[nodiscard]] std::vector<std::string> ParameterNames() const;
    /// Audio clips of the project, relative to Resources/.
    [[nodiscard]] std::vector<std::string> ClipPaths() const;
    [[nodiscard]] bool ClipExists(const std::string &clip) const;
    [[nodiscard]] const std::vector<editoraudio::EventWarning> &Warnings() const
    {
        return mWarnings;
    }

    /// Runs @p action before the next frame is drawn: panels hold references into the
    /// definitions while drawing, so structural changes wait.
    void Defer(std::function<void()> action)
    {
        mDeferred.push_back(std::move(action));
    }
    /// Ctrl+Z / Ctrl+Y and Space for the focused panel. Call inside its window.
    void HandleShortcuts();

    void SaveAll();
    void Revert(const std::string &bank);
    void CreateBank(std::string name);
    void GenerateCode();
    void AssignToSelectedEntity(const std::string &eventPath);
    /// New event from dropped clips, next to the selected one.
    void CreateEvent(const std::vector<std::string> &clips, fg::AudioNodeKind kind);
    /// The bank new events go to, creating a first one when the project has none.
    [[nodiscard]] std::string TargetBank();

    /// Plays the selected event as it is now, saved or not.
    void Play();
    /// Plays one node of the selected event on its own.
    void PlayNode(const fg::AudioNodeDef &node);
    void PlayClip(const std::string &clip);
    void Stop();
    [[nodiscard]] bool Playing() const;
    /// Sends `audition` to the playing voice.
    void ApplyAudition();
    /// Seconds into @p clip of the audition voice playing it.
    [[nodiscard]] std::optional<float> Playhead(const std::string &clip) const;

    /// Peaks of a clip, decoded on a worker thread; null until ready or when unreadable.
    [[nodiscard]] std::shared_ptr<const fg::WaveformData> Peaks(const std::string &clip);

  private:
    struct PeaksEntry
    {
        std::filesystem::file_time_type stamp;
        std::shared_ptr<const fg::WaveformData> data; ///< Null until decoded.
    };

    void refresh();
    void start(const fg::AudioBankEventDef &event);
    void decodeLoop(const std::stop_token &stop);

    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<fg::IAudioEngine> mEngine;
    skr::Arc<fg::AudioController> mController;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<SelectionContext> mSelection;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<AssetLibrary> mLibrary;

    std::vector<std::function<void()>> mDeferred;
    std::vector<editoraudio::EventWarning> mWarnings;
    HistoryStep mStep = HistoryStep::None;

    std::filesystem::path mRoot;
    std::map<std::string, std::filesystem::file_time_type> mStamps;
    std::filesystem::file_time_type mMixerStamp{};
    std::uint64_t mCatalogGeneration = 0;
    std::chrono::steady_clock::time_point mNextRefresh{};
    bool mScanned = false;

    fg::AudioEventInstance mInstance{};
    bool mEventLoops = false; ///< The playing event loops by itself.
    /// Event the audition plays, to follow edits to its attenuation; event -1 for a lone clip.
    editoraudio::Selection mAuditioned;
    fg::AudioAttenuationDef mAttenuation;
    bool mWasPlaying = false;

    std::mutex mMutex;
    std::condition_variable_any mWake;
    std::map<std::string, PeaksEntry> mPeaks; ///< Guarded by mMutex.
    std::deque<std::string> mPeakJobs;        ///< Guarded by mMutex.
    /// Last: joined before anything it uses is destroyed.
    std::jthread mWorker;
};
