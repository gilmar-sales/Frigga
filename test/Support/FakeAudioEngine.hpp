#pragma once

#include <Frigga/Audio/IAudioEngine.hpp>

#include <algorithm>
#include <format>
#include <map>
#include <string>
#include <thread>
#include <utility>
#include <vector>

/// IAudioEngine that plays nothing and records what it was asked to do. Sounds last until a test
/// calls Finish.
class FakeAudioEngine: public fg::IAudioEngine
{
  public:
    struct Instance
    {
        std::string event;
        bool        started  = false;
        bool        playing  = false; ///< Started and not stopped or finished.
        bool        paused   = false;
        bool        released = false;
        bool        loop     = false;
        bool        spatial  = false;
        float       volume   = 1.0f;
        float       fadeIn   = 0.0f;
        float       occlusion = 0.0f;
        int         starts   = 0;
        fra::Vec3   position {0.0f};
        fra::Vec3   velocity {0.0f};
        fg::AudioSync sync = fg::AudioSync::Immediate;
        std::map<std::string, float> sends;
        std::map<std::string, float> parameters;
    };

    std::vector<std::string>                       calls;
    std::map<std::uint64_t, Instance>              instances;
    std::map<std::string, fg::AudioEventInfo>      events;
    std::map<std::string, fg::AudioAttenuationDef> attenuations;
    std::vector<fg::AudioBeat>                     beats;
    std::vector<std::string>                       snapshots; ///< Every ApplySnapshot, in order.
    std::map<std::string, float>                   globals;
    std::map<std::string, float>                   busVolumesDb;
    fg::AudioMixerDefinition                       mixer;
    float clockBpm   = 0.0f;
    int   mixerSets  = 0;
    bool  calledOffThread = false;

    void AddEvent(const std::string &path, float bpm = 0.0f)
    {
        events[path] = fg::AudioEventInfo {.path = path, .bpm = bpm};
    }

    /// Instances of @p event, in creation order.
    [[nodiscard]] std::vector<Instance *> Of(const std::string &event)
    {
        std::vector<Instance *> found;
        for(auto &[id, instance]: instances)
        {
            if(instance.event == event)
            {
                found.push_back(&instance);
            }
        }
        return found;
    }

    /// The only instance of @p event.
    [[nodiscard]] Instance &One(const std::string &event)
    {
        return *Of(event).at(0);
    }

    void Finish(Instance &instance)
    {
        instance.playing = false;
    }

    [[nodiscard]] int Audible()
    {
        return static_cast<int>(std::ranges::count_if(instances, [](const auto &entry) {
            const auto &instance = entry.second;
            return instance.playing && !instance.paused && !instance.released;
        }));
    }

    [[nodiscard]] int Unreleased()
    {
        return static_cast<int>(std::ranges::count_if(
            instances, [](const auto &entry) { return !entry.second.released; }));
    }

    [[nodiscard]] bool IsInitialized() const override { return true; }
    bool Initialize() override { return true; }
    void Update(float) override {}
    void Shutdown() override {}
    void SetClipRoot(std::filesystem::path) override {}
    bool LoadBank(const std::filesystem::path &, std::vector<std::string> &) override
    {
        return true;
    }
    bool UnloadBank(const std::filesystem::path &) override { return true; }
    std::vector<std::filesystem::path> GetLoadedBanks() const override { return {}; }

    std::optional<fg::AudioEventInfo> GetEventInfo(std::string_view path) const override
    {
        const auto it = events.find(std::string(path));
        return it == events.end() ? std::nullopt : std::optional(it->second);
    }

    fg::AudioEventInstance CreateEventInstance(std::string_view path) override
    {
        note(std::format("create {}", path));
        if(!events.contains(std::string(path)))
        {
            return {};
        }
        instances[mNext].event = path;
        return {.id = mNext++};
    }

    void ReleaseEventInstance(fg::AudioEventInstance instance) override
    {
        with(instance, "release", [](Instance &it) { it.released = true; });
    }

    bool StartEvent(fg::AudioEventInstance instance) override
    {
        with(instance, "start", [](Instance &it) {
            it.started = it.playing = true;
            ++it.starts;
        });
        return true;
    }

    void StopEvent(fg::AudioEventInstance instance, bool) override
    {
        with(instance, "stop", [](Instance &it) { it.playing = false; });
    }

    void PauseEvent(fg::AudioEventInstance instance, bool paused) override
    {
        with(instance, paused ? "pause" : "resume", [&](Instance &it) { it.paused = paused; });
    }

    void SetEventVolume(fg::AudioEventInstance instance, float volume) override
    {
        with(instance, "volume", [&](Instance &it) { it.volume = volume; });
    }
    void SetEventPitch(fg::AudioEventInstance, float) override {}
    void SetEventLoop(fg::AudioEventInstance instance, bool loop) override
    {
        with(instance, "loop", [&](Instance &it) { it.loop = loop; });
    }
    void SetEventSpatialization(fg::AudioEventInstance instance, bool enabled) override
    {
        with(instance, "spatial", [&](Instance &it) { it.spatial = enabled; });
    }
    void SetEventMinMaxDistance(fg::AudioEventInstance, float, float) override {}
    bool SetEventParameter(fg::AudioEventInstance instance, std::string_view name,
                           float value) override
    {
        with(instance, "parameter",
             [&](Instance &it) { it.parameters[std::string(name)] = value; });
        return true;
    }
    void SetEvent3DAttributes(fg::AudioEventInstance instance, const fra::Vec3 &position,
                              const fra::Vec3 &velocity) override
    {
        with(instance, "3d", [&](Instance &it) {
            it.position = position;
            it.velocity = velocity;
        });
    }
    bool IsEventPlaying(fg::AudioEventInstance instance) const override
    {
        const auto it = instances.find(instance.id);
        return it != instances.end() && it->second.playing && !it->second.paused;
    }
    bool IsEventAtEnd(fg::AudioEventInstance instance) const override
    {
        const auto it = instances.find(instance.id);
        return it == instances.end() || (it->second.started && !it->second.playing);
    }
    void SetListenerTransform(const fra::Vec3 &, const fra::Quat &) override {}
    std::vector<fg::AudioBusInfo> GetMixerBuses() const override { return {}; }
    std::vector<fg::AudioVcaInfo> GetMixerVcas() const override { return {}; }
    void SetBusVolume(std::string_view, float) override {}
    void SetBusMute(std::string_view bus, bool muted) override
    {
        note(std::format("mute {} {}", bus, muted));
    }
    void SetVcaVolume(std::string_view, float) override {}
    std::optional<fg::WaveformData> DecodeWaveform(const std::filesystem::path &,
                                                   int) const override
    {
        return std::nullopt;
    }
    void OverrideEvent(const fg::AudioBankEventDef &) override {}
    bool StartEventSynced(fg::AudioEventInstance instance, fg::AudioSync sync) override
    {
        with(instance, "startSynced", [&](Instance &it) { it.sync = sync; });
        return StartEvent(instance);
    }
    void StopEventFaded(fg::AudioEventInstance instance, float fadeSec,
                        fg::AudioSync sync) override
    {
        // Keeps playing until the test ends the fade with Finish.
        with(instance, std::format("fade {}", fadeSec), [&](Instance &it) { it.sync = sync; });
    }
    void SetEventFadeIn(fg::AudioEventInstance instance, float fadeSec) override
    {
        with(instance, "fadeIn", [&](Instance &it) { it.fadeIn = fadeSec; });
    }
    void SeekEvent(fg::AudioEventInstance instance, float) override
    {
        with(instance, "seek", [](Instance &) {});
    }
    float GetEventTime(fg::AudioEventInstance) const override { return 0.0f; }
    void SetEventOcclusion(fg::AudioEventInstance instance, float occlusion) override
    {
        with(instance, "occlusion", [&](Instance &it) { it.occlusion = occlusion; });
    }
    void SetEventSend(fg::AudioEventInstance instance, std::string_view bus, float db) override
    {
        with(instance, "send", [&](Instance &it) {
            if(db <= -80.0f)
            {
                it.sends.erase(std::string(bus));
            }
            else
            {
                it.sends[std::string(bus)] = db;
            }
        });
    }
    void SetEventDirection(fg::AudioEventInstance, const fra::Vec3 &) override {}
    std::optional<fg::AudioAttenuationDef> GetEventAttenuation(
        std::string_view path) const override
    {
        const auto it = attenuations.find(std::string(path));
        return it == attenuations.end() ? std::nullopt : std::optional(it->second);
    }
    void SetListenerVelocity(const fra::Vec3 &) override {}
    bool SetMixer(const fg::AudioMixerDefinition &definition, std::string *) override
    {
        mixer = definition;
        ++mixerSets;
        return true;
    }
    const fg::AudioMixerDefinition &GetMixer() const override { return mixer; }
    void SetBusVolumeDb(std::string_view bus, float db, float) override
    {
        note(std::format("busVolume {}", bus));
        busVolumesDb[std::string(bus)] = db;
    }
    void SetBusSolo(std::string_view, bool) override {}
    void SetBusPaused(std::string_view bus, bool paused) override
    {
        note(std::format("busPaused {} {}", bus, paused));
    }
    bool SetBusEffectParam(std::string_view, std::string_view, std::string_view, float) override
    {
        return true;
    }
    bool SetBusEffectBypass(std::string_view, std::string_view, bool) override { return true; }
    std::vector<fg::AudioBusMeter> GetBusMeters() const override { return {}; }
    bool ApplySnapshot(std::string_view name, float) override
    {
        snapshots.emplace_back(name);
        return true;
    }
    std::string GetActiveSnapshot() const override
    {
        return snapshots.empty() ? std::string {} : snapshots.back();
    }
    void SetGlobalParameter(std::string_view name, float value) override
    {
        globals[std::string(name)] = value;
    }
    float GetGlobalParameter(std::string_view name) const override
    {
        const auto it = globals.find(std::string(name));
        return it == globals.end() ? 0.0f : it->second;
    }
    void StartMusicClock(float bpm, int) override
    {
        note(std::format("clock {}", bpm));
        clockBpm = bpm;
    }
    void StopMusicClock() override
    {
        note("clockStop");
        clockBpm = 0.0f;
    }
    std::vector<fg::AudioBeat> DrainBeats() override { return std::exchange(beats, {}); }
    fg::AudioEngineStats GetStats() const override { return {}; }
    std::vector<fg::AudioVoiceInfo> GetVoices() const override { return {}; }

  private:
    void note(std::string call)
    {
        calledOffThread |= std::this_thread::get_id() != mThread;
        calls.push_back(std::move(call));
    }

    template <typename Fn>
    void with(fg::AudioEventInstance instance, std::string_view call, Fn apply)
    {
        const auto it = instances.find(instance.id);
        if(it == instances.end())
        {
            return;
        }
        note(std::format("{} {}", call, it->second.event));
        apply(it->second);
    }

    std::thread::id mThread = std::this_thread::get_id();
    std::uint64_t   mNext   = 1;
};
