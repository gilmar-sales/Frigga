#pragma once

#include <Frigga/Export.hpp>

#include <Freyr/Freyr.hpp>
#include <Freya/Math/Math.hpp>
#include <imgui.h>

#include <optional>

namespace FRIGGA_NAMESPACE
{

    class FRI_API AudioDebugDraw
    {
      public:
        /// Icon billboards for AudioSource (speaker) and AudioListener (mic).
        static void Draw(ImDrawList *drawList, const skr::Arc<fr::Registry> &registry,
                         const fra::Mat4 &view, const fra::Mat4 &vulkanProjection,
                         const ImVec2 &imageMin, const ImVec2 &imageSize,
                         fr::Entity selectedEntity = static_cast<fr::Entity>(-1));

        /// Closest audio gizmo under the mouse within `pixelRadius`, or nullopt.
        static std::optional<fr::Entity> HitTest(const skr::Arc<fr::Registry> &registry,
                                                 const fra::Mat4 &view,
                                                 const fra::Mat4 &vulkanProjection,
                                                 const ImVec2 &imageMin, const ImVec2 &imageSize,
                                                 const ImVec2 &mouse, float pixelRadius = 16.0f);
    };

} // namespace FRIGGA_NAMESPACE
