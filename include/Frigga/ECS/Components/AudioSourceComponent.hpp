#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Audio/AudioTypes.hpp"
#include "Frigga/Audio/IAudioEngine.hpp"

#include <Freya/Math/Math.hpp>

#include <Freyr/Freyr.hpp>

#include <cstdint>
#include <string>
#include <unordered_map>

namespace FRIGGA_NAMESPACE
{

    enum class AudioPlaybackState : std::uint8_t
    {
        Stopped = 0,
        Playing,
        Paused,
    };

    /// Authored audio emitter. Playback intents (`desired`, `oneShot`) and `instance`
    /// are runtime-only — AudioSystem owns engine sync; AudioController mutates intents.
    struct FRI_API AudioSourceComponent
    {
        std::string eventPath;
        float volume      = 1.0f;
        float pitch       = 1.0f;
        bool playOnAwake  = false;
        bool loop         = false;
        bool is3D         = false;
        float minDistance = 1.0f;
        float maxDistance = 50.0f;

        /// Desired playback — written by AudioController / playOnAwake; applied by AudioSystem.
        AudioPlaybackState desired = AudioPlaybackState::Stopped;
        /// When true, System stops after the clip finishes (non-looping).
        bool oneShot = false;
        /// Cleared on Stop session; set when playOnAwake has been honored for this Play.
        bool awakeApplied = false;
        /// True after AudioSystem successfully started the engine instance this cycle.
        bool engineStarted = false;
        /// Set by AudioController::Play: the next sync starts the event from the beginning.
        bool restart = false;

        /// Runtime engine handle — only AudioSystem creates/releases.
        AudioEventInstance instance{};

        /// Ephemeral parameters applied when an instance exists (not serialized).
        std::unordered_map<std::string, float> parameters;
    };

    /// First active listener with a Transform wins; else AudioSystem falls back to main camera.
    struct FRI_API AudioListenerComponent
    {
        bool active = true;
    };

} // namespace FRIGGA_NAMESPACE

namespace FRIGGA_NAMESPACE
{

    enum class AudioZoneShape : std::uint8_t
    {
        Box = 0,
        Sphere,
    };

    /// Region that changes what the listener hears. It is centred on the entity, follows its
    /// rotation and is stretched by its scale.
    struct FRI_API AudioZoneComponent
    {
        AudioZoneShape shape       = AudioZoneShape::Box;
        fra::Vec3      halfExtents = fra::Vec3(5.0f, 3.0f, 5.0f); ///< Box.
        float          radius      = 5.0f;                        ///< Sphere.
        /// Distance outside the shape over which the zone fades in.
        float blendDistance = 2.0f;
        /// The highest wins the snapshot and takes its share of the sends first.
        int priority = 0;
        /// Mixer snapshot applied while the listener is inside; empty for none.
        std::string snapshot;
        /// Bus 3D sounds are also sent to while the listener is inside; empty for none.
        std::string reverbBus;
        float       sendDb = -6.0f;
        /// Event played while the listener is inside; empty for none.
        std::string ambienceEvent;
    };

} // namespace FRIGGA_NAMESPACE
