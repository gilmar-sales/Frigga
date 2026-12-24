#pragma once

/// Carbon themes. The values are persisted as `themeIndex` in preferences.json.
enum class EditorTheme
{
    Gray100 = 0,
    White   = 1,
    Gray90  = 2,
    Gray10  = 3,
    Default = Gray100
};

/// Applies palette and metrics, scaled by the current ImGuiIO::FontGlobalScale.
void ApplyTheme(EditorTheme theme);

/// Re-applies the last theme after a display scale change (no-op before the first ApplyTheme).
void ReapplyTheme();
