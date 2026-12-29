#include <Frigga/Audio/AudioMixerDefinition.hpp>
#include <Frigga/Serialization/FormatVersions.hpp>

#include "AudioJson.hpp"

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        using AudioJson::ForEachObject;
        using AudioJson::Read;
        using AudioJson::Writer;

        constexpr std::string_view kWhat = "audio mixer";

        std::array<std::string_view, 11> EffectKindNames()
        {
            std::array<std::string_view, 11> names{};
            for(std::size_t i = 0; i < names.size(); ++i)
            {
                names[i] = ToString(static_cast<AudioEffectKind>(i));
            }
            return names;
        }

        /// The master is the only bus that has no parent unless told otherwise.
        std::string_view DefaultParent(const AudioBusDef &bus)
        {
            return bus.path == kMasterBusPath ? std::string_view{} : kMasterBusPath;
        }

        template<class Map>
        void ReadFloatMap(const simdjson::dom::object &object, std::string_view key, Map &out)
        {
            simdjson::dom::object map;
            if(object[key].get_object().get(map) != simdjson::SUCCESS)
            {
                return;
            }
            for(const auto field: map)
            {
                float value = 0.0f;
                Read(field.value, value);
                out.insert_or_assign(std::string(field.key), value);
            }
        }

        template<class Map>
        void WriteFloatMap(Writer &out, std::string_view key, const Map &map)
        {
            if(map.empty())
            {
                return;
            }
            out.Key(key);
            out.Open('{');
            for(const auto &[name, value]: map)
            {
                out.Field(name, value);
            }
            out.Close('}');
        }

        bool ReadBus(const simdjson::dom::object &object, AudioBusDef &bus, std::string *error)
        {
            Read(object, "path", bus.path);
            bus.parent = DefaultParent(bus);
            Read(object, "parent", bus.parent);
            Read(object, "volumeDb", bus.volumeDb);
            Read(object, "muted", bus.muted);

            const auto names   = EffectKindNames();
            const bool effects = ForEachObject(object, "effects", [&](const auto &item) {
                AudioEffectDef effect;
                Read(item, "id", effect.id);
                if(!AudioJson::ReadEnum(item, "kind", names, effect.kind,
                                        std::format("bus '{}' effect '{}'", bus.path, effect.id),
                                        error))
                {
                    return false;
                }
                Read(item, "bypass", effect.bypass);
                Read(item, "wet", effect.wet);
                ReadFloatMap(item, "params", effect.params);
                bus.effects.push_back(std::move(effect));
                return true;
            });
            ForEachObject(object, "sends", [&](const auto &item) {
                AudioSendDef send;
                Read(item, "bus", send.bus);
                Read(item, "gainDb", send.gainDb);
                bus.sends.push_back(std::move(send));
                return true;
            });
            ForEachObject(object, "ducks", [&](const auto &item) {
                AudioDuckDef duck;
                Read(item, "trigger", duck.trigger);
                Read(item, "thresholdDb", duck.thresholdDb);
                Read(item, "amountDb", duck.amountDb);
                Read(item, "attackMs", duck.attackMs);
                Read(item, "releaseMs", duck.releaseMs);
                bus.ducks.push_back(std::move(duck));
                return true;
            });
            return effects;
        }

        void WriteBus(Writer &out, const AudioBusDef &bus)
        {
            const AudioBusDef defaults;
            out.Open('{');
            out.Field("path", bus.path);
            out.Field("parent", bus.parent, std::string(DefaultParent(bus)));
            out.Field("volumeDb", bus.volumeDb, defaults.volumeDb);
            out.Field("muted", bus.muted, defaults.muted);
            if(!bus.effects.empty())
            {
                out.Key("effects");
                out.Open('[');
                for(const AudioEffectDef &effect: bus.effects)
                {
                    const AudioEffectDef fallback;
                    out.Open('{');
                    out.Field("kind", ToString(effect.kind));
                    out.Field("id", effect.id);
                    out.Field("bypass", effect.bypass, fallback.bypass);
                    out.Field("wet", effect.wet, fallback.wet);
                    WriteFloatMap(out, "params", effect.params);
                    out.Close('}');
                }
                out.Close(']');
            }
            if(!bus.sends.empty())
            {
                out.Key("sends");
                out.Open('[');
                for(const AudioSendDef &send: bus.sends)
                {
                    out.Open('{');
                    out.Field("bus", send.bus);
                    out.Field("gainDb", send.gainDb, AudioSendDef{}.gainDb);
                    out.Close('}');
                }
                out.Close(']');
            }
            if(!bus.ducks.empty())
            {
                out.Key("ducks");
                out.Open('[');
                for(const AudioDuckDef &duck: bus.ducks)
                {
                    const AudioDuckDef fallback;
                    out.Open('{');
                    out.Field("trigger", duck.trigger);
                    out.Field("thresholdDb", duck.thresholdDb, fallback.thresholdDb);
                    out.Field("amountDb", duck.amountDb, fallback.amountDb);
                    out.Field("attackMs", duck.attackMs, fallback.attackMs);
                    out.Field("releaseMs", duck.releaseMs, fallback.releaseMs);
                    out.Close('}');
                }
                out.Close(']');
            }
            out.Close('}');
        }
    } // namespace

    bool ParseAudioMixer(std::string_view json, AudioMixerDefinition &out, std::string *error)
    {
        out = {};

        simdjson::dom::parser parser;
        simdjson::dom::object root;
        if(!AudioJson::ParseDocument(parser, json, FormatVersion::AudioMixer, kWhat, root, error))
        {
            return false;
        }

        AudioMixerDefinition mixer;
        Read(root, "maxVoices", mixer.maxVoices);
        if(!ForEachObject(root, "buses", [&](const auto &item) {
               AudioBusDef bus;
               if(!ReadBus(item, bus, error))
               {
                   return false;
               }
               mixer.buses.push_back(std::move(bus));
               return true;
           }))
        {
            return false;
        }
        ForEachObject(root, "snapshots", [&](const auto &item) {
            AudioSnapshotDef snapshot;
            Read(item, "name", snapshot.name);
            Read(item, "fadeSec", snapshot.fadeSec);
            ReadFloatMap(item, "busVolumeDb", snapshot.busVolumeDb);
            ReadFloatMap(item, "effectParams", snapshot.effectParams);
            mixer.snapshots.push_back(std::move(snapshot));
            return true;
        });
        ForEachObject(root, "parameters", [&](const auto &item) {
            AudioParameterDef parameter;
            Read(item, "name", parameter.name);
            Read(item, "min", parameter.min);
            Read(item, "max", parameter.max);
            Read(item, "defaultValue", parameter.defaultValue);
            Read(item, "smoothingSec", parameter.smoothingSec);
            mixer.parameters.push_back(std::move(parameter));
            return true;
        });
        out = std::move(mixer);
        return true;
    }

    std::string SerializeAudioMixer(const AudioMixerDefinition &mixer)
    {
        Writer out;
        out.Open('{');
        out.Field("version", FormatVersion::AudioMixer);
        out.Field("maxVoices", mixer.maxVoices, AudioMixerDefinition{}.maxVoices);
        out.Key("buses");
        out.Open('[');
        for(const AudioBusDef &bus: mixer.buses)
        {
            WriteBus(out, bus);
        }
        out.Close(']');
        if(!mixer.snapshots.empty())
        {
            out.Key("snapshots");
            out.Open('[');
            for(const AudioSnapshotDef &snapshot: mixer.snapshots)
            {
                out.Open('{');
                out.Field("name", snapshot.name);
                out.Field("fadeSec", snapshot.fadeSec, AudioSnapshotDef{}.fadeSec);
                WriteFloatMap(out, "busVolumeDb", snapshot.busVolumeDb);
                WriteFloatMap(out, "effectParams", snapshot.effectParams);
                out.Close('}');
            }
            out.Close(']');
        }
        if(!mixer.parameters.empty())
        {
            out.Key("parameters");
            out.Open('[');
            for(const AudioParameterDef &parameter: mixer.parameters)
            {
                const AudioParameterDef fallback;
                out.Open('{');
                out.Field("name", parameter.name);
                out.Field("min", parameter.min, fallback.min);
                out.Field("max", parameter.max, fallback.max);
                out.Field("defaultValue", parameter.defaultValue, fallback.defaultValue);
                out.Field("smoothingSec", parameter.smoothingSec, fallback.smoothingSec);
                out.Close('}');
            }
            out.Close(']');
        }
        out.Close('}');
        return out.Text();
    }

    bool LoadAudioMixerFile(const std::filesystem::path &absolutePath, AudioMixerDefinition &out,
                            std::string *error)
    {
        std::string text;
        return AudioJson::ReadFile(absolutePath, kWhat, text, error) &&
               ParseAudioMixer(text, out, error);
    }

    bool SaveAudioMixerFile(const std::filesystem::path &absolutePath,
                            const AudioMixerDefinition &mixer, std::string *error)
    {
        return AudioJson::WriteFile(absolutePath, kWhat, SerializeAudioMixer(mixer), error);
    }

} // namespace FRIGGA_NAMESPACE
