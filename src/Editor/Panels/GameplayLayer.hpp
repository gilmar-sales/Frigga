#pragma once

#include "Editor/Selection/SelectionContext.hpp"
#include "Editor/Preferences/EditorPreferences.hpp"
#include "Editor/Ui/FrameStatsOverlay.hpp"
#include "Editor/Viewport/PlayWindowOutput.hpp"
#include "Editor/Viewport/ViewportQuality.hpp"
#include "Editor/Viewport/ViewportTarget.hpp"

#include <Frigga/Frigga.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/Input/Input.hpp>
#include <Frigga/Physics/IPhysicsWorld.hpp>
#include <Frigga/ECS/UserComponentRegistry.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

#include <imgui.h>

class GameplayLayer: public fg::Layer
{
  public:
    GameplayLayer(skr::Arc<fra::Renderer> renderer, skr::Arc<fr::Registry> registry,
                  skr::Arc<fg::Scene> scene, skr::Arc<fg::PrimitiveMeshFactory> primitives,
                  skr::Arc<fg::SceneSimulationState> simulation,
                  skr::Arc<SelectionContext> selection,
                  skr::Arc<fg::IPhysicsWorld> physicsWorld,
                  skr::Arc<fg::UserComponentRegistry> userComponents,
                  skr::Arc<EditorPreferences> preferences, skr::Arc<fg::Input> input,
                  skr::Arc<fra::Window> window,
                  skr::Arc<diagnostics::FrameStatsHistory> frameStats,
                  skr::Arc<fra::TexturePool> textures, skr::Arc<fra::LightService> lights,
                  skr::Arc<fg::PlayWindowOutput> playWindow);
    ~GameplayLayer() override = default;

    void onAttach() override;
    void onDettach() override;
    void onSuspend() override;
    void onUpdate() override;
    void onGuiBegin() override;
    void onGuiEnd() override;

  private:
    void drawToolbar();
    void drawColliders(const ImVec2 &imageMin, const ImVec2 &imageSize);
    void syncMouseCapture();
    void syncFreyaUiPointer();
    /// Pointer, focus and mouse grab while the game is shown in the play window.
    void syncPlayWindowInput();
    bool computeActiveCamera(fra::Mat4 &viewOut, fra::Mat4 &projectionOut);

    skr::Arc<fra::Renderer> mRenderer;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<fg::Scene> mScene;
    skr::Arc<fg::PrimitiveMeshFactory> mPrimitives;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<SelectionContext> mSelection;
    skr::Arc<fg::IPhysicsWorld> mPhysicsWorld;
    skr::Arc<fg::UserComponentRegistry> mUserComponents;
    skr::Arc<EditorPreferences> mPreferences;
    skr::Arc<fg::Input> mInput;
    skr::Arc<fra::Window> mWindow;
    skr::Arc<fg::PlayWindowOutput> mPlayWindow;
    fg::ViewportTarget mViewport;
    FrameStatsOverlay mFrameStats;
    EditorViewport::AppliedQualityCache mQualityCache {};
    std::uint32_t mPendingWidth    = 1280;
    std::uint32_t mPendingHeight   = 720;
    bool mClaimOutput              = false;
    bool mGameplayWindowOpen       = false;
    bool mGameplayWindowBegun      = false;
    ImVec2 mLayoutAvail {};
    ImVec2 mLayoutImageMin {};
    bool mViewportHovered          = false;
    bool mMouseGrabbed             = false;
    /// Toggle via ToggleCursorLock (M): keep relative mouse while playing.
    bool mCursorLocked             = false;
};
