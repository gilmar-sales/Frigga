#include <Frigga/Editor/LightDebugDraw.hpp>

#include "Frigga/ECS/Components/LightComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"
#include "Frigga/Editor/EditorIconBillboard.hpp"
#include <Frigga/Scene/SceneLayers.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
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

        bool Project(const fra::Vec3 &world, const fra::Mat4 &viewProj, const ImVec2 &imageMin,
                     const ImVec2 &imageSize, ImVec2 &out)
        {
            const fra::Vec4 clip = viewProj * fra::Vec4(world, 1.0f);
            if(clip.w <= 1e-4f)
            {
                return false;
            }

            const float invW = 1.0f / clip.w;
            const float ndcX = clip.x * invW;
            const float ndcY = clip.y * invW;
            out.x            = imageMin.x + (ndcX * 0.5f + 0.5f) * imageSize.x;
            out.y            = imageMin.y + (1.0f - (ndcY * 0.5f + 0.5f)) * imageSize.y;
            return true;
        }

        void DrawSegment(ImDrawList *drawList, const fra::Mat4 &viewProj, const ImVec2 &imageMin,
                         const ImVec2 &imageSize, const fra::Vec3 &a, const fra::Vec3 &b,
                         ImU32 color, float thickness = 1.5f)
        {
            ImVec2 sa {};
            ImVec2 sb {};
            if(!Project(a, viewProj, imageMin, imageSize, sa) ||
               !Project(b, viewProj, imageMin, imageSize, sb))
            {
                return;
            }
            drawList->AddLine(sa, sb, color, thickness);
        }

        ImU32 ColorFromLight(const fra::Vec3 &color, bool selected)
        {
            const int r = static_cast<int>(std::clamp(color.x, 0.0f, 1.0f) * 255.0f);
            const int g = static_cast<int>(std::clamp(color.y, 0.0f, 1.0f) * 255.0f);
            const int b = static_cast<int>(std::clamp(color.z, 0.0f, 1.0f) * 255.0f);
            return IM_COL32(r, g, b, selected ? 255 : 220);
        }

        void DrawCross(ImDrawList *drawList, const fra::Mat4 &viewProj, const ImVec2 &imageMin,
                       const ImVec2 &imageSize, const fra::Vec3 &center, float size, ImU32 color,
                       float thickness)
        {
            DrawSegment(drawList, viewProj, imageMin, imageSize, center + fra::Vec3 {-size, 0, 0},
                        center + fra::Vec3 {size, 0, 0}, color, thickness);
            DrawSegment(drawList, viewProj, imageMin, imageSize, center + fra::Vec3 {0, -size, 0},
                        center + fra::Vec3 {0, size, 0}, color, thickness);
            DrawSegment(drawList, viewProj, imageMin, imageSize, center + fra::Vec3 {0, 0, -size},
                        center + fra::Vec3 {0, 0, size}, color, thickness);
        }

        void DrawCircle(ImDrawList *drawList, const fra::Mat4 &viewProj, const ImVec2 &imageMin,
                        const ImVec2 &imageSize, const fra::Vec3 &center, const fra::Vec3 &axisX,
                        const fra::Vec3 &axisY, float radius, ImU32 color, float thickness,
                        int segments = 24)
        {
            for(int i = 0; i < segments; ++i)
            {
                const float a0 =
                    (static_cast<float>(i) / segments) * 2.0f * std::numbers::pi_v<float>;
                const float a1 =
                    (static_cast<float>(i + 1) / segments) * 2.0f * std::numbers::pi_v<float>;
                const fra::Vec3 p0 =
                    center + axisX * (std::cos(a0) * radius) + axisY * (std::sin(a0) * radius);
                const fra::Vec3 p1 =
                    center + axisX * (std::cos(a1) * radius) + axisY * (std::sin(a1) * radius);
                DrawSegment(drawList, viewProj, imageMin, imageSize, p0, p1, color, thickness);
            }
        }

        void DrawCone(ImDrawList *drawList, const fra::Mat4 &viewProj, const ImVec2 &imageMin,
                      const ImVec2 &imageSize, const fra::Vec3 &origin, const fra::Vec3 &direction,
                      float length, float angleRad, ImU32 color, float thickness)
        {
            const fra::Vec3 dir = fra::Normalize(direction);
            fra::Vec3 up        = std::abs(dir.y) < 0.99f ? fra::Vec3 {0, 1, 0} : fra::Vec3 {1, 0, 0};
            const fra::Vec3 right = fra::Normalize(fra::Cross(dir, up));
            up                    = fra::Normalize(fra::Cross(right, dir));

            const float radius = length * std::tan(angleRad);
            const fra::Vec3 tip  = origin;
            const fra::Vec3 base = origin + dir * length;

            constexpr int spokes = 8;
            for(int i = 0; i < spokes; ++i)
            {
                const float a =
                    (static_cast<float>(i) / spokes) * 2.0f * std::numbers::pi_v<float>;
                const fra::Vec3 edge =
                    base + right * (std::cos(a) * radius) + up * (std::sin(a) * radius);
                DrawSegment(drawList, viewProj, imageMin, imageSize, tip, edge, color, thickness);
            }
            DrawCircle(drawList, viewProj, imageMin, imageSize, base, right, up, radius, color,
                       thickness);
        }

        void DrawRect(ImDrawList *drawList, const fra::Mat4 &viewProj, const ImVec2 &imageMin,
                      const ImVec2 &imageSize, const fra::Vec3 &center, const fra::Vec3 &normal,
                      const fra::Vec3 &tangent, float halfWidth, float halfHeight, ImU32 color,
                      float thickness)
        {
            const fra::Vec3 n = fra::Normalize(normal);
            fra::Vec3 t       = tangent - n * fra::Dot(tangent, n);
            if(fra::Dot(t, t) < 1e-8f)
            {
                const fra::Vec3 up =
                    std::abs(n.y) < 0.99f ? fra::Vec3 {0, 1, 0} : fra::Vec3 {1, 0, 0};
                t = fra::Cross(up, n);
            }
            t                   = fra::Normalize(t);
            const fra::Vec3 bit = fra::Normalize(fra::Cross(n, t));

            const fra::Vec3 c0 = center + t * halfWidth + bit * halfHeight;
            const fra::Vec3 c1 = center - t * halfWidth + bit * halfHeight;
            const fra::Vec3 c2 = center - t * halfWidth - bit * halfHeight;
            const fra::Vec3 c3 = center + t * halfWidth - bit * halfHeight;

            DrawSegment(drawList, viewProj, imageMin, imageSize, c0, c1, color, thickness);
            DrawSegment(drawList, viewProj, imageMin, imageSize, c1, c2, color, thickness);
            DrawSegment(drawList, viewProj, imageMin, imageSize, c2, c3, color, thickness);
            DrawSegment(drawList, viewProj, imageMin, imageSize, c3, c0, color, thickness);
            DrawSegment(drawList, viewProj, imageMin, imageSize, center, center + n * 0.35f, color,
                        thickness);
        }

        void DrawLightGizmo(ImDrawList *drawList, const fra::Mat4 &viewProj, const ImVec2 &imageMin,
                            const ImVec2 &imageSize, const TransformComponent &transform,
                            const LightComponent &light, bool selected)
        {
            const ImU32 color     = ColorFromLight(light.color, selected);
            const float thickness = selected ? 3.0f : 1.75f;
            const fra::Vec3 pos   = transform.position;
            const fra::Vec3 direction =
                fra::Normalize(transform.rotation * fra::Vec3 {0.0f, 0.0f, -1.0f});
            const fra::Vec3 safeDir =
                fra::Dot(direction, direction) > 1e-6f ? direction : fra::Vec3 {0.0f, -1.0f, 0.0f};
            const fra::Vec3 tangent = transform.rotation * fra::Vec3 {1.0f, 0.0f, 0.0f};

            DrawCross(drawList, viewProj, imageMin, imageSize, pos, selected ? 0.28f : 0.2f, color,
                      thickness);

            if(selected)
            {
                ImVec2 screen {};
                if(Project(pos, viewProj, imageMin, imageSize, screen))
                {
                    drawList->AddCircle(screen, EditorIconBillboard::Dpi(10.0f),
                                        IM_COL32(255, 220, 80, 220), 16,
                                        EditorIconBillboard::Dpi(1.5f));
                }
            }

            switch(light.type)
            {
            case fra::LightType::Point:
            {
                const float ring = std::min(light.radius * 0.15f, 1.5f);
                DrawCircle(drawList, viewProj, imageMin, imageSize, pos, {1, 0, 0}, {0, 1, 0}, ring,
                           color, thickness);
                DrawCircle(drawList, viewProj, imageMin, imageSize, pos, {1, 0, 0}, {0, 0, 1}, ring,
                           color, thickness);
                DrawCircle(drawList, viewProj, imageMin, imageSize, pos, {0, 1, 0}, {0, 0, 1}, ring,
                           color, thickness);
                break;
            }
            case fra::LightType::Directional:
                DrawSegment(drawList, viewProj, imageMin, imageSize, pos, pos + safeDir * 2.0f,
                            color, thickness + 0.5f);
                break;
            case fra::LightType::Spot:
            {
                const float length = std::clamp(light.radius * 0.25f, 0.75f, 3.0f);
                DrawCone(drawList, viewProj, imageMin, imageSize, pos, safeDir, length,
                         fra::Radians(std::max(light.outerAngleDegrees, 1.0f)), color, thickness);
                break;
            }
            case fra::LightType::Area:
                DrawRect(drawList, viewProj, imageMin, imageSize, pos, safeDir, tangent,
                         std::max(light.halfWidth, 0.01f), std::max(light.halfHeight, 0.01f), color,
                         thickness);
                break;
            }
        }
    } // namespace

    void LightDebugDraw::Draw(ImDrawList *drawList, const skr::Arc<fr::Registry> &registry,
                              const fra::Mat4 &view, const fra::Mat4 &vulkanProjection,
                              const ImVec2 &imageMin, const ImVec2 &imageSize,
                              fr::Entity selectedEntity)
    {
        if(drawList == nullptr || imageSize.x < 1.0f || imageSize.y < 1.0f)
        {
            return;
        }

        const fra::Mat4 viewProj = FlipYProjection(vulkanProjection) * view;

        registry->CreateMutation()->Each(
            [&](fr::Entity entity, TransformComponent &transform, LightComponent &light) {
                if(SceneLayers::IsHidden(*registry, entity))
                {
                    return;
                }
                const auto pose = TransformUtil::GetWorldPose(*registry, entity);
                TransformComponent worldXf = transform;
                worldXf.position           = pose.position;
                worldXf.rotation           = pose.rotation;
                worldXf.scale              = pose.scale;
                DrawLightGizmo(drawList, viewProj, imageMin, imageSize, worldXf, light,
                               entity == selectedEntity);
            });
    }

    std::optional<fr::Entity> LightDebugDraw::HitTest(const skr::Arc<fr::Registry> &registry,
                                                      const fra::Mat4 &view,
                                                      const fra::Mat4 &vulkanProjection,
                                                      const ImVec2 &imageMin,
                                                      const ImVec2 &imageSize, const ImVec2 &mouse,
                                                      float pixelRadius)
    {
        if(imageSize.x < 1.0f || imageSize.y < 1.0f)
        {
            return std::nullopt;
        }

        const fra::Mat4 viewProj = FlipYProjection(vulkanProjection) * view;
        const float scaledRadius = EditorIconBillboard::Dpi(pixelRadius);
        const float radiusSq     = scaledRadius * scaledRadius;

        fr::Entity bestEntity {};
        float bestDistSq = std::numeric_limits<float>::max();
        bool found       = false;

        registry->CreateMutation()->Each(
            [&](fr::Entity entity, TransformComponent &, LightComponent &) {
                if(SceneLayers::IsHidden(*registry, entity))
                {
                    return;
                }
                ImVec2 screen {};
                if(!Project(TransformUtil::GetWorldPose(*registry, entity).position, viewProj,
                            imageMin, imageSize, screen))
                {
                    return;
                }

                const float dx = screen.x - mouse.x;
                const float dy = screen.y - mouse.y;
                const float d2 = dx * dx + dy * dy;
                if(d2 <= radiusSq && d2 < bestDistSq)
                {
                    bestDistSq = d2;
                    bestEntity = entity;
                    found      = true;
                }
            });

        if(!found)
        {
            return std::nullopt;
        }
        return bestEntity;
    }

} // namespace FRIGGA_NAMESPACE
