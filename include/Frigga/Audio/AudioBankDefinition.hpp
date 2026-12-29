#pragma once

#include <Frigga/Export.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    /// Inclusive random range. min == max disables the randomization.
    struct FRI_API AudioRange
    {
        float min = 0.0f;
        float max = 0.0f;

        bool operator==(const AudioRange &) const = default;
    };

    struct FRI_API AudioCurvePoint
    {
        float x = 0.0f;
        float y = 0.0f;

        bool operator==(const AudioCurvePoint &) const = default;
    };

    /// How a node of the event tree picks what to play each time the event triggers.
    enum class AudioNodeKind : std::uint8_t
    {
        Clip,     ///< Leaf: one audio file.
        Random,   ///< One child, by weight, skipping the last `avoidRepeat` picks.
        Shuffle,  ///< One child, each once in random order before any repeats.
        Sequence, ///< One child per trigger, in order.
        Layers,   ///< Every child at once.
        Blend,    ///< Every child at once, crossfaded by `parameter` (child `blend*` ranges).
        Switch,   ///< The child whose `switchValue` equals the rounded `parameter`.
    };

    /// Node of an event's composition tree. The `weight`, `blend*` and `switchValue` fields are
    /// read by the parent container.
    struct FRI_API AudioNodeDef
    {
        AudioNodeKind kind = AudioNodeKind::Clip;
        std::string   name;

        // Clip.
        std::string clip;            ///< Relative to Resources/.
        float       startSec = 0.0f; ///< Trim start.
        float       endSec   = 0.0f; ///< Trim end; 0 plays to the end.

        // Every kind; accumulated down the tree.
        AudioRange volumeDb;
        AudioRange pitchSemitones;
        AudioRange delaySec;

        // Containers.
        std::uint32_t avoidRepeat = 1; ///< Random only.
        std::string   parameter;       ///< Blend and Switch.

        // Read by the parent.
        float weight       = 1.0f; ///< Random; 0 never plays.
        float blendMin     = 0.0f; ///< Blend: silent below, unless it equals blendFadeIn.
        float blendFadeIn  = 0.0f; ///< Full gain from here...
        float blendFadeOut = 1.0f; ///< ...to here.
        float blendMax     = 1.0f; ///< Silent above, unless it equals blendFadeOut.
        int   switchValue  = 0;

        std::vector<AudioNodeDef> children;

        bool operator==(const AudioNodeDef &) const = default;
    };

    /// Property a parameter curve drives (what Wwise and FMOD call an RTPC / automation).
    enum class AudioModTarget : std::uint8_t
    {
        VolumeDb,       ///< Added to the volume.
        PitchSemitones, ///< Added to the pitch.
        LowPassHz,      ///< The lowest of every contribution wins.
        HighPassHz,     ///< The highest of every contribution wins.
        SendDb,         ///< Added to every send of the event.
    };

    struct FRI_API AudioModulationDef
    {
        std::string                  parameter; ///< Instance value, else the global one.
        AudioModTarget               target = AudioModTarget::VolumeDb;
        std::vector<AudioCurvePoint> curve; ///< Sorted by x; linear, clamped at the ends.

        bool operator==(const AudioModulationDef &) const = default;
    };

    enum class AudioRolloff : std::uint8_t
    {
        Inverse,     ///< Realistic; never quite silent.
        Linear,      ///< Silent at maxDistance.
        Exponential,
        Custom,      ///< `customCurve`: x = distance / maxDistance, y = linear gain.
    };

    struct FRI_API AudioAttenuationDef
    {
        /// False leaves min/max distance to the AudioSourceComponent (v1 behaviour).
        bool         overrideSource = false;
        AudioRolloff rolloff        = AudioRolloff::Inverse;
        float        minDistance    = 1.0f;
        float        maxDistance    = 50.0f;
        float        rolloffFactor  = 1.0f;
        float        dopplerFactor  = 1.0f;
        /// Low-pass that closes with distance, 0 (off) to 1 (muffled at maxDistance).
        float airAbsorption = 0.0f;
        /// How much geometry between source and listener muffles the sound, 0 to 1.
        float occlusion         = 0.0f;
        float coneInnerDegrees  = 360.0f;
        float coneOuterDegrees  = 360.0f;
        float coneOuterGain     = 0.0f;
        std::vector<AudioCurvePoint> customCurve;

        bool operator==(const AudioAttenuationDef &) const = default;
    };

    /// What to do with a new instance when `maxInstances` are already playing.
    enum class AudioStealRule : std::uint8_t
    {
        StopOldest,
        StopQuietest,
        StopFarthest,
        RejectNew,
    };

    struct FRI_API AudioConcurrencyDef
    {
        std::uint32_t  maxInstances = 0; ///< 0 = unlimited.
        AudioStealRule rule         = AudioStealRule::StopOldest;
        float          cooldownSec  = 0.0f; ///< Minimum time between two starts.
        /// 0 (lowest) to 100. Decides who loses a voice when the engine is full.
        int priority = 50;

        bool operator==(const AudioConcurrencyDef &) const = default;
    };

    enum class AudioRetriggerMode : std::uint8_t
    {
        Off,
        Pulse,  ///< Measured from start to start (gunfire).
        Offset, ///< Measured from the end of one to the start of the next (ambience).
    };

    /// Triggers the tree again while the event plays.
    struct FRI_API AudioRetriggerDef
    {
        AudioRetriggerMode mode = AudioRetriggerMode::Off;
        AudioRange         intervalSec {1.0f, 1.0f};
        std::uint32_t      count = 0; ///< 0 = until stopped.
        /// Each trigger of a 3D event plays at a random point within this radius.
        float scatterRadius = 0.0f;

        bool operator==(const AudioRetriggerDef &) const = default;
    };

    struct FRI_API AudioSendDef
    {
        std::string bus;
        float       gainDb = 0.0f;

        bool operator==(const AudioSendDef &) const = default;
    };

    /// One authored event of an `.audiobank.json` file.
    struct FRI_API AudioBankEventDef
    {
        std::string path;           ///< e.g. "event:/SFX/Explosion"
        float       volume = 1.0f;  ///< Linear gain.
        float       pitch  = 1.0f;  ///< Playback ratio.
        bool        loop   = false; ///< Loops every clip of the tree.
        /// Decode while playing instead of up front. For music and long ambiences.
        bool        stream = false;
        std::string bus    = "bus:/SFX";

        /// v1 files store a single `clip`, read into a Clip node here.
        AudioNodeDef root;

        float fadeInSec  = 0.0f;
        float fadeOutSec = 0.05f;

        std::vector<AudioSendDef>       sends;
        std::vector<AudioModulationDef> modulations;
        AudioAttenuationDef             attenuation;
        AudioConcurrencyDef             concurrency;
        AudioRetriggerDef               retrigger;

        /// Tempo, for events played as music. 0 = unknown.
        float bpm         = 0.0f;
        int   beatsPerBar = 4;

        bool operator==(const AudioBankEventDef &) const = default;
    };

    /// Authored contents of one audio bank file.
    struct FRI_API AudioBankDefinition
    {
        std::vector<AudioBankEventDef> events;

        bool operator==(const AudioBankDefinition &) const = default;
    };

} // namespace FRIGGA_NAMESPACE
