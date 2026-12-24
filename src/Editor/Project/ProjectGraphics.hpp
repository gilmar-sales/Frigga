#pragma once

#include "Editor/Preferences/EditorPreferences.hpp"

#include <Frigga/Graphics/GraphicsConfig.hpp>

/**
 * The open project's graphics.json owns how the game looks. The Editor renders with a working
 * copy of those values in its preferences, so the viewport matches the game. The game window
 * settings (size, VSync, fullscreen, frame count) stay in graphics.json only: the preferences
 * fields of the same name describe the Editor's own window.
 */
namespace ProjectGraphics
{
    /// Copies the rendering settings of @p config into the Editor's working copy.
    void Apply(const fg::GraphicsConfig &config, GraphicsPreferences &graphics);

    /// Writes the working copy's rendering settings back into @p config.
    void Capture(const GraphicsPreferences &graphics, fg::GraphicsConfig &config);

    /// Upgrades a version 1 file, taking the fields it did not have from the working copy.
    /// Returns false when @p config is already current.
    bool Upgrade(const GraphicsPreferences &graphics, fg::GraphicsConfig &config);
} // namespace ProjectGraphics
