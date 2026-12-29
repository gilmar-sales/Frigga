#pragma once

#include <Frigga/Export.hpp>

#include <algorithm>
#include <cmath>

namespace FRIGGA_NAMESPACE
{

    /// Gains at or below this are treated as silence.
    inline constexpr float kSilenceDb = -80.0f;

    [[nodiscard]] inline float DbToGain(float db)
    {
        return db <= kSilenceDb ? 0.0f : std::pow(10.0f, db / 20.0f);
    }

    [[nodiscard]] inline float GainToDb(float gain)
    {
        return gain <= 0.0001f ? kSilenceDb : std::max(kSilenceDb, 20.0f * std::log10(gain));
    }

    [[nodiscard]] inline float SemitonesToRatio(float semitones)
    {
        return std::exp2(semitones / 12.0f);
    }

} // namespace FRIGGA_NAMESPACE
