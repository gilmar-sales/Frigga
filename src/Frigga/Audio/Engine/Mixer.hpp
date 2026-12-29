#pragma once

#include <Frigga/Audio/AudioMixerDefinition.hpp>
#include <Frigga/Audio/AudioTypes.hpp>

#include "Backend.hpp"
#include "BusNode.hpp"
#include "Glide.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace FRIGGA_NAMESPACE::mix
{

    /// Main thread state of the bus graph: definition, live changes, snapshots and solo.
    class Mixer
    {
      public:
        struct Bus
        {
            AudioBusDef def;
            std::size_t parent = 0; ///< Index; the master is its own.
            std::vector<std::size_t> sends;

            Glide faderDb;    ///< Live value.
            Glide snapshotDb; ///< Offset from the definition, on top of the live value.
            bool  muted  = false;
            bool  solo   = false;
            bool  paused = false;

            struct Effect
            {
                std::shared_ptr<AudioEffect> instance;
                std::vector<Glide>           params;
                Glide                        wet;
            };
            std::vector<Effect> effects;

            std::shared_ptr<BusNode>           node;
            std::shared_ptr<EffectChain>       chain;
            std::shared_ptr<std::vector<Duck>> ducks;
        };

        Mixer();

        /// Creates the nodes. Until then the mixer only keeps state.
        void Attach(Backend &backend);
        /// The backend is going away, with no audio thread running.
        void Detach();

        /// @p definition must be valid. Buses of the same path keep their node, live volume, mute
        /// and pause, and effects of the same id and kind their tail. Appends the graph changes to @p ops; @p removed
        /// receives what must outlive them.
        void Set(const AudioMixerDefinition &definition, GraphQueue::Ops &ops,
                 std::vector<std::shared_ptr<void>> &removed);

        [[nodiscard]] const AudioMixerDefinition &Definition() const
        {
            return mDefinition;
        }

        [[nodiscard]] const std::vector<Bus> &Buses() const
        {
            return mBuses;
        }

        /// The master when there is no such bus.
        [[nodiscard]] std::size_t Resolve(std::string_view path) const;
        [[nodiscard]] Bus        *Find(std::string_view path);

        /// Whether voices of @p bus are let into it, and into a send of theirs to @p target.
        [[nodiscard]] float VoiceGate(std::size_t bus) const;
        [[nodiscard]] float VoiceSendGate(std::size_t bus, std::size_t target) const;
        /// Itself or a parent is paused.
        [[nodiscard]] bool  Paused(std::size_t bus) const;
        /// Product of the faders from @p bus to the master, for ranking voices.
        [[nodiscard]] float ChainGain(std::size_t bus) const;
        [[nodiscard]] float Gain(const Bus &bus) const;

        /// Pushes faders, sends and effect values as of @p now.
        void Apply(std::uint64_t now);

        [[nodiscard]] bool SetEffectParam(std::string_view path, std::string_view effectId,
                                          std::string_view key, float value);
        [[nodiscard]] bool SetEffectBypass(std::string_view path, std::string_view effectId,
                                           bool bypass);
        [[nodiscard]] bool ApplySnapshot(std::string_view name, float fadeSec, std::uint64_t now,
                                         std::uint32_t sampleRate);

        [[nodiscard]] const std::string &ActiveSnapshot() const
        {
            return mSnapshot;
        }

        [[nodiscard]] std::vector<AudioBusMeter> Meters() const;

      private:
        [[nodiscard]] bool soloed(std::size_t bus) const;
        [[nodiscard]] bool anySolo() const;
        [[nodiscard]] bool sendsToSolo(std::size_t bus) const;
        [[nodiscard]] bool hasSoloedDescendant(std::size_t bus) const;
        void               build(GraphQueue::Ops &ops);

        AudioMixerDefinition mDefinition;
        std::vector<Bus>     mBuses;
        std::string          mSnapshot;
        Backend             *mBackend = nullptr;
        std::uint64_t        mNow     = 0;
    };

} // namespace FRIGGA_NAMESPACE::mix
