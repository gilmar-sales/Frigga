#include <Frigga/Audio/AudioController.hpp>

#include "AudioRuntime.hpp"

#include <utility>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        /// Mirrors what Play resolved on the calling thread.
        struct VoiceRequest
        {
            std::uint64_t                   id = 0;
            std::string                     event;
            AudioPlayOptions                options;
            std::optional<fr::EntityHandle> attached;
        };

        [[nodiscard]] bool Occludes(const IAudioEngine &engine, std::string_view event)
        {
            const auto attenuation = engine.GetEventAttenuation(event);
            return attenuation && attenuation->occlusion > 0.0f;
        }

        void Forget(detail::AudioRuntime &state, std::uint64_t id)
        {
            const std::scoped_lock lock(state.mutex);
            state.statuses.erase(id);
        }

        void StartVoice(detail::AudioRuntime &state, const VoiceRequest &request)
        {
            auto &engine        = *state.engine;
            const auto instance = engine.CreateEventInstance(request.event);
            if(!instance.IsValid())
            {
                Forget(state, request.id);
                state.ended.push_back(request.id);
                return;
            }

            const auto &options = request.options;
            detail::AudioVoiceState voice;
            voice.attached         = request.attached;
            voice.emitter.instance = instance;
            voice.emitter.spatial  = options.position.has_value() || request.attached.has_value();
            voice.emitter.occludes = voice.emitter.spatial && Occludes(engine, request.event);

            if(options.volume)
            {
                engine.SetEventVolume(instance, *options.volume);
            }
            if(options.pitch)
            {
                engine.SetEventPitch(instance, *options.pitch);
            }
            if(options.loop)
            {
                engine.SetEventLoop(instance, *options.loop);
            }
            engine.SetEventSpatialization(instance, voice.emitter.spatial);
            if(options.position)
            {
                voice.emitter.position = *options.position;
                engine.SetEvent3DAttributes(instance, *options.position, fra::Vec3(0.0f));
            }
            for(const auto &parameter: options.parameters)
            {
                (void)engine.SetEventParameter(instance, parameter.name, parameter.value);
            }
            if(options.fadeInSec)
            {
                engine.SetEventFadeIn(instance, *options.fadeInSec);
            }

            // An attached voice gets its position from AudioSystem before the next block mixes.
            const bool started = options.sync == AudioSync::Immediate
                                     ? engine.StartEvent(instance)
                                     : engine.StartEventSynced(instance, options.sync);
            if(!started)
            {
                engine.ReleaseEventInstance(instance);
                Forget(state, request.id);
                state.ended.push_back(request.id);
                return;
            }
            if(options.startSec > 0.0f)
            {
                engine.SeekEvent(instance, options.startSec);
            }
            state.voices.emplace(request.id, std::move(voice));
        }

        void StartMusic(detail::AudioRuntime &state, std::uint64_t id, const std::string &event,
                        const AudioMusicOptions &options)
        {
            auto &engine        = *state.engine;
            const auto info     = engine.GetEventInfo(event);
            const auto instance = engine.CreateEventInstance(event);
            if(!instance.IsValid())
            {
                Forget(state, id);
                state.ended.push_back(id);
                return;
            }

            auto *old = state.Find(state.music);
            const detail::AudioTempo tempo =
                info && info->bpm > 0.0f ? detail::AudioTempo {info->bpm, info->beatsPerBar}
                                         : detail::AudioTempo {};
            const bool transition = old != nullptr && state.clock.bpm > 0.0f &&
                                    options.sync != AudioSync::Immediate;

            engine.SetEventSpatialization(instance, false);
            if(options.fadeSec > 0.0f)
            {
                engine.SetEventFadeIn(instance, options.fadeSec);
            }
            state.pendingClock.reset();
            if(!transition)
            {
                if(tempo.bpm > 0.0f)
                {
                    engine.StartMusicClock(tempo.bpm, tempo.beatsPerBar);
                }
                else if(state.clock.bpm > 0.0f)
                {
                    engine.StopMusicClock();
                }
                state.clock = tempo;
            }
            // Synced to a clock that just started, so bar 0 is where the music begins.
            const bool started =
                transition     ? engine.StartEventSynced(instance, options.sync)
                : tempo.bpm > 0.0f ? engine.StartEventSynced(instance, AudioSync::Beat)
                                   : engine.StartEvent(instance);
            if(old != nullptr && !old->stopping)
            {
                old->stopping = true;
                engine.StopEventFaded(old->emitter.instance, options.fadeSec,
                                      transition ? options.sync : AudioSync::Immediate);
            }
            if(transition && tempo != state.clock)
            {
                if(tempo.bpm > 0.0f)
                {
                    // The clock changes on the boundary the new music starts at.
                    state.pendingClock = std::pair {tempo, options.sync};
                }
                else
                {
                    engine.StopMusicClock();
                    state.clock = tempo;
                }
            }

            if(!started)
            {
                engine.ReleaseEventInstance(instance);
                Forget(state, id);
                state.ended.push_back(id);
                return;
            }
            detail::AudioVoiceState voice;
            voice.emitter.instance = instance;
            state.voices.emplace(id, std::move(voice));
            state.music = id;
        }

        template <typename Fn>
        void QueueForSource(detail::AudioRuntime &runtime, fr::Entity entity, Fn apply)
        {
            runtime.Push([entity, apply = std::move(apply)](detail::AudioRuntime &state) {
                state.registry->TryGetComponents<AudioSourceComponent>(entity, apply);
            });
        }
    } // namespace

    void detail::AudioRuntime::EndVoice(std::uint64_t id)
    {
        const auto it = voices.find(id);
        if(it == voices.end())
        {
            return;
        }
        Release(it->second.emitter.instance);
        voices.erase(it);
        if(music == id)
        {
            music = 0;
            if(clock.bpm > 0.0f)
            {
                engine->StopMusicClock();
            }
            clock = {};
            pendingClock.reset();
        }
        Forget(*this, id);
        ended.push_back(id);
    }

    AudioController::AudioController(const skr::Arc<fr::Registry> &registry,
                                     const skr::Arc<IAudioEngine> &audioEngine)
        : mRegistry(registry), mAudioEngine(audioEngine),
          mRuntime(std::make_shared<detail::AudioRuntime>())
    {
        mRuntime->engine   = audioEngine;
        mRuntime->registry = registry;
    }

    AudioController::~AudioController()
    {
        // Voices and subscriptions may outlive the controller: cut what they reach. Swapped out
        // first, so that whatever the callbacks own is destroyed without the lock.
        std::vector<detail::AudioRuntime::Command> commands;
        decltype(mRuntime->beatCallbacks)   beats;
        decltype(mRuntime->finishCallbacks) finishes;
        {
            const std::scoped_lock lock(mRuntime->mutex);
            mRuntime->closed = true;
            mRuntime->statuses.clear();
            commands.swap(mRuntime->commands);
            beats.swap(mRuntime->beatCallbacks);
            finishes.swap(mRuntime->finishCallbacks);
        }
        mRuntime->engine.reset();
        mRuntime->registry.reset();
    }

    AudioVoice AudioController::Play(std::string_view event, const AudioPlayOptions &options)
    {
        if(event.empty())
        {
            return {};
        }

        VoiceRequest request {.event = std::string(event), .options = options};
        {
            const std::scoped_lock lock(mRuntime->mutex);
            request.id = mRuntime->nextId++;
            mRuntime->statuses.emplace(request.id, detail::AudioRuntime::Status {});
        }
        const auto id = request.id;
        mRuntime->Push([request = std::move(request)](detail::AudioRuntime &state) {
            StartVoice(state, request);
        });
        return AudioVoice(id, mRuntime);
    }

    AudioVoice AudioController::PlayAttached(std::string_view event, fr::Entity entity,
                                             const AudioPlayOptions &options)
    {
        if(event.empty() || !mRegistry->IsAlive(entity))
        {
            return {};
        }

        VoiceRequest request {.event    = std::string(event),
                              .options  = options,
                              .attached = mRegistry->HandleOf(entity)};
        {
            const std::scoped_lock lock(mRuntime->mutex);
            request.id = mRuntime->nextId++;
            mRuntime->statuses.emplace(request.id, detail::AudioRuntime::Status {});
        }
        const auto id = request.id;
        mRuntime->Push([request = std::move(request)](detail::AudioRuntime &state) {
            StartVoice(state, request);
        });
        return AudioVoice(id, mRuntime);
    }

    AudioVoice AudioController::PlayMusic(std::string_view event, const AudioMusicOptions &options)
    {
        if(event.empty())
        {
            return {};
        }

        std::uint64_t id = 0;
        {
            const std::scoped_lock lock(mRuntime->mutex);
            const auto current = mRuntime->statuses.find(mRuntime->musicRequest);
            if(current != mRuntime->statuses.end() && !current->second.stopping &&
               mRuntime->musicEvent == event)
            {
                return AudioVoice(mRuntime->musicRequest, mRuntime);
            }
            id = mRuntime->nextId++;
            mRuntime->statuses.emplace(id, detail::AudioRuntime::Status {});
            mRuntime->musicRequest = id;
            mRuntime->musicEvent   = event;
        }
        mRuntime->Push(
            [id, event = std::string(event), options](detail::AudioRuntime &state) {
                StartMusic(state, id, event, options);
            });
        return AudioVoice(id, mRuntime);
    }

    void AudioController::StopMusic(float fadeSec, AudioSync sync)
    {
        {
            const std::scoped_lock lock(mRuntime->mutex);
            if(const auto it = mRuntime->statuses.find(mRuntime->musicRequest);
               it != mRuntime->statuses.end())
            {
                it->second.stopping = true;
            }
        }
        mRuntime->Push([fadeSec, sync](detail::AudioRuntime &state) {
            if(auto *voice = state.Find(state.music))
            {
                voice->stopping = true;
                state.pendingClock.reset();
                state.engine->StopEventFaded(voice->emitter.instance, fadeSec, sync);
            }
        });
    }

    AudioSubscription AudioController::OnBeat(std::function<void(const AudioBeat &)> callback)
    {
        const std::scoped_lock lock(mRuntime->mutex);
        const auto id = mRuntime->nextId++;
        mRuntime->beatCallbacks.emplace(id, std::move(callback));
        return AudioSubscription(id, mRuntime);
    }

    AudioSubscription AudioController::OnFinished(const AudioVoice &voice,
                                                  std::function<void()> callback)
    {
        const std::scoped_lock lock(mRuntime->mutex);
        if(voice.mRuntime != mRuntime || !mRuntime->statuses.contains(voice.mId))
        {
            return {};
        }
        const auto id = mRuntime->nextId++;
        mRuntime->finishCallbacks.emplace(id, std::pair {voice.mId, std::move(callback)});
        return AudioSubscription(id, mRuntime);
    }

    bool AudioController::Play(fr::Entity entity, std::string_view eventPath, bool oneShot)
    {
        bool ok = false;
        mRegistry->TryGetComponents<AudioSourceComponent>(
            entity, [&](AudioSourceComponent &source) {
                ok = !eventPath.empty() || !source.eventPath.empty();
            });
        if(!ok)
        {
            return false;
        }

        QueueForSource(*mRuntime, entity,
                       [path = std::string(eventPath), oneShot](AudioSourceComponent &source) {
                           if(!path.empty())
                           {
                               source.eventPath = path;
                           }
                           source.desired = AudioPlaybackState::Playing;
                           source.oneShot = oneShot;
                           source.restart = true;
                       });
        return true;
    }

    void AudioController::Stop(fr::Entity entity)
    {
        QueueForSource(*mRuntime, entity, [](AudioSourceComponent &source) {
            source.desired = AudioPlaybackState::Stopped;
            source.oneShot = false;
        });
    }

    void AudioController::Pause(fr::Entity entity)
    {
        QueueForSource(*mRuntime, entity, [](AudioSourceComponent &source) {
            if(source.desired == AudioPlaybackState::Playing)
            {
                source.desired = AudioPlaybackState::Paused;
            }
        });
    }

    void AudioController::Resume(fr::Entity entity)
    {
        QueueForSource(*mRuntime, entity, [](AudioSourceComponent &source) {
            if(source.desired == AudioPlaybackState::Paused)
            {
                source.desired = AudioPlaybackState::Playing;
            }
        });
    }

    void AudioController::SetVolume(fr::Entity entity, float volume)
    {
        QueueForSource(*mRuntime, entity,
                       [volume](AudioSourceComponent &source) { source.volume = volume; });
    }

    void AudioController::SetPitch(fr::Entity entity, float pitch)
    {
        QueueForSource(*mRuntime, entity,
                       [pitch](AudioSourceComponent &source) { source.pitch = pitch; });
    }

    bool AudioController::SetParameter(fr::Entity entity, std::string_view name, float value)
    {
        if(name.empty() || !mRegistry->HasComponent<AudioSourceComponent>(entity))
        {
            return false;
        }

        QueueForSource(*mRuntime, entity,
                       [name = std::string(name), value](AudioSourceComponent &source) {
                           source.parameters[name] = value;
                       });
        return true;
    }

    void AudioController::SetGlobalParameter(std::string_view name, float value)
    {
        {
            const std::scoped_lock lock(mRuntime->mutex);
            mRuntime->globals.insert_or_assign(std::string(name), value);
        }
        mRuntime->Push([name = std::string(name), value](detail::AudioRuntime &state) {
            state.engine->SetGlobalParameter(name, value);
        });
    }

    float AudioController::GetGlobalParameter(std::string_view name) const
    {
        {
            const std::scoped_lock lock(mRuntime->mutex);
            if(const auto it = mRuntime->globals.find(name); it != mRuntime->globals.end())
            {
                return it->second;
            }
        }
        return mAudioEngine->GetGlobalParameter(name);
    }

    void AudioController::ApplySnapshot(std::string_view name, float fadeSec)
    {
        mRuntime->Push([name = std::string(name), fadeSec](detail::AudioRuntime &state) {
            state.gameplaySnapshot = name;
            state.mixTouched       = true;
            if(state.zoneSnapshot.empty())
            {
                (void)state.engine->ApplySnapshot(name, fadeSec);
            }
        });
    }

    void AudioController::SetBusVolumeDb(std::string_view busPath, float volumeDb, float fadeSec)
    {
        mRuntime->Push(
            [bus = std::string(busPath), volumeDb, fadeSec](detail::AudioRuntime &state) {
                state.mixTouched = true;
                state.engine->SetBusVolumeDb(bus, volumeDb, fadeSec);
            });
    }

    void AudioController::SetBusMute(std::string_view busPath, bool muted)
    {
        mRuntime->Push([bus = std::string(busPath), muted](detail::AudioRuntime &state) {
            state.mixTouched = true;
            state.engine->SetBusMute(bus, muted);
        });
    }

    void AudioController::SetBusPaused(std::string_view busPath, bool paused)
    {
        mRuntime->Push([bus = std::string(busPath), paused](detail::AudioRuntime &state) {
            state.mixTouched = true;
            state.engine->SetBusPaused(bus, paused);
        });
    }

    bool AudioController::IsPlaying(fr::Entity entity) const
    {
        bool playing = false;
        mRegistry->TryGetComponents<AudioSourceComponent>(
            entity, [&](AudioSourceComponent &source) {
                playing = source.desired == AudioPlaybackState::Playing;
            });
        return playing;
    }

    bool AudioController::HasEvent(std::string_view event) const
    {
        return mAudioEngine->GetEventInfo(event).has_value();
    }

    bool AudioController::PreviewEvent(std::string_view eventPath, float volume, bool loop)
    {
        if(eventPath.empty())
        {
            return false;
        }

        StopPreview();

        mPreview = mAudioEngine->CreateEventInstance(eventPath);
        if(!mPreview.IsValid())
        {
            return false;
        }

        mAudioEngine->SetEventVolume(mPreview, volume);
        mAudioEngine->SetEventLoop(mPreview, loop);
        mAudioEngine->SetEventSpatialization(mPreview, false);
        return mAudioEngine->StartEvent(mPreview);
    }

    void AudioController::StopPreview()
    {
        if(!mPreview.IsValid())
        {
            return;
        }
        mRuntime->Release(mPreview);
        mPreview = {};
    }

    bool AudioController::PlayOneShotAt(std::string_view eventPath, const fra::Vec3 &position,
                                        float volume)
    {
        return Play(eventPath, {.position = position, .volume = volume, .loop = false}).IsValid();
    }

    void AudioController::UpdateOneShots()
    {
        auto &state = *mRuntime;
        std::vector<std::uint64_t> finished;
        for(const auto &[id, voice]: state.voices)
        {
            const auto instance = voice.emitter.instance;
            if(mAudioEngine->IsEventPlaying(instance))
            {
                continue;
            }
            // A paused voice is silent without being over, unless it was also told to stop.
            const bool held = voice.paused || voice.suspended;
            if(voice.stopping || (!held && mAudioEngine->IsEventAtEnd(instance)))
            {
                finished.push_back(id);
            }
        }
        for(const auto id: finished)
        {
            state.EndVoice(id);
        }

        // Callbacks may call back into the controller, so none runs under the lock.
        for(const auto id: std::exchange(state.ended, {}))
        {
            std::vector<std::function<void()>> callbacks;
            {
                const std::scoped_lock lock(state.mutex);
                std::erase_if(state.finishCallbacks, [&](auto &entry) {
                    if(entry.second.first != id)
                    {
                        return false;
                    }
                    callbacks.push_back(std::move(entry.second.second));
                    return true;
                });
            }
            for(const auto &callback: callbacks)
            {
                callback();
            }
        }
    }

    void AudioController::StopAllPlayback()
    {
        StopPreview();

        auto &state = *mRuntime;
        std::vector<detail::AudioRuntime::Command> commands;
        decltype(state.finishCallbacks)            finishes;
        {
            const std::scoped_lock lock(state.mutex);
            commands.swap(state.commands);
            finishes.swap(state.finishCallbacks);
            state.statuses.clear();
            state.musicRequest = 0;
        }

        for(const auto &[id, voice]: state.voices)
        {
            state.Release(voice.emitter.instance);
        }
        state.voices.clear();
        state.ended.clear();
        for(const auto &[entity, source]: state.sources)
        {
            state.Release(source.emitter.instance);
        }
        state.sources.clear();
        for(const auto &[entity, ambience]: state.ambiences)
        {
            state.Release(ambience.instance);
        }
        state.ambiences.clear();

        if(state.clock.bpm > 0.0f)
        {
            mAudioEngine->StopMusicClock();
        }
        state.clock = {};
        state.music = 0;
        state.pendingClock.reset();
        if(!state.zoneSnapshot.empty())
        {
            state.zoneSnapshot.clear();
            (void)mAudioEngine->ApplySnapshot(state.gameplaySnapshot);
        }

        mRegistry->CreateMutation()->Each(
            [](fr::Entity /*entity*/, AudioSourceComponent &source) {
                source.instance      = {};
                source.desired       = AudioPlaybackState::Stopped;
                source.oneShot       = false;
                source.awakeApplied  = false;
                source.engineStarted = false;
                source.restart       = false;
            });
    }

    void AudioController::ResetMix()
    {
        auto &state = *mRuntime;
        if(std::exchange(state.mixTouched, false))
        {
            state.gameplaySnapshot.clear();
            (void)mAudioEngine->ApplySnapshot({}, 0.0f);
            // SetMixer keeps live bus state, so it goes back first; rebuilding drops the rest.
            const auto mixer = mAudioEngine->GetMixer();
            for(const auto &bus: mixer.buses)
            {
                mAudioEngine->SetBusVolumeDb(bus.path, bus.volumeDb);
                mAudioEngine->SetBusMute(bus.path, bus.muted);
                mAudioEngine->SetBusPaused(bus.path, false);
            }
            (void)mAudioEngine->SetMixer(mixer);
        }

        decltype(state.globals) globals;
        {
            const std::scoped_lock lock(state.mutex);
            globals.swap(state.globals);
        }
        for(const auto &[name, value]: globals)
        {
            float restored = 0.0f;
            for(const auto &parameter: mAudioEngine->GetMixer().parameters)
            {
                if(parameter.name == name)
                {
                    restored = parameter.defaultValue;
                }
            }
            mAudioEngine->SetGlobalParameter(name, restored);
        }
    }

} // namespace FRIGGA_NAMESPACE
