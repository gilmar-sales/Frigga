#pragma once

#include "Editor/Preferences/EditorPreferences.hpp"
#include "Editor/Selection/MaterialSelectionContext.hpp"
#include "Editor/Selection/SelectionContext.hpp"
#include "Editor/Viewport/ViewportTarget.hpp"
#include "Frigga/Asset/PrimitiveMeshFactory.hpp"
#include "Frigga/Scene/Scene.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Frigga/Frigga.hpp>

#include <imgui.h>

#include <array>
#include <optional>

class ShadingPreviewLayer: public fg::Layer
{
  public:
    ShadingPreviewLayer(skr::Arc<fra::Renderer> renderer, skr::Arc<fr::Registry> registry,
                        skr::Arc<fra::MeshPool> meshPool,
                        skr::Arc<fg::PrimitiveMeshFactory> primitives,
                        skr::Arc<MaterialSelectionContext> materialSelection,
                        skr::Arc<fg::Scene> scene, skr::Arc<EditorPreferences> preferences,
                        skr::Arc<fg::SceneSimulationState> simulation,
                        skr::Arc<SelectionContext> selection);
    ~ShadingPreviewLayer() override = default;

    void onDettach() override;
    void onSuspend() override;
    void onUpdate() override;
    void onGuiBegin() override;
    void onGuiEnd() override;

  private:
    void ensurePreviewScene();
    void syncPreviewMaterial();
    void syncPreviewShape();
    void syncPreviewLights();
    void destroyPreviewScene();
    [[nodiscard]] std::optional<std::uint32_t> selectedMeshId() const;
    void resetCamera();
    void syncCamera();
    void handleOrbit();

    skr::Arc<fra::Renderer> mRenderer;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<fra::MeshPool> mMeshPool;
    skr::Arc<fg::PrimitiveMeshFactory> mPrimitives;
    skr::Arc<MaterialSelectionContext> mMaterialSelection;
    skr::Arc<fg::Scene> mScene;
    skr::Arc<EditorPreferences> mPreferences;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<SelectionContext> mSelection;
    fg::ViewportTarget mViewport;

    fr::EntityHandle mPreviewRoot{};
    fr::Entity mPreviewSubject = fr::NullEntity;
    std::array<fr::Entity, 3> mLights{};
    std::optional<std::uint32_t> mDisplayedMesh;
    int mShape = 0;
    std::array<float, 3> mLightIntensities{45.0f, 18.0f, 25.0f};

    bool mClaimOutput        = false;
    bool mPreviewWindowOpen  = false;
    bool mPreviewWindowBegun = false;
    ImVec2 mLayoutAvail{};
    bool mViewportHovered = false;

    fra::Vec3 mPivot{0.0f, 0.75f, 0.0f};
    float mDistance         = 2.8f;
    float mMinDistance      = 0.5f;
    float mMaxDistance      = 12.0f;
    float mYawDegrees       = 35.0f;
    float mPitchDegrees     = 20.0f;
    float mOrbitSensitivity = 0.35f;
    float mFovDegrees       = 40.0f;
};
