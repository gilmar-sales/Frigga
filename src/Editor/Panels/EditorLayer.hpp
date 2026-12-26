#pragma once

#include "Editor/App/ProjectSession.hpp"
#include "Editor/History/CommandHistory.hpp"
#include "Editor/History/TransformCommand.hpp"
#include "Editor/Preferences/EditorPreferences.hpp"
#include "Editor/Selection/SelectionContext.hpp"
#include "Editor/Viewport/FocusBounds.hpp"
#include "Editor/Viewport/ViewportQuality.hpp"
#include "Editor/Viewport/ViewportTarget.hpp"
#include "ResourcesLayer.hpp"
#include "TerrainPanel.hpp"
#include <Frigga/Navigation/NavigationWorld.hpp>

#include "Frigga/Asset/PrimitiveMeshFactory.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/Scene/Scene.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"
#include "Frigga/ECS/UserComponentRegistry.hpp"

#include <Frigga/Frigga.hpp>

#include <Freya/Math/Math.hpp>
#include <optional>

#include <ImGuizmo.h>

class EditorLayer: public fg::Layer
{
  public:
    EditorLayer(skr::Arc<fra::Renderer> renderer, skr::Arc<fr::Registry> registry,
                skr::Arc<fg::PrimitiveMeshFactory> primitives, skr::Arc<SelectionContext> selection,
                skr::Arc<fg::Scene> scene, skr::Arc<fg::SceneSimulationState> simulation,
                skr::Arc<fg::UserComponentRegistry> userComponents,
                skr::Arc<EditorPreferences> preferences, skr::Arc<TerrainPanel> terrain,
                skr::Arc<ProjectSession> session, skr::Arc<fra::MeshPool> meshPool,
                skr::Arc<fg::NavigationWorld> navigation, skr::Arc<ResourcesLayer> resources,
                skr::Arc<AssetLibrary> library, skr::Arc<CommandHistory> history);
    ~EditorLayer() override = default;

    void onAttach() override;
    void onDettach() override;
    void onSuspend() override;
    void onUpdate() override;
    void onGuiBegin() override;
    void onGuiEnd() override;

  private:
    enum class NavMode
    {
        None,
        Fly,
        Orbit,
        ViewGizmo,
        Pan
    };

    void drawToolbar();
    /// Play, or the progress of the navmesh bake that Play started.
    void drawPlayButton();
    void drawTransformTools(ImVec2 origin, float size);
    void drawOverlaySettings();
    void drawViewGizmo(ImVec2 center, bool hovered);
    /// Drop target of the viewport image for spawnable assets; call right after presenting it.
    void acceptAssetDrop();
    void drawGizmos(const ImVec2 &imageMin, const ImVec2 &imageSize, bool allowManipulate);
    /// Records the selection's local poses at the start of a gizmo drag.
    void beginGizmoDrag();
    /// Pushes the drag as one undo entry (no-op when nothing changed). Also runs when the gizmo
    /// disappears mid-drag, e.g. the selection changed: the registry holds the poses to keep.
    void endGizmoDrag();
    void handleNavigation();
    /// Moves the editor camera, keeping its direction, so the selection and its children fill
    /// the view.
    void focusSelection();
    /// Outlines each entity of a group; a single selection already has the gizmo.
    void drawGroupOutlines(const fra::Mat4 &viewProjection) const;
    /// The entity is in a locked layer: clicks in the viewport ignore it.
    [[nodiscard]] bool isPickLocked(fr::Entity entity) const;
    void applyPick(fr::Entity entity);
    void handlePicking(const ImVec2 &imageMin, const ImVec2 &imageSize,
                       std::optional<fr::Entity> markerHit);
    void consumePickResult();
    [[nodiscard]] bool computeActiveCamera(fra::Mat4 &viewOut, fra::Mat4 &projectionOut) const;
    [[nodiscard]] static fra::Mat4 gizmoProjection(const fra::Mat4 &vulkanProjection);
    void syncOrbitPivot(const fg::TransformComponent &camera);
    void applyYawPitch(fg::TransformComponent &camera, float yawDegrees, float pitchDegrees) const;
    void extractYawPitch(const fg::TransformComponent &camera, float &yawDegrees,
                         float &pitchDegrees) const;
    [[nodiscard]] static fra::Vec3 cameraForward(const fg::TransformComponent &camera);
    [[nodiscard]] static fra::Vec3 cameraRight(const fg::TransformComponent &camera);
    [[nodiscard]] static fra::Vec3 cameraUp(const fg::TransformComponent &camera);

    skr::Arc<fra::Renderer> mRenderer;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<fg::PrimitiveMeshFactory> mPrimitives;
    skr::Arc<SelectionContext> mSelection;
    skr::Arc<fg::Scene> mScene;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<fg::UserComponentRegistry> mUserComponents;
    skr::Arc<EditorPreferences> mPreferences;
    skr::Arc<TerrainPanel> mTerrain;
    skr::Arc<ProjectSession> mSession;
    skr::Arc<fg::NavigationWorld> mNavigation;
    skr::Arc<fra::MeshPool> mMeshPool;
    skr::Arc<ResourcesLayer> mResources;
    skr::Arc<AssetLibrary> mLibrary;
    skr::Arc<CommandHistory> mHistory;
    fg::ViewportTarget mViewport;
    EditorViewport::AppliedQualityCache mQualityCache {};
    std::uint32_t mWidth         = 0;
    std::uint32_t mHeight        = 0;
    std::uint32_t mPendingWidth  = 1280;
    std::uint32_t mPendingHeight = 720;
    bool mClaimOutput            = true;
    bool mEditorWindowOpen       = false;
    bool mEditorWindowBegun      = false;
    ImVec2 mLayoutAvail {};
    ImVec2 mLayoutImageMin {};
    bool mViewportHovered        = false;
    bool mViewportFocused        = false;
    /// Ctrl or Shift was held on the last viewport click.
    bool mPickAdditive = false;

    struct GizmoDrag
    {
        bool active = false;
        std::vector<TransformCommand::Entry> entries;
    };
    GizmoDrag mGizmoDrag;

    ImGuizmo::OPERATION mOperation = ImGuizmo::TRANSLATE;
    ImGuizmo::MODE mMode           = ImGuizmo::LOCAL;
    bool mDrawGrid                 = true;
    bool mDrawLightGizmos          = true;
    bool mDrawCameraGizmos         = true;
    bool mDrawAudioGizmos          = true;
    bool mDrawComponentGizmos      = true;
    bool mHighlightCollider        = true;

    NavMode mNavMode           = NavMode::None;
    fra::Vec3 mOrbitPivot {0.0f, 0.0f, 0.0f};
    float mOrbitDistance       = 8.0f;
    float mFlyYawDegrees       = 0.0f;
    float mFlyPitchDegrees     = 0.0f;
    float mMoveSpeed           = 5.0f;
    float mLookSensitivity     = 0.18f;
    float mOrbitSensitivity    = 0.25f;
};
