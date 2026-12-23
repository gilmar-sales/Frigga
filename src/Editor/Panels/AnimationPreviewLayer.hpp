#pragma once

#include "Editor/Selection/AnimationMaskContext.hpp"
#include "Editor/Selection/SelectionContext.hpp"
#include "Editor/Preferences/EditorPreferences.hpp"
#include "Editor/Viewport/ViewportTarget.hpp"
#include "Frigga/Animation/AnimationController.hpp"
#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/Scene/Scene.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Frigga/Frigga.hpp>

#include <imgui.h>

#include <cstdint>

class AnimationPreviewLayer: public fg::Layer
{
  public:
    AnimationPreviewLayer(skr::Arc<fra::Renderer> renderer, skr::Arc<fr::Registry> registry,
                          skr::Arc<fra::MeshPool> meshPool, skr::Arc<SelectionContext> selection,
                          skr::Arc<fg::Scene> scene, skr::Arc<EditorPreferences> preferences,
                          skr::Arc<fg::SceneSimulationState> simulation,
                          skr::Arc<fg::AssetRegistry> assets,
                          skr::Arc<fg::AnimationController> controller,
                          skr::Arc<AnimationMaskContext> maskContext);
    ~AnimationPreviewLayer() override = default;

    void onAttach() override;
    void onDettach() override;
    void onSuspend() override;
    void onUpdate() override;
    void onGuiBegin() override;
    void onGuiEnd() override;

  private:
    struct FrameBounds
    {
        fra::Vec3 center {0.0f};
        float     radius = 1.0f;
    };

    void syncCameraToSelection();
    void handleOrbit();
    /// Joints of the mask context, colored by weight, over the image just presented.
    void drawMaskSkeleton();
    [[nodiscard]] fr::Entity skinnedBody(fr::Entity animator) const;
    [[nodiscard]] FrameBounds computeSelectionBounds(fr::Entity entity,
                                                      const fg::TransformComponent &transform) const;
    void applyFrame(const FrameBounds &bounds, bool resetOrbit);

    skr::Arc<fra::Renderer> mRenderer;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<fra::MeshPool> mMeshPool;
    skr::Arc<SelectionContext> mSelection;
    skr::Arc<fg::Scene> mScene;
    skr::Arc<EditorPreferences> mPreferences;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<fg::AnimationController> mController;
    skr::Arc<AnimationMaskContext> mMaskContext;
    fg::ViewportTarget mViewport;

    std::uint32_t mPendingWidth    = 1280;
    std::uint32_t mPendingHeight   = 720;
    bool mClaimOutput              = true;
    bool mPreviewWindowOpen        = false;
    bool mPreviewWindowBegun       = false;
    ImVec2 mLayoutAvail {};
    bool mViewportHovered          = false;

    fr::Entity mFramedEntity = SelectionContext::Invalid;
    fra::Vec3 mPivot {0.0f, 0.0f, 0.0f};
    float mDistance         = 3.0f;
    float mMinDistance      = 0.2f;
    float mMaxDistance      = 50.0f;
    float mYawDegrees       = 35.0f;
    float mPitchDegrees     = 20.0f;
    float mOrbitSensitivity = 0.35f;
    float mFovDegrees       = 40.0f;
};
