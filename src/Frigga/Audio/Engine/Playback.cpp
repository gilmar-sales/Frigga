// The life of an event instance: triggers, retriggers, pause, release and the end.
#include "EngineImpl.hpp"

#include <Frigga/Audio/AudioMath.hpp>

#include <algorithm>
#include <cmath>

namespace FRIGGA_NAMESPACE
{

    namespace
    {
        constexpr float kDeclickSec     = 0.003f;
        constexpr float kPauseFadeSec   = 0.005f;
        constexpr float kStealFadeSec   = 0.01f;
    } // namespace

    float MiniaudioEngine::Impl::parameter(const Instance &instance, std::string_view name) const
    {
        const std::uint64_t time = now();
        if(const auto it = instance.parameters.find(name); it != instance.parameters.end())
        {
            return it->second.At(time);
        }
        if(const auto it = globals.find(name); it != globals.end())
        {
            return it->second.At(time);
        }
        for(const AudioParameterDef &def : mixer.Definition().parameters)
        {
            if(def.name == name)
            {
                return def.defaultValue;
            }
        }
        return 0.0f;
    }

    bool MiniaudioEngine::Impl::looping(const Instance &instance) const
    {
        return instance.loop.value_or(instance.event->loop);
    }

    bool MiniaudioEngine::Impl::paused(const Instance &instance) const
    {
        return instance.paused || mixer.Paused(mixer.Resolve(instance.event->bus));
    }

    double MiniaudioEngine::Impl::position(const Instance &instance, const Voice &voice,
                                           std::uint64_t at) const
    {
        double frame = voice.cursor;
        if(voice.anchor != mix::kNever && at > voice.anchor)
        {
            frame += static_cast<double>(at - voice.anchor) * voice.pitch;
        }
        const auto length = static_cast<double>(voice.length);
        if(frame < length)
        {
            return frame;
        }
        return looping(instance) ? std::fmod(frame, length) : length;
    }

    bool MiniaudioEngine::Impl::finished(const Instance &instance, const Voice &voice) const
    {
        if(voice.real && voice.real->source.Done())
        {
            return true;
        }
        if(voice.pausedAt != mix::kNever)
        {
            return false;
        }
        if(voice.stopAt != mix::kNever && now() >= voice.stopAt)
        {
            return true;
        }
        return !voice.real && !looping(instance) &&
               position(instance, voice, now()) >= static_cast<double>(voice.length);
    }

    bool MiniaudioEngine::Impl::finished(const Instance &instance) const
    {
        const AudioRetriggerDef &retrigger = instance.event->retrigger;
        const bool more = retrigger.mode != AudioRetriggerMode::Off &&
                          instance.nextTrigger != mix::kNever &&
                          instance.nextTrigger < instance.stopFrom &&
                          (retrigger.count == 0 || instance.triggers < retrigger.count);
        return !more && std::ranges::all_of(instance.voices, [&](const auto &voice) {
            return finished(instance, *voice);
        });
    }

    bool MiniaudioEngine::Impl::trigger(Instance &instance, std::uint64_t at)
    {
        const AudioBankEventDef &event = *instance.event;
        const auto               plans = evaluator.Evaluate(
            event, [&](std::string_view name) { return parameter(instance, name); });

        fra::Vec3 offset {0.0f, 0.0f, 0.0f};
        if(instance.spatial && event.retrigger.scatterRadius > 0.0f)
        {
            // Uniform in the ball.
            std::uniform_real_distribution<float> unit(-1.0f, 1.0f);
            do
            {
                offset = fra::Vec3(unit(random), unit(random), unit(random));
            } while(fra::Length(offset) > 1.0f);
            offset = offset * event.retrigger.scatterRadius;
        }

        const bool          first = instance.triggers == 0;
        const std::uint32_t rate  = backend->SampleRate();
        std::uint64_t       end   = at;
        std::size_t         made  = 0;
        mix::GraphQueue::Ops ops;
        for(const AudioVoicePlan &plan : plans)
        {
            auto voice  = std::make_unique<Voice>();
            voice->plan = plan;
            voice->path = clipPath(plan.clip);
            const auto info = clips.Probe(voice->path);
            if(!info)
            {
                continue;
            }
            auto full = backend->Frames(static_cast<float>(info->seconds));
            if(!event.stream && info->seconds <= kStreamAboveSec)
            {
                voice->samples = clips.Load(voice->path, rate);
                if(!voice->samples)
                {
                    continue;
                }
                full = voice->samples->Frames();
            }
            voice->begin           = std::min(backend->Frames(plan.startSec), full);
            const std::uint64_t to = plan.endSec > 0.0f
                                         ? std::min(backend->Frames(plan.endSec), full)
                                         : full;
            voice->length          = to > voice->begin ? to - voice->begin : 0;
            if(voice->length == 0)
            {
                continue;
            }

            voice->startFrame = at + backend->Frames(plan.delaySec);
            voice->anchor     = voice->startFrame;
            voice->cursor     = std::min(instance.seek, static_cast<double>(voice->length - 1));
            voice->offset     = offset;
            if(first)
            {
                voice->fadeIn = backend->Frames(instance.fadeIn.value_or(event.fadeInSec));
            }
            compute(instance, *voice, ops);
            // A release was already scheduled for later than this trigger.
            if(instance.stopFrom != mix::kNever)
            {
                voice->stopFade = instance.fadeFrames;
                voice->stopAt   = instance.stopFrom + instance.fadeFrames;
            }
            end = std::max(end, voice->startFrame +
                                    static_cast<std::uint64_t>(
                                        static_cast<double>(voice->length) / voice->pitch));
            instance.voices.push_back(std::move(voice));
            ++made;
        }
        instance.seek = 0.0;
        ++instance.triggers;

        const AudioRetriggerDef &again = event.retrigger;
        instance.nextTrigger           = mix::kNever;
        if(again.mode != AudioRetriggerMode::Off)
        {
            const std::uint64_t interval =
                backend->Frames(std::max(0.0f, evaluator.Sample(again.intervalSec)));
            const std::uint64_t shortest = backend->Frames(0.005f);
            instance.nextTrigger = again.mode == AudioRetriggerMode::Pulse
                                       ? at + std::max(interval, shortest)
                                       : std::max(end + interval, at + shortest);
        }
        return made > 0 || plans.empty();
    }

    void MiniaudioEngine::Impl::retrigger(Instance &instance, std::uint64_t horizon)
    {
        const AudioRetriggerDef &again = instance.event->retrigger;
        if(again.mode == AudioRetriggerMode::Off || instance.state != State::Playing ||
           instance.frozenAt != mix::kNever)
        {
            return;
        }
        const std::uint64_t time = now();
        // Bounded, so a tiny interval after a long stall cannot flood the engine.
        for(int i = 0; i < 16; ++i)
        {
            if(instance.nextTrigger == mix::kNever || instance.nextTrigger > time + horizon ||
               instance.nextTrigger >= instance.stopFrom ||
               (again.count != 0 && instance.triggers >= again.count))
            {
                return;
            }
            trigger(instance, std::max(instance.nextTrigger, time));
        }
    }

    bool MiniaudioEngine::Impl::start(Instance &instance, std::uint64_t at)
    {
        if(instance.state == State::Playing && !instance.stopping)
        {
            if(instance.paused)
            {
                instance.paused = false;
                syncPause(instance);
                return true;
            }
            if(!finished(instance))
            {
                return true;
            }
        }

        const AudioConcurrencyDef &rules = instance.event->concurrency;
        if(rules.cooldownSec > 0.0f)
        {
            const auto last = lastStart.find(instance.eventPath);
            if(last != lastStart.end() && at < last->second + backend->Frames(rules.cooldownSec))
            {
                ++rejected;
                return false;
            }
        }
        while(rules.maxInstances > 0)
        {
            std::vector<Instance *> playing;
            for(auto &[id, other] : instances)
            {
                if(&other != &instance && other.eventPath == instance.eventPath &&
                   other.state == State::Playing && !other.stopping && !finished(other))
                {
                    playing.push_back(&other);
                }
            }
            if(playing.size() < rules.maxInstances)
            {
                break;
            }
            if(rules.rule == AudioStealRule::RejectNew)
            {
                ++rejected;
                return false;
            }
            const auto measure = [&](const Instance *other) {
                float loudness = 0.0f, distance = 0.0f;
                for(const auto &voice : other->voices)
                {
                    loudness = std::max(loudness, voice->loudness);
                    distance = std::max(distance, voice->distance);
                }
                switch(rules.rule)
                {
                case AudioStealRule::StopQuietest:
                    return std::pair(static_cast<double>(loudness), other->order);
                case AudioStealRule::StopFarthest:
                    return std::pair(-static_cast<double>(distance), other->order);
                default:
                    return std::pair(0.0, other->order);
                }
            };
            Instance *victim = *std::ranges::min_element(playing, {}, measure);
            release(*victim, now(), backend->Frames(kStealFadeSec));
            ++stolen;
        }

        // Whatever is still ringing from the last run goes quietly.
        stop(instance, now(), backend->Frames(kDeclickSec));
        lastStart[instance.eventPath] = at;
        instance.state                = State::Playing;
        instance.stopping             = false;
        instance.paused               = false;
        instance.frozenAt             = mix::kNever;
        instance.stopFrom             = mix::kNever;
        instance.triggers             = 0;
        instance.order                = nextOrder++;
        for(auto &[name, glide] : instance.parameters)
        {
            glide = mix::Glide::Of(glide.to);
        }

        if(!trigger(instance, at))
        {
            instance.state = State::Stopped;
            return false;
        }
        syncPause(instance);
        manage();
        return true;
    }

    void MiniaudioEngine::Impl::release(Instance &instance, std::uint64_t at, std::uint64_t fade)
    {
        instance.stopping   = true;
        instance.stopFrom   = at;
        instance.fadeFrames = fade;
        stop(instance, at, fade);
    }

    void MiniaudioEngine::Impl::stop(Instance &instance, std::uint64_t at, std::uint64_t fade)
    {
        const std::uint64_t time = now();
        std::erase_if(instance.voices, [&](const std::unique_ptr<Voice> &owned) {
            Voice &voice = *owned;
            // Nothing to fade: not started by then, or not heard.
            const bool drop = voice.startFrame >= at || voice.pausedAt != mix::kNever ||
                              (!voice.real && at <= time);
            if(drop)
            {
                retire(voice);
                return true;
            }
            if(at + fade < voice.stopAt)
            {
                voice.stopAt   = at + fade;
                voice.stopFade = fade;
                if(voice.real)
                {
                    voice.real->node.Ramp(mix::VoiceNode::Line::Release, at, fade, 0.0f);
                }
            }
            return false;
        });
    }

    void MiniaudioEngine::Impl::syncPause(Instance &instance)
    {
        const bool          wanted = instance.state == State::Playing && paused(instance);
        const std::uint64_t time   = now();

        if(wanted && instance.frozenAt == mix::kNever)
        {
            instance.frozenAt = time;
        }
        else if(!wanted && instance.frozenAt != mix::kNever)
        {
            if(instance.nextTrigger != mix::kNever)
            {
                instance.nextTrigger += time - instance.frozenAt;
            }
            instance.frozenAt = mix::kNever;
        }

        for(const auto &owned : instance.voices)
        {
            Voice &voice = *owned;
            if(wanted && voice.pausedAt == mix::kNever)
            {
                const bool          started = time > voice.startFrame;
                const std::uint64_t fade    = started ? backend->Frames(kPauseFadeSec) : 0;
                if(voice.real)
                {
                    voice.real->node.Ramp(mix::VoiceNode::Line::Gate, time, fade, 0.0f);
                    voice.real->source.SetHoldFrame(time + fade);
                    voice.demoteAt = mix::kNever;
                }
                else if(started)
                {
                    voice.cursor = position(instance, voice, time);
                    voice.anchor = mix::kNever;
                }
                voice.pausedAt = time;
            }
            else if(!wanted && voice.pausedAt != mix::kNever)
            {
                const std::uint64_t lasted = time - voice.pausedAt;
                if(voice.startFrame >= voice.pausedAt)
                {
                    voice.startFrame += lasted;
                    voice.anchor = voice.startFrame;
                }
                else if(!voice.real)
                {
                    voice.anchor = time;
                }
                voice.pausedAt = mix::kNever;
                if(voice.stopAt != mix::kNever)
                {
                    voice.stopAt += lasted;
                }
                if(voice.real)
                {
                    voice.real->source.SetStartFrame(voice.startFrame);
                    voice.real->source.SetHoldFrame(mix::kNever);
                    if(voice.startFrame >= time)
                    {
                        voice.real->node.SetFadeIn(voice.startFrame, voice.fadeIn);
                    }
                    voice.real->node.Ramp(mix::VoiceNode::Line::Gate, time,
                                          backend->Frames(kPauseFadeSec), 1.0f);
                    if(voice.stopAt != mix::kNever)
                    {
                        voice.real->node.Ramp(mix::VoiceNode::Line::Release,
                                              voice.stopAt - voice.stopFade, voice.stopFade, 0.0f);
                    }
                }
            }
        }
    }

    void MiniaudioEngine::Impl::sweep()
    {
        if(!backend)
        {
            return;
        }
        const std::uint64_t time = now();
        for(auto it = instances.begin(); it != instances.end();)
        {
            Instance &instance = it->second;
            std::erase_if(instance.voices, [&](const std::unique_ptr<Voice> &owned) {
                Voice &voice = *owned;
                if(finished(instance, voice))
                {
                    retire(voice);
                    return true;
                }
                if(voice.real && voice.demoteAt != mix::kNever && time >= voice.demoteAt)
                {
                    voice.cursor = static_cast<double>(voice.real->source.Position());
                    voice.anchor = time;
                    voice.demoteAt = mix::kNever;
                    retire(voice);
                }
                return false;
            });
            if(instance.state == State::Playing && finished(instance))
            {
                instance.state = State::Stopped;
            }
            if(instance.released && instance.voices.empty() && instance.state != State::Playing)
            {
                it = instances.erase(it);
            }
            else
            {
                ++it;
            }
        }
        backend->Queue().Reclaim();
    }

    std::uint64_t MiniaudioEngine::Impl::boundary(AudioSync sync) const
    {
        const std::uint64_t time = now();
        if(!clock.running || sync == AudioSync::Immediate)
        {
            return time;
        }
        const double unit = clock.framesPerBeat *
                            (sync == AudioSync::Bar ? clock.beatsPerBar : 1);
        const double earliest = static_cast<double>(time + backend->Margin()) - clock.origin;
        const double steps    = std::max(0.0, std::ceil(earliest / unit - 1.0e-6));
        return static_cast<std::uint64_t>(std::llround(clock.origin + steps * unit));
    }

} // namespace FRIGGA_NAMESPACE
