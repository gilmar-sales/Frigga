#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Audio/AudioMixerDefinition.hpp"
#include "Frigga/Audio/AudioTypes.hpp"

#include <Freya/Math/Math.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    class FRI_API IAudioEngine
    {
      public:
        virtual ~IAudioEngine() = default;

        [[nodiscard]] virtual bool IsInitialized() const = 0;

        /// Starts the backend. Optional: the engine starts itself on first use
        /// (LoadBank, CreateEventInstance). Callers must not guard other calls with
        /// IsInitialized() + Initialize(); that duplicates the engine's own ownership.
        virtual bool Initialize() = 0;
        virtual void Update(float deltaTime) = 0;
        virtual void Shutdown() = 0;
        /// Directory that relative clip paths (bank events, direct clip names) resolve
        /// against. The owning AssetRegistry pushes its resources root here.
        virtual void SetClipRoot(std::filesystem::path root) = 0;

        virtual bool LoadBank(const std::filesystem::path &absolutePath,
                              std::vector<std::string> &outEventPaths) = 0;
        virtual bool UnloadBank(const std::filesystem::path &absolutePath) = 0;
        [[nodiscard]] virtual std::vector<std::filesystem::path> GetLoadedBanks() const = 0;

        [[nodiscard]] virtual std::optional<AudioEventInfo> GetEventInfo(
            std::string_view eventPath) const = 0;

        [[nodiscard]] virtual AudioEventInstance CreateEventInstance(
            std::string_view eventPath) = 0;
        virtual void ReleaseEventInstance(AudioEventInstance instance) = 0;

        virtual bool StartEvent(AudioEventInstance instance) = 0;
        virtual void StopEvent(AudioEventInstance instance, bool allowFadeOut = true) = 0;
        virtual void PauseEvent(AudioEventInstance instance, bool paused) = 0;

        virtual void SetEventVolume(AudioEventInstance instance, float volume) = 0;
        virtual void SetEventPitch(AudioEventInstance instance, float pitch) = 0;
        virtual void SetEventLoop(AudioEventInstance instance, bool loop) = 0;
        virtual void SetEventSpatialization(AudioEventInstance instance, bool enabled) = 0;
        virtual void SetEventMinMaxDistance(AudioEventInstance instance, float minDistance,
                                            float maxDistance) = 0;
        virtual bool SetEventParameter(AudioEventInstance instance, std::string_view name,
                                       float value) = 0;
        virtual void SetEvent3DAttributes(AudioEventInstance instance, const fra::Vec3 &position,
                                          const fra::Vec3 &velocity) = 0;
        [[nodiscard]] virtual bool IsEventPlaying(AudioEventInstance instance) const = 0;
        [[nodiscard]] virtual bool IsEventAtEnd(AudioEventInstance instance) const = 0;

        virtual void SetListenerTransform(const fra::Vec3 &position, const fra::Quat &rotation) = 0;

        [[nodiscard]] virtual std::vector<AudioBusInfo> GetMixerBuses() const = 0;
        [[nodiscard]] virtual std::vector<AudioVcaInfo> GetMixerVcas() const = 0;
        virtual void SetBusVolume(std::string_view busPath, float volume) = 0;
        virtual void SetBusMute(std::string_view busPath, bool muted) = 0;
        virtual void SetVcaVolume(std::string_view vcaPath, float volume) = 0;

        [[nodiscard]] virtual std::optional<WaveformData> DecodeWaveform(
            const std::filesystem::path &absolutePath, int targetPeakCount = 2048) const = 0;

        // --- Events -------------------------------------------------------------------------

        /// Replaces the loaded definition of an event without touching its bank file, so the
        /// editor can audition unsaved changes. Playing instances keep the old one.
        virtual void OverrideEvent(const AudioBankEventDef &event) = 0;

        /// Starts on the next @p sync boundary of the music clock, sample-accurate. Same as
        /// StartEvent when the clock is stopped or @p sync is Immediate.
        virtual bool StartEventSynced(AudioEventInstance instance, AudioSync sync) = 0;
        /// Fades to silence and then stops. The instance stays valid until it is released;
        /// releasing it during the fade lets the fade finish.
        virtual void StopEventFaded(AudioEventInstance instance, float fadeSec,
                                    AudioSync sync = AudioSync::Immediate) = 0;
        /// Fades the instance from silence when it starts, overriding the event's own fade-in.
        virtual void SetEventFadeIn(AudioEventInstance instance, float fadeSec) = 0;
        virtual void SeekEvent(AudioEventInstance instance, float seconds) = 0;
        [[nodiscard]] virtual float GetEventTime(AudioEventInstance instance) const = 0;
        /// 0 is a clear line to the listener, 1 fully blocked. Smoothed by the engine.
        virtual void SetEventOcclusion(AudioEventInstance instance, float occlusion) = 0;
        /// Extra send to a bus, on top of the event's own (reverb zones). At most one per bus.
        virtual void SetEventSend(AudioEventInstance instance, std::string_view busPath,
                                  float gainDb) = 0;
        /// Orientation, for the attenuation cone.
        virtual void SetEventDirection(AudioEventInstance instance, const fra::Vec3 &forward) = 0;
        /// Attenuation the event was authored with; nothing for unknown events.
        [[nodiscard]] virtual std::optional<AudioAttenuationDef> GetEventAttenuation(
            std::string_view eventPath) const = 0;

        virtual void SetListenerVelocity(const fra::Vec3 &velocity) = 0;

        /// Replaces the attenuation of a playing instance, so the editor can tune it while it
        /// is heard.
        virtual void SetEventAttenuation(AudioEventInstance, const AudioAttenuationDef &)
        {
        }

        // --- Mixer --------------------------------------------------------------------------

        /// Rebuilds the bus graph. Playing voices move to the bus of the same path (master when
        /// it is gone). A bus that keeps its path keeps the volume and mute set live, and stays
        /// paused; solo, effect values and the snapshot are dropped. Returns false, keeping the
        /// current mixer, when @p mixer is not valid.
        virtual bool SetMixer(const AudioMixerDefinition &mixer, std::string *error = nullptr) = 0;
        [[nodiscard]] virtual const AudioMixerDefinition &GetMixer() const = 0;

        /// Live changes on top of the definition; see SetMixer for what survives it. The linear
        /// SetBusVolume above and this one write the same fader.
        virtual void SetBusVolumeDb(std::string_view busPath, float volumeDb,
                                    float fadeSec = 0.0f) = 0;
        virtual void SetBusSolo(std::string_view busPath, bool solo) = 0;
        virtual void SetBusPaused(std::string_view busPath, bool paused) = 0;
        virtual bool SetBusEffectParam(std::string_view busPath, std::string_view effectId,
                                       std::string_view paramKey, float value) = 0;
        virtual bool SetBusEffectBypass(std::string_view busPath, std::string_view effectId,
                                        bool bypass) = 0;
        [[nodiscard]] virtual std::vector<AudioBusMeter> GetBusMeters() const = 0;

        /// Blends to a snapshot. A negative @p fadeSec uses the authored one; an empty name goes
        /// back to the mixer's own values.
        virtual bool ApplySnapshot(std::string_view name, float fadeSec = -1.0f) = 0;
        [[nodiscard]] virtual std::string GetActiveSnapshot() const = 0;

        virtual void SetGlobalParameter(std::string_view name, float value) = 0;
        [[nodiscard]] virtual float GetGlobalParameter(std::string_view name) const = 0;

        // --- Music clock --------------------------------------------------------------------

        /// Starts (or restarts, at bar 0) the clock synced starts and stops align to.
        virtual void StartMusicClock(float bpm, int beatsPerBar) = 0;
        virtual void StopMusicClock() = 0;
        /// Beats passed since the last call, oldest first. Main thread.
        [[nodiscard]] virtual std::vector<AudioBeat> DrainBeats() = 0;

        // --- Diagnostics --------------------------------------------------------------------

        [[nodiscard]] virtual AudioEngineStats GetStats() const = 0;
        [[nodiscard]] virtual std::vector<AudioVoiceInfo> GetVoices() const = 0;
    };

} // namespace FRIGGA_NAMESPACE
