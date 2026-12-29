#pragma once

#include <Frigga/Export.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    struct FRI_API AudioEventInstance
    {
        std::uint64_t id = 0;

        [[nodiscard]] bool IsValid() const
        {
            return id != 0;
        }
    };

    struct FRI_API AudioBusHandle
    {
        std::uint64_t id = 0;

        [[nodiscard]] bool IsValid() const
        {
            return id != 0;
        }
    };

    struct FRI_API AudioVcaHandle
    {
        std::uint64_t id = 0;

        [[nodiscard]] bool IsValid() const
        {
            return id != 0;
        }
    };

    struct FRI_API AudioEventInfo
    {
        std::string path;
        float       minDurationSec = 0.0f;
        float       maxDurationSec = 0.0f;
        std::vector<std::string> parameters;
        float                    bpm         = 0.0f; ///< Authored tempo; 0 = unknown.
        int                      beatsPerBar = 4;
    };

    struct FRI_API AudioBusInfo
    {
        std::string path;
        float       volume = 1.0f;
        bool        muted  = false;
    };

    struct FRI_API AudioVcaInfo
    {
        std::string path;
        float       volume = 1.0f;
    };

    struct FRI_API AudioClipTrim
    {
        float startSec = 0.0f;
        float endSec   = 0.0f;
    };

    struct FRI_API WaveformData
    {
        std::vector<float> peaks;
        float              durationSec = 0.0f;
        int                sampleRate  = 0;
        int                channels    = 0;
    };

    /// Boundary of the music clock an action waits for.
    enum class AudioSync : std::uint8_t
    {
        Immediate,
        Beat,
        Bar,
    };

    struct FRI_API AudioBeat
    {
        int  bar  = 0; ///< From 0, since the clock started.
        int  beat = 0; ///< From 0, within the bar.
    };

    struct FRI_API AudioBusMeter
    {
        std::string path;
        float       peakLeft  = 0.0f; ///< Linear, post-fader, with the engine's meter decay.
        float       peakRight = 0.0f;
        float       rms       = 0.0f;
        float       duckDb    = 0.0f; ///< Current ducking, 0 or negative.
        float       gainReductionDb = 0.0f; ///< Of the bus's compressors and limiters.
    };

    struct FRI_API AudioVoiceInfo
    {
        std::uint64_t instance = 0;
        std::string   eventPath;
        std::string   clip;
        std::string   bus;
        float         timeSec   = 0.0f;
        float         gain      = 0.0f; ///< Final estimate, distance included.
        float         distance  = 0.0f; ///< To the listener; 0 for 2D.
        bool          is3D      = false;
        bool          isVirtual = false;
        bool          paused    = false;
    };

    struct FRI_API AudioEngineStats
    {
        std::uint32_t realVoices    = 0;
        std::uint32_t virtualVoices = 0;
        std::uint32_t instances     = 0;
        std::uint32_t stolen        = 0; ///< Since the engine started.
        std::uint32_t rejected      = 0; ///< By concurrency, since the engine started.
        std::uint32_t sampleRate    = 0;
        /// Time spent mixing over the time the block lasts, smoothed. 1 means dropouts.
        float dspLoad = 0.0f;
    };

} // namespace FRIGGA_NAMESPACE
