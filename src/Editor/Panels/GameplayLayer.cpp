#include <Frigga/Navigation/NavigationWorld.hpp>
#include <Frigga/ECS/Components/NavigationComponents.hpp>
#include "GameplayLayer.hpp"
#include "Editor/Theme/Carbon.hpp"

#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/App/DockLayout.hpp"
#include "Editor/Viewport/EditorViewportHost.hpp"
#include "Editor/Theme/UiScale.hpp"
#include "Editor/Viewport/ViewportDpi.hpp"
#include "Editor/Viewport/ViewportQuality.hpp"

#include <Frigga/Gui/Backends/imgui_impl_vulkan.h>
#include <Frigga/Gui/GuiLayer.hpp>
#include <Frigga/Input/Input.hpp>
#include <Frigga/Physics/ColliderDebugDraw.hpp>
#include <Frigga/ECS/Components/CameraComponent.hpp>
#include <Frigga/ECS/Components/TransformComponent.hpp>
#include <Frigga/ECS/TransformUtil.hpp>

#include <Freya/Platform/Platform.hpp>
#include <algorithm>
#include <cstdint>
#include <imgui.h>

GameplayLayer::GameplayLayer(skr::Arc<fra::Renderer> renderer, skr::Arc<fr::Registry> registry,
                             skr::Arc<fg::Scene> scene,
                             skr::Arc<fg::PrimitiveMeshFactory> primitives,
                             skr::Arc<fg::SceneSimulationState> simulation,
                             skr::Arc<SelectionContext> selection,
                             skr::Arc<fg::IPhysicsWorld> physicsWorld,
                             skr::Arc<fg::UserComponentRegistry> userComponents,
                             skr::Arc<EditorPreferences> preferences,
                             skr::Arc<fg::Input> input, skr::Arc<fra::Window> window,
                             skr::Arc<diagnostics::FrameStatsHistory> frameStats,
                             skr::Arc<fra::TexturePool> textures,
                             skr::Arc<fra::LightService> lights,
                             skr::Arc<fg::PlayWindowOutput> playWindow)
    : fg::Layer("Gameplay"), mRenderer(std::move(renderer)), mRegistry(std::move(registry)),
      mScene(std::move(scene)), mPrimitives(std::move(primitives)),
      mSimulation(std::move(simulation)), mSelection(std::move(selection)),
      mPhysicsWorld(std::move(physicsWorld)), mUserComponents(std::move(userComponents)),
      mPreferences(std::move(preferences)),
      mInput(std::move(input)), mWindow(std::move(window)),
      mPlayWindow(std::move(playWindow)), mViewport(mRenderer),
      mFrameStats(std::move(frameStats), mRenderer, mRegistry, std::move(textures),
                  std::move(lights))
{
}

void GameplayLayer::onAttach()
{
    // Editor owns the output target by default; prepare a dormant target size only.
}

void GameplayLayer::onDettach()
{
    if(mWindow && mMouseGrabbed)
    {
        mWindow->SetMouseGrab(false);
        mMouseGrabbed = false;
    }
    mCursorLocked = false;
    if(mInput)
    {
        mInput->SetGameplayViewportHovered(false);
    }
    mViewport.Release();
}

void GameplayLayer::onSuspend()
{
    mClaimOutput     = false;
    mViewportHovered = false;
    if(mInput)
    {
        mInput->SetGameplayViewportHovered(false);
    }
    if(mWindow && mMouseGrabbed)
    {
        mWindow->SetMouseGrab(false);
        mMouseGrabbed = false;
    }
    mCursorLocked = false;
    mViewport.Suspend();
}

void GameplayLayer::onUpdate()
{
    if(!mSimulation->IsPlaying())
    {
        mClaimOutput = false;
        if(mInput)
        {
            mInput->SetGameplayViewportHovered(false);
        }
        if(mWindow && mMouseGrabbed)
        {
            mWindow->SetMouseGrab(false);
            mMouseGrabbed = false;
        }
        mCursorLocked = false;
        return;
    }

    mClaimOutput = true;
    if(mPreferences &&
       EditorViewport::ApplyQualityPreferences(*mRenderer,
                                               mPreferences->graphics.gameplayViewport,
                                               mQualityCache))
    {
        fg::GuiLayer::RecreateMainPipeline(mRenderer);
    }
    mScene->PreferGameplayCamera();
}

void GameplayLayer::onGuiBegin()
{
    mGameplayWindowBegun = false;
    if(!mSimulation->IsPlaying())
    {
        mClaimOutput     = false;
        mGameplayWindowOpen = false;
        mViewportHovered = false;
        if(mInput)
        {
            mInput->SetGameplayViewportHovered(false);
        }
        if(mWindow && mMouseGrabbed)
        {
            mWindow->SetMouseGrab(false);
            mMouseGrabbed = false;
        }
        mCursorLocked = false;
        mFrameStats.Reset();
        EditorViewportHost::Request({&mViewport, 0, 0, false});
        return;
    }

    const auto title = EditorDock::WindowId("Gameplay");

    if(mSimulation->ConsumeFocusGameplayRequest())
    {
        ImGui::SetNextWindowFocus();
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    mGameplayWindowOpen = ImGui::Begin(title.c_str());
    mGameplayWindowBegun = true;
    if(mGameplayWindowOpen)
    {
        mClaimOutput = true;

        drawToolbar();

        mLayoutAvail = ImGui::GetContentRegionAvail();
        EditorViewport::ContentSizeToRenderPixels(mLayoutAvail, mPendingWidth, mPendingHeight);
        mLayoutImageMin = ImGui::GetCursorScreenPos();

        EditorViewportHost::Request({&mViewport, mPendingWidth, mPendingHeight,
                                     mClaimOutput && mSimulation->IsPlaying()});
        // After PumpEvents (window coords) and before RenderScene / Freya UI Begin.
        syncFreyaUiPointer();
    }
    else
    {
        mClaimOutput     = false;
        mViewportHovered = false;
        if(mInput)
        {
            mInput->SetGameplayViewportHovered(false);
        }
        if(mWindow && mMouseGrabbed)
        {
            mWindow->SetMouseGrab(false);
            mMouseGrabbed = false;
        }
        mCursorLocked = false;
        EditorViewportHost::Request({&mViewport, 0, 0, false});
        if(mRenderer)
        {
            mRenderer->GetUiContext().SetPointerFramebuffer(-1.0f, -1.0f);
        }
    }

    // Last, so it wins over the panel's hover state, and before the game runs this frame:
    // mouse move events carry window coordinates that the HUD pointer must override.
    if(mPlayWindow->IsActive())
    {
        syncPlayWindowInput();
    }
}

void GameplayLayer::onGuiEnd()
{
    if(!mGameplayWindowBegun)
    {
        return;
    }

    if(mGameplayWindowOpen && mSimulation->IsPlaying() && mPlayWindow->IsActive())
    {
        ImGui::TextDisabled("The game is running in the Frigga Play window.");
        const auto size = mPlayWindow->window->GetPixelSize();
        mFrameStats.Draw(mLayoutImageMin, mLayoutAvail, size.width, size.height);
    }
    else if(mGameplayWindowOpen && mSimulation->IsPlaying())
    {
        if(mViewport.IsActive())
        {
            mViewport.present(mLayoutAvail);
            mViewportHovered = ImGui::IsItemHovered() || mCursorLocked;
            if(mInput)
            {
                mInput->SetGameplayViewportHovered(mViewportHovered);
            }
            syncMouseCapture();
            // Editing gizmos (lights, cameras, audio) belong to the Editor viewport only;
            // physics and navigation overlays are available during play.
            drawColliders(mLayoutImageMin, mLayoutAvail);
            mFrameStats.Draw(mLayoutImageMin, mLayoutAvail, mViewport.Width(),
                             mViewport.Height());
        }
        else
        {
            mViewportHovered = false;
            if(mInput)
            {
                mInput->SetGameplayViewportHovered(false);
            }
        }
    }

    ImGui::End();
    ImGui::PopStyleVar();
    mGameplayWindowOpen = false;
    mGameplayWindowBegun = false;
}

void GameplayLayer::drawToolbar()
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, EditorUiScale::V(8.0f, 6.0f));
    ImGui::SetCursorPos(
        ImVec2(EditorUiScale::S(8.0f), ImGui::GetCursorPosY() + EditorUiScale::S(6.0f)));

    if(mSimulation->IsPaused())
    {
        if(ImGui::Button(ICON_FG_PLAY " Resume"))
        {
            mSimulation->Resume();
        }
        if(ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Resume play (Ctrl+P)");
        }
    }
    else
    {
        if(ImGui::Button(ICON_FG_PAUSE " Pause"))
        {
            mSimulation->Pause();
        }
        if(ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Pause play (Ctrl+P)");
        }
    }

    ImGui::SameLine();
    if(ImGui::Button(ICON_FG_STEP " Step"))
    {
        mSimulation->Step();
    }
    if(ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Step one physics tick (Ctrl+.)");
    }

    ImGui::SameLine();
    if(ImGui::Button(ICON_FG_STOP " Stop"))
    {
        mSimulation->Stop();
    }
    if(ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Stop and restore edit scene (Ctrl+Shift+P)");
    }

    ImGui::SameLine();
    bool showColliders = mSimulation->GetShowColliders();
    if(Carbon::Checkbox(ICON_FG_BOUNDING_BOX " Colliders", &showColliders))
    {
        mSimulation->SetShowColliders(showColliders);
    }

    ImGui::SameLine();
    bool profileOnPlay = mSimulation->GetProfileOnPlay();
    ImGui::BeginDisabled(mSimulation->IsPlaying());
    if(Carbon::Checkbox(ICON_FG_ACTIVITY " Profile", &profileOnPlay))
    {
        mSimulation->SetProfileOnPlay(profileOnPlay);
    }
    ImGui::EndDisabled();
    if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    {
        ImGui::SetTooltip(mSimulation->IsProfiling()
                              ? "Freyr Perfetto trace recording (ends on Stop)"
                              : "Record a Freyr Perfetto trace for the next Play session");
    }

    ImGui::SameLine();
    bool cursorLocked = mInput && mInput->IsCursorLocked();
    if(Carbon::Checkbox(ICON_FG_CURSOR " Cursor Lock", &cursorLocked))
    {
        if(mInput)
        {
            mInput->SetCursorLocked(cursorLocked);
        }
        mCursorLocked = cursorLocked;
        if(!cursorLocked && mWindow && mMouseGrabbed &&
           !(mViewportHovered && ImGui::IsMouseDown(ImGuiMouseButton_Right)))
        {
            mWindow->SetMouseGrab(false);
            mMouseGrabbed = false;
        }
    }
    if(ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Lock mouse to gameplay viewport (M)");
    }

    ImGui::SameLine();
    ImGui::TextDisabled(mSimulation->IsPaused() ? "Paused" : "Playing");

    mFrameStats.DrawToolbarButton();

    ImGui::PopStyleVar();
    ImGui::Dummy(EditorUiScale::V(0.0f, 4.0f));
}

void GameplayLayer::drawColliders(const ImVec2 &imageMin, const ImVec2 &imageSize)
{
    const auto &navigation = mSimulation->GetNavigationWorld();
    bool drawMesh = false;
    if(navigation && navigation->Mesh().IsBuilt())
    {
        mRegistry->CreateMutation()->Each([&](fr::Entity, const fg::NavMeshSurfaceComponent &s) {
            drawMesh |= s.built && s.drawDebug;
        });
    }
    if(!drawMesh && !mSimulation->GetShowColliders())
    {
        return;
    }

    fra::Mat4 view;
    fra::Mat4 projection;
    if(!computeActiveCamera(view, projection))
    {
        return;
    }

    if(drawMesh)
    {
        fg::ColliderDebugDraw::DrawNavMesh(ImGui::GetWindowDrawList(), navigation->Mesh(), view,
                                           projection, imageMin, imageSize);
    }
    if(!mSimulation->GetShowColliders())
    {
        return;
    }
    const fr::Entity selected =
        mSelection->HasSelection() ? mSelection->Get() : SelectionContext::Invalid;
    fg::ColliderDebugDraw::Draw(ImGui::GetWindowDrawList(), mRegistry, mPrimitives, view,
                                projection, imageMin, imageSize, selected, mPhysicsWorld,
                                /*dimInactiveBodies=*/true, mUserComponents);
}

bool GameplayLayer::computeActiveCamera(fra::Mat4 &viewOut, fra::Mat4 &projectionOut)
{
    const fr::Entity camera = mScene->GetMainCameraEntity();

    fra::Vec3 position {0.0f};
    fra::Quat rotation {0.0f, 0.0f, 0.0f, 1.0f};
    float      fovDegrees = 60.0f;
    float      nearPlane  = 0.1f;
    float      farPlane   = 1000.0f;
    bool       found      = false;

    mRegistry->TryGetComponents<fg::TransformComponent>(
        camera, [&](const fg::TransformComponent &transform) {
            const auto pose = fg::TransformUtil::GetWorldPose(*mRegistry, camera);
            position        = pose.position;
            rotation        = pose.rotation;
            (void)transform;
        });
    mRegistry->TryGetComponents<fg::CameraComponent>(
        camera, [&](const fg::CameraComponent &cam) {
            fovDegrees = cam.fovDegrees;
            nearPlane  = cam.nearPlane;
            farPlane   = cam.farPlane;
            found      = true;
        });
    if(!found)
    {
        return false;
    }

    const float aspect = mPendingHeight > 0
                             ? static_cast<float>(mPendingWidth) /
                                   static_cast<float>(mPendingHeight)
                             : 16.0f / 9.0f;

    const auto matrices = fg::ViewportTarget::Compute(mRenderer, position, rotation, fovDegrees,
                                                      nearPlane, farPlane, aspect);
    viewOut       = matrices.view;
    projectionOut = matrices.projection;
    return true;
}

void GameplayLayer::syncPlayWindowInput()
{
    const auto &window = *mPlayWindow->window;
    const bool focused = window.HasKeyboardFocus();

    float fbX = -1.0f;
    float fbY = -1.0f;
    if(window.HasMouseFocus())
    {
        const auto pointer = window.GetMousePosition();
        fbX                = pointer.x;
        fbY                = pointer.y;
    }
    mRenderer->GetUiContext().SetPointerFramebuffer(fbX, fbY);

    if(mInput)
    {
        mInput->SetGameplayViewportHovered(focused);
    }
    const bool wantGrab =
        focused && mSimulation->IsRunning() && mInput &&
        (mInput->IsCursorLocked() || fra::Platform::GetMouseState().IsDown(fra::MouseButton::Right));
    if(wantGrab != mPlayWindow->window->IsMouseGrab())
    {
        mPlayWindow->window->SetMouseGrab(wantGrab);
    }
}

void GameplayLayer::syncFreyaUiPointer()
{
    // The play window drives the game pointer itself (syncPlayWindowInput).
    if(!mRenderer || mPlayWindow->IsActive())
    {
        return;
    }

    float fbX = -1.0f;
    float fbY = -1.0f;

    // Use the pending claim size — ApplyClaims runs after onGuiBegin, and HUD
    // Begin uses that same offscreen extent once the claim is active.
    if(mClaimOutput && mSimulation->IsPlaying() && mPendingWidth > 0 &&
       mPendingHeight > 0 && mLayoutAvail.x > 0.0f && mLayoutAvail.y > 0.0f)
    {
        const ImVec2 mouse = ImGui::GetMousePos();
        // The statistics overlay covers the game HUD: do not click through it.
        if(mFrameStats.Contains(mouse) ||
           !fg::ViewportTarget::MapScreenToFramebuffer(
               mouse, mLayoutImageMin, mLayoutAvail, mPendingWidth, mPendingHeight, fbX,
               fbY))
        {
            fbX = -1.0f;
            fbY = -1.0f;
        }
    }

    mRenderer->GetUiContext().SetPointerFramebuffer(fbX, fbY);
}

void GameplayLayer::syncMouseCapture()
{
    if(!mWindow)
    {
        return;
    }

    // ToggleCursorLock is handled by gameplay (ThirdPersonCameraSystem) via Input.
    const bool cursorLocked = mInput && mInput->IsCursorLocked();
    mCursorLocked           = cursorLocked;

    const bool holdLook =
        mViewportHovered && ImGui::IsMouseDown(ImGuiMouseButton_Right) &&
        !ImGui::IsAnyItemActive();

    const bool wantGrab =
        mSimulation->IsPlaying() && mSimulation->IsRunning() &&
        (cursorLocked || holdLook);

    if(wantGrab && !mMouseGrabbed)
    {
        mWindow->SetMouseGrab(true);
        mMouseGrabbed = true;
    }
    else if(!wantGrab && mMouseGrabbed)
    {
        mWindow->SetMouseGrab(false);
        mMouseGrabbed = false;
    }
}
