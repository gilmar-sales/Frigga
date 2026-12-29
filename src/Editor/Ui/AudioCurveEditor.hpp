#pragma once

#include "Frigga/Audio/AudioBankDefinition.hpp"

#include <functional>
#include <vector>

namespace EditorAudioUi
{
    struct CurveAxis
    {
        const char *label;
        const char *unit;
        float min;
        float max;
        bool logarithmic = false;
    };

    /// Curve with draggable points: double-click adds one, right-click removes it.
    bool CurveEditor(const char *id, std::vector<fg::AudioCurvePoint> &curve, const CurveAxis &x,
                     const CurveAxis &y, float height);

    /// The same frame and axes around a read-only function.
    void CurvePlot(const char *id, const std::function<float(float)> &function, const CurveAxis &x,
                   const CurveAxis &y, float height);
} // namespace EditorAudioUi
