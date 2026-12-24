#pragma once

#include "../Preferences/EditorPreferences.hpp"

#include <Freya/WindowOptions.hpp>
#include <Frigga/Frigga.hpp>

#include <optional>

/// Settings of this Editor installation. What belongs to a project is in ProjectSettingsLayer.
class PreferencesLayer: public fg::Layer
{
  public:
    PreferencesLayer(const skr::Arc<fra::Window> &window,
                     const skr::Arc<fra::Renderer> &renderer,
                     const skr::Arc<fra::WindowOptions> &freyaOptions,
                     const skr::Arc<EditorPreferences> &preferences)
        : fg::Layer("Preferences"),
          mWindow(window),
          mRenderer(renderer),
          mFreyaOptions(freyaOptions),
          mPreferences(preferences)
    {
    }

    ~PreferencesLayer() = default;

    void onUpdate() override;
    void onGui() override;

    static bool IsOpen;

  private:
    void drawDisplayTab();
    void drawAppearanceTab();
    void persist();
    void applyTheme(int themeIndex) const;
    void applyPendingGraphics();

    skr::Arc<fra::Window>        mWindow;
    skr::Arc<fra::Renderer>      mRenderer;
    skr::Arc<fra::WindowOptions> mFreyaOptions;
    skr::Arc<EditorPreferences>  mPreferences;
    /// Recreates the UI pipeline, so it runs in onUpdate, never mid-ImGui.
    std::optional<bool> mPendingVSync;
};
