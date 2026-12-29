#include <Frigga/Editor/AudioDebugDraw.hpp>

#include "Frigga/ECS/Components/AudioSourceComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"
#include "Frigga/Editor/EditorIconBillboard.hpp"
#include <Frigga/Scene/SceneLayers.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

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

        constexpr ImU32 kZoneColor  = IM_COL32(110, 170, 255, 200);
        constexpr ImU32 kBlendColor = IM_COL32(110, 170, 255, 90);

        /// The zone's shape grown by @p margin, as the listener test sees it.
        void DrawZone(ImDrawList *drawList, const AudioZoneComponent &zone,
                      const TransformUtil::Pose &pose, float margin, ImU32 color,
                      const fra::Mat4 &viewProj, const ImVec2 &imageMin, const ImVec2 &imageSize)
        {
            const auto line = [&](const fra::Vec3 &from, const fra::Vec3 &to) {
                ImVec2 a {};
                ImVec2 b {};
                if(Project(pose.position + pose.rotation * from, viewProj, imageMin, imageSize, a) &&
                   Project(pose.position + pose.rotation * to, viewProj, imageMin, imageSize, b))
                {
                    drawList->AddLine(a, b, color, 1.0f);
                }
            };

            if(zone.shape == AudioZoneShape::Sphere)
            {
                const float scale = std::max({std::abs(pose.scale.x), std::abs(pose.scale.y),
                                              std::abs(pose.scale.z)});
                const float radius = zone.radius * scale + margin;
                constexpr int kSegments = 48;
                for(int axis = 0; axis < 3; ++axis)
                {
                    const auto point = [&](int i) {
                        const float angle = 6.2831853f * static_cast<float>(i) / kSegments;
                        fra::Vec3 p(0.0f);
                        p[(axis + 1) % 3] = std::cos(angle) * radius;
                        p[(axis + 2) % 3] = std::sin(angle) * radius;
                        return p;
                    };
                    for(int i = 0; i < kSegments; ++i)
                    {
                        line(point(i), point(i + 1));
                    }
                }
                return;
            }

            const fra::Vec3 half(std::abs(zone.halfExtents.x * pose.scale.x) + margin,
                                 std::abs(zone.halfExtents.y * pose.scale.y) + margin,
                                 std::abs(zone.halfExtents.z * pose.scale.z) + margin);
            const auto corner = [&](int i) {
                return fra::Vec3((i & 1) ? half.x : -half.x, (i & 2) ? half.y : -half.y,
                                 (i & 4) ? half.z : -half.z);
            };
            for(int i = 0; i < 8; ++i)
            {
                for(int bit = 1; bit <= 4; bit <<= 1)
                {
                    if((i & bit) == 0)
                    {
                        line(corner(i), corner(i | bit));
                    }
                }
            }
        }

        void ConsiderHit(fr::Entity entity, const fra::Vec3 &world, const fra::Mat4 &viewProj,
                         const ImVec2 &imageMin, const ImVec2 &imageSize, const ImVec2 &mouse,
                         float radiusSq, fr::Entity &bestEntity, float &bestDistSq, bool &found)
        {
            ImVec2 screen {};
            if(!Project(world, viewProj, imageMin, imageSize, screen))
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
        }
    } // namespace

    void AudioDebugDraw::Draw(ImDrawList *drawList, const skr::Arc<fr::Registry> &registry,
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
            [&](fr::Entity entity, TransformComponent &, AudioZoneComponent &zone) {
                if(SceneLayers::IsHidden(*registry, entity))
                {
                    return;
                }
                const auto pose = TransformUtil::GetWorldPose(*registry, entity);
                DrawZone(drawList, zone, pose, 0.0f, kZoneColor, viewProj, imageMin, imageSize);
                // The fade region only for the selection, to keep the viewport readable.
                if(entity == selectedEntity && zone.blendDistance > 0.0f)
                {
                    DrawZone(drawList, zone, pose, zone.blendDistance, kBlendColor, viewProj,
                             imageMin, imageSize);
                }
                ImVec2 screen {};
                if(Project(pose.position, viewProj, imageMin, imageSize, screen))
                {
                    EditorIconBillboard::Draw(drawList, screen, EditorIconBillboard::kVolumeUp,
                                              kZoneColor, entity == selectedEntity);
                }
            });

        registry->CreateMutation()->Each(
            [&](fr::Entity entity, TransformComponent &, AudioSourceComponent &) {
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

                const bool selected = entity == selectedEntity;
                EditorIconBillboard::Draw(drawList, screen, EditorIconBillboard::kVolumeUp,
                                          selected ? IM_COL32(120, 220, 160, 255)
                                                   : IM_COL32(90, 180, 130, 230),
                                          selected);
            });

        registry->CreateMutation()->Each(
            [&](fr::Entity entity, TransformComponent &, AudioListenerComponent &) {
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

                const bool selected = entity == selectedEntity;
                EditorIconBillboard::Draw(drawList, screen, EditorIconBillboard::kMic,
                                          selected ? IM_COL32(255, 190, 90, 255)
                                                   : IM_COL32(220, 160, 70, 230),
                                          selected);
            });
    }

    std::optional<fr::Entity> AudioDebugDraw::HitTest(const skr::Arc<fr::Registry> &registry,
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
            [&](fr::Entity entity, TransformComponent &, AudioZoneComponent &) {
                if(SceneLayers::IsHidden(*registry, entity))
                {
                    return;
                }
                ConsiderHit(entity, TransformUtil::GetWorldPose(*registry, entity).position, viewProj,
                            imageMin, imageSize, mouse, radiusSq, bestEntity, bestDistSq, found);
            });

        registry->CreateMutation()->Each(
            [&](fr::Entity entity, TransformComponent &, AudioSourceComponent &) {
                if(SceneLayers::IsHidden(*registry, entity))
                {
                    return;
                }
                ConsiderHit(entity, TransformUtil::GetWorldPose(*registry, entity).position, viewProj,
                            imageMin, imageSize, mouse, radiusSq, bestEntity, bestDistSq, found);
            });

        registry->CreateMutation()->Each(
            [&](fr::Entity entity, TransformComponent &, AudioListenerComponent &) {
                if(SceneLayers::IsHidden(*registry, entity))
                {
                    return;
                }
                ConsiderHit(entity, TransformUtil::GetWorldPose(*registry, entity).position, viewProj,
                            imageMin, imageSize, mouse, radiusSq, bestEntity, bestDistSq, found);
            });

        if(!found)
        {
            return std::nullopt;
        }
        return bestEntity;
    }

} // namespace FRIGGA_NAMESPACE
