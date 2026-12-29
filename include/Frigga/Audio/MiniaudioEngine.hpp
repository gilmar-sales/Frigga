#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"
#include "Frigga/Audio/IAudioEngine.hpp"

#include <Skirnir/Logging/Logger.hpp>
#include <Skirnir/Skirnir.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace FRIGGA_NAMESPACE
{

    /// Where a MiniaudioEngine's audio goes. The engine calls Open and Close from a thread of
    /// its own and never waits long for them: both may block, even forever.
    class FRI_API IAudioOutput
    {
      public:
        /// Writes interleaved stereo into a buffer that starts out silent.
        using Render = std::function<void(float *stereo, std::uint32_t frames)>;

        virtual ~IAudioOutput() = default;

        /// Starts calling @p render at @p sampleRate. False when there is no such device.
        virtual bool Open(std::uint32_t sampleRate, Render render) = 0;
        virtual void Close()                                       = 0;

        [[nodiscard]] virtual std::uint32_t PeriodFrames() const
        {
            return 0;
        }

        /// For the log.
        [[nodiscard]] virtual std::string Description() const = 0;
    };

    struct FRI_API AudioEngineOptions
    {
        /// No device: the caller mixes with RenderOffline.
        bool offline = false;
        std::uint32_t sampleRate = 48000; ///< Of the mix; a device converts from it.
        /// Makes the output, once per attempt. Empty for the system's default device.
        std::function<std::shared_ptr<IAudioOutput>()> output;
        /// Without a callback for this long, Update mixes silently in the device's place.
        float deviceGraceSec = 0.5f;
        /// And after this long the device is opened again, then less and less often.
        float deviceRetrySec = 3.0f;
    };

    /// Audio backend over miniaudio. Main thread only, like everything IAudioEngine declares;
    /// the engine owns its audio thread. Call Update every frame: it retriggers, moves fades of
    /// parameters and snapshots, frees finished voices and hands out the voice limit.
    ///
    /// Never waits for the device. While none is taking audio (failed, stalled or gone) it
    /// keeps running silently, driven by Update, and takes the device back when it returns.
    class FRI_API MiniaudioEngine: public IAudioEngine
    {
      public:
        explicit MiniaudioEngine(const skr::Arc<skr::Logger<MiniaudioEngine>> &logger);
        MiniaudioEngine(const skr::Arc<skr::Logger<MiniaudioEngine>> &logger,
                        AudioEngineOptions                             options);
        ~MiniaudioEngine() override;

        MiniaudioEngine(const MiniaudioEngine &)            = delete;
        MiniaudioEngine &operator=(const MiniaudioEngine &) = delete;

        /// Mixes the next @p frames of interleaved stereo. Silence unless the engine is offline.
        /// This is the audio thread of a deviceless engine: it may run on a thread of its own
        /// once Initialize has returned, and must have stopped before Shutdown.
        void RenderOffline(float *stereo, std::uint32_t frames);

        [[nodiscard]] bool IsInitialized() const override;

        bool Initialize() override;
        void Update(float deltaTime) override;
        void Shutdown() override;
        void SetClipRoot(std::filesystem::path root) override;

        bool LoadBank(const std::filesystem::path &absolutePath,
                      std::vector<std::string> &outEventPaths) override;
        bool UnloadBank(const std::filesystem::path &absolutePath) override;
        [[nodiscard]] std::vector<std::filesystem::path> GetLoadedBanks() const override;

        [[nodiscard]] std::optional<AudioEventInfo> GetEventInfo(
            std::string_view eventPath) const override;

        [[nodiscard]] AudioEventInstance CreateEventInstance(std::string_view eventPath) override;
        void ReleaseEventInstance(AudioEventInstance instance) override;

        bool StartEvent(AudioEventInstance instance) override;
        void StopEvent(AudioEventInstance instance, bool allowFadeOut = true) override;
        void PauseEvent(AudioEventInstance instance, bool paused) override;

        void SetEventVolume(AudioEventInstance instance, float volume) override;
        void SetEventPitch(AudioEventInstance instance, float pitch) override;
        void SetEventLoop(AudioEventInstance instance, bool loop) override;
        void SetEventSpatialization(AudioEventInstance instance, bool enabled) override;
        void SetEventMinMaxDistance(AudioEventInstance instance, float minDistance,
                                    float maxDistance) override;
        bool SetEventParameter(AudioEventInstance instance, std::string_view name,
                               float value) override;
        void SetEvent3DAttributes(AudioEventInstance instance, const fra::Vec3 &position,
                                  const fra::Vec3 &velocity) override;
        [[nodiscard]] bool IsEventPlaying(AudioEventInstance instance) const override;
        [[nodiscard]] bool IsEventAtEnd(AudioEventInstance instance) const override;

        void SetListenerTransform(const fra::Vec3 &position,
                                  const fra::Quat &rotation) override;

        [[nodiscard]] std::vector<AudioBusInfo> GetMixerBuses() const override;
        [[nodiscard]] std::vector<AudioVcaInfo> GetMixerVcas() const override;
        void SetBusVolume(std::string_view busPath, float volume) override;
        void SetBusMute(std::string_view busPath, bool muted) override;
        void SetVcaVolume(std::string_view vcaPath, float volume) override;

        [[nodiscard]] std::optional<WaveformData> DecodeWaveform(
            const std::filesystem::path &absolutePath, int targetPeakCount = 2048) const override;

        void OverrideEvent(const AudioBankEventDef &event) override;
        bool StartEventSynced(AudioEventInstance instance, AudioSync sync) override;
        void StopEventFaded(AudioEventInstance instance, float fadeSec,
                            AudioSync sync = AudioSync::Immediate) override;
        void SetEventFadeIn(AudioEventInstance instance, float fadeSec) override;
        void SeekEvent(AudioEventInstance instance, float seconds) override;
        [[nodiscard]] float GetEventTime(AudioEventInstance instance) const override;
        void SetEventOcclusion(AudioEventInstance instance, float occlusion) override;
        void SetEventSend(AudioEventInstance instance, std::string_view busPath,
                          float gainDb) override;
        void SetEventDirection(AudioEventInstance instance, const fra::Vec3 &forward) override;
        [[nodiscard]] std::optional<AudioAttenuationDef> GetEventAttenuation(
            std::string_view eventPath) const override;
        void SetListenerVelocity(const fra::Vec3 &velocity) override;
        void SetEventAttenuation(AudioEventInstance instance,
                                 const AudioAttenuationDef &attenuation) override;
        bool SetMixer(const AudioMixerDefinition &mixer, std::string *error = nullptr) override;
        [[nodiscard]] const AudioMixerDefinition &GetMixer() const override;
        void SetBusVolumeDb(std::string_view busPath, float volumeDb,
                            float fadeSec = 0.0f) override;
        void SetBusSolo(std::string_view busPath, bool solo) override;
        void SetBusPaused(std::string_view busPath, bool paused) override;
        bool SetBusEffectParam(std::string_view busPath, std::string_view effectId,
                               std::string_view paramKey, float value) override;
        bool SetBusEffectBypass(std::string_view busPath, std::string_view effectId,
                                bool bypass) override;
        [[nodiscard]] std::vector<AudioBusMeter> GetBusMeters() const override;
        bool ApplySnapshot(std::string_view name, float fadeSec = -1.0f) override;
        [[nodiscard]] std::string GetActiveSnapshot() const override;
        void SetGlobalParameter(std::string_view name, float value) override;
        [[nodiscard]] float GetGlobalParameter(std::string_view name) const override;
        void StartMusicClock(float bpm, int beatsPerBar) override;
        void StopMusicClock() override;
        [[nodiscard]] std::vector<AudioBeat> DrainBeats() override;
        [[nodiscard]] AudioEngineStats GetStats() const override;
        [[nodiscard]] std::vector<AudioVoiceInfo> GetVoices() const override;

      private:
        struct Impl;

        std::unique_ptr<Impl> mImpl;
    };

} // namespace FRIGGA_NAMESPACE
