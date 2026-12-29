#include <Frigga/Navigation/NavMesh.hpp>
#include <Frigga/Physics/ColliderDebugDraw.hpp>

#include "Frigga/ECS/Components/CharacterComponent.hpp"
#include "Frigga/ECS/Components/RigidBodyComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"
#include "Frigga/Physics/CharacterPhysics.hpp"
#include "Frigga/Physics/MeshColliderHull.hpp"
#include <Frigga/Scene/SceneLayers.hpp>

#include <algorithm>
#include <cmath>
#include <Freya/Math/Math.hpp>
#include <numbers>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        fra::Mat4 FlipYProjection(const fra::Mat4 &vulkanProjection)
        {
            fra::Mat4 projection = vulkanProjection;
            projection[1][1] *= -1.0f;
            return projection;
        }

        /// Project a segment, clipping against the near plane when one endpoint is behind.
        void DrawSegment(ImDrawList *drawList, const fra::Mat4 &viewProj, const ImVec2 &imageMin,
                         const ImVec2 &imageSize, const fra::Vec3 &a, const fra::Vec3 &b,
                         ImU32 color, float thickness)
        {
            fra::Vec4 ca = viewProj * fra::Vec4(a, 1.0f);
            fra::Vec4 cb = viewProj * fra::Vec4(b, 1.0f);
            constexpr float kNearW = 1e-4f;

            if(ca.w <= kNearW && cb.w <= kNearW)
            {
                return;
            }

            if(ca.w <= kNearW || cb.w <= kNearW)
            {
                const float t = (kNearW - ca.w) / (cb.w - ca.w);
                const fra::Vec4 clipped = ca + t * (cb - ca);
                if(ca.w <= kNearW)
                {
                    ca = clipped;
                }
                else
                {
                    cb = clipped;
                }
            }

            const float invWa = 1.0f / ca.w;
            const float invWb = 1.0f / cb.w;
            const ImVec2 sa {imageMin.x + (ca.x * invWa * 0.5f + 0.5f) * imageSize.x,
                             imageMin.y + (1.0f - (ca.y * invWa * 0.5f + 0.5f)) * imageSize.y};
            const ImVec2 sb {imageMin.x + (cb.x * invWb * 0.5f + 0.5f) * imageSize.x,
                             imageMin.y + (1.0f - (cb.y * invWb * 0.5f + 0.5f)) * imageSize.y};
            drawList->AddLine(sa, sb, color, thickness);
        }

        ImU32 ColorForMotion(BodyMotionType motion)
        {
            switch(motion)
            {
            case BodyMotionType::Static:
                return IM_COL32(80, 220, 120, 220);
            case BodyMotionType::Kinematic:
                return IM_COL32(80, 180, 255, 220);
            case BodyMotionType::Dynamic:
                return IM_COL32(255, 200, 70, 220);
            }
            return IM_COL32(255, 255, 255, 220);
        }

        ImU32 AdjustColor(ImU32 color, bool selected, bool inactive)
        {
            if(selected)
            {
                return IM_COL32(255, 230, 90, 255);
            }
            if(inactive)
            {
                const auto rgb = color & 0x00FFFFFFu;
                return rgb | (90u << 24);
            }
            return color;
        }

        void DrawBox(ImDrawList *drawList, const fra::Mat4 &model, const fra::Mat4 &viewProj,
                     const ImVec2 &imageMin, const ImVec2 &imageSize, const fra::Vec3 &halfExtents,
                     ImU32 color, float thickness)
        {
            const fra::Vec3 corners[8] = {
                {-halfExtents.x, -halfExtents.y, -halfExtents.z},
                { halfExtents.x, -halfExtents.y, -halfExtents.z},
                { halfExtents.x,  halfExtents.y, -halfExtents.z},
                {-halfExtents.x,  halfExtents.y, -halfExtents.z},
                {-halfExtents.x, -halfExtents.y,  halfExtents.z},
                { halfExtents.x, -halfExtents.y,  halfExtents.z},
                { halfExtents.x,  halfExtents.y,  halfExtents.z},
                {-halfExtents.x,  halfExtents.y,  halfExtents.z},
            };

            fra::Vec3 world[8];
            for(int i = 0; i < 8; ++i)
            {
                world[i] = fra::Vec3(model * fra::Vec4(corners[i], 1.0f));
            }

            static constexpr int edges[12][2] = {
                {0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
                {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7},
            };
            for(const auto &edge : edges)
            {
                DrawSegment(drawList, viewProj, imageMin, imageSize, world[edge[0]],
                            world[edge[1]], color, thickness);
            }
        }

        void DrawSphere(ImDrawList *drawList, const fra::Mat4 &model, const fra::Mat4 &viewProj,
                        const ImVec2 &imageMin, const ImVec2 &imageSize, float radius, ImU32 color,
                        float thickness)
        {
            constexpr int segments = 24;
            for(int axis = 0; axis < 3; ++axis)
            {
                for(int i = 0; i < segments; ++i)
                {
                    const float a0 =
                        (static_cast<float>(i) / segments) * 2.0f * std::numbers::pi_v<float>;
                    const float a1 =
                        (static_cast<float>(i + 1) / segments) * 2.0f * std::numbers::pi_v<float>;
                    fra::Vec3 p0 {};
                    fra::Vec3 p1 {};
                    if(axis == 0)
                    {
                        p0 = {0.0f, radius * std::cos(a0), radius * std::sin(a0)};
                        p1 = {0.0f, radius * std::cos(a1), radius * std::sin(a1)};
                    }
                    else if(axis == 1)
                    {
                        p0 = {radius * std::cos(a0), 0.0f, radius * std::sin(a0)};
                        p1 = {radius * std::cos(a1), 0.0f, radius * std::sin(a1)};
                    }
                    else
                    {
                        p0 = {radius * std::cos(a0), radius * std::sin(a0), 0.0f};
                        p1 = {radius * std::cos(a1), radius * std::sin(a1), 0.0f};
                    }
                    DrawSegment(drawList, viewProj, imageMin, imageSize,
                                fra::Vec3(model * fra::Vec4(p0, 1.0f)),
                                fra::Vec3(model * fra::Vec4(p1, 1.0f)), color, thickness);
                }
            }
        }

        void DrawCapsule(ImDrawList *drawList, const fra::Mat4 &model, const fra::Mat4 &viewProj,
                         const ImVec2 &imageMin, const ImVec2 &imageSize, float radius, float height,
                         ImU32 color, float thickness)
        {
            const float halfCylinder = std::max(0.5f * height, 0.001f);
            constexpr int segments   = 20;

            for(int i = 0; i < segments; ++i)
            {
                const float a0 =
                    (static_cast<float>(i) / segments) * 2.0f * std::numbers::pi_v<float>;
                const float a1 =
                    (static_cast<float>(i + 1) / segments) * 2.0f * std::numbers::pi_v<float>;
                const fra::Vec3 top0 {radius * std::cos(a0), halfCylinder, radius * std::sin(a0)};
                const fra::Vec3 top1 {radius * std::cos(a1), halfCylinder, radius * std::sin(a1)};
                const fra::Vec3 bot0 {radius * std::cos(a0), -halfCylinder, radius * std::sin(a0)};
                const fra::Vec3 bot1 {radius * std::cos(a1), -halfCylinder, radius * std::sin(a1)};

                DrawSegment(drawList, viewProj, imageMin, imageSize,
                            fra::Vec3(model * fra::Vec4(top0, 1.0f)),
                            fra::Vec3(model * fra::Vec4(top1, 1.0f)), color, thickness);
                DrawSegment(drawList, viewProj, imageMin, imageSize,
                            fra::Vec3(model * fra::Vec4(bot0, 1.0f)),
                            fra::Vec3(model * fra::Vec4(bot1, 1.0f)), color, thickness);
            }

            for(int i = 0; i < 4; ++i)
            {
                const float a = (static_cast<float>(i) / 4.0f) * 2.0f * std::numbers::pi_v<float>;
                const fra::Vec3 top {radius * std::cos(a), halfCylinder, radius * std::sin(a)};
                const fra::Vec3 bot {radius * std::cos(a), -halfCylinder, radius * std::sin(a)};
                DrawSegment(drawList, viewProj, imageMin, imageSize,
                            fra::Vec3(model * fra::Vec4(top, 1.0f)),
                            fra::Vec3(model * fra::Vec4(bot, 1.0f)), color, thickness);
            }

            for(int hemi = 0; hemi < 2; ++hemi)
            {
                const float yBase = hemi == 0 ? halfCylinder : -halfCylinder;
                const float ySign = hemi == 0 ? 1.0f : -1.0f;
                for(int plane = 0; plane < 2; ++plane)
                {
                    // Half circle from rim to rim through the pole (a = pi/2).
                    for(int i = 0; i < segments / 2; ++i)
                    {
                        const float a0 =
                            (static_cast<float>(i) / (segments / 2)) * std::numbers::pi_v<float>;
                        const float a1 = (static_cast<float>(i + 1) / (segments / 2)) *
                                         std::numbers::pi_v<float>;
                        const float side0 = radius * std::cos(a0);
                        const float side1 = radius * std::cos(a1);
                        const float y0    = yBase + ySign * radius * std::sin(a0);
                        const float y1    = yBase + ySign * radius * std::sin(a1);

                        const fra::Vec3 p0 = plane == 0 ? fra::Vec3 {side0, y0, 0.0f}
                                                        : fra::Vec3 {0.0f, y0, side0};
                        const fra::Vec3 p1 = plane == 0 ? fra::Vec3 {side1, y1, 0.0f}
                                                        : fra::Vec3 {0.0f, y1, side1};
                        DrawSegment(drawList, viewProj, imageMin, imageSize,
                                    fra::Vec3(model * fra::Vec4(p0, 1.0f)),
                                    fra::Vec3(model * fra::Vec4(p1, 1.0f)), color, thickness);
                    }
                }
            }
        }

        void DrawMeshHull(ImDrawList *drawList, const fra::Mat4 &model, const fra::Mat4 &viewProj,
                          const ImVec2 &imageMin, const ImVec2 &imageSize, const ConvexHull &hull,
                          ImU32 color, float thickness)
        {
            for(const auto &[a, b] : hull.edges)
            {
                DrawSegment(drawList, viewProj, imageMin, imageSize,
                            fra::Vec3(model * fra::Vec4(a, 1.0f)),
                            fra::Vec3(model * fra::Vec4(b, 1.0f)), color, thickness);
            }
        }
    } // namespace

    void ColliderDebugDraw::DrawNavMesh(ImDrawList *drawList, const NavMesh &mesh,
                                        const fra::Mat4 &view, const fra::Mat4 &projection,
                                        const ImVec2 &imageMin, const ImVec2 &imageSize)
    {
        std::vector<fra::Vec3> vertices;
        std::vector<int> counts;
        std::vector<std::uint8_t> boundary;
        mesh.CollectPolygons(vertices, counts, boundary);
        const auto vp = FlipYProjection(projection) * view;

        // Translucent faces show where the agent can stand. Outlines are drawn only on the
        // border of the mesh, so seams between walkable polygons stay out of the picture.
        constexpr ImU32 kFill    = IM_COL32(40, 224, 184, 70);
        constexpr ImU32 kOutline = IM_COL32(40, 224, 184, 150);
        constexpr float kNearW   = 1e-4f;

        std::vector<fra::Vec4> clip;
        std::vector<fra::Vec4> clipped;
        std::vector<ImVec2> points;
        std::size_t first = 0;
        for(const int count: counts)
        {
            // Clip the polygon against the near plane (Sutherland-Hodgman on w), so faces that
            // straddle the camera are kept instead of vanishing.
            clip.clear();
            for(int k = 0; k < count; ++k)
            {
                clip.push_back(vp * fra::Vec4(vertices[first + static_cast<std::size_t>(k)], 1.0f));
            }

            clipped.clear();
            for(std::size_t k = 0; k < clip.size(); ++k)
            {
                const fra::Vec4 &a = clip[k];
                const fra::Vec4 &b = clip[(k + 1) % clip.size()];
                const float da     = a.w - kNearW;
                const float db     = b.w - kNearW;
                if(da >= 0.0f)
                {
                    clipped.push_back(a);
                }
                if((da >= 0.0f) != (db >= 0.0f))
                {
                    const float t = da / (da - db);
                    clipped.push_back(a + t * (b - a));
                }
            }
            if(clipped.size() >= 3)
            {
                points.clear();
                for(const auto &c: clipped)
                {
                    const float invW = 1.0f / c.w;
                    points.push_back(
                        {imageMin.x + (c.x * invW * 0.5f + 0.5f) * imageSize.x,
                         imageMin.y + (1.0f - (c.y * invW * 0.5f + 0.5f)) * imageSize.y});
                }
                drawList->AddConvexPolyFilled(points.data(), static_cast<int>(points.size()),
                                              kFill);
            }

            for(int k = 0; k < count; ++k)
            {
                if(boundary[first + static_cast<std::size_t>(k)] == 0)
                {
                    continue;
                }
                DrawSegment(drawList, vp, imageMin, imageSize,
                            vertices[first + static_cast<std::size_t>(k)],
                            vertices[first + static_cast<std::size_t>((k + 1) % count)],
                            kOutline, 1.0f);
            }
            first += static_cast<std::size_t>(count);
        }
    }

    void ColliderDebugDraw::Draw(ImDrawList *drawList, const skr::Arc<fr::Registry> &registry,
                                 const skr::Arc<PrimitiveMeshFactory> & /*primitives*/,
                                 const fra::Mat4 &view, const fra::Mat4 &vulkanProjection,
                                 const ImVec2 &imageMin, const ImVec2 &imageSize,
                                 fr::Entity selectedEntity,
                                 const skr::Arc<IPhysicsWorld> &physicsWorld,
                                 bool dimInactiveBodies,
                                 const skr::Arc<UserComponentRegistry> &userComponents,
                                 bool selectedOnly)
    {
        if(drawList == nullptr || imageSize.x < 1.0f || imageSize.y < 1.0f)
        {
            return;
        }

        const fra::Mat4 proj     = FlipYProjection(vulkanProjection);
        const fra::Mat4 viewProj = proj * view;

        registry->CreateMutation()->Each(
            [&](fr::Entity entity, TransformComponent &, RigidBodyComponent &rigidBody) {
                if((selectedOnly && entity != selectedEntity) ||
                   SceneLayers::IsHidden(*registry, entity))
                {
                    return;
                }
                // Characters are drawn in their own pass below (feet on the entity position).
                if(registry->HasComponent<CharacterComponent>(entity))
                {
                    return;
                }
                const bool selected = entity == selectedEntity;
                // Static/Kinematic are never "active" in Jolt — only dim sleeping Dynamics.
                bool inactive = false;
                if(dimInactiveBodies && physicsWorld && rigidBody.body.IsValid() &&
                   rigidBody.motion == BodyMotionType::Dynamic)
                {
                    inactive = !physicsWorld->IsBodyActive(rigidBody.body);
                }

                const ImU32 color =
                    AdjustColor(ColorForMotion(rigidBody.motion), selected, inactive);
                const float thickness = selected ? 3.0f : 1.5f;
                fra::Mat4 model       = TransformUtil::GetWorldMatrix(*registry, entity);
                if(rigidBody.centerOffset.x != 0.0f || rigidBody.centerOffset.y != 0.0f ||
                   rigidBody.centerOffset.z != 0.0f)
                {
                    model = model * fra::Translate(fra::Mat4(1.0f), rigidBody.centerOffset);
                }

                switch(rigidBody.shape)
                {
                case ColliderShape::Box:
                    DrawBox(drawList, model, viewProj, imageMin, imageSize, rigidBody.halfExtents,
                            color, thickness);
                    break;
                case ColliderShape::Sphere:
                    DrawSphere(drawList, model, viewProj, imageMin, imageSize, rigidBody.radius,
                               color, thickness);
                    break;
                case ColliderShape::Capsule:
                {
                    // Same scaling as JoltPhysicsWorld::CreateBody: the caps stay spherical under
                    // non-uniform scale, so the scale goes into the dimensions, not the matrix.
                    const auto pose = TransformUtil::Decompose(model);
                    const float radius =
                        std::max(rigidBody.radius * std::max(pose.scale.x, pose.scale.z), 0.001f);
                    const float height = rigidBody.height * pose.scale.y;
                    const fra::Mat4 unscaled =
                        fra::Translate(fra::Mat4(1.0f), pose.position) * fra::ToMat4(pose.rotation);
                    DrawCapsule(drawList, unscaled, viewProj, imageMin, imageSize, radius, height,
                                color, thickness);
                    break;
                }
                case ColliderShape::Mesh:
                    DrawMeshHull(drawList, model, viewProj, imageMin, imageSize,
                                 *MeshColliderHull(*registry, entity, rigidBody.body.IsValid()), color,
                                 thickness);
                    break;
                }
            });

        // CharacterComponent capsule: unlike a rigid body it is not centred on the entity. Physics
        // puts the feet on the entity position, so the centre is lifted by half the cylinder plus
        // the radius (CapsuleCenterLocalFromDesc), then offset by centerOffset.
        registry->CreateMutation()->Each([&](fr::Entity entity, TransformComponent &,
                                             CharacterComponent &character,
                                             RigidBodyComponent &rigidBody) {
            if((selectedOnly && entity != selectedEntity) ||
               SceneLayers::IsHidden(*registry, entity))
            {
                return;
            }
            const auto pose = TransformUtil::GetWorldPose(*registry, entity);
            const auto desc = MakeCharacterDesc(rigidBody, character, pose.position, pose.rotation,
                                                0);
            const fra::Vec3 center =
                pose.position + pose.rotation * CapsuleCenterLocalFromDesc(desc);
            const fra::Mat4 model = fra::Translate(fra::Mat4(1.0f), center) *
                                    fra::ToMat4(pose.rotation);
            const bool selected   = entity == selectedEntity;
            const ImU32 color     = AdjustColor(IM_COL32(220, 120, 255, 220), selected, false);
            const float thickness = selected ? 3.0f : 1.5f;
            DrawCapsule(drawList, model, viewProj, imageMin, imageSize, desc.radius, desc.height,
                        color, thickness);
        });

        // A legacy CharacterController with a RigidBody is drawn as the capsule above; only a
        // controller without a body gets a ghost capsule here.
        if(userComponents)
        {
            const auto ops = userComponents->Find(kCharacterControllerTypeId);
            if(ops && ops->forEachEntity && ops->toInstance)
            {
                ops->forEachEntity(*registry, [&](fr::Entity entity) {
                    if((selectedOnly && entity != selectedEntity) ||
                       !registry->HasComponent<TransformComponent>(entity))
                    {
                        return;
                    }
                    // Linked RigidBody already drawn above (as a character capsule or a body).
                    if(registry->HasComponent<RigidBodyComponent>(entity))
                    {
                        return;
                    }
                    UserComponentInstance instance {};
                    if(!ops->toInstance(*registry, entity, instance))
                    {
                        return;
                    }
                    const auto desc     = CharacterDescFromInstance(instance);
                    const bool selected = entity == selectedEntity;
                    const ImU32 color =
                        AdjustColor(IM_COL32(220, 120, 255, 220), selected, false);
                    const float thickness = selected ? 3.0f : 1.5f;
                    const float radius    = std::max(desc.radius, 0.001f);
                    const auto pose       = TransformUtil::GetWorldPose(*registry, entity);
                    const fra::Vec3 center =
                        pose.position + pose.rotation * CapsuleCenterLocalFromDesc(desc);
                    fra::Mat4 model = fra::Translate(fra::Mat4(1.0f), center);
                    model           = model * fra::ToMat4(pose.rotation);
                    DrawCapsule(drawList, model, viewProj, imageMin, imageSize, radius, desc.height,
                                color, thickness);
                });
            }
        }
    }

} // namespace FRIGGA_NAMESPACE
