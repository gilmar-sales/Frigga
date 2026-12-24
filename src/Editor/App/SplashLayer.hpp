#pragma once

#include <Frigga/Core/LayerStack.hpp>

#include "ProjectSession.hpp"

struct ImTextureData;

/// Splash screen shown while a project loads; it also drives the load stages.
class SplashLayer: public fg::Layer
{
  public:
    explicit SplashLayer(skr::Arc<ProjectSession> session);

    void onUpdate() override;
    void onGui() override;

  private:
    skr::Arc<ProjectSession> mSession;
    /// Owned by ImGui's texture list once registered; released by the backend at shutdown.
    ImTextureData *mLogo = nullptr;
    /// Frames drawn since the last stage ran.
    int mFramesDrawn = 0;
};
