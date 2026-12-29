#include "AudioEditorSession.hpp"

#include "Editor/Audio/AudioCodegen.hpp"
#include "Editor/Ui/AssetLibrary.hpp"
#include "Editor/Ui/AudioEditRequest.hpp"
#include "Editor/Ui/HistoryShortcut.hpp"
#include "Frigga/Asset/AssetRegistry.hpp"
#include "Frigga/Audio/AudioBankIO.hpp"
#include "Frigga/ECS/Components/AudioSourceComponent.hpp"
#include "Frigga/ECS/Components/NameComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"

#include <algorithm>

namespace
{
    constexpr auto kRefreshInterval = std::chrono::milliseconds(500);
    /// Never a bank path, so auditioning a node does not replace an authored event.
    constexpr const char *kNodePreviewPath = "event:/__editor/preview";

    std::filesystem::file_time_type StampOf(const std::filesystem::path &path)
    {
        std::error_code ec;
        const auto stamp = std::filesystem::last_write_time(path, ec);
        return ec ? std::filesystem::file_time_type{} : stamp;
    }
} // namespace

AudioEditorSession::AudioEditorSession(skr::Arc<fg::AssetRegistry> assets,
                                       skr::Arc<fg::IAudioEngine> engine,
                                       skr::Arc<fg::AudioController> controller,
                                       skr::Arc<fg::SceneSimulationState> simulation,
                                       skr::Arc<SelectionContext> selection,
                                       skr::Arc<fr::Registry> registry,
                                       skr::Arc<AssetLibrary> library)
    : Layer("Audio Editor"), mAssets(std::move(assets)), mEngine(std::move(engine)),
      mController(std::move(controller)), mSimulation(std::move(simulation)),
      mSelection(std::move(selection)), mRegistry(std::move(registry)),
      mLibrary(std::move(library)), mWorker([this](std::stop_token stop) { decodeLoop(stop); })
{
}

AudioEditorSession::~AudioEditorSession()
{
    mWorker.request_stop();
}

bool AudioEditorSession::Editable() const
{
    return !mSimulation->IsPlaying();
}

const fg::AudioMixerDefinition &AudioEditorSession::Mixer() const
{
    static const auto fallback = fg::DefaultAudioMixer();
    const auto &mixer          = mEngine->GetMixer();
    return mixer.buses.empty() ? fallback : mixer;
}

std::vector<std::string> AudioEditorSession::BusPaths() const
{
    std::vector<std::string> paths;
    for(const auto &bus: Mixer().buses)
    {
        paths.push_back(bus.path);
    }
    return paths;
}

std::vector<std::string> AudioEditorSession::ParameterNames() const
{
    std::vector<std::string> names;
    for(const auto &parameter: Mixer().parameters)
    {
        names.push_back(parameter.name);
    }
    return names;
}

std::vector<std::string> AudioEditorSession::ClipPaths() const
{
    std::vector<std::string> paths;
    const auto &database = mLibrary->Database();
    for(const auto handle: database.ByType(editorassets::AssetType::AudioClip))
    {
        paths.push_back(database.Resolve(handle)->path);
    }
    return paths;
}

bool AudioEditorSession::ClipExists(const std::string &clip) const
{
    std::error_code ec;
    return std::filesystem::is_regular_file(mAssets->ToAbsoluteResourcePath(clip), ec);
}

void AudioEditorSession::onUpdate()
{
    const auto now = std::chrono::steady_clock::now();
    if(now >= mNextRefresh || mCatalogGeneration != mAssets->CatalogGeneration())
    {
        mNextRefresh = now + kRefreshInterval;
        refresh();
    }

    // AudioSystem silences its own voices when Play starts and ends; so does the audition.
    if(mSimulation->IsPlaying() != mWasPlaying)
    {
        mWasPlaying = mSimulation->IsPlaying();
        Stop();
    }
    if(mInstance.IsValid() && mEngine->IsEventAtEnd(mInstance))
    {
        Stop();
    }
}

void AudioEditorSession::onSuspend()
{
    Stop();
}

void AudioEditorSession::refresh()
{
    const auto root = mAssets->ResourcesRoot();
    if(root != mRoot)
    {
        mRoot = root;
        Stop();
        document.Clear();
        mStamps.clear();
        audition = {};
        browsedClip.clear();
        status.clear();
        mScanned = false;
        std::scoped_lock lock(mMutex);
        mPeaks.clear();
        mPeakJobs.clear();
    }
    const bool catalogChanged = mCatalogGeneration != mAssets->CatalogGeneration();
    mCatalogGeneration        = mAssets->CatalogGeneration();

    bool filesChanged = false;
    std::map<std::string, std::filesystem::file_time_type> stamps;
    for(const auto &file: mAssets->DiscoverBankFiles())
    {
        const auto key      = file.generic_string();
        const auto absolute = mAssets->ToAbsoluteResourcePath(key);
        const auto stamp    = StampOf(absolute);
        stamps[key]         = stamp;

        const auto known   = mStamps.find(key);
        const bool changed = known == mStamps.end() || known->second != stamp;
        if(changed || catalogChanged)
        {
            fg::AudioBankDefinition definition;
            std::string error;
            if(!fg::LoadAudioBankFile(absolute, definition, &error))
            {
                status = key + ": " + error;
                continue;
            }
            document.Load(key, definition);
            // An edit from outside the Editor: the engine must hear it too.
            if(changed && known != mStamps.end() && !document.Dirty(key))
            {
                (void)mAssets->ReloadBank(key);
            }
            filesChanged = true;
        }
        // Banks list their events, and the engine plays them, only once loaded.
        (void)mAssets->AcquireBank(file);
    }
    for(const auto &[key, stamp]: mStamps)
    {
        if(!stamps.contains(key))
        {
            document.Drop(key);
            filesChanged = true;
        }
    }
    mStamps = std::move(stamps);

    const auto mixerStamp = StampOf(mRoot / fg::kAudioMixerRelativePath);
    const bool mixerSaved = mixerStamp != mMixerStamp;
    mMixerStamp           = mixerStamp;
    // Opening the project writes nothing; saving a bank or the mixer does.
    if(mScanned && !catalogChanged && (filesChanged || mixerSaved))
    {
        GenerateCode();
    }
    mScanned = true;

    mWarnings = editoraudio::CheckEvents(
        document.Banks(), Mixer(), [this](const std::string &clip) { return ClipExists(clip); });
}

void AudioEditorSession::onGui()
{
    auto deferred = std::exchange(mDeferred, {});
    for(const auto &action: deferred)
    {
        action();
    }

    if(const auto step = std::exchange(mStep, HistoryStep::None); step != HistoryStep::None)
    {
        step == HistoryStep::Undo ? document.Undo() : document.Redo();
        mNextRefresh = {};
    }

    if(!EditorAudioUi::g_editEventRequest.empty())
    {
        const auto request = std::exchange(EditorAudioUi::g_editEventRequest, {});
        if(document.Select(request))
        {
            browsedClip.clear();
        }
        else
        {
            status = "No bank has the event " + request;
        }
    }

    // Heard while the slider moves.
    if(const auto *event = document.SelectedEvent();
       mInstance.IsValid() && event && document.selection.bank == mAuditioned.bank &&
       document.selection.event == mAuditioned.event && event->attenuation != mAttenuation)
    {
        mAttenuation = event->attenuation;
        mEngine->SetEventAttenuation(mInstance, mAttenuation);
    }

    // A drag or a text being typed is one step, recorded when it ends.
    if(!ImGui::IsAnyItemActive() && document.Commit())
    {
        mNextRefresh = {};
    }
    mLibrary->SetBankDirty(document.AnyDirty());
}

void AudioEditorSession::HandleShortcuts()
{
    if(!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) ||
       ImGui::GetIO().WantTextInput || ImGui::IsAnyItemActive())
    {
        return;
    }
    if(const auto step = PollHistoryShortcut(); step != HistoryStep::None && Editable())
    {
        mStep = step;
    }
    if(ImGui::IsKeyPressed(ImGuiKey_Space, false))
    {
        Play();
    }
}

void AudioEditorSession::SaveAll()
{
    document.Commit();
    int saved = 0;
    std::vector<std::string> dirty;
    for(const auto &view: document.Banks())
    {
        if(document.Dirty(view.path))
        {
            dirty.emplace_back(view.path);
        }
    }
    for(const auto &path: dirty)
    {
        std::string error;
        if(!mAssets->SaveBank(path, *document.Working(path), &error))
        {
            status = "Save failed: " + error;
            return;
        }
        fg::AudioBankDefinition onDisk;
        if(fg::LoadAudioBankFile(mAssets->ToAbsoluteResourcePath(path), onDisk))
        {
            document.MarkSaved(path, onDisk);
            mStamps[path] = StampOf(mAssets->ToAbsoluteResourcePath(path));
            ++saved;
        }
    }
    status = "Saved " + std::to_string(saved) + " bank(s).";
    mLibrary->SetBankDirty(document.AnyDirty());
    GenerateCode();
}

void AudioEditorSession::Revert(const std::string &bank)
{
    Stop();
    document.Revert(bank);
    // Drops what an audition of unsaved changes left in the engine.
    (void)mAssets->ReloadBank(bank);
    status = "Reverted " + bank;
}

void AudioEditorSession::CreateBank(std::string name)
{
    const auto first = name.find_first_not_of(" \t");
    if(first == std::string::npos)
    {
        status = "Enter a bank name first.";
        return;
    }
    name = name.substr(first, name.find_last_not_of(" \t") - first + 1);
    if(name.find_first_of("/\\") != std::string::npos || name.find("..") != std::string::npos)
    {
        status = "Bank name cannot contain path separators.";
        return;
    }
    if(!fg::AssetRegistry::IsBankFilename(name))
    {
        name += ".audiobank.json";
    }
    const auto relative = "Audio/Banks/" + name;
    if(document.Working(relative))
    {
        status = relative + " already exists.";
        return;
    }
    std::string error;
    if(!mAssets->SaveBank(relative, {}, &error))
    {
        status = "Create failed: " + error;
        return;
    }
    document.Load(relative, {});
    status       = "Created " + relative;
    mNextRefresh = {};
}

std::string AudioEditorSession::TargetBank()
{
    if(!document.selection.bank.empty() && document.Working(document.selection.bank))
    {
        return document.selection.bank;
    }
    if(document.Banks().empty())
    {
        CreateBank("main");
    }
    const auto banks = document.Banks();
    return banks.empty() ? std::string{} : std::string(banks.front().path);
}

void AudioEditorSession::CreateEvent(const std::vector<std::string> &clips, fg::AudioNodeKind kind)
{
    const auto bank = TargetBank();
    if(bank.empty())
    {
        return;
    }
    std::string folder = "event:/SFX/";
    if(const auto *selected = document.SelectedEvent())
    {
        if(const auto slash = selected->path.rfind('/'); slash != std::string::npos)
        {
            folder = selected->path.substr(0, slash + 1);
        }
    }
    const auto name = clips.empty() ? std::string("NewEvent")
                                    : std::filesystem::path(clips.front()).stem().string();
    const auto path = editoraudio::UniqueEventPath(document.Banks(), folder + name);
    document.AddEvent(bank, editoraudio::MakeEventFromClips(path, clips, kind));
    browsedClip.clear();
}

void AudioEditorSession::GenerateCode()
{
    const auto project = mLibrary->ProjectRoot();
    if(project.empty())
    {
        return;
    }
    std::string error;
    switch(editoraudio::WriteAudioHeader(project, mAssets->ResourcesRoot(), &error))
    {
    case editoraudio::CodegenResult::Written:
        status = std::string("Wrote ") + std::string(editoraudio::kAudioHeaderRelativePath);
        break;
    case editoraudio::CodegenResult::Failed:
        status = "Code generation: " + error;
        break;
    case editoraudio::CodegenResult::Unchanged:
        break;
    }
}

void AudioEditorSession::AssignToSelectedEntity(const std::string &eventPath)
{
    if(!Editable())
    {
        return;
    }
    const fr::Entity entity = mSelection->Get();
    if(entity == SelectionContext::Invalid)
    {
        mSelection->Select(mRegistry->CreateEntity(
            fg::NameComponent{.name = "Audio Source"}, fg::TransformComponent{},
            fg::AudioSourceComponent{.eventPath = eventPath}));
    }
    else if(!mRegistry->HasComponent<fg::AudioSourceComponent>(entity))
    {
        mRegistry->AddComponents(entity, fg::AudioSourceComponent{.eventPath = eventPath});
    }
    else
    {
        mRegistry->TryGetComponents<fg::AudioSourceComponent>(
            entity, [&](fg::AudioSourceComponent &source) { source.eventPath = eventPath; });
    }
}

void AudioEditorSession::start(const fg::AudioBankEventDef &event)
{
    Stop();
    mController->StopPreview();
    mEngine->OverrideEvent(event);
    mInstance = mEngine->CreateEventInstance(event.path);
    if(!mInstance.IsValid())
    {
        status = "Could not play " + event.path + ": check its clips.";
        return;
    }
    mEventLoops  = event.loop;
    mAttenuation = event.attenuation;
    mAuditioned  = browsedClip.empty() ? document.selection : editoraudio::Selection{};
    ApplyAudition();
    (void)mEngine->StartEvent(mInstance);
}

void AudioEditorSession::Play()
{
    const auto *event = document.SelectedEvent();
    if(!browsedClip.empty())
    {
        PlayClip(browsedClip);
    }
    else if(event && !event->path.empty())
    {
        start(*event);
    }
}

void AudioEditorSession::PlayNode(const fg::AudioNodeDef &node)
{
    const auto *event             = document.SelectedEvent();
    fg::AudioBankEventDef preview = event ? *event : fg::AudioBankEventDef{};
    preview.path                  = kNodePreviewPath;
    preview.root                  = node;
    preview.retrigger             = {};
    preview.concurrency           = {};
    start(preview);
}

void AudioEditorSession::PlayClip(const std::string &clip)
{
    fg::AudioBankEventDef preview;
    preview.path = kNodePreviewPath;
    preview.root = editoraudio::ClipNode(clip);
    start(preview);
}

void AudioEditorSession::Stop()
{
    if(mInstance.IsValid())
    {
        mEngine->StopEvent(mInstance, true);
        mEngine->ReleaseEventInstance(mInstance);
        mInstance = {};
    }
}

bool AudioEditorSession::Playing() const
{
    return mInstance.IsValid();
}

void AudioEditorSession::ApplyAudition()
{
    if(!mInstance.IsValid())
    {
        return;
    }
    for(const auto &[name, value]: audition.parameters)
    {
        (void)mEngine->SetEventParameter(mInstance, name, value);
    }
    mEngine->SetEventLoop(mInstance, audition.loop || mEventLoops);
    if(audition.spatial)
    {
        // In Play the game owns the listener; in Edit the pad is relative to the origin.
        if(!mSimulation->IsPlaying())
        {
            mEngine->SetListenerTransform(fra::Vec3(0.0f), fra::Quat(1.0f, 0.0f, 0.0f, 0.0f));
        }
        mEngine->SetEvent3DAttributes(mInstance, fra::Vec3(audition.x, 0.0f, audition.z),
                                      fra::Vec3(0.0f));
    }
    mEngine->SetEventSpatialization(mInstance, audition.spatial);
}

std::optional<float> AudioEditorSession::Playhead(const std::string &clip) const
{
    if(!mInstance.IsValid())
    {
        return std::nullopt;
    }
    for(const auto &voice: mEngine->GetVoices())
    {
        if(voice.instance == mInstance.id && voice.clip == clip)
        {
            return voice.timeSec;
        }
    }
    return std::nullopt;
}

std::shared_ptr<const fg::WaveformData> AudioEditorSession::Peaks(const std::string &clip)
{
    const auto absolute = mAssets->ToAbsoluteResourcePath(clip);
    const auto key      = absolute.string();
    const auto stamp    = StampOf(absolute);

    std::scoped_lock lock(mMutex);
    auto [it, added] = mPeaks.try_emplace(key);
    if(added || it->second.stamp != stamp)
    {
        it->second = {.stamp = stamp, .data = nullptr};
        mPeakJobs.push_back(key);
        mWake.notify_one();
    }
    return it->second.data;
}

void AudioEditorSession::decodeLoop(const std::stop_token &stop)
{
    constexpr int kPeaks = 32768;
    while(!stop.stop_requested())
    {
        std::string path;
        {
            std::unique_lock lock(mMutex);
            if(!mWake.wait(lock, stop, [this] { return !mPeakJobs.empty(); }))
            {
                return;
            }
            path = std::move(mPeakJobs.front());
            mPeakJobs.pop_front();
        }

        auto data = mEngine->DecodeWaveform(path, kPeaks);

        std::scoped_lock lock(mMutex);
        if(const auto it = mPeaks.find(path); it != mPeaks.end() && data)
        {
            if(!data->peaks.empty())
            {
                it->second.data = std::make_shared<const fg::WaveformData>(std::move(*data));
            }
        }
    }
}
