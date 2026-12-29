#pragma once

#include <imgui.h>

/// Vertical level fader on the scale of editorassets::FaderPosition. Drags relative to where it
/// was grabbed, with a detent at 0 dB; Shift drags finely, a double-click resets to 0 dB and
/// Ctrl+click types a value. True when @p db changed.
bool AudioFader(const char *id, float &db, ImVec2 size);
