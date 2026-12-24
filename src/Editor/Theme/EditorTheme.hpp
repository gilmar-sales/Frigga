#pragma once

enum class EditorTheme
{
    PhantomDark  = 0,
    PhantomLight = 1,
    Dark         = 2,
    Light        = 3,
    Classic      = 4,
    Default      = PhantomDark
};

/// Applies palette and metrics, scaled by the current ImGuiIO::FontGlobalScale.
void ApplyTheme(EditorTheme theme);

/// Re-applies the last theme after a display scale change (no-op before the first ApplyTheme).
void ReapplyTheme();
