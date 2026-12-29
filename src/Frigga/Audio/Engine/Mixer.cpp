#include "Mixer.hpp"

#include <Frigga/Audio/AudioMath.hpp>

#include <algorithm>

namespace FRIGGA_NAMESPACE::mix
{

    namespace
    {
        std::vector<float> ParamValues(const AudioEffectDef &def)
        {
            std::vector<float> values;
            for(const AudioEffectParam &param : AudioEffectParams(def.kind))
            {
                const auto it = def.params.find(param.key);
                values.push_back(std::clamp(it != def.params.end() ? it->second
                                                                   : param.defaultValue,
                                            param.min, param.max));
            }
            return values;
        }
    } // namespace

    Mixer::Mixer()
    {
        GraphQueue::Ops                    ops;
        std::vector<std::shared_ptr<void>> removed;
        Set(DefaultAudioMixer(), ops, removed);
    }

    void Mixer::Attach(Backend &backend)
    {
        mBackend = &backend;
        mNow     = backend.Now();
        GraphQueue::Ops ops;
        build(ops);
        backend.Queue().Push(std::move(ops));
    }

    void Mixer::Detach()
    {
        for(Bus &bus : mBuses)
        {
            bus.node.reset();
            bus.chain.reset();
            bus.ducks.reset();
            for(Bus::Effect &effect : bus.effects)
            {
                effect.instance.reset();
                for(Glide &glide : effect.params)
                {
                    glide = {.from = glide.to, .to = glide.to, .logarithmic = glide.logarithmic};
                }
                effect.wet = Glide::Of(effect.wet.to);
            }
            // Glides are in the old engine's time.
            bus.faderDb    = Glide::Of(bus.faderDb.to);
            bus.snapshotDb = Glide::Of(bus.snapshotDb.to);
        }
        mBackend = nullptr;
        mNow     = 0;
    }

    void Mixer::Set(const AudioMixerDefinition &definition, GraphQueue::Ops &ops,
                    std::vector<std::shared_ptr<void>> &removed)
    {
        std::vector<Bus> old = std::move(mBuses);
        mBuses.clear();
        mDefinition = definition;
        mSnapshot.clear();

        for(const AudioBusDef &def : mDefinition.buses)
        {
            Bus bus;
            bus.def        = def;
            bus.faderDb    = Glide::Of(def.volumeDb);
            bus.snapshotDb = Glide::Of(0.0f);
            bus.muted      = def.muted;

            const auto previous = std::ranges::find(old, def.path,
                                                    [](const Bus &b) { return b.def.path; });
            if(previous != old.end())
            {
                bus.node  = previous->node;
                bus.chain  = previous->chain;
                bus.ducks  = previous->ducks;
                bus.paused = previous->paused;
                // A fader or mute moved off its authored value stays where it was put.
                if(previous->faderDb.to != std::max(previous->def.volumeDb, kSilenceDb))
                {
                    bus.faderDb = previous->faderDb;
                }
                if(previous->muted != previous->def.muted)
                {
                    bus.muted = previous->muted;
                }
            }
            for(const AudioEffectDef &effectDef : def.effects)
            {
                Bus::Effect effect;
                for(const float value : ParamValues(effectDef))
                {
                    effect.params.push_back(Glide::Of(value));
                }
                const auto params = AudioEffectParams(effectDef.kind);
                for(std::size_t i = 0; i < effect.params.size(); ++i)
                {
                    effect.params[i].logarithmic = params[i].logarithmic;
                }
                effect.wet = Glide::Of(effectDef.wet);
                if(previous != old.end())
                {
                    for(std::size_t i = 0; i < previous->def.effects.size(); ++i)
                    {
                        if(previous->def.effects[i].id == effectDef.id &&
                           previous->def.effects[i].kind == effectDef.kind)
                        {
                            effect.instance = previous->effects[i].instance;
                        }
                    }
                }
                bus.effects.push_back(std::move(effect));
            }
            mBuses.push_back(std::move(bus));
        }

        for(Bus &bus : mBuses)
        {
            bus.parent = Resolve(bus.def.parent.empty() ? kMasterBusPath
                                                        : std::string_view(bus.def.parent));
            for(const AudioSendDef &send : bus.def.sends)
            {
                bus.sends.push_back(Resolve(send.bus));
            }
        }

        if(mBackend == nullptr)
        {
            return;
        }
        // Everything is rewired in one block, so nothing is heard half connected.
        for(Bus &bus : old)
        {
            if(bus.node)
            {
                ops.emplace_back([node = bus.node.get()] {
                    ma_node_detach_all_output_buses(node->Handle());
                });
                removed.push_back(bus.node);
                removed.push_back(bus.chain);
                removed.push_back(bus.ducks);
                for(Bus::Effect &effect : bus.effects)
                {
                    removed.push_back(effect.instance);
                }
            }
        }
        build(ops);
    }

    void Mixer::build(GraphQueue::Ops &ops)
    {
        for(Bus &bus : mBuses)
        {
            if(!bus.node)
            {
                bus.node = std::make_shared<BusNode>();
                if(!bus.node->Init(mBackend->Engine()))
                {
                    bus.node.reset();
                }
            }
        }

        for(std::size_t index = 0; index < mBuses.size(); ++index)
        {
            Bus &bus = mBuses[index];
            if(!bus.node)
            {
                continue;
            }
            auto chain = std::make_shared<EffectChain>();
            for(std::size_t i = 0; i < bus.effects.size(); ++i)
            {
                Bus::Effect          &effect = bus.effects[i];
                const AudioEffectDef &def    = bus.def.effects[i];
                if(!effect.instance)
                {
                    effect.instance = CreateAudioEffect(def, mBackend->SampleRate());
                }
                if(effect.instance)
                {
                    effect.instance->SetBypass(def.bypass);
                    chain->push_back(effect.instance);
                }
            }
            auto ducks = std::make_shared<std::vector<Duck>>();
            for(const AudioDuckDef &def : bus.def.ducks)
            {
                const Bus &trigger = mBuses[Resolve(def.trigger)];
                if(trigger.node)
                {
                    ducks->push_back({.trigger        = trigger.node->Level(),
                                      .threshold      = DbToGain(def.thresholdDb),
                                      .amountDb       = std::min(0.0f, def.amountDb),
                                      .attackSeconds  = def.attackMs / 1000.0f,
                                      .releaseSeconds = def.releaseMs / 1000.0f});
                }
            }
            bus.chain = chain;
            bus.ducks = ducks;
            ops.emplace_back([node = bus.node.get(), chain = chain.get(), ducks = ducks.get()] {
                node->SetChain(chain);
                node->SetDucks(ducks);
            });

            ma_node *target = bus.parent == index
                                  ? ma_node_graph_get_endpoint(
                                        ma_engine_get_node_graph(mBackend->Engine()))
                                  : mBuses[bus.parent].node->Handle();
            ops.emplace_back([node = bus.node.get(), target] {
                ma_node_attach_output_bus(node->Handle(), 0, target, 0);
            });
            for(std::size_t send = 0; send < bus.sends.size() && send < kMaxAudioSends; ++send)
            {
                ops.emplace_back([node = bus.node.get(), send,
                                  to = mBuses[bus.sends[send]].node->Handle()] {
                    ma_node_attach_output_bus(node->Handle(), static_cast<ma_uint32>(send + 1), to,
                                              0);
                });
            }
        }
        // Before the command runs, so a new node's first block is already at its levels.
        Apply(mBackend->Now());
    }

    std::size_t Mixer::Resolve(std::string_view path) const
    {
        std::size_t master = 0;
        for(std::size_t i = 0; i < mBuses.size(); ++i)
        {
            if(mBuses[i].def.path == path)
            {
                return i;
            }
            if(mBuses[i].def.path == kMasterBusPath)
            {
                master = i;
            }
        }
        return master;
    }

    Mixer::Bus *Mixer::Find(std::string_view path)
    {
        if(path == "bus:/")
        {
            path = kMasterBusPath;
        }
        const auto it =
            std::ranges::find(mBuses, path, [](const Bus &bus) { return bus.def.path; });
        return it == mBuses.end() ? nullptr : &*it;
    }

    bool Mixer::soloed(std::size_t bus) const
    {
        while(true)
        {
            if(mBuses[bus].solo)
            {
                return true;
            }
            if(mBuses[bus].parent == bus)
            {
                return false;
            }
            bus = mBuses[bus].parent;
        }
    }

    bool Mixer::anySolo() const
    {
        return std::ranges::any_of(mBuses, &Bus::solo);
    }

    bool Mixer::sendsToSolo(std::size_t bus) const
    {
        return std::ranges::any_of(mBuses[bus].sends,
                                   [this](std::size_t target) { return soloed(target); });
    }

    bool Mixer::hasSoloedDescendant(std::size_t bus) const
    {
        for(std::size_t i = 0; i < mBuses.size(); ++i)
        {
            if(i == bus || !mBuses[i].solo)
            {
                continue;
            }
            for(std::size_t up = i; mBuses[up].parent != up; up = mBuses[up].parent)
            {
                if(mBuses[up].parent == bus)
                {
                    return true;
                }
            }
        }
        return false;
    }

    float Mixer::VoiceGate(std::size_t bus) const
    {
        if(!anySolo() || soloed(bus))
        {
            return 1.0f;
        }
        // A bus on its way to a soloed return still has to receive its voices.
        for(std::size_t at = bus;; at = mBuses[at].parent)
        {
            if(sendsToSolo(at))
            {
                return 1.0f;
            }
            if(mBuses[at].parent == at)
            {
                return 0.0f;
            }
        }
    }

    float Mixer::VoiceSendGate(std::size_t bus, std::size_t target) const
    {
        return !anySolo() || soloed(bus) || soloed(target) ? 1.0f : 0.0f;
    }

    bool Mixer::Paused(std::size_t bus) const
    {
        while(!mBuses[bus].paused)
        {
            if(mBuses[bus].parent == bus)
            {
                return false;
            }
            bus = mBuses[bus].parent;
        }
        return true;
    }

    float Mixer::Gain(const Bus &bus) const
    {
        return bus.muted ? 0.0f : DbToGain(bus.faderDb.At(mNow) + bus.snapshotDb.At(mNow));
    }

    float Mixer::ChainGain(std::size_t bus) const
    {
        float gain = Gain(mBuses[bus]);
        while(mBuses[bus].parent != bus)
        {
            bus = mBuses[bus].parent;
            gain *= Gain(mBuses[bus]);
        }
        return gain;
    }

    void Mixer::Apply(std::uint64_t now)
    {
        mNow = now;
        const bool solo = anySolo();
        for(std::size_t index = 0; index < mBuses.size(); ++index)
        {
            Bus &bus = mBuses[index];
            if(!bus.node)
            {
                continue;
            }
            const bool in = !solo || soloed(index);
            // Closed only for a bus that is heard solely to feed a soloed return.
            const bool open = in || !sendsToSolo(index) || hasSoloedDescendant(index);
            bus.node->SetGain(Gain(bus));
            for(std::size_t send = 0; send < bus.sends.size() && send < kMaxAudioSends; ++send)
            {
                const bool pass = in || soloed(bus.sends[send]);
                bus.node->SetSendGain(send, pass ? DbToGain(bus.def.sends[send].gainDb) : 0.0f);
            }
            bus.node->SetMainOpen(open);

            for(Bus::Effect &effect : bus.effects)
            {
                if(!effect.instance)
                {
                    continue;
                }
                for(std::size_t i = 0; i < effect.params.size(); ++i)
                {
                    effect.instance->SetParam(i, effect.params[i].At(now));
                }
                effect.instance->SetWet(effect.wet.At(now));
            }
        }
    }

    bool Mixer::SetEffectParam(std::string_view path, std::string_view effectId,
                               std::string_view key, float value)
    {
        Bus *bus = Find(path);
        if(bus == nullptr)
        {
            return false;
        }
        for(std::size_t i = 0; i < bus->effects.size(); ++i)
        {
            if(bus->def.effects[i].id != effectId)
            {
                continue;
            }
            if(key == "wet")
            {
                bus->effects[i].wet = Glide::Of(std::clamp(value, 0.0f, 1.0f));
                return true;
            }
            const auto params = AudioEffectParams(bus->def.effects[i].kind);
            for(std::size_t p = 0; p < params.size(); ++p)
            {
                if(params[p].key == key)
                {
                    Glide &glide = bus->effects[i].params[p];
                    glide        = Glide::Of(std::clamp(value, params[p].min, params[p].max));
                    glide.logarithmic = params[p].logarithmic;
                    return true;
                }
            }
        }
        return false;
    }

    bool Mixer::SetEffectBypass(std::string_view path, std::string_view effectId, bool bypass)
    {
        Bus *bus = Find(path);
        if(bus == nullptr)
        {
            return false;
        }
        for(std::size_t i = 0; i < bus->effects.size(); ++i)
        {
            if(bus->def.effects[i].id == effectId)
            {
                bus->def.effects[i].bypass = bypass;
                if(bus->effects[i].instance)
                {
                    bus->effects[i].instance->SetBypass(bypass);
                }
                return true;
            }
        }
        return false;
    }

    bool Mixer::ApplySnapshot(std::string_view name, float fadeSec, std::uint64_t now,
                              std::uint32_t sampleRate)
    {
        const AudioSnapshotDef *snapshot = nullptr;
        for(const AudioSnapshotDef &candidate : mDefinition.snapshots)
        {
            if(candidate.name == name)
            {
                snapshot = &candidate;
            }
        }
        if(snapshot == nullptr && !name.empty())
        {
            return false;
        }
        float seconds = fadeSec;
        if(seconds < 0.0f)
        {
            // Going back takes as long as leaving did.
            seconds = snapshot != nullptr ? snapshot->fadeSec : AudioSnapshotDef {}.fadeSec;
            for(const AudioSnapshotDef &candidate : mDefinition.snapshots)
            {
                if(snapshot == nullptr && candidate.name == mSnapshot)
                {
                    seconds = candidate.fadeSec;
                }
            }
        }
        const auto frames = static_cast<std::uint64_t>(std::max(0.0f, seconds) * sampleRate);

        for(Bus &bus : mBuses)
        {
            if(snapshot == nullptr)
            {
                bus.snapshotDb.Aim(0.0f, now, frames);
            }
            else if(const auto it = snapshot->busVolumeDb.find(bus.def.path);
                    it != snapshot->busVolumeDb.end())
            {
                bus.snapshotDb.Aim(std::max(it->second, kSilenceDb) - bus.def.volumeDb, now,
                                   frames);
            }

            for(std::size_t i = 0; i < bus.effects.size(); ++i)
            {
                const AudioEffectDef &def    = bus.def.effects[i];
                const auto            params = AudioEffectParams(def.kind);
                const auto            values = ParamValues(def);
                const auto            listed = [&](std::string_view key) -> const float            *{
                    if(snapshot == nullptr)
                    {
                        return nullptr;
                    }
                    const auto it = snapshot->effectParams.find(bus.def.path + '|' + def.id + '|' +
                                                                std::string(key));
                    return it == snapshot->effectParams.end() ? nullptr : &it->second;
                };
                for(std::size_t p = 0; p < params.size(); ++p)
                {
                    if(snapshot == nullptr)
                    {
                        bus.effects[i].params[p].Aim(values[p], now, frames);
                    }
                    else if(const float *value = listed(params[p].key))
                    {
                        bus.effects[i].params[p].Aim(
                            std::clamp(*value, params[p].min, params[p].max), now, frames);
                    }
                }
                if(snapshot == nullptr)
                {
                    bus.effects[i].wet.Aim(def.wet, now, frames);
                }
                else if(const float *value = listed("wet"))
                {
                    bus.effects[i].wet.Aim(std::clamp(*value, 0.0f, 1.0f), now, frames);
                }
            }
        }
        mSnapshot = name;
        return true;
    }

    std::vector<AudioBusMeter> Mixer::Meters() const
    {
        std::vector<AudioBusMeter> meters;
        meters.reserve(mBuses.size());
        for(const Bus &bus : mBuses)
        {
            AudioBusMeter meter {.path = bus.def.path};
            if(bus.node)
            {
                meter.peakLeft  = bus.node->PeakLeft();
                meter.peakRight = bus.node->PeakRight();
                meter.rms       = bus.node->Rms();
                meter.duckDb    = bus.node->DuckDb();
            }
            for(const Bus::Effect &effect : bus.effects)
            {
                if(effect.instance)
                {
                    meter.gainReductionDb += effect.instance->GainReductionDb();
                }
            }
            meters.push_back(std::move(meter));
        }
        return meters;
    }

} // namespace FRIGGA_NAMESPACE::mix
