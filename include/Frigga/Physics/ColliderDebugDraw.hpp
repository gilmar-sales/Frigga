#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Asset/PrimitiveMeshFactory.hpp"
#include "Frigga/ECS/UserComponentRegistry.hpp"
#include "Frigga/Physics/IPhysicsWorld.hpp"

#include <Freyr/Freyr.hpp>
#include <Freya/Math/Math.hpp>
#include <imgui.h>

namespace FRIGGA_NAMESPACE
{

    class FRI_API ColliderDebugDraw
    {
      public:
        static void DrawNavMesh(ImDrawList *drawList, const class NavMesh &mesh,
                                const fra::Mat4 &view, const fra::Mat4 &projection,
                                const ImVec2 &imageMin, const ImVec2 &imageSize);

        /// @p selectedOnly outlines just the collider of @p selectedEntity.
        static void Draw(ImDrawList *drawList, const skr::Arc<fr::Registry> &registry,
                         const skr::Arc<PrimitiveMeshFactory> &primitives, const fra::Mat4 &view,
                         const fra::Mat4 &vulkanProjection, const ImVec2 &imageMin,
                         const ImVec2 &imageSize,
                         fr::Entity selectedEntity = static_cast<fr::Entity>(-1),
                         const skr::Arc<IPhysicsWorld> &physicsWorld = {},
                         bool dimInactiveBodies = false,
                         const skr::Arc<UserComponentRegistry> &userComponents = {},
                         bool selectedOnly = false);
    };

} // namespace FRIGGA_NAMESPACE
