#pragma once

#include <Freya/Core/Window.hpp>

namespace EditorWindowLayout
{
    /// Keeps a windowed window at the same apparent size as at 100% display scale: resizes it
    /// when the scale differs from the one last applied. Cheap; call every frame.
    void SyncDisplayScale(fra::Window &window);

    /// Turns the window into a centered, borderless splash screen.
    void BeginSplash(fra::Window &window);

    /// Undoes BeginSplash (no-op without one).
    void EndSplash(fra::Window &window);

    /// Saves current window bounds and maximizes for the editor session.
    void PrepareForEditor(fra::Window &window);

    /// Restores bounds saved by PrepareForEditor (no-op if fullscreen or nothing saved).
    void RestoreForHome(fra::Window &window);
} // namespace EditorWindowLayout
