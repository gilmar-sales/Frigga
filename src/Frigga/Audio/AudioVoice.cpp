#include <Frigga/Audio/AudioVoice.hpp>

#include "AudioRuntime.hpp"

#include <utility>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        template <typename Fn>
        void QueueForVoice(const std::shared_ptr<detail::AudioRuntime> &runtime, std::uint64_t id,
                           Fn apply)
        {
            if(!runtime)
            {
                return;
            }
            runtime->Push([id, apply = std::move(apply)](detail::AudioRuntime &state) {
                if(auto *voice = state.Find(id))
                {
                    apply(state, *voice);
                }
            });
        }

        /// Records what the caller asked for right away, so queries agree before the queue runs.
        template <typename Fn>
        void MarkStatus(const std::shared_ptr<detail::AudioRuntime> &runtime, std::uint64_t id,
                        Fn mark)
        {
            if(!runtime)
            {
                return;
            }
            const std::scoped_lock lock(runtime->mutex);
            if(const auto it = runtime->statuses.find(id); it != runtime->statuses.end())
            {
                mark(it->second);
            }
        }
    } // namespace

    AudioVoice::AudioVoice(std::uint64_t id, std::shared_ptr<detail::AudioRuntime> runtime)
        : mId(id), mRuntime(std::move(runtime))
    {
    }

    bool AudioVoice::IsValid() const
    {
        if(!mRuntime)
        {
            return false;
        }
        const std::scoped_lock lock(mRuntime->mutex);
        return mRuntime->statuses.contains(mId);
    }

    bool AudioVoice::IsPlaying() const
    {
        if(!mRuntime)
        {
            return false;
        }
        const std::scoped_lock lock(mRuntime->mutex);
        const auto it = mRuntime->statuses.find(mId);
        return it != mRuntime->statuses.end() && !it->second.paused && !it->second.stopping;
    }

    const AudioVoice &AudioVoice::SetVolume(float volume) const
    {
        QueueForVoice(mRuntime, mId, [volume](auto &state, auto &voice) {
            state.engine->SetEventVolume(voice.emitter.instance, volume);
        });
        return *this;
    }

    const AudioVoice &AudioVoice::SetPitch(float pitch) const
    {
        QueueForVoice(mRuntime, mId, [pitch](auto &state, auto &voice) {
            state.engine->SetEventPitch(voice.emitter.instance, pitch);
        });
        return *this;
    }

    const AudioVoice &AudioVoice::SetParameter(std::string_view name, float value) const
    {
        QueueForVoice(mRuntime, mId,
                      [name = std::string(name), value](auto &state, auto &voice) {
                          (void)state.engine->SetEventParameter(voice.emitter.instance, name,
                                                                value);
                      });
        return *this;
    }

    const AudioVoice &AudioVoice::SetPosition(const fra::Vec3 &position) const
    {
        QueueForVoice(mRuntime, mId, [position](auto &state, auto &voice) {
            auto &emitter = voice.emitter;
            voice.attached.reset();
            if(!emitter.spatial)
            {
                emitter.spatial = true;
                state.engine->SetEventSpatialization(emitter.instance, true);
            }
            emitter.position = position;
            state.engine->SetEvent3DAttributes(emitter.instance, position, fra::Vec3(0.0f));
        });
        return *this;
    }

    const AudioVoice &AudioVoice::Pause() const
    {
        MarkStatus(mRuntime, mId, [](auto &status) { status.paused = true; });
        QueueForVoice(mRuntime, mId, [](auto &state, auto &voice) {
            voice.paused = true;
            state.engine->PauseEvent(voice.emitter.instance, true);
        });
        return *this;
    }

    const AudioVoice &AudioVoice::Resume() const
    {
        MarkStatus(mRuntime, mId, [](auto &status) { status.paused = false; });
        QueueForVoice(mRuntime, mId, [](auto &state, auto &voice) {
            voice.paused = false;
            if(!voice.suspended)
            {
                state.engine->PauseEvent(voice.emitter.instance, false);
            }
        });
        return *this;
    }

    void AudioVoice::Stop(float fadeSec) const
    {
        MarkStatus(mRuntime, mId, [](auto &status) { status.stopping = true; });
        QueueForVoice(mRuntime, mId, [fadeSec](auto &state, auto &voice) {
            voice.stopping = true;
            if(fadeSec < 0.0f)
            {
                state.engine->StopEvent(voice.emitter.instance, true);
            }
            else
            {
                state.engine->StopEventFaded(voice.emitter.instance, fadeSec);
            }
        });
    }

    AudioSubscription::AudioSubscription(std::uint64_t id,
                                         std::weak_ptr<detail::AudioRuntime> runtime)
        : mId(id), mRuntime(std::move(runtime))
    {
    }

    AudioSubscription::~AudioSubscription()
    {
        Reset();
    }

    AudioSubscription::AudioSubscription(AudioSubscription &&other) noexcept
        : mId(std::exchange(other.mId, 0)), mRuntime(std::move(other.mRuntime))
    {
    }

    AudioSubscription &AudioSubscription::operator=(AudioSubscription &&other) noexcept
    {
        if(this != &other)
        {
            Reset();
            mId      = std::exchange(other.mId, 0);
            mRuntime = std::move(other.mRuntime);
        }
        return *this;
    }

    void AudioSubscription::Reset()
    {
        if(const auto runtime = mRuntime.lock(); runtime && mId != 0)
        {
            // Destroyed outside the lock: a callback may own voices or subscriptions.
            std::function<void(const AudioBeat &)> beat;
            std::function<void()>                  finish;
            const std::scoped_lock                 lock(runtime->mutex);
            if(const auto it = runtime->beatCallbacks.find(mId); it != runtime->beatCallbacks.end())
            {
                beat = std::move(it->second);
                runtime->beatCallbacks.erase(it);
            }
            if(const auto it = runtime->finishCallbacks.find(mId);
               it != runtime->finishCallbacks.end())
            {
                finish = std::move(it->second.second);
                runtime->finishCallbacks.erase(it);
            }
        }
        mId = 0;
        mRuntime.reset();
    }

} // namespace FRIGGA_NAMESPACE
