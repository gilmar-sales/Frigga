#pragma once

#include "Editor/Diagnostics/FrameStatsHistory.hpp"

#include <Freya/Asset/TexturePool.hpp>
#include <Freya/Core/LightService.hpp>
#include <Frigga/Frigga.hpp>

#include <imgui.h>

#include <cstdint>
#include <vector>

/// Collapsible frame statistics drawn over the top-left corner of a viewport image.
/// The header keeps frame, CPU and GPU times visible while collapsed.
class FrameStatsOverlay
{
  public:
    FrameStatsOverlay(skr::Arc<diagnostics::FrameStatsHistory> history,
                      skr::Arc<fra::Renderer> renderer, skr::Arc<fr::Registry> registry,
                      skr::Arc<fra::TexturePool> textures, skr::Arc<fra::LightService> lights);

    /// Call after the viewport image, in the same window.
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
    ImVec2                                  mRectMin {};
    ImVec2                                  mRectMax {};
};
