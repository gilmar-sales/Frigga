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

} // namespace FRIGGA_NAMESPACE
