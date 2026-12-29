#include <Frigga/Audio/AudioBankIO.hpp>
#include <Frigga/Serialization/FormatVersions.hpp>

#include "AudioJson.hpp"

#include <vector>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        using AudioJson::Fail;
        using AudioJson::ForEachObject;
        using AudioJson::Read;
        using AudioJson::ReadEnum;
        using AudioJson::Writer;

        constexpr std::string_view kWhat = "audio bank";
        /// Levels of the event tree, the root included.
        constexpr int kMaxNodeDepth = 16;

        // Each table is indexed by the enum value.
        constexpr std::array<std::string_view, 7> kNodeKinds{
            "clip", "random", "shuffle", "sequence", "layers", "blend", "switch"};
        constexpr std::array<std::string_view, 5> kModTargets{"volumeDb", "pitchSemitones",
                                                              "lowPassHz", "highPassHz", "sendDb"};
        constexpr std::array<std::string_view, 4> kRolloffs{"inverse", "linear", "exponential",
                                                            "custom"};
        constexpr std::array<std::string_view, 4> kStealRules{"stopOldest", "stopQuietest",
                                                              "stopFarthest", "rejectNew"};
        constexpr std::array<std::string_view, 3> kRetriggerModes{"off", "pulse", "offset"};

        template<class Enum, std::size_t N>
        void WriteEnum(Writer &out, std::string_view key,
                       const std::array<std::string_view, N> &names, Enum value, Enum fallback)
        {
            if(value != fallback)
            {
                out.Field(key, names[static_cast<std::size_t>(value)]);
            }
        }

        /// Two numbers as `[a, b]`: ranges and curve points.
        void ReadPair(const simdjson::dom::element &value, float &first, float &second)
        {
            simdjson::dom::array array;
            if(value.get_array().get(array) != simdjson::SUCCESS || array.size() != 2)
            {
                return;
            }
            Read(array.at(0).value_unsafe(), first);
            Read(array.at(1).value_unsafe(), second);
        }

        void WritePair(Writer &out, float first, float second)
        {
            out.Open('[');
            out.Value(first);
            out.Value(second);
            out.Close(']');
        }

        void ReadRange(const simdjson::dom::object &object, std::string_view key, AudioRange &out)
        {
            simdjson::dom::element value;
            if(object[key].get(value) == simdjson::SUCCESS)
            {
                ReadPair(value, out.min, out.max);
            }
        }

        void WriteRange(Writer &out, std::string_view key, const AudioRange &range,
                        const AudioRange &fallback = {})
        {
            if(range != fallback)
            {
                out.Key(key);
                WritePair(out, range.min, range.max);
            }
        }

        void ReadCurve(const simdjson::dom::object &object, std::string_view key,
                       std::vector<AudioCurvePoint> &out)
        {
            simdjson::dom::array points;
            if(object[key].get_array().get(points) != simdjson::SUCCESS)
            {
                return;
            }
            for(const auto element: points)
            {
                AudioCurvePoint point;
                ReadPair(element, point.x, point.y);
                out.push_back(point);
            }
        }

        void WriteCurve(Writer &out, std::string_view key,
                        const std::vector<AudioCurvePoint> &curve)
        {
            if(curve.empty())
            {
                return;
            }
            out.Key(key);
            out.Open('[');
            for(const AudioCurvePoint &point: curve)
            {
                WritePair(out, point.x, point.y);
            }
            out.Close(']');
        }

        bool ReadNode(const simdjson::dom::object &object, AudioNodeDef &node, int depth,
                      const std::string &where, std::string *error)
        {
            if(depth > kMaxNodeDepth)
            {
                return Fail(error, std::format("{}: the tree is deeper than {} levels", where,
                                               kMaxNodeDepth));
            }
            if(!ReadEnum(object, "kind", kNodeKinds, node.kind, where, error))
            {
                return false;
            }
            Read(object, "name", node.name);
            Read(object, "clip", node.clip);
            Read(object, "startSec", node.startSec);
            Read(object, "endSec", node.endSec);
            ReadRange(object, "volumeDb", node.volumeDb);
            ReadRange(object, "pitchSemitones", node.pitchSemitones);
            ReadRange(object, "delaySec", node.delaySec);
            Read(object, "avoidRepeat", node.avoidRepeat);
            Read(object, "parameter", node.parameter);
            Read(object, "weight", node.weight);
            Read(object, "blendMin", node.blendMin);
            Read(object, "blendFadeIn", node.blendFadeIn);
            Read(object, "blendFadeOut", node.blendFadeOut);
            Read(object, "blendMax", node.blendMax);
            Read(object, "switchValue", node.switchValue);
            return ForEachObject(object, "children", [&](const auto &item) {
                return ReadNode(item, node.children.emplace_back(), depth + 1, where, error);
            });
        }

        void WriteNode(Writer &out, const AudioNodeDef &node)
        {
            const AudioNodeDef defaults;
            out.Open('{');
            WriteEnum(out, "kind", kNodeKinds, node.kind, defaults.kind);
            out.Field("name", node.name, defaults.name);
            out.Field("clip", node.clip, defaults.clip);
            out.Field("startSec", node.startSec, defaults.startSec);
            out.Field("endSec", node.endSec, defaults.endSec);
            WriteRange(out, "volumeDb", node.volumeDb);
            WriteRange(out, "pitchSemitones", node.pitchSemitones);
            WriteRange(out, "delaySec", node.delaySec);
            out.Field("avoidRepeat", node.avoidRepeat, defaults.avoidRepeat);
            out.Field("parameter", node.parameter, defaults.parameter);
            out.Field("weight", node.weight, defaults.weight);
            out.Field("blendMin", node.blendMin, defaults.blendMin);
            out.Field("blendFadeIn", node.blendFadeIn, defaults.blendFadeIn);
            out.Field("blendFadeOut", node.blendFadeOut, defaults.blendFadeOut);
            out.Field("blendMax", node.blendMax, defaults.blendMax);
            out.Field("switchValue", node.switchValue, defaults.switchValue);
            if(!node.children.empty())
            {
                out.Key("children");
                out.Open('[');
                for(const AudioNodeDef &child: node.children)
                {
                    WriteNode(out, child);
                }
                out.Close(']');
            }
            out.Close('}');
        }

        bool ReadAttenuation(const simdjson::dom::object &object, AudioAttenuationDef &out,
                             const std::string &where, std::string *error)
        {
            Read(object, "overrideSource", out.overrideSource);
            Read(object, "minDistance", out.minDistance);
            Read(object, "maxDistance", out.maxDistance);
            Read(object, "rolloffFactor", out.rolloffFactor);
            Read(object, "dopplerFactor", out.dopplerFactor);
            Read(object, "airAbsorption", out.airAbsorption);
            Read(object, "occlusion", out.occlusion);
            Read(object, "coneInnerDegrees", out.coneInnerDegrees);
            Read(object, "coneOuterDegrees", out.coneOuterDegrees);
            Read(object, "coneOuterGain", out.coneOuterGain);
            ReadCurve(object, "customCurve", out.customCurve);
            return ReadEnum(object, "rolloff", kRolloffs, out.rolloff, where, error);
        }

        void WriteAttenuation(Writer &out, const AudioAttenuationDef &def)
        {
            const AudioAttenuationDef defaults;
            if(def == defaults)
            {
                return;
            }
            out.Key("attenuation");
            out.Open('{');
            out.Field("overrideSource", def.overrideSource, defaults.overrideSource);
            WriteEnum(out, "rolloff", kRolloffs, def.rolloff, defaults.rolloff);
            out.Field("minDistance", def.minDistance, defaults.minDistance);
            out.Field("maxDistance", def.maxDistance, defaults.maxDistance);
            out.Field("rolloffFactor", def.rolloffFactor, defaults.rolloffFactor);
            out.Field("dopplerFactor", def.dopplerFactor, defaults.dopplerFactor);
            out.Field("airAbsorption", def.airAbsorption, defaults.airAbsorption);
            out.Field("occlusion", def.occlusion, defaults.occlusion);
            out.Field("coneInnerDegrees", def.coneInnerDegrees, defaults.coneInnerDegrees);
            out.Field("coneOuterDegrees", def.coneOuterDegrees, defaults.coneOuterDegrees);
            out.Field("coneOuterGain", def.coneOuterGain, defaults.coneOuterGain);
            WriteCurve(out, "customCurve", def.customCurve);
            out.Close('}');
        }

        bool ReadEvent(const simdjson::dom::object &object, AudioBankEventDef &event,
                       std::string *error)
        {
            Read(object, "path", event.path);
            const std::string where = std::format("audio event '{}'", event.path);
            Read(object, "volume", event.volume);
            Read(object, "pitch", event.pitch);
            Read(object, "loop", event.loop);
            Read(object, "stream", event.stream);
            Read(object, "bus", event.bus);
            Read(object, "fadeInSec", event.fadeInSec);
            Read(object, "fadeOutSec", event.fadeOutSec);
            Read(object, "bpm", event.bpm);
            Read(object, "beatsPerBar", event.beatsPerBar);

            simdjson::dom::object nested;
            if(object["root"].get_object().get(nested) == simdjson::SUCCESS)
            {
                if(!ReadNode(nested, event.root, 1, where, error))
                {
                    return false;
                }
            }
            else
            {
                // Version 1: the event is its one clip.
                Read(object, "clip", event.root.clip);
            }

            ForEachObject(object, "sends", [&](const auto &item) {
                AudioSendDef send;
                Read(item, "bus", send.bus);
                Read(item, "gainDb", send.gainDb);
                event.sends.push_back(std::move(send));
                return true;
            });
            if(!ForEachObject(object, "modulations", [&](const auto &item) {
                   AudioModulationDef modulation;
                   Read(item, "parameter", modulation.parameter);
                   ReadCurve(item, "curve", modulation.curve);
                   if(!ReadEnum(item, "target", kModTargets, modulation.target, where, error))
                   {
                       return false;
                   }
                   event.modulations.push_back(std::move(modulation));
                   return true;
               }))
            {
                return false;
            }
            if(object["attenuation"].get_object().get(nested) == simdjson::SUCCESS &&
               !ReadAttenuation(nested, event.attenuation, where, error))
            {
                return false;
            }
            if(object["concurrency"].get_object().get(nested) == simdjson::SUCCESS)
            {
                auto &concurrency = event.concurrency;
                Read(nested, "maxInstances", concurrency.maxInstances);
                Read(nested, "cooldownSec", concurrency.cooldownSec);
                Read(nested, "priority", concurrency.priority);
                if(!ReadEnum(nested, "rule", kStealRules, concurrency.rule, where, error))
                {
                    return false;
                }
            }
            if(object["retrigger"].get_object().get(nested) == simdjson::SUCCESS)
            {
                auto &retrigger = event.retrigger;
                ReadRange(nested, "intervalSec", retrigger.intervalSec);
                Read(nested, "count", retrigger.count);
                Read(nested, "scatterRadius", retrigger.scatterRadius);
                if(!ReadEnum(nested, "mode", kRetriggerModes, retrigger.mode, where, error))
                {
                    return false;
                }
            }
            return true;
        }

        void WriteEvent(Writer &out, const AudioBankEventDef &event)
        {
            const AudioBankEventDef defaults;
            out.Open('{');
            out.Field("path", event.path);
            out.Field("volume", event.volume, defaults.volume);
            out.Field("pitch", event.pitch, defaults.pitch);
            out.Field("loop", event.loop, defaults.loop);
            out.Field("stream", event.stream, defaults.stream);
            out.Field("bus", event.bus, defaults.bus);
            if(event.root != defaults.root)
            {
                out.Key("root");
                WriteNode(out, event.root);
            }
            out.Field("fadeInSec", event.fadeInSec, defaults.fadeInSec);
            out.Field("fadeOutSec", event.fadeOutSec, defaults.fadeOutSec);
            if(!event.sends.empty())
            {
                out.Key("sends");
                out.Open('[');
                for(const AudioSendDef &send: event.sends)
                {
                    out.Open('{');
                    out.Field("bus", send.bus);
                    out.Field("gainDb", send.gainDb, AudioSendDef{}.gainDb);
                    out.Close('}');
                }
                out.Close(']');
            }
            if(!event.modulations.empty())
            {
                out.Key("modulations");
                out.Open('[');
                for(const AudioModulationDef &modulation: event.modulations)
                {
                    out.Open('{');
                    out.Field("parameter", modulation.parameter);
                    WriteEnum(out, "target", kModTargets, modulation.target,
                              AudioModulationDef{}.target);
                    WriteCurve(out, "curve", modulation.curve);
                    out.Close('}');
                }
                out.Close(']');
            }
            WriteAttenuation(out, event.attenuation);
            if(const AudioConcurrencyDef fallback; event.concurrency != fallback)
            {
                const auto &concurrency = event.concurrency;
                out.Key("concurrency");
                out.Open('{');
                out.Field("maxInstances", concurrency.maxInstances, fallback.maxInstances);
                WriteEnum(out, "rule", kStealRules, concurrency.rule, fallback.rule);
                out.Field("cooldownSec", concurrency.cooldownSec, fallback.cooldownSec);
                out.Field("priority", concurrency.priority, fallback.priority);
                out.Close('}');
            }
            if(const AudioRetriggerDef fallback; event.retrigger != fallback)
            {
                const auto &retrigger = event.retrigger;
                out.Key("retrigger");
                out.Open('{');
                WriteEnum(out, "mode", kRetriggerModes, retrigger.mode, fallback.mode);
                WriteRange(out, "intervalSec", retrigger.intervalSec, fallback.intervalSec);
                out.Field("count", retrigger.count, fallback.count);
                out.Field("scatterRadius", retrigger.scatterRadius, fallback.scatterRadius);
                out.Close('}');
            }
            out.Field("bpm", event.bpm, defaults.bpm);
            out.Field("beatsPerBar", event.beatsPerBar, defaults.beatsPerBar);
            out.Close('}');
        }
    } // namespace

    bool ParseAudioBankDefinition(std::string_view json, AudioBankDefinition &out,
                                  std::string *error)
    {
        out.events.clear();

        simdjson::dom::parser parser;
        simdjson::dom::object root;
        if(!AudioJson::ParseDocument(parser, json, FormatVersion::AudioBank, kWhat, root, error))
        {
            return false;
        }
        if(root["events"].error() != simdjson::NO_SUCH_FIELD && !root["events"].is_array())
        {
            return Fail(error, "audio bank 'events' must be an array");
        }

        std::vector<AudioBankEventDef> events;
        if(!ForEachObject(root, "events", [&](const auto &item) {
               return ReadEvent(item, events.emplace_back(), error);
           }))
        {
            return false;
        }
        out.events = std::move(events);
        return true;
    }

    std::string SerializeAudioBankDefinition(const AudioBankDefinition &bank)
    {
        Writer out;
        out.Open('{');
        out.Field("version", FormatVersion::AudioBank);
        out.Key("events");
        out.Open('[');
        for(const AudioBankEventDef &event: bank.events)
        {
            WriteEvent(out, event);
        }
        out.Close(']');
        out.Close('}');
        return out.Text();
    }

    bool LoadAudioBankFile(const std::filesystem::path &absolutePath, AudioBankDefinition &out,
                           std::string *error)
    {
        std::string text;
        return AudioJson::ReadFile(absolutePath, kWhat, text, error) &&
               ParseAudioBankDefinition(text, out, error);
    }

    bool SaveAudioBankFile(const std::filesystem::path &absolutePath,
                           const AudioBankDefinition &bank, std::string *error)
    {
        return AudioJson::WriteFile(absolutePath, kWhat, SerializeAudioBankDefinition(bank), error);
    }

} // namespace FRIGGA_NAMESPACE
