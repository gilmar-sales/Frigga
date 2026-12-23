#include "AnimationPreviewLayer.hpp"
#include <Frigga/Asset/AssetRegistry.hpp>

#include "Editor/App/DockLayout.hpp"
#include "Editor/Theme/UiScale.hpp"
#include "Editor/Viewport/EditorViewportHost.hpp"
#include "Editor/Viewport/ViewportDpi.hpp"
#include "Editor/Viewport/ViewportQuality.hpp"
#include "Frigga/Asset/FreyaHandles.hpp"
#include "Frigga/ECS/Components/AnimatorComponent.hpp"
#include "Frigga/ECS/Components/MeshComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"
#include "Frigga/Gui/Backends/imgui_impl_vulkan.h"
#include "Frigga/Gui/GuiLayer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <imgui.h>
#include <limits>

namespace
{
    constexpr float kPitchLimitDegrees = 85.0f;
    constexpr float kDefaultFovDegrees = 40.0f;
    constexpr float kFitPadding        = 1.25f;
}

AnimationPreviewLayer::AnimationPreviewLayer(skr::Arc<fra::Renderer> renderer,
                                             skr::Arc<fr::Registry> registry,
                                             skr::Arc<fra::MeshPool> meshPool,
                                             skr::Arc<SelectionContext> selection,
                                             skr::Arc<fg::Scene> scene,
                                             skr::Arc<EditorPreferences> preferences,
                                             skr::Arc<fg::SceneSimulationState> simulation,
                                             skr::Arc<fg::AssetRegistry> assets,
                                             skr::Arc<fg::AnimationController> controller,
                                             skr::Arc<AnimationMaskContext> maskContext)
    : fg::Layer("Preview"), mRenderer(std::move(renderer)), mRegistry(std::move(registry)),
      mMeshPool(std::move(meshPool)), mSelection(std::move(selection)), mScene(std::move(scene)),
      mPreferences(std::move(preferences)), mSimulation(std::move(simulation)),
      mAssets(std::move(assets)), mController(std::move(controller)),
      mMaskContext(std::move(maskContext)), mViewport(mRenderer)
{
}

void AnimationPreviewLayer::onAttach()
{
}

void AnimationPreviewLayer::onDettach()
{
    mViewport.Release();
    mScene->ClearRenderIsolation();
}

void AnimationPreviewLayer::onSuspend()
{
    mClaimOutput     = false;
    mViewportHovered = false;
    mViewport.Suspend();
    mScene->ClearRenderIsolation();
}

void AnimationPreviewLayer::onUpdate()
{
    if(mSimulation && mSimulation->IsPlaying())
    {
        mClaimOutput     = false;
        mViewportHovered = false;
        mScene->ClearRenderIsolation();
        return;
    }

    if(!mClaimOutput)
    {
        mScene->ClearRenderIsolation();
        return;
    }

    mScene->PreferPreviewCamera();

    if(mPreferences &&
       EditorViewport::ApplyQualityPreferences(*mRenderer,
                                               mPreferences->graphics.editorViewport))
    {
        fg::GuiLayer::RecreateMainPipeline(mRenderer);
    }

    if(mSelection->HasSelection())
    {
        mScene->SetRenderIsolation(mSelection->Get());
    }
    else
    {
        mScene->ClearRenderIsolation();
    }

    syncCameraToSelection();
}

void AnimationPreviewLayer::onGuiBegin()
{
    mPreviewWindowBegun = false;
    if(mSimulation && mSimulation->IsPlaying())
    {
        mClaimOutput        = false;
        mPreviewWindowOpen  = false;
        mViewportHovered    = false;
        EditorViewportHost::Request({&mViewport, 0, 0, false});
        return;
    }

    const auto title = EditorDock::WindowId("Preview");

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    mPreviewWindowOpen = ImGui::Begin(title.c_str());
    mPreviewWindowBegun = true;
    if(mPreviewWindowOpen)
    {
        mClaimOutput = true;

        mLayoutAvail = ImGui::GetContentRegionAvail();
        EditorViewport::ContentSizeToRenderPixels(mLayoutAvail, mPendingWidth, mPendingHeight);

        EditorViewportHost::Request(
            {&mViewport, mPendingWidth, mPendingHeight,
             mClaimOutput && mSelection->HasSelection()});
    }
    else
    {
        mClaimOutput     = false;
        mViewportHovered = false;
        EditorViewportHost::Request({&mViewport, 0, 0, false});
    }
}

void AnimationPreviewLayer::onGuiEnd()
{
    if(!mPreviewWindowBegun)
    {
        return;
    }

    if(mPreviewWindowOpen && (!mSimulation || !mSimulation->IsPlaying()))
    {
        if(!mSelection->HasSelection())
        {
            const char *hint      = "Select an entity to preview";
            const ImVec2 textSize = ImGui::CalcTextSize(hint);
            ImGui::SetCursorPosX((mLayoutAvail.x - textSize.x) * 0.5f);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (mLayoutAvail.y - textSize.y) * 0.5f);
            ImGui::TextDisabled("%s", hint);
            mViewportHovered = false;
        }
        else if(mViewport.IsActive())
        {
            mViewport.present(mLayoutAvail);
            mViewportHovered = ImGui::IsItemHovered();
            drawMaskSkeleton();
            handleOrbit();
        }
        else
        {
            mViewportHovered = false;
        }
    }

    ImGui::End();
    ImGui::PopStyleVar();
    mPreviewWindowOpen = false;
    mPreviewWindowBegun = false;
}

AnimationPreviewLayer::FrameBounds AnimationPreviewLayer::computeSelectionBounds(
    fr::Entity entity, const fg::TransformComponent &transform) const
{
    FrameBounds bounds {.center = transform.position, .radius = 1.0f};

    // An animator root usually keeps its mesh on a child.
    const fr::Entity body =
        mRegistry->HasComponent<fg::MeshComponent>(entity) ? entity : skinnedBody(entity);
    std::uint32_t meshId = 0;
    bool hasMesh         = false;
    mRegistry->TryGetComponents<fg::MeshComponent>(body, [&](fg::MeshComponent &mesh) {
        meshId  = mesh.meshId;
        hasMesh = true;
    });

    if(!hasMesh || mMeshPool == nullptr || !mMeshPool->Contains(fg::AsMeshHandle(meshId)))
    {
        const float extent = std::max(
            {std::abs(transform.scale.x), std::abs(transform.scale.y), std::abs(transform.scale.z),
             0.25f});
        bounds.radius = extent * 0.5f;
        return bounds;
    }

    const auto &mesh = mMeshPool->GetMesh(fg::AsMeshHandle(meshId));
    const fra::Mat4 model = fg::TransformUtil::GetWorldMatrix(*mRegistry, body);

    const fra::Vec3 corners[8] = {
        {mesh.aabbMin.x, mesh.aabbMin.y, mesh.aabbMin.z},
        {mesh.aabbMax.x, mesh.aabbMin.y, mesh.aabbMin.z},
        {mesh.aabbMin.x, mesh.aabbMax.y, mesh.aabbMin.z},
        {mesh.aabbMax.x, mesh.aabbMax.y, mesh.aabbMin.z},
        {mesh.aabbMin.x, mesh.aabbMin.y, mesh.aabbMax.z},
        {mesh.aabbMax.x, mesh.aabbMin.y, mesh.aabbMax.z},
        {mesh.aabbMin.x, mesh.aabbMax.y, mesh.aabbMax.z},
        {mesh.aabbMax.x, mesh.aabbMax.y, mesh.aabbMax.z},
    };

    fra::Vec3 worldMin(std::numeric_limits<float>::max());
    fra::Vec3 worldMax(std::numeric_limits<float>::lowest());
    for(const fra::Vec3 &local : corners)
    {
        const fra::Vec3 world = fra::Vec3(model * fra::Vec4(local, 1.0f));
        worldMin              = fra::Min(worldMin, world);
        worldMax              = fra::Max(worldMax, world);
    }

    bounds.center = (worldMin + worldMax) * 0.5f;
    bounds.radius = std::max(fra::Length(worldMax - worldMin) * 0.5f, 0.05f);
    return bounds;
}

void AnimationPreviewLayer::applyFrame(const FrameBounds &bounds, bool resetOrbit)
{
    mPivot = bounds.center;

    const float halfFov = fra::Radians(mFovDegrees * 0.5f);
    const float fitDistance =
        (bounds.radius * kFitPadding) / std::max(std::tan(halfFov), 1.0e-3f);

    mMinDistance = std::max(bounds.radius * 0.35f, 0.05f);
    mMaxDistance = std::max(bounds.radius * 20.0f, mMinDistance * 8.0f);

    if(resetOrbit)
    {
        mDistance     = std::clamp(fitDistance, mMinDistance, mMaxDistance);
        mYawDegrees   = 35.0f;
        mPitchDegrees = 18.0f;
    }
    else
    {
        mDistance = std::clamp(mDistance, mMinDistance, mMaxDistance);
    }
}

void AnimationPreviewLayer::syncCameraToSelection()
{
    if(!mSelection->HasSelection())
    {
        mFramedEntity = SelectionContext::Invalid;
        return;
    }

    const fr::Entity entity = mSelection->Get();
    bool hasTransform       = false;
    fg::TransformComponent transform {};

    mRegistry->TryGetComponents<fg::TransformComponent>(entity, [&](fg::TransformComponent &t) {
        transform    = t;
        hasTransform = true;
    });

    if(!hasTransform)
    {
        return;
    }

    const FrameBounds bounds = computeSelectionBounds(entity, transform);
    applyFrame(bounds, entity != mFramedEntity);
    mFramedEntity = entity;

    const float yaw   = fra::Radians(mYawDegrees);
    const float pitch = fra::Radians(mPitchDegrees);
    // Orbit on unit sphere: yaw around Y, pitch elevation (positive = above).
    const fra::Vec3 offset {std::cos(pitch) * std::sin(yaw), std::sin(pitch),
                            std::cos(pitch) * std::cos(yaw)};

    auto &camera              = mScene->GetPreviewCamera();
    camera.transform.position = mPivot + offset * mDistance;
    // Freya camera looks along local -Z; quatLookAt(dir) aims -Z toward dir.
    const fra::Vec3 toTarget = fra::Normalize(mPivot - camera.transform.position);
    const fra::Vec3 worldUp {0.0f, 1.0f, 0.0f};
    fra::Vec3 right = fra::Cross(toTarget, worldUp);
    if(fra::Dot(right, right) < 1.0e-8f)
    {
        right = fra::Vec3(1.0f, 0.0f, 0.0f);
    }
    right                     = fra::Normalize(right);
    const fra::Vec3 up        = fra::Normalize(fra::Cross(right, toTarget));
    camera.transform.rotation = fra::LookRotation(toTarget, up);
    camera.fovDegrees         = mFovDegrees;
    camera.nearPlane          = std::max(mMinDistance * 0.01f, 0.01f);
    camera.farPlane           = std::max(mMaxDistance * 4.0f, camera.nearPlane + 10.0f);
}

fr::Entity AnimationPreviewLayer::skinnedBody(fr::Entity animator) const
{
    // The palette is applied by the mesh entities, which may add a scale of their own.
    std::vector<fr::Entity> queue {animator};
    for(std::size_t i = 0; i < queue.size(); ++i)
    {
        bool found = false;
        mRegistry->TryGetComponents<fg::MeshComponent>(queue[i], [&](fg::MeshComponent &mesh) {
            const fg::ModelAsset *model = nullptr;
            std::uint32_t submesh       = 0;
            found = mAssets->TryFindModelByMeshId(mesh.meshId, model, submesh) &&
                    model->skinned && !mAssets->IsRigidMesh(mesh.meshId);
        });
        if(found)
        {
            return queue[i];
        }
        for(const auto child : mRegistry->Children(queue[i]))
        {
            queue.push_back(child);
        }
    }
    return animator;
}

void AnimationPreviewLayer::drawMaskSkeleton()
{
    const auto entity = mSelection->Get();
    if(!mMaskContext->showSkeleton || mMaskContext->entity != entity || mViewport.Height() == 0)
    {
        return;
    }

    const fg::ModelAsset *model = nullptr;
    fra::LocalPose pose;
    mRegistry->TryGetComponents<fg::AnimatorComponent>(
        entity, [&](fg::AnimatorComponent &animator) {
            model = mAssets->FindModel(animator.modelSource);
            if(model == nullptr || !model->skinned)
            {
                model = nullptr;
                return;
            }
            if(auto *graph = mController->TryGetAnimGraph(entity))
            {
                pose = graph->SampleCurrent();
            }
            else if(!model->clips.empty())
            {
                // Same lookup as AnimationSystem: exact name, then substring, then first clip.
                auto clip = std::ranges::find(model->clips, animator.clipName,
                                              &fra::AnimationClip::name);
                if(clip == model->clips.end())
                {
                    clip = std::ranges::find_if(model->clips, [&](const auto &candidate) {
                        return candidate.name.contains(animator.clipName);
                    });
                }
                pose = fra::SampleClip(model->skeleton,
                                       clip != model->clips.end() ? *clip : model->clips.front(),
                                       animator.timeSec);
            }
            else
            {
                pose = fra::RestLocalPose(model->skeleton);
            }
            if(const auto *layer = mController->GetLayer(entity))
            {
                pose = fg::ApplyAnimationLayer(*layer, *model, std::move(pose));
            }
        });
    if(model == nullptr)
    {
        return;
    }

    const ImVec2 imageMin = ImGui::GetItemRectMin();
    const ImVec2 imageMax = ImGui::GetItemRectMax();
    const ImVec2 size {imageMax.x - imageMin.x, imageMax.y - imageMin.y};
    ImVec2 uv0;
    ImVec2 uv1;
    fg::ViewportTarget::ComputeLetterboxUv(mViewport.Width(), mViewport.Height(), size, uv0, uv1);

    const auto &camera  = mScene->GetPreviewCamera();
    const auto matrices = fg::ViewportTarget::Compute(
        mRenderer, camera.transform.position, camera.transform.rotation, camera.fovDegrees,
        camera.nearPlane, camera.farPlane,
        static_cast<float>(mViewport.Width()) / static_cast<float>(mViewport.Height()));
    const fra::Mat4 toClip =
        matrices.projection * matrices.view *
        fg::TransformUtil::GetWorldMatrix(*mRegistry, skinnedBody(entity));

    const auto joints = fra::LocalToGlobal(model->skeleton, pose);
    std::vector<ImVec2> points(joints.size());
    std::vector<bool> visible(joints.size());
    for(std::size_t i = 0; i < joints.size(); ++i)
    {
        const fra::Vec4 clip = toClip * joints[i][3];
        visible[i]           = clip.w > camera.nearPlane;
        if(visible[i])
        {
            const float u = clip.x / clip.w * 0.5f + 0.5f;
            const float v = clip.y / clip.w * 0.5f + 0.5f;
            points[i]     = {imageMin.x + (u - uv0.x) / (uv1.x - uv0.x) * size.x,
                             imageMin.y + (v - uv0.y) / (uv1.y - uv0.y) * size.y};
        }
    }

    const auto mask       = model->boneMasks.find(mMaskContext->mask);
    const auto weightOf   = [&](std::size_t joint) {
        return mask != model->boneMasks.end() ? mask->second.weights[joint] : 0.0f;
    };
    const float radius    = EditorUiScale::S(4.0f);
    const float thickness = EditorUiScale::S(2.5f);

    auto *draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(imageMin, imageMax, true);
    for(std::size_t i = 0; i < joints.size(); ++i)
    {
        const auto parent = model->skeleton.parents[i];
        if(parent >= 0 && visible[i] && visible[static_cast<std::size_t>(parent)])
        {
            const auto &from = points[static_cast<std::size_t>(parent)];
            draw->AddLine(from, points[i], IM_COL32(0, 0, 0, 160), thickness * 2.0f);
            draw->AddLine(from, points[i], AnimationMaskContext::WeightColor(weightOf(i)),
                          thickness);
        }
    }

    std::int32_t hovered = -1;
    if(mViewportHovered)
    {
        const ImVec2 mouse = ImGui::GetMousePos();
        float nearest      = EditorUiScale::S(10.0f);
        for(std::size_t i = 0; i < joints.size(); ++i)
        {
            const float distance = std::hypot(points[i].x - mouse.x, points[i].y - mouse.y);
            if(visible[i] && distance < nearest)
            {
                nearest = distance;
                hovered = static_cast<std::int32_t>(i);
            }
        }
    }
    for(std::size_t i = 0; i < joints.size(); ++i)
    {
        if(!visible[i])
        {
            continue;
        }
        const bool selected = mMaskContext->joint == static_cast<std::int32_t>(i);
        const bool hot      = hovered == static_cast<std::int32_t>(i);
        draw->AddCircleFilled(points[i], hot ? radius * 1.5f : radius,
                              AnimationMaskContext::WeightColor(weightOf(i)));
        draw->AddCircle(points[i], selected ? radius * 1.8f : (hot ? radius * 1.5f : radius),
                        selected ? IM_COL32_WHITE : IM_COL32(0, 0, 0, 200), 0,
                        selected ? thickness : 1.0f);
    }
    draw->PopClipRect();

    if(hovered >= 0 && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
    {
        ImGui::SetTooltip("%s: %.2f",
                          model->skeleton.names[static_cast<std::size_t>(hovered)].c_str(),
                          weightOf(static_cast<std::size_t>(hovered)));
    }
    // A drag orbits the camera; only a click without movement picks a joint.
    if(hovered >= 0 && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
       ImGui::GetIO().MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] <
           ImGui::GetIO().MouseDragThreshold * ImGui::GetIO().MouseDragThreshold)
    {
        mMaskContext->SelectJoint(hovered, true);
    }
}

void AnimationPreviewLayer::handleOrbit()
{
    if(!mViewportHovered)
    {
        return;
    }

    const ImGuiIO &io = ImGui::GetIO();
    if(ImGui::IsMouseDragging(ImGuiMouseButton_Left) ||
       ImGui::IsMouseDragging(ImGuiMouseButton_Right))
    {
        mYawDegrees += io.MouseDelta.x * mOrbitSensitivity;
        mPitchDegrees =
            std::clamp(mPitchDegrees + io.MouseDelta.y * mOrbitSensitivity, -kPitchLimitDegrees,
                       kPitchLimitDegrees);
    }

    if(std::abs(io.MouseWheel) > 0.0f)
    {
        mDistance =
            std::clamp(mDistance * (1.0f - io.MouseWheel * 0.1f), mMinDistance, mMaxDistance);
    }
}
