#pragma once

#include "Frigga/Audio/AudioController.hpp"

#include <Freyr/Freyr.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

/// State shared by AudioController, its voices and AudioSystem.
namespace FRIGGA_NAMESPACE::detail
{

    /// What the world does to one playing instance.
    struct AudioEmitter
    {
        AudioEventInstance instance {};
        bool               spatial  = false;
        bool               occludes = false; ///< The event's attenuation asks for raycasts.
        bool               traced   = false;
        fra::Vec3          position {0.0f};
        std::optional<fra::Vec3> previousPosition;
        std::optional<fra::Vec3> forward;
        std::map<std::string, float, std::less<>> zoneSends; ///< Bus to dB, as applied.
    };

    struct AudioVoiceState
    {
        AudioEmitter                   emitter;
        std::optional<fr::EntityHandle> attached;
        bool                           paused    = false;
        bool                           suspended = false; ///< Paused with the simulation.
        bool                           stopping  = false;
    };

    /// The instance of one AudioSourceComponent, with the values last pushed to it.
    struct AudioSourceState
    {
        AudioEmitter    emitter;
        fr::EntityHandle entity {};
        std::string     eventPath;
        float           volume      = 1.0f;
        float           pitch       = 1.0f;
        bool            loop        = false;
        float           minDistance = 1.0f;
        float           maxDistance = 50.0f;
        std::unordered_map<std::string, float> parameters;
        bool paused  = false;
        bool visited = false;
    };

    struct AudioAmbienceState
    {
        AudioEventInstance instance {};
        fr::EntityHandle   zone {};
        std::string        eventPath;
        float              volume = 0.0f;
    };

    struct AudioTempo
    {
        float bpm         = 0.0f; ///< 0 = no clock.
        int   beatsPerBar = 4;

        bool operator==(const AudioTempo &) const = default;
    };

    struct AudioRuntime
    {
        using Command = std::function<void(AudioRuntime &)>;

        struct Status
        {
            bool paused   = false;
            bool stopping = false;
        };

        // Guarded by mutex: written by whoever calls the controller.
        std::mutex                        mutex;
        bool                              closed = false;
        std::uint64_t                     nextId = 1;
        std::vector<Command>              commands;
        std::map<std::uint64_t, Status>   statuses;
        std::map<std::uint64_t, std::function<void(const AudioBeat &)>> beatCallbacks;
        std::map<std::uint64_t, std::pair<std::uint64_t, std::function<void()>>> finishCallbacks;
        std::map<std::string, float, std::less<>> globals;
        std::uint64_t musicRequest = 0; ///< Voice of the last PlayMusic.
        std::string   musicEvent;

        // Main thread only.
        skr::Arc<IAudioEngine> engine;
        skr::Arc<fr::Registry> registry;
        std::map<std::uint64_t, AudioVoiceState> voices;
        std::map<fr::Entity, AudioSourceState>   sources;
        std::map<fr::Entity, AudioAmbienceState> ambiences;
        std::vector<std::uint64_t>               ended;
        std::uint64_t             music = 0;
        AudioTempo                clock;
        std::optional<std::pair<AudioTempo, AudioSync>> pendingClock;
        std::string gameplaySnapshot;
        std::string zoneSnapshot;
        bool        mixTouched = false;
        bool        suspended  = false;

        void Push(Command command)
        {
            const std::scoped_lock lock(mutex);
            if(!closed)
            {
                commands.push_back(std::move(command));
            }
        }

        void Drain()
        {
            std::vector<Command> pending;
            {
                const std::scoped_lock lock(mutex);
                pending.swap(commands);
            }
            for(auto &command: pending)
            {
                command(*this);
            }
        }

        [[nodiscard]] AudioVoiceState *Find(std::uint64_t id)
        {
            const auto it = voices.find(id);
            return it == voices.end() ? nullptr : &it->second;
        }

        /// Fades the instance out and forgets it.
        void Release(AudioEventInstance instance)
        {
            engine->StopEvent(instance, true);
            engine->ReleaseEventInstance(instance);
        }

        /// Ends a voice; OnFinished runs on the next UpdateOneShots.
        void EndVoice(std::uint64_t id);
    };

} // namespace FRIGGA_NAMESPACE::detail
