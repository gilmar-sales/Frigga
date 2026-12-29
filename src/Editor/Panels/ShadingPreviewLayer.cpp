#include "ShadingPreviewLayer.hpp"

#include "Editor/App/DockLayout.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Viewport/EditorViewportHost.hpp"
#include "Editor/Viewport/ViewportDpi.hpp"
#include "Editor/Viewport/ViewportQuality.hpp"
#include "Frigga/Asset/FreyaHandles.hpp"
#include "Frigga/ECS/Components/LightComponent.hpp"
#include "Frigga/ECS/Components/MaterialComponent.hpp"
#include "Frigga/ECS/Components/MeshComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"
#include "Frigga/Gui/GuiLayer.hpp"

#include <Freya/Asset/MeshPool.hpp>

#include <algorithm>
#include <cmath>

namespace
{
    constexpr float kPitchLimitDegrees = 85.0f;
    constexpr std::array kShapes{fg::PrimitiveType::Sphere, fg::PrimitiveType::Cube,
                                 fg::PrimitiveType::Plane, fg::PrimitiveType::Cylinder};
    constexpr int kSelectedMesh = static_cast<int>(kShapes.size());
} // namespace

ShadingPreviewLayer::ShadingPreviewLayer(
    skr::Arc<fra::Renderer> renderer, skr::Arc<fr::Registry> registry,
    skr::Arc<fra::MeshPool> meshPool, skr::Arc<fg::PrimitiveMeshFactory> primitives,
    skr::Arc<MaterialSelectionContext> materialSelection, skr::Arc<fg::Scene> scene,
    skr::Arc<EditorPreferences> preferences, skr::Arc<fg::SceneSimulationState> simulation,
    skr::Arc<SelectionContext> selection)
    : fg::Layer("Preview"), mRenderer(std::move(renderer)), mRegistry(std::move(registry)),
      mMeshPool(std::move(meshPool)), mPrimitives(std::move(primitives)),
      mMaterialSelection(std::move(materialSelection)), mScene(std::move(scene)),
      mPreferences(std::move(preferences)), mSimulation(std::move(simulation)),
      mSelection(std::move(selection)), mViewport(mRenderer)
{
}

void ShadingPreviewLayer::onDettach()
{
    destroyPreviewScene();
    mViewport.Release();
}

void ShadingPreviewLayer::destroyPreviewScene()
{
    if(mScene->HasRenderIsolation() && mScene->GetRenderIsolation() == mPreviewRoot.entity)
    {
        mScene->ClearRenderIsolation();
        if(mScene->IsUsingPreviewCamera())
        {
            mScene->PreferEditorCamera();
        }
    }
    if(mRegistry->IsAlive(mPreviewRoot))
    {
        mRegistry->DestroyEntity(mPreviewRoot.entity);
        mRegistry->ExecuteTasks();
    }
    mPreviewRoot    = {};
    mPreviewSubject = fr::NullEntity;
}

void ShadingPreviewLayer::onSuspend()
{
    mClaimOutput     = false;
    mViewportHovered = false;
    mViewport.Suspend();
    destroyPreviewScene();
}

void ShadingPreviewLayer::ensurePreviewScene()
{
    if(mRegistry->IsAlive(mPreviewRoot))
    {
        return;
    }

    // Keep the stage unnamed so the editor hierarchy and scene serializer omit it.
    mDisplayedMesh.reset();
    mPreviewRoot = mRegistry->HandleOf(mRegistry->CreateEntity(fg::TransformComponent{}));

    mPreviewSubject = mRegistry->CreateEntity(
        fg::TransformComponent{},
        fg::MeshComponent{.meshId = mPrimitives->GetMesh(fg::PrimitiveType::Sphere)},
        fg::MaterialComponent{.materialId = mPrimitives->GetDefaultMaterial()});
    mRegistry->SetParent(mPreviewSubject, mPreviewRoot.entity);

    fg::TransformComponent groundTransform;
    groundTransform.scale = {0.6f, 1.0f, 0.6f};
    const auto ground     = mRegistry->CreateEntity(
        groundTransform,
        fg::MeshComponent{.meshId = mPrimitives->GetMesh(fg::PrimitiveType::Plane)},
        fg::MaterialComponent{.materialId = mPrimitives->GetDefaultMaterial()});
    mRegistry->SetParent(ground, mPreviewRoot.entity);

    const std::array positions{
        fra::Vec3{2.5f,  3.5f, 2.0f },
        fra::Vec3{-2.0f, 2.0f, 1.5f },
        fra::Vec3{0.0f,  2.5f, -3.0f}
    };
    const std::array colors{
        fra::Vec3{1.0f,  1.0f,  1.0f },
        fra::Vec3{0.85f, 0.9f,  1.0f },
        fra::Vec3{1.0f,  0.95f, 0.85f}
    };
    for(std::size_t i = 0; i < mLights.size(); ++i)
    {
        fg::TransformComponent transform;
        transform.position = positions[i];
        mLights[i] = mRegistry->CreateEntity(transform,
                                             fg::LightComponent{.type      = fra::LightType::Point,
                                                                .color     = colors[i],
                                                                .radius    = 20.0f,
                                                                .intensity = mLightIntensities[i]});
        mRegistry->SetParent(mLights[i], mPreviewRoot.entity);
    }
    fg::TransformUtil::Flush(*mRegistry);
}

void ShadingPreviewLayer::syncPreviewMaterial()
{
    const auto materialId = mMaterialSelection->HasSelection() ? mMaterialSelection->Get()
                                                               : mPrimitives->GetDefaultMaterial();

    mRegistry->TryGetComponents<fg::MaterialComponent>(
        mPreviewSubject,
        [&](fg::MaterialComponent &material) { material.materialId = materialId; });
}

std::optional<std::uint32_t> ShadingPreviewLayer::selectedMeshId() const
{
    const auto entity = mSelection->Get();
    std::optional<std::uint32_t> meshId;
    if(mRegistry->IsAlive(entity))
    {
        mRegistry->TryGetComponents<fg::MeshComponent>(entity, [&](fg::MeshComponent &mesh) {
            if(mMeshPool->Contains(fg::AsMeshHandle(mesh.meshId)))
            {
                meshId = mesh.meshId;
            }
        });
    }
    return meshId;
}

void ShadingPreviewLayer::syncPreviewShape()
{
    const auto selected = mShape == kSelectedMesh ? selectedMeshId() : std::nullopt;
    if(mShape == kSelectedMesh && !selected)
    {
        mShape = 0;
    }
    const auto primitive = selected ? kShapes.front() : kShapes[mShape];
    const auto meshId    = selected ? *selected : mPrimitives->GetMesh(primitive);
    if(mDisplayedMesh == meshId || !mMeshPool->Contains(fg::AsMeshHandle(meshId)))
    {
        return;
    }
    mDisplayedMesh    = meshId;
    const auto mesh   = mMeshPool->GetMesh(fg::AsMeshHandle(meshId));
    const auto size   = mesh.aabbMax - mesh.aabbMin;
    const float scale = 1.0f / std::max({size.x, size.y, size.z, 0.001f});
    const auto center = (mesh.aabbMin + mesh.aabbMax) * (0.5f * scale);
    mPivot            = fra::Vec3(0.0f, size.y * scale * 0.5f + 0.025f, 0.0f);
    mRegistry->TryGetComponents<fg::MeshComponent, fg::TransformComponent>(
        mPreviewSubject, [&](fg::MeshComponent &component, fg::TransformComponent &transform) {
            component.meshId   = meshId;
            transform.position = mPivot - center;
            transform.scale    = fra::Vec3(scale);
        });
    fg::TransformUtil::MarkDirty(*mRegistry, mPreviewSubject);
}

void ShadingPreviewLayer::syncPreviewLights()
{
    for(std::size_t i = 0; i < mLights.size(); ++i)
    {
        mRegistry->TryGetComponents<fg::LightComponent>(
            mLights[i], [&](fg::LightComponent &light) { light.intensity = mLightIntensities[i]; });
    }
}

void ShadingPreviewLayer::resetCamera()
{
    mYawDegrees   = 35.0f;
    mPitchDegrees = 20.0f;
    mDistance     = 2.8f;
}

void ShadingPreviewLayer::syncCamera()
{
    const float yaw   = fra::Radians(mYawDegrees);
    const float pitch = fra::Radians(mPitchDegrees);
    const fra::Vec3 offset{std::cos(pitch) * std::sin(yaw), std::sin(pitch),
                           std::cos(pitch) * std::cos(yaw)};

    auto &camera              = mScene->GetPreviewCamera();
    camera.transform.position = mPivot + offset * mDistance;
    const fra::Vec3 toTarget  = fra::Normalize(mPivot - camera.transform.position);
    const fra::Vec3 worldUp{0.0f, 1.0f, 0.0f};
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

void ShadingPreviewLayer::handleOrbit()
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
        mPitchDegrees = std::clamp(mPitchDegrees + io.MouseDelta.y * mOrbitSensitivity,
                                   -kPitchLimitDegrees, kPitchLimitDegrees);
    }

    if(std::abs(io.MouseWheel) > 0.0f)
    {
        mDistance =
            std::clamp(mDistance * (1.0f - io.MouseWheel * 0.1f), mMinDistance, mMaxDistance);
    }
}

void ShadingPreviewLayer::onUpdate()
{
    if(mSimulation && mSimulation->IsPlaying())
    {
        mClaimOutput     = false;
        mViewportHovered = false;
        destroyPreviewScene();
        return;
    }

    if(!mClaimOutput)
    {
        destroyPreviewScene();
        return;
    }

    ensurePreviewScene();
    syncPreviewMaterial();
    syncPreviewShape();
    syncPreviewLights();
    mScene->PreferPreviewCamera();
    mScene->SetRenderIsolation(mPreviewRoot.entity);
    syncCamera();

    if(mPreferences &&
       EditorViewport::ApplyQualityPreferences(*mRenderer, mPreferences->graphics.editorViewport))
    {
        fg::GuiLayer::RecreateMainPipeline(mRenderer);
    }
}

void ShadingPreviewLayer::onGuiBegin()
{
    mPreviewWindowBegun = false;
    if(mSimulation && mSimulation->IsPlaying())
    {
        mClaimOutput       = false;
        mPreviewWindowOpen = false;
        mViewportHovered   = false;
        EditorViewportHost::Request({&mViewport, 0, 0, false});
        return;
    }

    const auto title = EditorDock::WindowId("Preview");

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    mPreviewWindowOpen  = ImGui::Begin(title.c_str());
    mPreviewWindowBegun = true;
    if(mPreviewWindowOpen)
    {
        ImGui::Indent(Carbon::Px(8.0f));
        constexpr std::array labels{"Sphere", "Cube", "Plane", "Cylinder", "Selected mesh"};
        ImGui::SetNextItemWidth(Carbon::Px(144.0f));
        if(ImGui::BeginCombo("##PreviewShape", labels[mShape]))
        {
            const bool hasSelectedMesh = selectedMeshId().has_value();
            for(int i = 0; i < static_cast<int>(labels.size()); ++i)
            {
                ImGui::BeginDisabled(i == kSelectedMesh && !hasSelectedMesh);
                if(ImGui::Selectable(labels[i], mShape == i))
                {
                    mShape = i;
                    resetCamera();
                }
                ImGui::EndDisabled();
            }
            ImGui::EndCombo();
        }
        if(ImGui::GetContentRegionAvail().x >= Carbon::Px(304.0f))
        {
            ImGui::SameLine();
        }
        if(Carbon::Button("Reset view"))
        {
            resetCamera();
        }
        ImGui::SameLine();
        if(Carbon::Button("Lighting"))
        {
            ImGui::OpenPopup("Preview lighting");
        }
        if(ImGui::BeginPopup("Preview lighting"))
        {
            if(Carbon::Button("Studio", Carbon::ButtonKind::Ghost, 0, Carbon::kSizeSm))
            {
                mLightIntensities = {45.0f, 18.0f, 25.0f};
            }
            ImGui::SameLine();
            if(Carbon::Button("Soft", Carbon::ButtonKind::Ghost, 0, Carbon::kSizeSm))
            {
                mLightIntensities = {30.0f, 28.0f, 12.0f};
            }
            ImGui::SameLine();
            if(Carbon::Button("Rim", Carbon::ButtonKind::Ghost, 0, Carbon::kSizeSm))
            {
                mLightIntensities = {10.0f, 5.0f, 65.0f};
            }
            constexpr std::array lightLabels{"Key", "Fill", "Rim"};
            for(std::size_t i = 0; i < lightLabels.size(); ++i)
            {
                ImGui::SetNextItemWidth(Carbon::Px(144.0f));
                ImGui::SliderFloat(lightLabels[i], &mLightIntensities[i], 0.0f, 80.0f, "%.0f");
            }
            ImGui::EndPopup();
        }
        ImGui::Unindent(Carbon::Px(8.0f));

        mLayoutAvail         = ImGui::GetContentRegionAvail();
        mClaimOutput         = mLayoutAvail.x > 0.0f && mLayoutAvail.y > 0.0f;
        std::uint32_t width  = 0;
        std::uint32_t height = 0;
        if(mClaimOutput)
        {
            EditorViewport::ContentSizeToRenderPixels(mLayoutAvail, width, height);
        }
        EditorViewportHost::Request({&mViewport, width, height, mClaimOutput});
    }
    else
    {
        mClaimOutput     = false;
        mViewportHovered = false;
        EditorViewportHost::Request({&mViewport, 0, 0, false});
    }
}

void ShadingPreviewLayer::onGuiEnd()
{
    if(!mPreviewWindowBegun)
    {
        return;
    }

    if(mPreviewWindowOpen && (!mSimulation || !mSimulation->IsPlaying()))
    {
        if(mClaimOutput && mViewport.IsActive())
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
    mPreviewWindowOpen  = false;
    mPreviewWindowBegun = false;
}
