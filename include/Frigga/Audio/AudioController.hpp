#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Audio/AudioEventRef.hpp"
#include "Frigga/Audio/AudioVoice.hpp"
#include "Frigga/Audio/IAudioEngine.hpp"
#include "Frigga/ECS/Components/AudioSourceComponent.hpp"

#include <Freyr/Freyr.hpp>

#include <Freya/Math/Math.hpp>
#include <functional>
#include <memory>
#include <string_view>

namespace FRIGGA_NAMESPACE
{

    /**
     * @brief Gameplay-facing audio API.
     *
     * Calls that change something only queue a command, so they are safe from ForEachAsync and
     * other worker threads. AudioSystem applies the queue on the main thread while the game
     * plays. PreviewEvent is the only direct engine path (edit-mode tooling).
     */
    class FRI_API AudioController
    {
      public:
        AudioController(const skr::Arc<fr::Registry> &registry,
                        const skr::Arc<IAudioEngine> &audioEngine);
        ~AudioController();

        AudioController(const AudioController &)            = delete;
        AudioController &operator=(const AudioController &) = delete;

        /// Starts a sound of its own: calls overlap.
        AudioVoice Play(std::string_view event, const AudioPlayOptions &options = {});
        /// A 3D sound that follows @p entity and stops when it is destroyed.
        AudioVoice PlayAttached(std::string_view event, fr::Entity entity,
                                const AudioPlayOptions &options = {});

        /// Crossfades from the current music and starts the music clock at the event's tempo.
        /// Asking for the music already playing returns its voice.
        AudioVoice PlayMusic(std::string_view event, const AudioMusicOptions &options = {});
        void StopMusic(float fadeSec = 1.0f, AudioSync sync = AudioSync::Immediate);

        /// Called on the main thread for every beat of the music clock.
        [[nodiscard]] AudioSubscription OnBeat(std::function<void(const AudioBeat &)> callback);
        /// Called once on the main thread when @p voice ends, however it ends, except when the
        /// session or the scene is torn down. Nothing is registered for a voice already over.
        [[nodiscard]] AudioSubscription OnFinished(const AudioVoice &voice,
                                                   std::function<void()> callback);

        /// Retriggers the entity's own AudioSourceComponent. False without one, or without an
        /// event to play.
        bool Play(fr::Entity entity, std::string_view eventPath = {}, bool oneShot = false);
        void Stop(fr::Entity entity);
        void Pause(fr::Entity entity);
        void Resume(fr::Entity entity);

        void SetVolume(fr::Entity entity, float volume);
        void SetPitch(fr::Entity entity, float pitch);
        bool SetParameter(fr::Entity entity, std::string_view name, float value);
        void SetGlobalParameter(std::string_view name, float value);
        [[nodiscard]] float GetGlobalParameter(std::string_view name) const;

        /// Blends to a mixer snapshot; an empty name goes back to the mixer's own values. A
        /// negative @p fadeSec uses the authored one. An audio zone overrides it while the
        /// listener is inside.
        void ApplySnapshot(std::string_view name, float fadeSec = -1.0f);
        void SetBusVolumeDb(std::string_view busPath, float volumeDb, float fadeSec = 0.0f);
        void SetBusMute(std::string_view busPath, bool muted);
        void SetBusPaused(std::string_view busPath, bool paused);

        [[nodiscard]] bool IsPlaying(fr::Entity entity) const;
        /// Whether the engine can play @p event (bank event or clip). Main thread.
        [[nodiscard]] bool HasEvent(std::string_view event) const;

        /// Preview in edit mode (does not require play session).
        bool PreviewEvent(std::string_view eventPath, float volume = 1.0f, bool loop = false);
        void StopPreview();

        /// One-shot 3D sound at a world position.
        bool PlayOneShotAt(std::string_view eventPath, const fra::Vec3 &position,
                           float volume = 1.0f);

        /// Releases finished voices and calls their OnFinished. AudioSystem calls it each frame.
        void UpdateOneShots();

        /// Stops the preview, every voice and every AudioSource instance. Main thread.
        void StopAllPlayback();

        /// Undoes the mixer changes made through this controller. Main thread.
        void ResetMix();

      private:
        friend class AudioSystem;

        skr::Arc<fr::Registry> mRegistry;
        skr::Arc<IAudioEngine> mAudioEngine;
        std::shared_ptr<detail::AudioRuntime> mRuntime;
        AudioEventInstance mPreview {};
    };

} // namespace FRIGGA_NAMESPACE
