#pragma once

#include <Frigga/Audio/MiniaudioEngine.hpp>

#include "../AudioEventEvaluator.hpp"
#include "Backend.hpp"
#include "ClipSource.hpp"
#include "ClipStore.hpp"
#include "Mixer.hpp"
#include "VoiceNode.hpp"

#include <array>
#include <map>
#include <memory>
#include <random>

namespace FRIGGA_NAMESPACE
{

    /// Instances, their voices and which of those get to be heard. Everything here belongs to
    /// the main thread; the audio thread only sees the nodes and sources of real voices.
    struct MiniaudioEngine::Impl
    {
        /// Longer clips are streamed rather than decoded on the main thread.
        static constexpr double kStreamAboveSec = 10.0;

        using Event = std::shared_ptr<const AudioBankEventDef>;

        /// The nodes of a voice that is being mixed. A virtual voice has none.
        struct RealVoice
        {
            mix::ClipSource                    source;
            mix::VoiceNode                     node;
            ma_sound                           sound {};
            bool                               soundReady = false;
            std::array<ma_node *, mix::kOutputs> wired {};

            RealVoice() = default;
            ~RealVoice()
            {
                if(soundReady)
                {
                    ma_sound_uninit(&sound);
                }
            }
        };

        struct Voice
        {
            AudioVoicePlan                      plan;
            std::filesystem::path               path;
            std::shared_ptr<const mix::Samples> samples; ///< Null when streamed.
            std::uint64_t                       begin  = 0;
            std::uint64_t                       length = 0;

            // Where it is: `cursor` at engine frame `anchor`, moving at `pitch` from there.
            // A real voice reports its own position instead.
            double        cursor     = 0.0;
            std::uint64_t anchor     = 0;
            std::uint64_t startFrame = 0;
            std::uint64_t fadeIn     = 0;
            std::uint64_t stopAt     = mix::kNever;
            std::uint64_t stopFade   = 0;
            std::uint64_t pausedAt   = mix::kNever;
            std::uint64_t demoteAt   = mix::kNever;
            bool          played     = false; ///< Has been real before.
            fra::Vec3     offset {0.0f, 0.0f, 0.0f};

            // As of the last compute().
            float       pitch    = 1.0f;
            float       gain     = 0.0f; ///< Before distance and buses.
            float       loudness = 0.0f; ///< With distance.
            float       distance = 0.0f;
            std::size_t bus      = 0;

            std::shared_ptr<RealVoice> real;
        };

        enum class State : std::uint8_t
        {
            Idle,
            Playing, ///< Also while releasing, until the last voice ends.
            Stopped,
        };

        struct Instance
        {
            std::uint64_t id = 0;
            std::string   eventPath;
            Event         event;
            State         state    = State::Idle;
            bool          released = false;
            bool          paused   = false;
            bool          stopping = false;

            float                volume = 1.0f;
            float                pitch  = 1.0f;
            std::optional<bool>  loop;
            std::optional<float> fadeIn;
            bool                 spatial = false;
            fra::Vec3            position {0.0f, 0.0f, 0.0f};
            fra::Vec3            velocity {0.0f, 0.0f, 0.0f};
            fra::Vec3            direction {0.0f, 0.0f, -1.0f};
            std::optional<std::pair<float, float>> distances;
            mix::Glide                             occlusion;
            std::map<std::string, mix::Glide, std::less<>> parameters;
            std::map<std::string, float, std::less<>>      sends;
            double                                         seek = 0.0; ///< Frames, at start.

            std::vector<std::unique_ptr<Voice>> voices;
            std::uint32_t                       triggers    = 0;
            std::uint64_t                       nextTrigger = mix::kNever;
            std::uint64_t                       stopFrom    = mix::kNever;
            std::uint64_t                       fadeFrames  = 0;
            std::uint64_t                       frozenAt    = mix::kNever;
            std::uint64_t                       order       = 0;
        };

        struct Clock
        {
            bool          running       = false;
            double        origin        = 0.0;
            double        framesPerBeat = 0.0;
            int           beatsPerBar   = 4;
            std::uint64_t nextBeat      = 0;
        };

        Impl(const skr::Arc<skr::Logger<MiniaudioEngine>> &logger, AudioEngineOptions options)
            : logger(logger), options(options)
        {
        }

        bool initialize();
        void shutdown();
        void update(float deltaTime);

        [[nodiscard]] std::uint64_t now() const
        {
            return backend ? backend->Now() : 0;
        }

        [[nodiscard]] Instance       *find(AudioEventInstance instance);
        [[nodiscard]] const Instance *find(AudioEventInstance instance) const;

        // Events.
        [[nodiscard]] std::filesystem::path clipPath(const std::string &clip) const;
        [[nodiscard]] Event                 resolve(std::string_view eventPath) const;
        [[nodiscard]] bool                  preload(const AudioBankEventDef &event);

        // Playback.
        [[nodiscard]] float parameter(const Instance &instance, std::string_view name) const;
        bool                start(Instance &instance, std::uint64_t at);
        /// Fades the voices out; no retrigger happens from @p at on.
        void                release(Instance &instance, std::uint64_t at, std::uint64_t fade);
        /// Ends the voices only, leaving the instance as it is.
        void                stop(Instance &instance, std::uint64_t at, std::uint64_t fade);
        bool                trigger(Instance &instance, std::uint64_t at);
        void                retrigger(Instance &instance, std::uint64_t horizon);
        void                syncPause(Instance &instance);
        [[nodiscard]] bool  paused(const Instance &instance) const;
        [[nodiscard]] bool  finished(const Instance &instance) const;
        [[nodiscard]] bool  finished(const Instance &instance, const Voice &voice) const;
        [[nodiscard]] bool  looping(const Instance &instance) const;
        [[nodiscard]] double position(const Instance &instance, const Voice &voice,
                                      std::uint64_t at) const;
        void                 sweep();

        // Voices.
        /// Recomputes gains, pitch and routing and pushes them to a real voice.
        void compute(Instance &instance, Voice &voice, mix::GraphQueue::Ops &ops);
        void refresh(Instance &instance);
        void refreshAll();
        void applySpatial(const Instance &instance, const Voice &voice) const;
        [[nodiscard]] std::pair<float, float> distanceRange(const Instance &instance) const;
        void realize(Instance &instance, Voice &voice);
        void retire(Voice &voice);
        /// Gives the voice limit to the voices that matter most.
        void manage();

        [[nodiscard]] std::uint64_t boundary(AudioSync sync) const;
        void                        applyListener() const;

        skr::Arc<skr::Logger<MiniaudioEngine>> logger;
        AudioEngineOptions                     options;
        std::filesystem::path                  clipRoot {"Resources"};

        std::unique_ptr<mix::Backend> backend;
        std::uint64_t                 lastUpdate = 0;

        mix::Mixer          mixer;
        mix::ClipStore      clips;
        AudioEventEvaluator evaluator;
        std::mt19937        random {std::random_device {}()};

        std::unordered_map<std::filesystem::path, std::vector<std::string>> banks;
        std::unordered_map<std::string, Event>                              events;
        std::unordered_map<std::string, std::uint64_t>                      lastStart;
        std::map<std::uint64_t, Instance>                                   instances;
        std::map<std::string, mix::Glide, std::less<>>                      globals;
        std::uint64_t                                                       nextId    = 1;
        std::uint64_t                                                       nextOrder = 1;

        Clock     clock;
        fra::Vec3 listenerPosition {0.0f, 0.0f, 0.0f};
        fra::Vec3 listenerVelocity {0.0f, 0.0f, 0.0f};
        fra::Vec3 listenerForward {0.0f, 0.0f, -1.0f};
        fra::Vec3 listenerUp {0.0f, 1.0f, 0.0f};

        std::uint32_t stolen   = 0;
        std::uint32_t rejected = 0;
    };

} // namespace FRIGGA_NAMESPACE
