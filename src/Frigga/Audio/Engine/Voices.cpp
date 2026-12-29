// Which voices are mixed, what they sound like and where they are.
#include "EngineImpl.hpp"

#include <Frigga/Audio/AudioMath.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace FRIGGA_NAMESPACE
{

    namespace
    {
        constexpr float kOpenLowPassHz  = 20000.0f;
        constexpr float kOpenHighPassHz = 20.0f;
        constexpr float kReturnFadeSec  = 0.01f; ///< Of a voice coming back from virtual.
        constexpr float kStealFadeSec   = 0.01f;

        // Hysteresis: a voice has to be clearly audible to come back and clearly quiet to go.
        constexpr float kAudibleGain   = 0.001f;
        constexpr float kInaudibleGain = 0.0005f;
        constexpr float kRealBonus     = 1.4f;

        /// Low-pass that closes from fully open at 0 to @p closedHz at 1.
        float Closing(float closedHz, float amount)
        {
            return kOpenLowPassHz *
                   std::pow(closedHz / kOpenLowPassHz, std::clamp(amount, 0.0f, 1.0f));
        }

        ma_attenuation_model Model(AudioRolloff rolloff)
        {
            switch(rolloff)
            {
            case AudioRolloff::Inverse:
                return ma_attenuation_model_inverse;
            case AudioRolloff::Linear:
                return ma_attenuation_model_linear;
            case AudioRolloff::Exponential:
                return ma_attenuation_model_exponential;
            case AudioRolloff::Custom:
                break;
            }
            return ma_attenuation_model_none;
        }
    } // namespace

    std::pair<float, float> MiniaudioEngine::Impl::distanceRange(const Instance &instance) const
    {
        const AudioAttenuationDef &attenuation = instance.event->attenuation;
        float                      minimum     = attenuation.minDistance;
        float                      maximum     = attenuation.maxDistance;
        if(!attenuation.overrideSource && instance.distances)
        {
            std::tie(minimum, maximum) = *instance.distances;
        }
        minimum = std::max(minimum, 0.01f);
        return {minimum, std::max(maximum, minimum)};
    }

    void MiniaudioEngine::Impl::applySpatial(const Instance &instance, const Voice &voice) const
    {
        ma_sound *sound = &voice.real->sound;
        ma_sound_set_spatialization_enabled(sound, instance.spatial ? MA_TRUE : MA_FALSE);
        if(!instance.spatial)
        {
            return;
        }
        const AudioAttenuationDef &attenuation = instance.event->attenuation;
        const fra::Vec3            position    = instance.position + voice.offset;
        ma_sound_set_position(sound, position.x, position.y, position.z);
        ma_sound_set_velocity(sound, instance.velocity.x, instance.velocity.y,
                              instance.velocity.z);
        ma_sound_set_direction(sound, instance.direction.x, instance.direction.y,
                               instance.direction.z);
        constexpr float kRadians = std::numbers::pi_v<float> / 180.0f;
        ma_sound_set_cone(sound, attenuation.coneInnerDegrees * kRadians,
                          attenuation.coneOuterDegrees * kRadians, attenuation.coneOuterGain);
        ma_sound_set_doppler_factor(sound, attenuation.dopplerFactor);
        ma_sound_set_attenuation_model(sound, Model(attenuation.rolloff));
        ma_sound_set_rolloff(sound, attenuation.rolloffFactor);

        const auto [minimum, maximum] = distanceRange(instance);
        ma_sound_set_min_distance(sound, minimum);
        // Nobody asked for a limit: leave miniaudio's (none), as v1 did. Linear needs one.
        if(attenuation.overrideSource || instance.distances ||
           attenuation.rolloff == AudioRolloff::Linear)
        {
            ma_sound_set_max_distance(sound, maximum);
        }
    }

    void MiniaudioEngine::Impl::compute(Instance &instance, Voice &voice,
                                        mix::GraphQueue::Ops &ops)
    {
        const AudioBankEventDef   &event       = *instance.event;
        const AudioAttenuationDef &attenuation = event.attenuation;
        const std::uint64_t        time        = now();

        float volumeDb = voice.plan.volumeDb;
        float semis    = voice.plan.pitchSemitones;
        float lowPass  = kOpenLowPassHz;
        float highPass = kOpenHighPassHz;
        float sendDb   = 0.0f;
        for(const AudioModulationDef &modulation : event.modulations)
        {
            if(modulation.curve.empty())
            {
                continue;
            }
            const float value = EvaluateAudioCurve(modulation.curve,
                                                   parameter(instance, modulation.parameter));
            switch(modulation.target)
            {
            case AudioModTarget::VolumeDb:
                volumeDb += value;
                break;
            case AudioModTarget::PitchSemitones:
                semis += value;
                break;
            case AudioModTarget::LowPassHz:
                lowPass = std::min(lowPass, value);
                break;
            case AudioModTarget::HighPassHz:
                highPass = std::max(highPass, value);
                break;
            case AudioModTarget::SendDb:
                sendDb += value;
                break;
            }
        }

        float gain = event.volume * instance.volume * DbToGain(volumeDb);
        for(const AudioVoicePlan::Blend &blend : voice.plan.blends)
        {
            gain *= EvaluateBlend(blend, parameter(instance, blend.parameter));
        }
        const float pitch = std::clamp(
            event.pitch * instance.pitch * SemitonesToRatio(semis), 0.01f, 16.0f);

        const float occlusion = instance.occlusion.At(time) * attenuation.occlusion;
        if(occlusion > 0.0f)
        {
            gain *= 1.0f - 0.7f * std::min(occlusion, 1.0f);
            lowPass = std::min(lowPass, Closing(500.0f, occlusion));
        }

        float distanceGain = 1.0f;
        voice.distance     = 0.0f;
        if(instance.spatial)
        {
            voice.distance =
                fra::Length(instance.position + voice.offset - listenerPosition);
            const auto [minimum, maximum] = distanceRange(instance);
            const bool  bounded = attenuation.overrideSource || instance.distances ||
                                 attenuation.rolloff == AudioRolloff::Linear;
            const float reach = std::max(voice.distance, minimum);
            const float d     = bounded ? std::min(reach, maximum) : reach;
            const float span  = std::max(maximum - minimum, 0.001f);
            if(attenuation.airAbsorption > 0.0f)
            {
                const float t = std::clamp((voice.distance - minimum) / span, 0.0f, 1.0f);
                lowPass = std::min(lowPass, Closing(1500.0f, t * attenuation.airAbsorption));
            }
            switch(attenuation.rolloff)
            {
            case AudioRolloff::Inverse:
                distanceGain = minimum / (minimum + attenuation.rolloffFactor * (d - minimum));
                break;
            case AudioRolloff::Linear:
                distanceGain = std::clamp(
                    1.0f - attenuation.rolloffFactor * (d - minimum) / span, 0.0f, 1.0f);
                break;
            case AudioRolloff::Exponential:
                distanceGain = std::pow(d / minimum, -attenuation.rolloffFactor);
                break;
            case AudioRolloff::Custom:
                // miniaudio does not attenuate these; the curve is part of the voice gain.
                if(!attenuation.customCurve.empty())
                {
                    gain *= EvaluateAudioCurve(attenuation.customCurve, voice.distance / maximum);
                }
                break;
            }
        }

        if(pitch != voice.pitch)
        {
            // A virtual voice moved at the old pitch until now.
            if(!voice.real && voice.anchor != mix::kNever && time > voice.anchor)
            {
                voice.cursor = position(instance, voice, time);
                voice.anchor = time;
            }
            voice.pitch = pitch;
        }
        voice.gain     = gain;
        voice.loudness = gain * distanceGain;
        voice.bus      = mixer.Resolve(event.bus);
        if(!voice.real)
        {
            return;
        }

        RealVoice &real = *voice.real;
        real.node.SetFilter(lowPass, highPass);
        real.node.SetGain(0, gain * mixer.VoiceGate(voice.bus));
        real.source.SetPitch(voice.pitch);
        real.source.SetLooping(looping(instance));
        ma_sound_set_pitch(&real.sound, voice.pitch);
        applySpatial(instance, voice);

        // The event's sends, with the instance's on top (at most one per bus).
        std::map<std::size_t, float> sends;
        for(const AudioSendDef &send : event.sends)
        {
            sends[mixer.Resolve(send.bus)] = send.gainDb;
        }
        for(const auto &[bus, gainDb] : instance.sends)
        {
            sends[mixer.Resolve(bus)] = gainDb;
        }

        const auto &buses = mixer.Buses();
        std::array<ma_node *, mix::kOutputs> wanted {};
        wanted[0]          = buses[voice.bus].node->Handle();
        std::size_t output = 1;
        for(const auto &[target, gainDb] : sends)
        {
            if(output >= mix::kOutputs)
            {
                break;
            }
            real.node.SetGain(output, gain * DbToGain(gainDb + sendDb) *
                                          mixer.VoiceSendGate(voice.bus, target));
            wanted[output++] = buses[target].node->Handle();
        }

        for(std::size_t i = 0; i < mix::kOutputs; ++i)
        {
            if(wanted[i] == real.wired[i])
            {
                continue;
            }
            ma_node *node = real.node.Handle();
            if(wanted[i] != nullptr)
            {
                ops.emplace_back([node, i, to = wanted[i]] {
                    ma_node_attach_output_bus(node, static_cast<ma_uint32>(i), to, 0);
                });
            }
            else
            {
                ops.emplace_back([node, i] {
                    ma_node_detach_output_bus(node, static_cast<ma_uint32>(i));
                });
            }
            real.wired[i] = wanted[i];
        }
    }

    void MiniaudioEngine::Impl::refresh(Instance &instance)
    {
        mix::GraphQueue::Ops ops;
        for(const auto &voice : instance.voices)
        {
            compute(instance, *voice, ops);
        }
        if(!ops.empty())
        {
            backend->Queue().Push(std::move(ops));
        }
    }

    void MiniaudioEngine::Impl::refreshAll()
    {
        if(!backend)
        {
            return;
        }
        for(auto &[id, instance] : instances)
        {
            syncPause(instance);
            refresh(instance);
        }
    }

    void MiniaudioEngine::Impl::realize(Instance &instance, Voice &voice)
    {
        const std::uint64_t time   = now();
        const std::uint64_t margin = backend->Margin();
        // A voice that should already be playing joins at the position it would be at.
        const bool returning = voice.played || time > voice.anchor + margin;

        auto real = std::make_shared<RealVoice>();

        mix::ClipSource::Setup setup {
            .samples = voice.samples,
            .path    = voice.path,
            .begin   = voice.begin,
            .length  = voice.length,
            .loop    = looping(instance),
            .pitch   = voice.pitch,
        };
        setup.startFrame = returning ? std::max(voice.startFrame, time + margin) : voice.startFrame;
        setup.catchUp    = returning;
        setup.position   = static_cast<std::uint64_t>(
            returning ? position(instance, voice, setup.startFrame) : voice.cursor);
        if(!real->source.Init(backend->Engine(), std::move(setup)) ||
           !real->node.Init(backend->Engine()))
        {
            return;
        }

        ma_sound_config config    = ma_sound_config_init_2(backend->Engine());
        config.pDataSource        = real->source.Handle();
        config.pInitialAttachment = real->node.Handle();
        if(ma_sound_init_ex(backend->Engine(), &config, &real->sound) != MA_SUCCESS)
        {
            return;
        }
        real->soundReady = true;

        const bool fadingIn = voice.startFrame + voice.fadeIn > time;
        if(returning && !fadingIn)
        {
            real->node.SetFadeIn(time + margin, backend->Frames(kReturnFadeSec));
        }
        else
        {
            real->node.SetFadeIn(voice.startFrame, voice.fadeIn);
        }
        if(voice.stopAt != mix::kNever)
        {
            real->node.Ramp(mix::VoiceNode::Line::Release, voice.stopAt - voice.stopFade,
                            voice.stopFade, 0.0f);
        }

        voice.real     = std::move(real);
        voice.played   = true;
        voice.demoteAt = mix::kNever;
        // Gains first: the node is attached by the ops, so its first block has them.
        mix::GraphQueue::Ops ops;
        compute(instance, voice, ops);
        ma_sound_start(&voice.real->sound);
        backend->Queue().Push(std::move(ops));
    }

    void MiniaudioEngine::Impl::retire(Voice &voice)
    {
        if(!voice.real)
        {
            return;
        }
        backend->Queue().Push({[node = voice.real->node.Handle()] {
            ma_node_detach_all_output_buses(node);
        }});
        backend->Queue().Retire(std::move(voice.real));
        voice.real = nullptr;
    }

    void MiniaudioEngine::Impl::manage()
    {
        struct Candidate
        {
            Instance *instance;
            Voice    *voice;
            int       priority;
            bool      audible;
            float     score;
        };

        std::vector<Candidate> candidates;
        for(auto &[id, instance] : instances)
        {
            for(const auto &owned : instance.voices)
            {
                Voice &voice = *owned;
                // Releasing and paused voices keep what they have. A release still ahead
                // (synced stop) is no reason to leave a new voice unheard.
                const bool releasing =
                    voice.stopAt != mix::kNever &&
                    now() + backend->Margin() >= voice.stopAt - voice.stopFade;
                if(releasing || voice.pausedAt != mix::kNever || finished(instance, voice))
                {
                    continue;
                }
                const bool  holding = voice.real && voice.demoteAt == mix::kNever;
                const float limit   = voice.real ? kInaudibleGain : kAudibleGain;
                // Blend layers stay in step with each other even while silent.
                const bool audible = voice.loudness >= limit || !voice.plan.blends.empty();
                candidates.push_back(
                    {&instance, &voice, instance.event->concurrency.priority, audible,
                     voice.loudness * mixer.ChainGain(voice.bus) * (holding ? kRealBonus : 1.0f)});
            }
        }
        std::ranges::stable_sort(candidates, [](const Candidate &a, const Candidate &b) {
            return std::tie(a.audible, a.priority, a.score) >
                   std::tie(b.audible, b.priority, b.score);
        });

        const std::uint64_t time  = now();
        std::uint32_t       taken = 0;
        for(const Candidate &candidate : candidates)
        {
            Voice &voice = *candidate.voice;
            if(candidate.audible && taken < mixer.Definition().maxVoices)
            {
                ++taken;
                if(!voice.real)
                {
                    realize(*candidate.instance, voice);
                }
                else if(voice.demoteAt != mix::kNever)
                {
                    voice.demoteAt = mix::kNever;
                    voice.real->node.Ramp(mix::VoiceNode::Line::Gate, time,
                                          backend->Frames(kStealFadeSec), 1.0f);
                }
            }
            else if(voice.real && voice.demoteAt == mix::kNever)
            {
                const std::uint64_t fade = backend->Frames(kStealFadeSec);
                voice.demoteAt           = time + backend->Margin() + fade;
                voice.real->node.Ramp(mix::VoiceNode::Line::Gate, time, fade, 0.0f);
                stolen += candidate.audible ? 1 : 0;
            }
        }
    }

} // namespace FRIGGA_NAMESPACE
