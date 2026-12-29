#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Audio/AudioTypes.hpp"

#include <Freya/Math/Math.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    namespace detail
    {
        struct AudioRuntime;
    }

    struct FRI_API AudioParameterValue
    {
        std::string name;
        float       value = 0.0f;
    };

    /// How a sound starts. Whatever is left out comes from the event.
    struct FRI_API AudioPlayOptions
    {
        std::optional<fra::Vec3> position {}; ///< World position; makes the sound 3D.
        std::optional<float>     volume {};   ///< Linear, on top of the event's.
        std::optional<float>     pitch {};    ///< Ratio, on top of the event's.
        std::optional<float>     fadeInSec {};
        std::optional<bool>      loop {};
        AudioSync                sync = AudioSync::Immediate; ///< Waits for the music clock.
        std::vector<AudioParameterValue> parameters {};
        float                            startSec = 0.0f;
    };

    struct FRI_API AudioMusicOptions
    {
        float     fadeSec = 1.0f; ///< Crossfade with the music already playing.
        AudioSync sync    = AudioSync::Immediate;
    };

    /**
     * @brief Handle to one sound started through AudioController.
     *
     * Copyable and safe to keep: once the sound is over, or on an empty handle, every call does
     * nothing. Changes are queued, so they can be made from any thread.
     */
    class FRI_API AudioVoice
    {
      public:
        AudioVoice() = default;

        /// The sound still exists: queued, playing, paused or fading out.
        [[nodiscard]] bool IsValid() const;
        /// It exists and was neither paused nor stopped.
        [[nodiscard]] bool IsPlaying() const;

        const AudioVoice &SetVolume(float volume) const;
        const AudioVoice &SetPitch(float pitch) const;
        const AudioVoice &SetParameter(std::string_view name, float value) const;
        /// Makes the sound 3D at @p position. A sound attached to an entity stops following it.
        const AudioVoice &SetPosition(const fra::Vec3 &position) const;
        const AudioVoice &Pause() const;
        const AudioVoice &Resume() const;
        /// A negative @p fadeSec uses the event's own fade-out.
        void Stop(float fadeSec = -1.0f) const;

        bool operator==(const AudioVoice &) const = default;

      private:
        friend class AudioController;

        AudioVoice(std::uint64_t id, std::shared_ptr<detail::AudioRuntime> runtime);

        std::uint64_t                         mId = 0;
        std::shared_ptr<detail::AudioRuntime> mRuntime;
    };

    /// Keeps a callback registered for as long as it lives.
    class FRI_API AudioSubscription
    {
      public:
        AudioSubscription() = default;
        ~AudioSubscription();

        AudioSubscription(AudioSubscription &&other) noexcept;
        AudioSubscription &operator=(AudioSubscription &&other) noexcept;
        AudioSubscription(const AudioSubscription &)            = delete;
        AudioSubscription &operator=(const AudioSubscription &) = delete;

        void Reset();

      private:
        friend class AudioController;

        AudioSubscription(std::uint64_t id, std::weak_ptr<detail::AudioRuntime> runtime);

        std::uint64_t                       mId = 0;
        std::weak_ptr<detail::AudioRuntime> mRuntime;
    };

} // namespace FRIGGA_NAMESPACE
