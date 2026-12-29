#pragma once

#include "Editor/Assets/AudioMixerEdit.hpp"

#include <imgui.h>

/// What a stereo meter shows: linear levels from the engine plus the holds kept by the editor.
struct AudioMeterState
{
    float                   peakLeft  = 0.0f;
    float                   peakRight = 0.0f;
    float                   rms       = 0.0f;
    editorassets::MeterHold holdLeft;
    editorassets::MeterHold holdRight;
};

/// Stereo peak bars with RMS line, peak hold and latched clip lights, on the fader scale.
/// Clicking it clears the clip lights. @p grip matches the fader's end padding.
void AudioMeter(const char *id, AudioMeterState &state, ImVec2 size);
