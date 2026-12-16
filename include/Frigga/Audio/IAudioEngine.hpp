#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Audio/AudioTypes.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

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
        virtual void SetEvent3DAttributes(AudioEventInstance instance, const glm::vec3 &position,
                                          const glm::vec3 &velocity) = 0;
        [[nodiscard]] virtual bool IsEventPlaying(AudioEventInstance instance) const = 0;
        [[nodiscard]] virtual bool IsEventAtEnd(AudioEventInstance instance) const = 0;

        virtual void SetListenerTransform(const glm::vec3 &position, const glm::quat &rotation) = 0;

        [[nodiscard]] virtual std::vector<AudioBusInfo> GetMixerBuses() const = 0;
        [[nodiscard]] virtual std::vector<AudioVcaInfo> GetMixerVcas() const = 0;
        virtual void SetBusVolume(std::string_view busPath, float volume) = 0;
        virtual void SetBusMute(std::string_view busPath, bool muted) = 0;
        virtual void SetVcaVolume(std::string_view vcaPath, float volume) = 0;

        [[nodiscard]] virtual std::optional<WaveformData> DecodeWaveform(
            const std::filesystem::path &absolutePath, int targetPeakCount = 2048) const = 0;
    };

} // namespace FRIGGA_NAMESPACE
