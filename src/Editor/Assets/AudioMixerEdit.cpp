#include "AudioMixerEdit.hpp"

#include "Frigga/Audio/AudioMath.hpp"
#include "Frigga/Audio/Dsp/AudioEffect.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <format>
#include <numbers>
#include <tuple>
#include <utility>

namespace editorassets
{
    namespace
    {
        constexpr std::string_view kBusPrefix = "bus:/";
        constexpr std::string_view kWet       = "wet";

        void appendChildren(const fg::AudioMixerDefinition &mixer, std::string_view parent,
                            int depth, std::vector<bool> &seen, std::vector<MixerStrip> &out)
        {
            for(std::size_t i = 0; i < mixer.buses.size(); ++i)
            {
                if(!seen[i] && mixer.buses[i].parent == parent)
                {
                    seen[i] = true;
                    out.push_back({i, depth});
                    appendChildren(mixer, mixer.buses[i].path, depth + 1, seen, out);
                }
            }
        }

        bool reaches(const fg::AudioMixerDefinition &mixer, std::string_view from,
                     std::string_view to, std::vector<std::string_view> &visited)
        {
            if(from == to)
            {
                return true;
            }
            const fg::AudioBusDef *bus = FindBus(mixer, from);
            if(bus == nullptr || std::ranges::find(visited, from) != visited.end())
            {
                return false;
            }
            visited.push_back(from);
            return (!bus->parent.empty() && reaches(mixer, bus->parent, to, visited)) ||
                   std::ranges::any_of(bus->sends, [&](const fg::AudioSendDef &send) {
                       return reaches(mixer, send.bus, to, visited);
                   });
        }

        /// "bus|effect|param" split at its first separator.
        std::string_view keyBus(std::string_view key)
        {
            return key.substr(0, key.find('|'));
        }

        std::vector<std::string> snapshotNames(const fg::AudioMixerDefinition &mixer)
        {
            std::vector<std::string> names;
            for(const auto &snapshot: mixer.snapshots)
            {
                names.push_back(snapshot.name);
            }
            return names;
        }

        /// Every value an effect can be automated on.
        std::vector<std::string_view> effectKeys(const fg::AudioEffectDef &effect)
        {
            std::vector<std::string_view> keys {kWet};
            for(const auto &param: fg::AudioEffectParams(effect.kind))
            {
                keys.push_back(param.key);
            }
            return keys;
        }

        const fg::AudioEffectDef *findEffect(const fg::AudioBusDef &bus, std::string_view id)
        {
            const auto it = std::ranges::find(bus.effects, id, &fg::AudioEffectDef::id);
            return it == bus.effects.end() ? nullptr : &*it;
        }

        std::string lower(std::string_view text)
        {
            std::string out(text);
            for(char &c: out)
            {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            return out;
        }

        // Fader travel: (dB, position), linear in between.
        constexpr std::array<std::pair<float, float>, 7> kFaderScale {{{fg::kSilenceDb, 0.0f},
                                                                       {-60.0f, 0.06f},
                                                                       {-40.0f, 0.17f},
                                                                       {-20.0f, 0.40f},
                                                                       {-10.0f, 0.57f},
                                                                       {0.0f, 0.78f},
                                                                       {kFaderMaxDb, 1.0f}}};
    } // namespace

    std::vector<MixerStrip> MixerStripOrder(const fg::AudioMixerDefinition &mixer)
    {
        std::vector<MixerStrip> out;
        std::vector<bool> seen(mixer.buses.size(), false);
        for(std::size_t i = 0; i < mixer.buses.size(); ++i)
        {
            seen[i] = mixer.buses[i].path == fg::kMasterBusPath;
        }
        appendChildren(mixer, fg::kMasterBusPath, 1, seen, out);
        for(std::size_t i = 0; i < mixer.buses.size(); ++i)
        {
            if(!seen[i])
            {
                out.push_back({i, 0});
            }
        }
        return out;
    }

    fg::AudioBusDef *FindBus(fg::AudioMixerDefinition &mixer, std::string_view path)
    {
        const auto it = std::ranges::find(mixer.buses, path, &fg::AudioBusDef::path);
        return it == mixer.buses.end() ? nullptr : &*it;
    }

    const fg::AudioBusDef *FindBus(const fg::AudioMixerDefinition &mixer, std::string_view path)
    {
        const auto it = std::ranges::find(mixer.buses, path, &fg::AudioBusDef::path);
        return it == mixer.buses.end() ? nullptr : &*it;
    }

    bool CanRouteBus(const fg::AudioMixerDefinition &mixer, std::string_view bus,
                     std::string_view target)
    {
        std::vector<std::string_view> visited;
        return FindBus(mixer, target) != nullptr && !reaches(mixer, target, bus, visited);
    }

    std::string AddBus(fg::AudioMixerDefinition &mixer, std::string_view parent)
    {
        std::string path = "bus:/Bus";
        for(int i = 2; FindBus(mixer, path) != nullptr; ++i)
        {
            path = std::format("bus:/Bus {}", i);
        }
        mixer.buses.push_back({.path = path, .parent = std::string(parent)});
        return path;
    }

    bool RenameBus(fg::AudioMixerDefinition &mixer, std::string_view from, std::string_view to)
    {
        // The views may point into the strings being renamed.
        const std::string source(from);
        const std::string target(to);
        if(source == fg::kMasterBusPath || !target.starts_with(kBusPrefix) ||
           target.size() == kBusPrefix.size() || target.find('|') != std::string::npos ||
           FindBus(mixer, source) == nullptr || FindBus(mixer, target) != nullptr)
        {
            return false;
        }

        const auto rename = [&](std::string &path) {
            if(path == source)
            {
                path = target;
            }
        };
        for(auto &bus: mixer.buses)
        {
            rename(bus.path);
            rename(bus.parent);
            for(auto &send: bus.sends)
            {
                rename(send.bus);
            }
            for(auto &duck: bus.ducks)
            {
                rename(duck.trigger);
            }
        }
        for(auto &snapshot: mixer.snapshots)
        {
            if(const auto node = snapshot.busVolumeDb.find(source);
               node != snapshot.busVolumeDb.end())
            {
                const float value = node->second;
                snapshot.busVolumeDb.erase(node);
                snapshot.busVolumeDb.insert_or_assign(target, value);
            }
            decltype(snapshot.effectParams) params;
            for(const auto &[key, value]: snapshot.effectParams)
            {
                params.insert_or_assign(
                    keyBus(key) == source ? target + key.substr(source.size()) : key, value);
            }
            snapshot.effectParams = std::move(params);
        }
        return true;
    }

    std::vector<std::string> DescribeBusDeletion(const fg::AudioMixerDefinition &mixer,
                                                 std::string_view path)
    {
        std::vector<std::string> changes;
        const fg::AudioBusDef *removed = FindBus(mixer, path);
        if(removed == nullptr)
        {
            return changes;
        }
        for(const auto &bus: mixer.buses)
        {
            if(bus.path == path)
            {
                continue;
            }
            if(bus.parent == path)
            {
                changes.push_back(std::format("{} moves to {}", bus.path, removed->parent));
            }
            if(std::ranges::find(bus.sends, path, &fg::AudioSendDef::bus) != bus.sends.end())
            {
                changes.push_back(std::format("{} loses its send to it", bus.path));
            }
            if(std::ranges::find(bus.ducks, path, &fg::AudioDuckDef::trigger) != bus.ducks.end())
            {
                changes.push_back(std::format("{} is no longer ducked by it", bus.path));
            }
        }
        for(const auto &snapshot: mixer.snapshots)
        {
            const bool used =
                snapshot.busVolumeDb.contains(path) ||
                std::ranges::any_of(snapshot.effectParams,
                                    [&](const auto &item) { return keyBus(item.first) == path; });
            if(used)
            {
                changes.push_back(
                    std::format("snapshot \"{}\" loses its values for it", snapshot.name));
            }
        }
        return changes;
    }

    bool DeleteBus(fg::AudioMixerDefinition &mixer, std::string_view path)
    {
        const fg::AudioBusDef *removed = FindBus(mixer, path);
        if(removed == nullptr || path == fg::kMasterBusPath)
        {
            return false;
        }
        const std::string gone(path);
        const std::string parent = removed->parent;

        std::erase_if(mixer.buses, [&](const fg::AudioBusDef &bus) { return bus.path == gone; });
        for(auto &bus: mixer.buses)
        {
            if(bus.parent == gone)
            {
                bus.parent = parent;
            }
            std::erase_if(bus.sends, [&](const auto &send) { return send.bus == gone; });
            std::erase_if(bus.ducks, [&](const auto &duck) { return duck.trigger == gone; });
        }
        for(auto &snapshot: mixer.snapshots)
        {
            snapshot.busVolumeDb.erase(gone);
            std::erase_if(snapshot.effectParams,
                          [&](const auto &item) { return keyBus(item.first) == gone; });
        }
        return true;
    }

    std::vector<std::string> EventsUsingBus(const fg::AudioBankDefinition &bank,
                                            std::string_view busPath)
    {
        std::vector<std::string> events;
        for(const auto &event: bank.events)
        {
            if(event.bus == busPath ||
               std::ranges::find(event.sends, busPath, &fg::AudioSendDef::bus) !=
                   event.sends.end())
            {
                events.push_back(event.path);
            }
        }
        return events;
    }

    std::string AddEffect(fg::AudioBusDef &bus, fg::AudioEffectKind kind)
    {
        const std::string base(fg::ToString(kind));
        std::string id = base;
        for(int i = 2; findEffect(bus, id) != nullptr; ++i)
        {
            id = std::format("{}{}", base, i);
        }
        bus.effects.push_back({.kind = kind, .id = id});
        return id;
    }

    bool RemoveEffect(fg::AudioMixerDefinition &mixer, std::string_view busPath,
                      std::string_view effectId)
    {
        fg::AudioBusDef *bus = FindBus(mixer, busPath);
        if(bus == nullptr || findEffect(*bus, effectId) == nullptr)
        {
            return false;
        }
        const std::string prefix = SnapshotKey(busPath, effectId, "");
        std::erase_if(bus->effects, [&](const auto &effect) { return effect.id == effectId; });
        for(auto &snapshot: mixer.snapshots)
        {
            std::erase_if(snapshot.effectParams,
                          [&](const auto &item) { return item.first.starts_with(prefix); });
        }
        return true;
    }

    bool MoveEffect(fg::AudioBusDef &bus, std::size_t from, std::size_t to)
    {
        if(from >= bus.effects.size() || to >= bus.effects.size() || from == to)
        {
            return false;
        }
        const auto begin = bus.effects.begin();
        const auto at    = [&](std::size_t i) { return begin + static_cast<std::ptrdiff_t>(i); };
        if(from < to)
        {
            std::rotate(at(from), at(from + 1), at(to + 1));
        }
        else
        {
            std::rotate(at(to), at(from), at(from + 1));
        }
        return true;
    }

    float EffectValue(const fg::AudioEffectDef &effect, std::string_view key)
    {
        if(key == kWet)
        {
            return effect.wet;
        }
        if(const auto it = effect.params.find(key); it != effect.params.end())
        {
            return it->second;
        }
        for(const auto &param: fg::AudioEffectParams(effect.kind))
        {
            if(param.key == key)
            {
                return param.defaultValue;
            }
        }
        return 0.0f;
    }

    bool IsFilterEffect(fg::AudioEffectKind kind)
    {
        using enum fg::AudioEffectKind;
        return kind == LowPass || kind == HighPass || kind == BandPass || kind == PeakEq ||
               kind == LowShelf || kind == HighShelf;
    }

    std::vector<float> FilterResponseDb(std::span<const fg::AudioEffectDef> effects,
                                        std::span<const float> frequenciesHz)
    {
        // Long enough for a resonant low filter to ring out.
        constexpr std::uint32_t kFrames     = 16384;
        constexpr std::uint32_t kSampleRate = 48000;

        std::vector<float> impulse(kFrames * 2, 0.0f);
        impulse[0] = impulse[1] = 1.0f;
        for(const auto &def: effects)
        {
            if(IsFilterEffect(def.kind))
            {
                fg::CreateAudioEffect(def, kSampleRate)->Process(impulse.data(), kFrames);
            }
        }

        std::vector<float> response;
        response.reserve(frequenciesHz.size());
        for(const float hz: frequenciesHz)
        {
            // One bin of the DFT, rotating a phasor instead of calling sin and cos per sample.
            const double step = 2.0 * std::numbers::pi * hz / kSampleRate;
            const double cosStep = std::cos(step), sinStep = std::sin(step);
            double c = 1.0, s = 0.0, real = 0.0, imaginary = 0.0;
            for(std::uint32_t i = 0; i < kFrames; ++i)
            {
                real += impulse[2 * i] * c;
                imaginary -= impulse[2 * i] * s;
                const double next = c * cosStep - s * sinStep;
                s                 = s * cosStep + c * sinStep;
                c                 = next;
            }
            response.push_back(fg::GainToDb(static_cast<float>(std::hypot(real, imaginary))));
        }
        return response;
    }

    std::string SnapshotKey(std::string_view busPath, std::string_view effectId,
                            std::string_view paramKey)
    {
        return std::format("{}|{}|{}", busPath, effectId, paramKey);
    }

    std::size_t CreateSnapshot(fg::AudioMixerDefinition &mixer)
    {
        fg::AudioSnapshotDef snapshot;
        snapshot.name = UniqueName("Snapshot", snapshotNames(mixer));
        for(const auto &bus: mixer.buses)
        {
            snapshot.busVolumeDb.insert_or_assign(bus.path, bus.volumeDb);
            for(const auto &effect: bus.effects)
            {
                for(const std::string_view key: effectKeys(effect))
                {
                    snapshot.effectParams.insert_or_assign(SnapshotKey(bus.path, effect.id, key),
                                                           EffectValue(effect, key));
                }
            }
        }
        mixer.snapshots.push_back(std::move(snapshot));
        return mixer.snapshots.size() - 1;
    }

    std::size_t CaptureSnapshotChanges(fg::AudioMixerDefinition &mixer,
                                       const fg::AudioMixerDefinition &saved, std::size_t snapshot)
    {
        if(snapshot >= mixer.snapshots.size())
        {
            return 0;
        }
        fg::AudioSnapshotDef &target = mixer.snapshots[snapshot];
        std::size_t stored           = 0;
        for(auto &bus: mixer.buses)
        {
            // What is not saved yet has no base value to go back to.
            const fg::AudioBusDef *base = FindBus(saved, bus.path);
            if(base == nullptr)
            {
                continue;
            }
            if(bus.volumeDb != base->volumeDb)
            {
                target.busVolumeDb.insert_or_assign(bus.path, bus.volumeDb);
                bus.volumeDb = base->volumeDb;
                ++stored;
            }
            for(auto &effect: bus.effects)
            {
                const fg::AudioEffectDef *original = findEffect(*base, effect.id);
                if(original == nullptr || original->kind != effect.kind)
                {
                    continue;
                }
                for(const std::string_view key: effectKeys(effect))
                {
                    const float value = EffectValue(effect, key);
                    if(value == EffectValue(*original, key))
                    {
                        continue;
                    }
                    target.effectParams.insert_or_assign(SnapshotKey(bus.path, effect.id, key),
                                                         value);
                    ++stored;
                }
                effect.wet    = original->wet;
                effect.params = original->params;
            }
        }
        return stored;
    }

    std::string UniqueName(std::string_view base, std::span<const std::string> taken)
    {
        std::string name(base);
        for(int i = 2; std::ranges::find(taken, name) != taken.end(); ++i)
        {
            name = std::format("{} {}", base, i);
        }
        return name;
    }

    bool DiffLiveChanges(const fg::AudioMixerDefinition &from, const fg::AudioMixerDefinition &to,
                         std::vector<MixerLiveChange> &out)
    {
        using Kind = MixerLiveChange::Kind;
        out.clear();
        if(from.buses.size() != to.buses.size() || from.snapshots != to.snapshots ||
           from.parameters != to.parameters || from.maxVoices != to.maxVoices)
        {
            return false;
        }
        for(std::size_t i = 0; i < to.buses.size(); ++i)
        {
            const auto &a = from.buses[i];
            const auto &b = to.buses[i];
            if(a.path != b.path || a.parent != b.parent || a.sends != b.sends ||
               a.ducks != b.ducks || a.effects.size() != b.effects.size())
            {
                return false;
            }
            if(a.volumeDb != b.volumeDb)
            {
                out.push_back({Kind::Volume, b.path, {}, {}, b.volumeDb});
            }
            if(a.muted != b.muted)
            {
                out.push_back({Kind::Mute, b.path, {}, {}, b.muted ? 1.0f : 0.0f});
            }
            for(std::size_t e = 0; e < b.effects.size(); ++e)
            {
                const auto &before = a.effects[e];
                const auto &after  = b.effects[e];
                if(before.id != after.id || before.kind != after.kind)
                {
                    return false;
                }
                if(before.bypass != after.bypass)
                {
                    out.push_back({Kind::EffectBypass, b.path, after.id, {},
                                   after.bypass ? 1.0f : 0.0f});
                }
                for(const std::string_view key: effectKeys(after))
                {
                    if(EffectValue(before, key) != EffectValue(after, key))
                    {
                        out.push_back({Kind::EffectParam, b.path, after.id, std::string(key),
                                       EffectValue(after, key)});
                    }
                }
            }
        }
        return true;
    }

    void AudioMixerHistory::Reset(const fg::AudioMixerDefinition &document)
    {
        mUndo.clear();
        mRedo.clear();
        mCurrent = document;
    }

    bool AudioMixerHistory::Commit(const fg::AudioMixerDefinition &document)
    {
        if(document == mCurrent)
        {
            return false;
        }
        mUndo.push_back(std::exchange(mCurrent, document));
        if(mUndo.size() > kCapacity)
        {
            mUndo.pop_front();
        }
        mRedo.clear();
        return true;
    }

    bool AudioMixerHistory::Undo(fg::AudioMixerDefinition &document)
    {
        Commit(document);
        if(mUndo.empty())
        {
            return false;
        }
        mRedo.push_back(std::move(mCurrent));
        mCurrent = std::move(mUndo.back());
        mUndo.pop_back();
        document = mCurrent;
        return true;
    }

    bool AudioMixerHistory::Redo(fg::AudioMixerDefinition &document)
    {
        Commit(document);
        if(mRedo.empty())
        {
            return false;
        }
        mUndo.push_back(std::move(mCurrent));
        mCurrent = std::move(mRedo.back());
        mRedo.pop_back();
        document = mCurrent;
        return true;
    }

    float FaderPosition(float db)
    {
        db = std::clamp(db, fg::kSilenceDb, kFaderMaxDb);
        for(std::size_t i = 1; i < kFaderScale.size(); ++i)
        {
            const auto [highDb, high] = kFaderScale[i];
            if(db <= highDb)
            {
                const auto [lowDb, low] = kFaderScale[i - 1];
                return std::lerp(low, high, (db - lowDb) / (highDb - lowDb));
            }
        }
        return 1.0f;
    }

    float FaderDb(float position)
    {
        position = std::clamp(position, 0.0f, 1.0f);
        for(std::size_t i = 1; i < kFaderScale.size(); ++i)
        {
            const auto [highDb, high] = kFaderScale[i];
            if(position <= high)
            {
                const auto [lowDb, low] = kFaderScale[i - 1];
                return std::lerp(lowDb, highDb, (position - low) / (high - low));
            }
        }
        return kFaderMaxDb;
    }

    void MeterHold::Update(float peak, float deltaSec)
    {
        clipped            = clipped || peak >= 1.0f;
        const float peakDb = fg::GainToDb(peak);
        if(peakDb >= holdDb)
        {
            holdDb = peakDb;
            age    = 0.0f;
            return;
        }
        age += deltaSec;
        if(age > kHoldSec)
        {
            holdDb = std::max(peakDb, holdDb - kFallDbPerSec * deltaSec);
        }
    }

    std::string_view VoiceState(const fg::AudioVoiceInfo &voice)
    {
        return voice.paused ? "Paused" : voice.isVirtual ? "Virtual" : "Playing";
    }

    bool VoiceMatches(const fg::AudioVoiceInfo &voice, std::string_view filter)
    {
        if(filter.empty())
        {
            return true;
        }
        const std::string needle = lower(filter);
        const std::array<std::string_view, 4> fields {voice.eventPath, voice.clip, voice.bus,
                                                      VoiceState(voice)};
        return std::ranges::any_of(fields, [&](std::string_view field) {
            return lower(field).find(needle) != std::string::npos;
        });
    }

    void SortVoices(std::vector<fg::AudioVoiceInfo> &voices, VoiceColumn column, bool ascending)
    {
        const auto less = [column](const fg::AudioVoiceInfo &a, const fg::AudioVoiceInfo &b) {
            switch(column)
            {
            case VoiceColumn::Event: return a.eventPath < b.eventPath;
            case VoiceColumn::Clip: return a.clip < b.clip;
            case VoiceColumn::Bus: return a.bus < b.bus;
            case VoiceColumn::Time: return a.timeSec < b.timeSec;
            case VoiceColumn::Gain: return a.gain < b.gain;
            case VoiceColumn::Distance: return a.distance < b.distance;
            case VoiceColumn::State: return VoiceState(a) < VoiceState(b);
            }
            return false;
        };
        // By instance first, so rows with equal keys do not swap places between frames.
        std::ranges::sort(voices, {}, &fg::AudioVoiceInfo::instance);
        std::ranges::stable_sort(voices, [&](const auto &a, const auto &b) {
            return ascending ? less(a, b) : less(b, a);
        });
    }
} // namespace editorassets
