#pragma once

#include "Editor/Diagnostics/FrameStatsHistory.hpp"

#include <Freya/Asset/TexturePool.hpp>
#include <Freya/Core/LightService.hpp>
#include <Frigga/Frigga.hpp>

#include <imgui.h>

#include <cstdint>
#include <vector>

/// Frame statistics: a toolbar button that keeps frame, CPU and GPU times visible, and a details
/// panel over the top-right corner of the viewport image, closed until that button is clicked.
class FrameStatsOverlay
{
  public:
    FrameStatsOverlay(skr::Arc<diagnostics::FrameStatsHistory> history,
                      skr::Arc<fra::Renderer> renderer, skr::Arc<fr::Registry> registry,
                      skr::Arc<fra::TexturePool> textures, skr::Arc<fra::LightService> lights);

    /// Right-aligned in the current toolbar row. Call every frame: it also refreshes the numbers.
    void DrawToolbarButton();

    /// Details, when open. Call after the viewport image, in the same window.
    void Draw(const ImVec2 &imageMin, const ImVec2 &imageSize, std::uint32_t renderWidth,
              std::uint32_t renderHeight);

    /// Refresh the numbers and forget the last rectangle (new Play session).
    void Reset();

    /// True when a screen position is over the overlay as last drawn.
    [[nodiscard]] bool Contains(const ImVec2 &screen) const;

  private:
    void refresh();
    void drawTimings();
    void drawGpuPasses();
    void drawScene(std::uint32_t renderWidth, std::uint32_t renderHeight);
    void drawCpuCulling();

    skr::Arc<diagnostics::FrameStatsHistory> mHistory;
    skr::Arc<fra::Renderer>                  mRenderer;
    skr::Arc<fr::Registry>                   mRegistry;
    skr::Arc<fra::TexturePool>               mTextures;
    skr::Arc<fra::LightService>              mLights;

    diagnostics::FrameStatsHistory::Summary mSummary;
    fra::FrameGpuTimingSample               mGpu {};
    fra::GpuMemoryBudget                    mMemory {};
    std::vector<float>                      mFrameTimes;
    std::size_t                             mEntities     = 0;
    float                                   mRefreshTimer = 0.0f;
    bool                                    mExpanded     = false;
    ImVec2                                  mRectMin {};
    ImVec2                                  mRectMax {};
};
