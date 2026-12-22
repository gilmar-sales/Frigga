#include "AnimationPreviewLayer.hpp"

#include "Editor/App/DockLayout.hpp"
#include "Editor/Viewport/EditorViewportHost.hpp"
#include "Editor/Viewport/ViewportDpi.hpp"
#include "Editor/Viewport/ViewportQuality.hpp"
#include "Frigga/Asset/FreyaHandles.hpp"
#include "Frigga/ECS/Components/MeshComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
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
                                             skr::Arc<fg::SceneSimulationState> simulation)
    : fg::Layer("Preview"), mRenderer(std::move(renderer)), mRegistry(std::move(registry)),
      mMeshPool(std::move(meshPool)), mSelection(std::move(selection)), mScene(std::move(scene)),
      mPreferences(std::move(preferences)), mSimulation(std::move(simulation)),
      mViewport(mRenderer)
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

    std::uint32_t meshId = 0;
    bool hasMesh         = false;
    mRegistry->TryGetComponents<fg::MeshComponent>(entity, [&](fg::MeshComponent &mesh) {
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
    const fra::Mat4 model = fra::Translate(fra::Mat4(1.0f), transform.position) *
                            fra::ToMat4(transform.rotation) * fra::Scale(fra::Mat4(1.0f), transform.scale);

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
