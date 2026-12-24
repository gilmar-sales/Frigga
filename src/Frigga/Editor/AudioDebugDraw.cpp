#include <Frigga/Editor/AudioDebugDraw.hpp>

#include "Frigga/ECS/Components/AudioSourceComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"
#include "Frigga/Editor/EditorIconBillboard.hpp"
#include <Frigga/Scene/SceneLayers.hpp>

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
