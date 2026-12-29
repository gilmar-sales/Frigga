#include <Frigga/Audio/AudioMixerDefinition.hpp>

#include <algorithm>
#include <array>
#include <format>
#include <set>
#include <unordered_map>
#include <utility>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        constexpr float kMinHz = 20.0f;
        constexpr float kMaxHz = 20000.0f;

        constexpr AudioEffectParam kQ{"q", "Resonance", "", 0.1f, 18.0f, 0.707f, true};
        constexpr AudioEffectParam kEqGain{"gainDb", "Gain", "dB", -24.0f, 24.0f, 0.0f};

        constexpr std::array kLowPass{
            AudioEffectParam{"cutoffHz", "Cutoff", "Hz", kMinHz, kMaxHz, 5000.0f, true},
            kQ
        };
        constexpr std::array kHighPass{
            AudioEffectParam{"cutoffHz", "Cutoff", "Hz", kMinHz, kMaxHz, 200.0f, true},
            kQ
        };
        constexpr std::array kBandPass{
            AudioEffectParam{"centerHz", "Center", "Hz", kMinHz, kMaxHz, 1000.0f, true},
            AudioEffectParam{"q",        "Q",      "",   0.1f,   18.0f,  1.0f,    true}
        };
        constexpr std::array kPeakEq{
            AudioEffectParam{"frequencyHz", "Frequency", "Hz", kMinHz, kMaxHz, 1000.0f, true},
            kEqGain, AudioEffectParam{"q",           "Q",         "",   0.1f,   18.0f,  1.0f,    true}
        };
        constexpr std::array kLowShelf{
            AudioEffectParam{"frequencyHz", "Frequency", "Hz", kMinHz, kMaxHz, 200.0f, true},
            kEqGain
        };
        constexpr std::array kHighShelf{
            AudioEffectParam{"frequencyHz", "Frequency", "Hz", kMinHz, kMaxHz, 4000.0f, true},
            kEqGain
        };
        constexpr std::array kCompressor{
            AudioEffectParam{"thresholdDb", "Threshold", "dB", -60.0f, 0.0f, -18.0f},
            AudioEffectParam{"ratio", "Ratio", "", 1.0f, 20.0f, 4.0f, true},
            AudioEffectParam{"attackMs", "Attack", "ms", 0.1f, 200.0f, 10.0f, true},
            AudioEffectParam{"releaseMs", "Release", "ms", 5.0f, 2000.0f, 120.0f, true},
            AudioEffectParam{"kneeDb", "Knee", "dB", 0.0f, 24.0f, 6.0f},
            AudioEffectParam{"makeupDb", "Makeup", "dB", 0.0f, 24.0f, 0.0f}
        };
        constexpr std::array kLimiter{
            AudioEffectParam{"ceilingDb", "Ceiling", "dB", -24.0f, 0.0f, -1.0f},
            AudioEffectParam{"releaseMs", "Release", "ms", 5.0f, 1000.0f, 80.0f, true}
        };
        constexpr std::array kDelay{
            AudioEffectParam{"timeMs", "Time", "ms", 1.0f, 2000.0f, 350.0f, true},
            // Below 1 so the echoes always die away.
            AudioEffectParam{"feedback", "Feedback", "", 0.0f, 0.95f, 0.35f},
            AudioEffectParam{"dampingHz", "Damping", "Hz", 200.0f, kMaxHz, 6000.0f, true}
        };
        constexpr std::array kReverb{
            AudioEffectParam{"roomSize",   "Room size", "",   0.0f, 1.0f,   0.5f },
            AudioEffectParam{"damping",    "Damping",   "",   0.0f, 1.0f,   0.5f },
            AudioEffectParam{"width",      "Width",     "",   0.0f, 1.0f,   1.0f },
            AudioEffectParam{"preDelayMs", "Pre-delay", "ms", 0.0f, 200.0f, 20.0f}
        };
        constexpr std::array kDistortion{
            AudioEffectParam{"drive", "Drive", "", 0.0f, 1.0f, 0.3f},
            AudioEffectParam{"toneHz", "Tone", "Hz", 200.0f, kMaxHz, 8000.0f, true}
        };

        static_assert(kCompressor.size() <= kMaxAudioEffectParams);

        /// True when following parents and sends from @p bus returns to a bus on the way there.
        bool FindCycle(const std::unordered_map<std::string_view, const AudioBusDef *> &buses,
                       std::unordered_map<std::string_view, bool> &done, std::string_view bus)
        {
            const auto found = buses.find(bus);
            if(found == buses.end())
            {
                return false;
            }
            const auto [state, first] = done.try_emplace(bus, false);
            if(!first)
            {
                // Seen but not finished means it is still on the stack.
                return !state->second;
            }
            const AudioBusDef &def = *found->second;
            if(!def.parent.empty() && FindCycle(buses, done, def.parent))
            {
                return true;
            }
            for(const AudioSendDef &send: def.sends)
            {
                if(FindCycle(buses, done, send.bus))
                {
                    return true;
                }
            }
            done[bus] = true;
            return false;
        }
    } // namespace

    std::span<const AudioEffectParam> AudioEffectParams(AudioEffectKind kind)
    {
        switch(kind)
        {
        case AudioEffectKind::LowPass:
            return kLowPass;
        case AudioEffectKind::HighPass:
            return kHighPass;
        case AudioEffectKind::BandPass:
            return kBandPass;
        case AudioEffectKind::PeakEq:
            return kPeakEq;
        case AudioEffectKind::LowShelf:
            return kLowShelf;
        case AudioEffectKind::HighShelf:
            return kHighShelf;
        case AudioEffectKind::Compressor:
            return kCompressor;
        case AudioEffectKind::Limiter:
            return kLimiter;
        case AudioEffectKind::Delay:
            return kDelay;
        case AudioEffectKind::Reverb:
            return kReverb;
        case AudioEffectKind::Distortion:
            return kDistortion;
        }
        return {};
    }

    std::string_view ToString(AudioEffectKind kind)
    {
        switch(kind)
        {
        case AudioEffectKind::LowPass:
            return "lowPass";
        case AudioEffectKind::HighPass:
            return "highPass";
        case AudioEffectKind::BandPass:
            return "bandPass";
        case AudioEffectKind::PeakEq:
            return "peakEq";
        case AudioEffectKind::LowShelf:
            return "lowShelf";
        case AudioEffectKind::HighShelf:
            return "highShelf";
        case AudioEffectKind::Compressor:
            return "compressor";
        case AudioEffectKind::Limiter:
            return "limiter";
        case AudioEffectKind::Delay:
            return "delay";
        case AudioEffectKind::Reverb:
            return "reverb";
        case AudioEffectKind::Distortion:
            return "distortion";
        }
        return {};
    }

    AudioMixerDefinition DefaultAudioMixer()
    {
        AudioMixerDefinition mixer;
        mixer.buses.push_back({.path = std::string(kMasterBusPath), .parent = {}});
        for(const char *path: {"bus:/SFX", "bus:/Music", "bus:/UI", "bus:/Voice", "bus:/Ambience"})
        {
            mixer.buses.push_back({.path = path});
        }
        AudioBusDef reverb{.path = "bus:/Reverb"};
        reverb.effects.push_back({.kind = AudioEffectKind::Reverb, .id = "reverb"});
        mixer.buses.push_back(std::move(reverb));
        return mixer;
    }

    std::vector<std::string> ValidateAudioMixer(const AudioMixerDefinition &mixer)
    {
        std::vector<std::string> problems;
        std::unordered_map<std::string_view, const AudioBusDef *> buses;
        for(const AudioBusDef &bus: mixer.buses)
        {
            if(bus.path.empty())
            {
                problems.emplace_back("a bus has no path");
            }
            else if(!buses.emplace(bus.path, &bus).second)
            {
                problems.push_back(std::format("bus '{}' is defined twice", bus.path));
            }
        }
        if(!buses.contains(kMasterBusPath))
        {
            problems.push_back(std::format("the mixer has no '{}'", kMasterBusPath));
        }

        for(const AudioBusDef &bus: mixer.buses)
        {
            if(bus.path == kMasterBusPath)
            {
                if(!bus.parent.empty())
                {
                    problems.emplace_back("the master bus cannot have a parent");
                }
            }
            else if(!buses.contains(bus.parent))
            {
                problems.push_back(
                    std::format("bus '{}' has an unknown parent '{}'", bus.path, bus.parent));
            }

            if(bus.sends.size() > kMaxAudioSends)
            {
                problems.push_back(
                    std::format("bus '{}' has more than {} sends", bus.path, kMaxAudioSends));
            }
            for(const AudioSendDef &send: bus.sends)
            {
                if(!buses.contains(send.bus))
                {
                    problems.push_back(
                        std::format("bus '{}' sends to unknown bus '{}'", bus.path, send.bus));
                }
            }
            // Ducks only read levels, so they add no edge to the graph.
            for(const AudioDuckDef &duck: bus.ducks)
            {
                if(duck.trigger == bus.path)
                {
                    problems.push_back(std::format("bus '{}' ducks itself", bus.path));
                }
                else if(!buses.contains(duck.trigger))
                {
                    problems.push_back(std::format("bus '{}' is ducked by unknown bus '{}'",
                                                   bus.path, duck.trigger));
                }
            }
            std::set<std::string_view> ids;
            for(const AudioEffectDef &effect: bus.effects)
            {
                if(!ids.insert(effect.id).second)
                {
                    problems.push_back(
                        std::format("bus '{}' repeats the effect id '{}'", bus.path, effect.id));
                }
            }
        }

        std::unordered_map<std::string_view, bool> done;
        for(const AudioBusDef &bus: mixer.buses)
        {
            if(FindCycle(buses, done, bus.path))
            {
                problems.push_back(
                    std::format("parents and sends form a cycle through bus '{}'", bus.path));
                break;
            }
        }
        return problems;
    }

} // namespace FRIGGA_NAMESPACE
