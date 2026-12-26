#include "EditorLayer.hpp"
#include "Editor/Theme/Carbon.hpp"

#include "Editor/App/DockLayout.hpp"
#include "Editor/History/ApplyHistory.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/Theme/UiScale.hpp"
#include "Editor/Ui/HistoryShortcut.hpp"
#include "Editor/Viewport/ComponentGizmos.hpp"
#include "Editor/Viewport/EditorViewportHost.hpp"
#include "Editor/Viewport/FocusBounds.hpp"
#include "Editor/Viewport/GroupTransform.hpp"
#include "Editor/Viewport/SceneGeometry.hpp"
#include "Editor/Viewport/ViewAxes.hpp"
#include "Editor/Viewport/ViewportDpi.hpp"
#include "Editor/Viewport/ViewportQuality.hpp"
#include "Frigga/Asset/FreyaHandles.hpp"
#include "Frigga/ECS/Components/MeshComponent.hpp"
#include "Frigga/ECS/Components/TerrainComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"
#include "Frigga/Editor/AudioDebugDraw.hpp"
#include "Frigga/Editor/CameraDebugDraw.hpp"
#include "Frigga/Editor/InfiniteGridDraw.hpp"
#include "Frigga/Editor/LightDebugDraw.hpp"
#include "Frigga/Gui/Backends/imgui_impl_vulkan.h"
#include "Frigga/Gui/GuiLayer.hpp"
#include "Frigga/Physics/ColliderDebugDraw.hpp"
#include "Frigga/Scene/SceneLayers.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include <Freya/Math/Math.hpp>
#include <imgui.h>

#include <Freya/Advanced.hpp>

namespace
{
    constexpr float kPitchLimitDegrees     = 89.0f;
    constexpr float kMinOrbitDistance      = 0.25f;
    constexpr float kDefaultEditorFovDegrees = 50.0f;
    constexpr float kMinFovDegrees           = 1.0f;
    constexpr float kMaxFovDegrees           = 179.0f;
    constexpr float kFovZoomDegreesPerSecond = 5.0f;
}

EditorLayer::EditorLayer(skr::Arc<fra::Renderer> renderer, skr::Arc<fr::Registry> registry,
                         skr::Arc<fg::PrimitiveMeshFactory> primitives,
                         skr::Arc<SelectionContext> selection, skr::Arc<fg::Scene> scene,
                         skr::Arc<fg::SceneSimulationState> simulation,
                         skr::Arc<fg::UserComponentRegistry> userComponents,
                         skr::Arc<EditorPreferences> preferences, skr::Arc<TerrainPanel> terrain,
                         skr::Arc<ProjectSession> session, skr::Arc<fra::MeshPool> meshPool,
                         skr::Arc<fg::NavigationWorld> navigation,
                         skr::Arc<ResourcesLayer> resources, skr::Arc<AssetLibrary> library,
                         skr::Arc<CommandHistory> history)
    : fg::Layer("Editor"), mRenderer(std::move(renderer)), mRegistry(std::move(registry)),
      mPrimitives(std::move(primitives)), mSelection(std::move(selection)),
      mScene(std::move(scene)), mSimulation(std::move(simulation)),
      mUserComponents(std::move(userComponents)), mPreferences(std::move(preferences)),
      mTerrain(std::move(terrain)), mSession(std::move(session)), mMeshPool(std::move(meshPool)),
      mViewport(mRenderer), mNavigation(std::move(navigation)), mResources(std::move(resources)),
      mLibrary(std::move(library)), mHistory(std::move(history))
{
    // The toolbar shows the progress, so the bake must not block the frame.
    mNavigation->SetAsyncBake(true);
}

void EditorLayer::onAttach()
{
}

void EditorLayer::onDettach()
{
    mViewport.Release();
    mWidth  = 0;
    mHeight = 0;
}

void EditorLayer::onSuspend()
{
    mClaimOutput     = false;
    mViewportHovered = false;
    mViewportFocused = false;
    mNavMode         = NavMode::None;
    mViewport.Suspend();
    mWidth  = 0;
    mHeight = 0;
}

void EditorLayer::onUpdate()
{
    consumePickResult();
    // Same step as the Hierarchy: whichever panel asked, it runs once here.
    ApplyPendingHistory(*mHistory, *mSelection, *mRegistry, mSimulation->IsPlaying());

    if(mSimulation->IsPlaying())
    {
        mClaimOutput     = false;
        mViewportHovered = false;
        mViewportFocused = false;
        mNavMode         = NavMode::None;
        return;
    }

    if(mPreferences &&
       EditorViewport::ApplyQualityPreferences(*mRenderer,
                                               mPreferences->graphics.editorViewport,
                                               mQualityCache))
    {
        fg::GuiLayer::RecreateMainPipeline(mRenderer);
    }

    mScene->PreferEditorCamera();

    if(mSelection->ConsumeFocusRequest(ImGui::GetFrameCount()))
    {
        focusSelection();
    }
}

void EditorLayer::onGuiBegin()
{
    ImGuizmo::BeginFrame();
    mEditorWindowBegun = false;

    if(mSimulation->IsPlaying())
    {
        mClaimOutput       = false;
        mEditorWindowOpen  = false;
        mViewportHovered   = false;
        mViewportFocused   = false;
        mNavMode           = NavMode::None;
        // Play restores the scene on Stop; a drag begun before it is not recorded.
        mGizmoDrag = {};
        EditorViewportHost::Request({&mViewport, 0, 0, false});
        return;
    }

    const auto title = EditorDock::WindowId("Editor");

    if(mSimulation->ConsumeFocusEditorRequest())
    {
        ImGui::SetNextWindowFocus();
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    mEditorWindowOpen = ImGui::Begin(title.c_str());
    mEditorWindowBegun = true;
    if(mEditorWindowOpen)
    {
        mViewportFocused =
            ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        mClaimOutput = true;

        drawToolbar();

        mLayoutAvail = ImGui::GetContentRegionAvail();
        EditorViewport::ContentSizeToRenderPixels(mLayoutAvail, mPendingWidth, mPendingHeight);
        mLayoutImageMin = ImGui::GetCursorScreenPos();

        EditorViewportHost::Request({&mViewport, mPendingWidth, mPendingHeight,
                                     mClaimOutput && !mSimulation->IsPlaying()});
    }
    else
    {
        mClaimOutput     = false;
        mViewportHovered = false;
        mViewportFocused = false;
        mNavMode         = NavMode::None;
        EditorViewportHost::Request({&mViewport, 0, 0, false});
    }
}

void EditorLayer::onGuiEnd()
{
    if(!mEditorWindowBegun)
    {
        return;
    }

    if(mEditorWindowOpen && !mSimulation->IsPlaying())
    {
        mWidth  = mPendingWidth;
        mHeight = mPendingHeight;

        if(mViewport.IsActive())
        {
            mViewport.present(mLayoutAvail);
            mViewportHovered = ImGui::IsItemHovered();
            acceptAssetDrop();
            const float radius = EditorUiScale::S(54);
            const float inset  = radius + EditorUiScale::S(8);
            const ImVec2 center{mLayoutImageMin.x + mLayoutAvail.x - inset,
                                mLayoutImageMin.y + inset};
            const ImVec2 mouse = ImGui::GetMousePos();
            const float margin = EditorUiScale::S(10);
            const ImVec2 tools{mLayoutImageMin.x + margin, mLayoutImageMin.y + margin};
            const float size = std::min(EditorUiScale::S(40), (mLayoutAvail.y - 2 * margin) / 3);
            const bool visible = !mScene->IsUsingPreviewCamera() && mLayoutAvail.y >= 2 * inset &&
                                 mLayoutAvail.x >= 2 * inset + size + margin;
            mTerrain->Select(mSelection->Get());
            const bool sculpt = !mSimulation->IsPlaying() && mSelection->HasSelection() &&
                                mTerrain->Sculpting() &&
                                mRegistry->HasComponent<fg::TerrainComponent>(mSelection->Get());
            const bool showTools =
                !sculpt && size >= EditorUiScale::S(22) && mLayoutAvail.x >= size + 2 * margin;
            const bool overTools = showTools && ImGui::IsMouseHoveringRect(
                                                    tools, {tools.x + size, tools.y + 3 * size});
            mViewportHovered &= !overTools;
            const bool inside = std::hypot(mouse.x - center.x, mouse.y - center.y) <= radius;
            bool hovered = false;
            if(visible && (mNavMode == NavMode::ViewGizmo ||
                           (inside && mViewportHovered && mNavMode == NavMode::None &&
                            !ImGuizmo::IsUsing())))
            {
                ImGui::SetCursorScreenPos({center.x - radius, center.y - radius});
                ImGui::InvisibleButton("##ViewGizmo", {2 * radius, 2 * radius});
                hovered = inside && ImGui::IsItemHovered();
                if(ImGui::IsItemActivated())
                {
                    mNavMode = NavMode::ViewGizmo;
                    syncOrbitPivot(mScene->GetEditorCamera().transform);
                }
            }
            handleNavigation();

            fra::Mat4 view;
            fra::Mat4 projection;
            const bool hasCamera = computeActiveCamera(view, projection);

            const bool navigating = mNavMode != NavMode::None;
            ImGuizmo::Enable(!navigating);
            const bool toolClick = overTools && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
            std::optional<fr::Entity> markerHit;
            bool terrainHit = false;
            // Back to front: grid, terrain brush, colliders, component icons, then the transform
            // gizmo.
            if(hasCamera)
            {
                const fr::Entity selected = mSelection->HasSelection() ? mSelection->Get()
                                                                       : SelectionContext::Invalid;
                if(mDrawGrid && mLayoutAvail.x >= 1.0f && mLayoutAvail.y >= 1.0f)
                {
                    // Infinite Y=0 grid clipped to the visible ground region (soft contrast).
                    fg::InfiniteGridDraw::Draw(ImGui::GetWindowDrawList(), view, projection,
                                               mLayoutImageMin, mLayoutAvail);
                }
                if(sculpt && !fg::SceneLayers::IsHidden(*mRegistry, selected))
                {
                    const auto world = fg::TransformUtil::GetWorldMatrix(*mRegistry, selected);
                    mRegistry->TryGetComponents<fg::TerrainComponent>(
                        selected, [&](fg::TerrainComponent &terrain) {
                            terrainHit = mTerrain->Viewport(
                                terrain, world, projection * view, mLayoutImageMin, mLayoutAvail,
                                mViewportHovered && !navigating && !hovered && !toolClick);
                        });
                }
                // The selected collider is always outlined; "Show colliders" adds the others.
                const bool allColliders = mSimulation->GetShowColliders();
                if(allColliders || mSelection->HasSelection())
                {
                    fg::ColliderDebugDraw::Draw(
                        ImGui::GetWindowDrawList(), mRegistry, mPrimitives, view, projection,
                        mLayoutImageMin, mLayoutAvail,
                        !allColliders || mHighlightCollider ? selected : SelectionContext::Invalid,
                        {}, false, mUserComponents, !allColliders);
                }
                if(mDrawLightGizmos)
                {
                    fg::LightDebugDraw::Draw(ImGui::GetWindowDrawList(), mRegistry, view,
                                             projection, mLayoutImageMin, mLayoutAvail, selected);
                }
                if(mDrawCameraGizmos)
                {
                    fg::CameraDebugDraw::Draw(ImGui::GetWindowDrawList(), mRegistry, view,
                                              projection, mLayoutImageMin, mLayoutAvail, selected,
                                              mScene->GetMainCameraEntity());
                }
                if(mDrawAudioGizmos)
                {
                    fg::AudioDebugDraw::Draw(ImGui::GetWindowDrawList(), mRegistry, view,
                                             projection, mLayoutImageMin, mLayoutAvail, selected);
                }
                if(mDrawComponentGizmos && mUserComponents)
                {
                    ComponentGizmos gizmos(projection * view, mLayoutImageMin, mLayoutAvail);
                    gizmos.Draw(*mRegistry, *mUserComponents, selected);
                    markerHit = gizmos.HoveredMarker();
                }
            }
            if(hasCamera)
            {
                drawGroupOutlines(projection * view);
            }
            drawGizmos(mLayoutImageMin, mLayoutAvail, !sculpt && !navigating && !toolClick);
            if(!terrainHit) handlePicking(mLayoutImageMin, mLayoutAvail, markerHit);
            if(showTools)
            {
                drawTransformTools(tools, size);
            }
            if(visible)
            {
                drawViewGizmo(center, hovered);
            }
            if(mNavMode == NavMode::ViewGizmo &&
               (!visible || !ImGui::IsMouseDown(ImGuiMouseButton_Left)))
            {
                mNavMode = NavMode::None;
            }
        }
        else
        {
            mViewportHovered = false;
            mNavMode         = NavMode::None;
        }

        // Undo/redo follows the Hierarchy's rules: the sculpt brush owns Ctrl+Z while it is active.
        if((mViewportHovered || mViewportFocused) && mNavMode == NavMode::None &&
           !ImGuizmo::IsUsing() && !ImGui::GetIO().WantTextInput && !mTerrain->Sculpting())
        {
            if(const auto step = PollHistoryShortcut(); step != HistoryStep::None)
            {
                mHistory->RequestStep(step);
            }
        }

        // Hovering is enough for shortcuts, so typing in another panel or its Ctrl shortcuts
        // must not trigger them.
        if((mViewportHovered || mViewportFocused) && mNavMode == NavMode::None &&
           !ImGuizmo::IsUsing() && !ImGui::GetIO().WantTextInput && !ImGui::GetIO().KeyCtrl)
        {
            if(ImGui::IsKeyPressed(ImGuiKey_W))
            {
                mOperation = ImGuizmo::TRANSLATE;
            }
            else if(ImGui::IsKeyPressed(ImGuiKey_E))
            {
                mOperation = ImGuizmo::ROTATE;
            }
            else if(ImGui::IsKeyPressed(ImGuiKey_R))
            {
                mOperation = ImGuizmo::SCALE;
            }
            else if(ImGui::IsKeyPressed(ImGuiKey_F))
            {
                mScene->GetEditorCamera().fovDegrees = kDefaultEditorFovDegrees;
                focusSelection();
            }
        }
    }

    ImGui::End();
    ImGui::PopStyleVar();
    mEditorWindowOpen = false;
    mEditorWindowBegun = false;
}

void EditorLayer::drawToolbar()
{
    const float pad = EditorUiScale::S(8);
    ImGui::SetCursorPos({pad, ImGui::GetCursorPosY() + EditorUiScale::S(5)});
    drawPlayButton();

    ImGui::SameLine();
    bool playInNewWindow = mSession->GetPlayInNewWindow();
    if(Carbon::Checkbox("New Window", &playInNewWindow))
    {
        mSession->SetPlayInNewWindow(playInNewWindow);
    }
    ImGui::SetItemTooltip(
        "Play opens the game in its own window, so the Editor does not render it. "
        "Profile on Play applies there.");

    ImGui::SameLine();
    const char *settings = ICON_FG_LAYERS "  " ICON_FG_CHEVRON_DOWN "##Overlays";
    const float width =
        ImGui::CalcTextSize(settings, nullptr, true).x + 2 * ImGui::GetStyle().FramePadding.x;
    const float right     = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - width - pad;
    const float modeWidth = ImGui::CalcTextSize("World").x + ImGui::GetFrameHeight() + 2 * pad;
    if(ImGui::GetCursorPosX() + modeWidth < right)
    {
        ImGui::BeginDisabled(mOperation == ImGuizmo::SCALE);
        ImGui::SetNextItemWidth(modeWidth);
        if(ImGui::BeginCombo("##TransformSpace", mMode == ImGuizmo::LOCAL ? "Local" : "World"))
        {
            if(ImGui::Selectable("Local", mMode == ImGuizmo::LOCAL)) mMode = ImGuizmo::LOCAL;
            if(ImGui::Selectable("World", mMode == ImGuizmo::WORLD)) mMode = ImGuizmo::WORLD;
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
    }
    if constexpr(EditorViewportHost::kDebugClaims)
    {
        const ImVec2 fb = EditorViewport::FramebufferScale();
        const auto img  = fra::Advanced(*mRenderer).GetViewportImage();
        ImGui::TextDisabled("claim %ux%u  img %ux%u  fb %.2f", mPendingWidth, mPendingHeight,
                            img.valid ? img.width : 0u, img.valid ? img.height : 0u, fb.x);
        ImGui::SameLine();
    }

    ImGui::SetCursorPosX(std::max(right, ImGui::GetCursorPosX()));
    if(ImGui::Button(settings)) ImGui::OpenPopup("ViewportSettings");
    ImGui::SetItemTooltip("Viewport overlays and profiling");
    drawOverlaySettings();
    ImGui::Dummy(EditorUiScale::V(0, 2));
}

void EditorLayer::drawPlayButton()
{
    if(const auto progress = mNavigation->BakeProgress())
    {
        char label[32] {};
        std::snprintf(label, sizeof(label), "NavMesh %.0f%%", *progress * 100.0f);
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, Carbon::Color().buttonPrimary);
        ImGui::ProgressBar(*progress, {EditorUiScale::S(150), ImGui::GetFrameHeight()}, label);
        ImGui::PopStyleColor();
        ImGui::SetItemTooltip("Baking the navigation mesh. The game is already running;\n"
                              "agents start moving when it finishes. Stop cancels.");
        return;
    }
    if(ImGui::Button(ICON_FG_PLAY " Play"))
    {
        mSession->RequestPlay(*mSimulation);
    }
    ImGui::SetItemTooltip(mSession->GetPlayInNewWindow()
                              ? "Play in a separate window with only the game (Ctrl+P)"
                              : "Play simulation (Ctrl+P)");
}

void EditorLayer::drawOverlaySettings()
{
    const auto anchor = ImGui::GetItemRectMax();
    ImGui::SetNextWindowPos({anchor.x, anchor.y + EditorUiScale::S(5)}, ImGuiCond_Appearing,
                            {1, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, EditorUiScale::V(14, 12));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, EditorUiScale::V(10, 8));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, EditorUiScale::S(6));
    if(ImGui::BeginPopup("ViewportSettings"))
    {
        ImGui::TextDisabled("Viewport Overlays");
        Carbon::Checkbox("Floor grid", &mDrawGrid);

        ImGui::SeparatorText("Gizmos");
        Carbon::Checkbox("Lights", &mDrawLightGizmos);
        Carbon::Checkbox("Cameras", &mDrawCameraGizmos);
        Carbon::Checkbox("Audio", &mDrawAudioGizmos);
        ImGui::SetItemTooltip("Audio sources and listeners");
        Carbon::Checkbox("Module components", &mDrawComponentGizmos);
        ImGui::SetItemTooltip("Gizmos drawn by gameplay module components");

        ImGui::SeparatorText(ICON_FG_BOUNDING_BOX " Colliders");
        bool colliders = mSimulation->GetShowColliders();
        if(Carbon::Checkbox("Show all colliders", &colliders)) mSimulation->SetShowColliders(colliders);
        ImGui::SetItemTooltip("The selected collider is always outlined (Ctrl+Shift+C)");
        ImGui::BeginDisabled(!colliders);
        Carbon::Checkbox("Highlight selected collider", &mHighlightCollider);
        ImGui::EndDisabled();

        ImGui::SeparatorText(ICON_FG_ACTIVITY " Profiling");
        bool profile = mSimulation->GetProfileOnPlay();
        if(Carbon::Checkbox("Profile on Play", &profile)) mSimulation->SetProfileOnPlay(profile);
        ImGui::TextDisabled("Record a Perfetto trace until Stop.");
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(3);
}

void EditorLayer::drawTransformTools(ImVec2 origin, float size)
{
    struct Tool
    {
        ImGuizmo::OPERATION operation;
        const char *name;
        const char *description;
        const char *shortcut;
    };
    constexpr Tool tools[] = {
        {ImGuizmo::TRANSLATE, "Move",   "Move selected items.",   "W"},
        {ImGuizmo::ROTATE,    "Rotate", "Rotate selected items.", "E"},
        {ImGuizmo::SCALE,     "Scale",  "Resize selected items.", "R"},
    };
    auto *draw           = ImGui::GetWindowDrawList();
    draw->AddRectFilled(origin, {origin.x + size, origin.y + 3 * size},
                        Carbon::U32(Carbon::Color().layer01));
    for(int i = 0; i < 3; ++i)
    {
        const auto &tool = tools[i];
        const ImVec2 top{origin.x, origin.y + i * size};
        ImGui::SetCursorScreenPos(top);
        if(ImGui::InvisibleButton(tool.name, {size, size})) mOperation = tool.operation;
        const bool active = mOperation == tool.operation;
        if(active || ImGui::IsItemHovered())
        {
            draw->AddRectFilled(top, {top.x + size, top.y + size},
                                Carbon::U32(active ? Carbon::Color().buttonPrimary
                                                   : Carbon::Color().layerHover));
        }
        if(i > 0) draw->AddLine(top, {top.x + size, top.y}, Carbon::U32(Carbon::Color().borderSubtle));

        const auto p = [=](float x, float y) {
            return ImVec2(top.x + size * (0.5f + x), top.y + size * (0.5f + y));
        };
        const ImU32 ink    = Carbon::U32(active ? Carbon::Color().textOnColor
                                                 : Carbon::Color().textPrimary);
        const float stroke = size * 0.045f;
        if(tool.operation == ImGuizmo::TRANSLATE)
        {
            for(float d: {-1.f, 1.f})
            {
                draw->AddTriangleFilled(p(.32f * d, 0), p(.18f * d, -.085f), p(.18f * d, .085f),
                                        ink);
                draw->AddTriangleFilled(p(0, .32f * d), p(-.085f, .18f * d), p(.085f, .18f * d),
                                        ink);
            }
            draw->AddLine(p(-.2f, 0), p(.2f, 0), ink, stroke);
            draw->AddLine(p(0, -.2f), p(0, .2f), ink, stroke);
        }
        else if(tool.operation == ImGuizmo::ROTATE)
        {
            for(float angle: {0.f, IM_PI})
            {
                draw->PathArcTo(p(0, 0), size * .25f, angle + .34f, angle + IM_PI - .28f);
                draw->PathStroke(ink, stroke);
            }
            draw->AddTriangleFilled(p(-.25f, -.06f), p(-.33f, .1f), p(-.15f, .1f), ink);
            draw->AddTriangleFilled(p(.25f, .06f), p(.33f, -.1f), p(.15f, -.1f), ink);
            draw->AddCircleFilled(p(0, 0), size * .065f, ink);
        }
        else
        {
            draw->AddRect(p(-.19f, -.26f), p(.26f, .19f), ink, 0, stroke);
            draw->AddRectFilled(p(-.28f, .01f), p(-.01f, .28f), ink);
            draw->AddLine(p(-.03f, .03f), p(.14f, -.14f), ink, stroke);
            draw->AddTriangleFilled(p(.18f, -.18f), p(.02f, -.15f), p(.15f, -.02f), ink);
        }

        if(ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
        {
            ImGui::SetNextWindowPos({top.x + size + EditorUiScale::S(7), top.y});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, EditorUiScale::V(12, 9));
            if(ImGui::BeginTooltip())
            {
                ImGui::TextUnformatted(tool.name);
                ImGui::TextUnformatted(tool.description);
                ImGui::TextDisabled("Shortcut: %s", tool.shortcut);
                ImGui::EndTooltip();
            }
            ImGui::PopStyleVar();
        }
    }
}

void EditorLayer::consumePickResult()
{
    std::uint32_t id = 0;
    if(!mRenderer->TryConsumePickResult(id))
    {
        return;
    }

    applyPick(id == SelectionContext::Invalid ? SelectionContext::Invalid
                                              : static_cast<fr::Entity>(id));
}

bool EditorLayer::isPickLocked(fr::Entity entity) const
{
    return mRegistry->IsAlive(entity) &&
           fg::SceneLayers::IsLocked(*mScene, *mRegistry, entity);
}

void EditorLayer::applyPick(fr::Entity entity)
{
    if(entity != SelectionContext::Invalid && isPickLocked(entity))
    {
        // Same as clicking empty space.
        entity = SelectionContext::Invalid;
    }
    if(!mPickAdditive)
    {
        mSelection->Select(entity);
    }
    else if(entity != SelectionContext::Invalid)
    {
        mSelection->Toggle(entity);
    }
}

void EditorLayer::handlePicking(const ImVec2 &imageMin, const ImVec2 &imageSize,
                                std::optional<fr::Entity> markerHit)
{
    ImGuiIO &io = ImGui::GetIO();

    if(!mViewportHovered || mNavMode != NavMode::None || io.KeyAlt ||
       ImGuizmo::IsUsing() || ImGuizmo::IsOver() ||
       !ImGui::IsMouseClicked(ImGuiMouseButton_Left))
    {
        return;
    }

    if(mWidth == 0 || mHeight == 0 || imageSize.x <= 0.0f || imageSize.y <= 0.0f)
    {
        return;
    }

    const ImVec2 mouse = ImGui::GetMousePos();
    const float u      = (mouse.x - imageMin.x) / imageSize.x;
    const float v      = (mouse.y - imageMin.y) / imageSize.y;
    if(u < 0.0f || v < 0.0f || u >= 1.0f || v >= 1.0f)
    {
        return;
    }

    mPickAdditive = io.KeyCtrl || io.KeyShift;
    if(markerHit && !isPickLocked(*markerHit))
    {
        applyPick(*markerHit);
        return;
    }

    // Prefer light/camera/audio gizmos (screen-space) over GPU mesh pick; hidden ones are not
    // clickable.
    fra::Mat4 view;
    fra::Mat4 projection;
    if(computeActiveCamera(view, projection))
    {
        if(const auto cameraHit =
               mDrawCameraGizmos ? fg::CameraDebugDraw::HitTest(mRegistry, view, projection, imageMin,
                                                             imageSize, mouse)
                                : std::nullopt;
               cameraHit && !isPickLocked(*cameraHit))
        {
            applyPick(*cameraHit);
            return;
        }
        if(const auto audioHit =
               mDrawAudioGizmos ? fg::AudioDebugDraw::HitTest(mRegistry, view, projection, imageMin,
                                                             imageSize, mouse)
                                : std::nullopt;
               audioHit && !isPickLocked(*audioHit))
        {
            applyPick(*audioHit);
            return;
        }
        if(const auto lightHit =
               mDrawLightGizmos ? fg::LightDebugDraw::HitTest(mRegistry, view, projection, imageMin,
                                                             imageSize, mouse)
                                : std::nullopt;
               lightHit && !isPickLocked(*lightHit))
        {
            applyPick(*lightHit);
            return;
        }
    }

    const auto x = static_cast<std::uint32_t>(u * static_cast<float>(mWidth));
    const auto y = static_cast<std::uint32_t>(v * static_cast<float>(mHeight));
    mRenderer->RequestPick(std::min(x, mWidth - 1), std::min(y, mHeight - 1));
}

void EditorLayer::handleNavigation()
{
    fg::TransformComponent &camera = mScene->GetEditorCamera().transform;
    ImGuiIO &io                    = ImGui::GetIO();
    const float dt                 = std::max(io.DeltaTime, 0.0f);

    const bool allowStart =
        mViewportHovered && !ImGuizmo::IsUsing() && mNavMode == NavMode::None;

    if(allowStart)
    {
        if(ImGui::IsMouseClicked(ImGuiMouseButton_Right))
        {
            mNavMode = NavMode::Fly;
            extractYawPitch(camera, mFlyYawDegrees, mFlyPitchDegrees);
        }
        else if(io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
        {
            mNavMode = NavMode::Orbit;
            syncOrbitPivot(camera);
        }
        else if(ImGui::IsMouseClicked(ImGuiMouseButton_Middle))
        {
            mNavMode = NavMode::Pan;
            syncOrbitPivot(camera);
        }
    }

    if(mNavMode == NavMode::Fly && !ImGui::IsMouseDown(ImGuiMouseButton_Right))
    {
        mNavMode = NavMode::None;
    }
    else if(mNavMode == NavMode::Orbit &&
            !(io.KeyAlt && ImGui::IsMouseDown(ImGuiMouseButton_Left)))
    {
        mNavMode = NavMode::None;
    }
    else if(mNavMode == NavMode::Pan && !ImGui::IsMouseDown(ImGuiMouseButton_Middle))
    {
        mNavMode = NavMode::None;
    }

    // Scroll zooms by adjusting the editor camera FOV (position stays put).
    if((mViewportHovered || mNavMode != NavMode::None) && io.MouseWheel != 0.0f &&
       !ImGuizmo::IsUsing())
    {
        auto &editorCamera = mScene->GetEditorCamera();
        // Scroll up zooms in (narrower FOV), rate in degrees/second.
        editorCamera.fovDegrees = std::clamp(
            editorCamera.fovDegrees - io.MouseWheel * kFovZoomDegreesPerSecond * dt,
            kMinFovDegrees, kMaxFovDegrees);
    }

    if(mNavMode == NavMode::None)
    {
        return;
    }

    const ImVec2 mouseDelta = io.MouseDelta;

    if(mNavMode == NavMode::Fly)
    {
        mFlyYawDegrees += mouseDelta.x * mLookSensitivity;
        mFlyPitchDegrees -= mouseDelta.y * mLookSensitivity;
        mFlyPitchDegrees =
            std::clamp(mFlyPitchDegrees, -kPitchLimitDegrees, kPitchLimitDegrees);
        applyYawPitch(camera, mFlyYawDegrees, mFlyPitchDegrees);

        const float boost       = io.KeyShift ? 3.0f : 1.0f;
        const float speed       = mMoveSpeed * boost * dt;
        const fra::Vec3 forward = cameraForward(camera);
        const fra::Vec3 right   = cameraRight(camera);
        const fra::Vec3 up {0.0f, 1.0f, 0.0f};

        fra::Vec3 move {0.0f};
        if(ImGui::IsKeyDown(ImGuiKey_W))
        {
            move += forward;
        }
        if(ImGui::IsKeyDown(ImGuiKey_S))
        {
            move -= forward;
        }
        if(ImGui::IsKeyDown(ImGuiKey_D))
        {
            move += right;
        }
        if(ImGui::IsKeyDown(ImGuiKey_A))
        {
            move -= right;
        }
        if(ImGui::IsKeyDown(ImGuiKey_E))
        {
            move += up;
        }
        if(ImGui::IsKeyDown(ImGuiKey_Q))
        {
            move -= up;
        }

        if(fra::Dot(move, move) > 1e-6f)
        {
            camera.position += fra::Normalize(move) * speed;
        }

        mOrbitPivot = camera.position + cameraForward(camera) * mOrbitDistance;
    }
    else if(mNavMode == NavMode::Orbit ||
            (mNavMode == NavMode::ViewGizmo && ImGui::IsMouseDragging(ImGuiMouseButton_Left)))
    {
        float yaw   = 0.0f;
        float pitch = 0.0f;
        extractYawPitch(camera, yaw, pitch);

        yaw += mouseDelta.x * mOrbitSensitivity;
        pitch -= mouseDelta.y * mOrbitSensitivity;
        pitch = std::clamp(pitch, -kPitchLimitDegrees, kPitchLimitDegrees);
        applyYawPitch(camera, yaw, pitch);

        camera.position = mOrbitPivot - cameraForward(camera) * mOrbitDistance;
    }
    else if(mNavMode == NavMode::Pan)
    {
        const float panScale  = std::max(mOrbitDistance, 1.0f) * 0.0025f;
        const fra::Vec3 right = cameraRight(camera);
        const fra::Vec3 up    = cameraUp(camera);
        const fra::Vec3 delta =
            (-right * mouseDelta.x + up * mouseDelta.y) * panScale;
        camera.position += delta;
        mOrbitPivot += delta;
    }
}

void EditorLayer::acceptAssetDrop()
{
    if(!ImGui::BeginDragDropTarget())
    {
        return;
    }

    const ImGuiPayload *peek = ImGui::GetDragDropPayload();
    if(peek != nullptr && peek->IsDataType(kAssetDragPayloadId))
    {
        const auto handle = *static_cast<const AssetDragPayload *>(peek->Data);
        const auto *asset = mLibrary->Database().Resolve(handle);
        fra::Mat4 view;
        fra::Mat4 projection;
        if(asset && ResourcesLayer::IsSpawnable(asset->type) &&
           ImGui::AcceptDragDropPayload(kAssetDragPayloadId) &&
           computeActiveCamera(view, projection))
        {
            const ImVec2 mouse = ImGui::GetMousePos();
            const fra::Vec2 ndc{(mouse.x - mLayoutImageMin.x) / mLayoutAvail.x * 2.0f - 1.0f,
                                (mouse.y - mLayoutImageMin.y) / mLayoutAvail.y * 2.0f - 1.0f};
            if(const auto ray = EditorViewport::ViewportRay(projection * view, ndc))
            {
                constexpr float kReach = 200.0f;
                auto surface =
                    EditorViewport::RaycastScene(*mRegistry, *mMeshPool, *ray, kReach);
                if(!surface)
                {
                    // Dropped on the sky: in the air, under the cursor.
                    surface = EditorViewport::SurfacePoint{ray->At(8.0f)};
                }
                mResources->QueueSpawn(handle, surface);
            }
        }
    }
    ImGui::EndDragDropTarget();
}

void EditorLayer::drawGroupOutlines(const fra::Mat4 &viewProjection) const
{
    if(mSelection->Count() < 2)
    {
        return;
    }

    auto *draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(mLayoutImageMin,
                       {mLayoutImageMin.x + mLayoutAvail.x, mLayoutImageMin.y + mLayoutAvail.y},
                       true);
    const auto project = [&](const fra::Vec3 &point) -> std::optional<ImVec2> {
        const auto clip = viewProjection * fra::Vec4(point, 1.0f);
        if(clip.w <= 1e-3f)
        {
            return std::nullopt;
        }
        return ImVec2(mLayoutImageMin.x + (clip.x / clip.w * 0.5f + 0.5f) * mLayoutAvail.x,
                      mLayoutImageMin.y + (clip.y / clip.w * 0.5f + 0.5f) * mLayoutAvail.y);
    };
    for(const auto entity: mSelection->Items())
    {
        if(!mRegistry->IsAlive(entity) ||
           !mRegistry->HasComponent<fg::TransformComponent>(entity))
        {
            continue;
        }
        const bool active = entity == mSelection->Get();
        const ImU32 color = active ? IM_COL32(255, 255, 255, 230) : IM_COL32(190, 149, 255, 200);
        const float width = EditorUiScale::S(active ? 2.0f : 1.5f);
        const auto bounds = EditorViewport::GeometryBounds(*mRegistry, *mMeshPool, entity);
        if(!bounds.valid)
        {
            const auto world = fg::TransformUtil::GetWorldMatrix(*mRegistry, entity);
            if(const auto center = project(fra::Vec3(world[3])))
            {
                draw->AddCircle(*center, EditorUiScale::S(18.0f), color, 0, width);
            }
            continue;
        }
        std::array<std::optional<ImVec2>, 8> corners;
        for(int corner = 0; corner < 8; ++corner)
        {
            corners[corner] = project({(corner & 1) ? bounds.max.x : bounds.min.x,
                                       (corner & 2) ? bounds.max.y : bounds.min.y,
                                       (corner & 4) ? bounds.max.z : bounds.min.z});
        }
        for(int corner = 0; corner < 8; ++corner)
        {
            for(const int axis: {1, 2, 4})
            {
                const auto &from = corners[corner];
                const auto &to   = corners[corner | axis];
                if((corner & axis) == 0 && from && to)
                {
                    draw->AddLine(*from, *to, color, width);
                }
            }
        }
    }
    draw->PopClipRect();
}

void EditorLayer::focusSelection()
{
    EditorViewport::FocusBounds geometry;
    // Lights, cameras and empty groups have no size of their own.
    EditorViewport::FocusBounds positions;
    for(const auto selected: mSelection->Items())
    {
        if(!mRegistry->IsAlive(selected))
        {
            continue;
        }
        if(const auto bounds = EditorViewport::GeometryBounds(*mRegistry, *mMeshPool, selected);
           bounds.valid)
        {
            geometry.Add(bounds.min);
            geometry.Add(bounds.max);
            continue;
        }
        const auto addPosition = [&](fr::Entity entity) {
            if(mRegistry->HasComponent<fg::TransformComponent>(entity))
            {
                const auto world = fg::TransformUtil::GetWorldMatrix(*mRegistry, entity);
                positions.Add(fra::Vec3(world[3]) - fra::Vec3(1.0f));
                positions.Add(fra::Vec3(world[3]) + fra::Vec3(1.0f));
            }
        };
        addPosition(selected);
        mRegistry->ForEachDescendant(selected, addPosition);
    }

    auto bounds = geometry;
    if(positions.valid)
    {
        bounds.Add(positions.min);
        bounds.Add(positions.max);
    }
    if(!bounds.valid)
    {
        return;
    }

    auto &camera       = mScene->GetEditorCamera();
    const float aspect = mHeight > 0 ? static_cast<float>(mWidth) / static_cast<float>(mHeight)
                                     : 16.0f / 9.0f;
    mOrbitPivot        = bounds.Center();
    // Something as large as the ground would put the camera where the far plane hides it.
    mOrbitDistance =
        std::clamp(EditorViewport::FocusDistance(bounds.Radius(), camera.fovDegrees, aspect),
                   kMinOrbitDistance + camera.nearPlane, camera.farPlane * 0.25f);
    camera.transform.position = mOrbitPivot - cameraForward(camera.transform) * mOrbitDistance;
}

void EditorLayer::syncOrbitPivot(const fg::TransformComponent &camera)
{
    if(mSelection->HasSelection() &&
       mRegistry->HasComponent<fg::TransformComponent>(mSelection->Get()))
    {
        mOrbitPivot =
            fra::Vec3(fg::TransformUtil::GetWorldMatrix(*mRegistry, mSelection->Get())[3]);
        mOrbitDistance = std::max(kMinOrbitDistance, fra::Length(camera.position - mOrbitPivot));
        return;
    }

    const fra::Vec3 forward = cameraForward(camera);
    mOrbitPivot             = camera.position + forward * mOrbitDistance;
}

void EditorLayer::applyYawPitch(fg::TransformComponent &camera, float yawDegrees,
                                float pitchDegrees) const
{
    const float yaw   = fra::Radians(yawDegrees);
    const float pitch = fra::Radians(pitchDegrees);

    const fra::Vec3 forward {
        std::sin(yaw) * std::cos(pitch),
        std::sin(pitch),
        -std::cos(yaw) * std::cos(pitch),
    };

    fra::Vec3 safeForward = forward;
    if(fra::Dot(safeForward, safeForward) < 1e-6f)
    {
        safeForward = {0.0f, 0.0f, -1.0f};
    }
    else
    {
        safeForward = fra::Normalize(safeForward);
    }

    camera.rotation = fra::LookRotation(safeForward, fra::Vec3 {0.0f, 1.0f, 0.0f});
}

void EditorLayer::extractYawPitch(const fg::TransformComponent &camera, float &yawDegrees,
                                  float &pitchDegrees) const
{
    const fra::Vec3 forward = cameraForward(camera);
    pitchDegrees =
        fra::Degrees(std::asin(std::clamp(forward.y, -1.0f, 1.0f)));
    const auto right = cameraRight(camera);
    yawDegrees       = fra::Degrees(std::atan2(right.z, right.x));
}

fra::Vec3 EditorLayer::cameraForward(const fg::TransformComponent &camera)
{
    const fra::Vec3 forward =
        fra::Normalize(camera.rotation * fra::Vec3(0.0f, 0.0f, -1.0f));
    if(fra::Dot(forward, forward) < 1e-6f)
    {
        return {0.0f, 0.0f, -1.0f};
    }
    return forward;
}

fra::Vec3 EditorLayer::cameraRight(const fg::TransformComponent &camera)
{
    const fra::Vec3 right =
        fra::Normalize(camera.rotation * fra::Vec3(1.0f, 0.0f, 0.0f));
    if(fra::Dot(right, right) < 1e-6f)
    {
        return {1.0f, 0.0f, 0.0f};
    }
    return right;
}

fra::Vec3 EditorLayer::cameraUp(const fg::TransformComponent &camera)
{
    const fra::Vec3 up = fra::Normalize(camera.rotation * fra::Vec3(0.0f, 1.0f, 0.0f));
    if(fra::Dot(up, up) < 1e-6f)
    {
        return {0.0f, 1.0f, 0.0f};
    }
    return up;
}

void EditorLayer::beginGizmoDrag()
{
    mGizmoDrag.entries.clear();
    for(const auto entity: mSelection->Items())
    {
        if(!mRegistry->IsAlive(entity))
        {
            continue;
        }
        mRegistry->TryGetComponents<fg::TransformComponent>(
            entity, [&](fg::TransformComponent &local) {
                mGizmoDrag.entries.push_back({mRegistry->HandleOf(entity), local, local});
            });
    }
    mGizmoDrag.active = true;
}

void EditorLayer::endGizmoDrag()
{
    if(!mGizmoDrag.active)
    {
        return;
    }
    mGizmoDrag.active = false;
    auto entries      = std::exchange(mGizmoDrag.entries, {});

    // The gizmo has already written the final poses; read them now as the "after" side.
    std::vector<TransformCommand::Entry> finished;
    for(auto &entry: entries)
    {
        const auto entity = mRegistry->Resolve(entry.handle);
        if(!entity)
        {
            continue;
        }
        bool found = false;
        mRegistry->TryGetComponents<fg::TransformComponent>(*entity,
                                                            [&](fg::TransformComponent &local) {
                                                                entry.after = local;
                                                                found       = true;
                                                            });
        if(found)
        {
            finished.push_back(std::move(entry));
        }
    }
    if(auto command = TransformCommand::Make(mRegistry, mHistory->Remap(), std::move(finished)))
    {
        mHistory->Push(std::move(command));
    }
}

void EditorLayer::drawGizmos(const ImVec2 &imageMin, const ImVec2 &imageSize, bool allowManipulate)
{
    if(imageSize.x < 1.0f || imageSize.y < 1.0f)
    {
        endGizmoDrag();
        return;
    }

    fra::Mat4 viewVulkan;
    fra::Mat4 projectionVulkan;
    if(!computeActiveCamera(viewVulkan, projectionVulkan))
    {
        endGizmoDrag();
        return;
    }
    // Match Freya view; undo Vulkan Y-flip so ImGuizmo's OpenGL NDC mapping lines up
    // with the ImGui image (see ImGuizmo::worldToPos `trans.y = 1.f - trans.y`).
    const fra::Mat4 view = viewVulkan;
    const fra::Mat4 proj = gizmoProjection(projectionVulkan);

    ImGuizmo::SetOrthographic(false);
    ImGuizmo::SetDrawlist(ImGui::GetWindowDrawList());
    ImGuizmo::SetRect(imageMin.x, imageMin.y, imageSize.x, imageSize.y);

    if(!allowManipulate || !mSelection->HasSelection())
    {
        endGizmoDrag();
        return;
    }

    const fr::Entity selected = mSelection->Get();
    if(!mRegistry->HasComponent<fg::TransformComponent>(selected))
    {
        endGizmoDrag();
        return;
    }

    mRegistry->TryGetComponents<fg::TransformComponent>(
        selected, [this, &view, &proj, selected](fg::TransformComponent &) {
            fra::Mat4 model = fg::TransformUtil::GetWorldMatrix(*mRegistry, selected);

            ImGuizmo::Manipulate(&view[0].x, &proj[0].x, mOperation, mMode,
                                 &model[0].x);

            if(!ImGuizmo::IsUsing())
            {
                endGizmoDrag();
                return;
            }
            // First frame of the drag: nothing has been written yet, so these are the start poses.
            if(!mGizmoDrag.active)
            {
                beginGizmoDrag();
            }
            if(mSelection->Count() == 1)
            {
                fg::TransformUtil::SetWorldMatrix(*mRegistry, selected, model);
                return;
            }
            const auto before = fg::TransformUtil::GetWorldPose(*mRegistry, selected);
            const auto after  = fg::TransformUtil::Decompose(model);
            for(const auto entity: mSelection->Roots(*mRegistry))
            {
                if(entity == selected)
                {
                    fg::TransformUtil::SetWorldMatrix(*mRegistry, entity, model);
                }
                else if(mRegistry->HasComponent<fg::TransformComponent>(entity))
                {
                    const auto pose = EditorViewport::FollowActive(
                        before, after, fg::TransformUtil::GetWorldPose(*mRegistry, entity));
                    fra::Mat4 world = fra::Translate(fra::Mat4(1.0f), pose.position);
                    world           = world * fra::ToMat4(pose.rotation);
                    fg::TransformUtil::SetWorldMatrix(*mRegistry, entity,
                                                      fra::Scale(world, pose.scale));
                }
            }
        });
}

fra::Mat4 EditorLayer::gizmoProjection(const fra::Mat4 &vulkanProjection)
{
    fra::Mat4 projection = vulkanProjection;
    projection[1][1] *= -1.0f;
    return projection;
}

bool EditorLayer::computeActiveCamera(fra::Mat4 &viewOut, fra::Mat4 &projectionOut) const
{
    const fg::EditorCamera &camera =
        mScene->IsUsingPreviewCamera() ? mScene->GetPreviewCamera() : mScene->GetEditorCamera();

    const float aspect = mHeight > 0 ? static_cast<float>(mWidth) / static_cast<float>(mHeight)
                                     : 16.0f / 9.0f;

    const auto matrices = fg::ViewportTarget::Compute(
        mRenderer, camera.transform.position, camera.transform.rotation, camera.fovDegrees,
        camera.nearPlane, camera.farPlane, aspect);
    viewOut       = matrices.view;
    projectionOut = matrices.projection;
    return true;
}

void EditorLayer::drawViewGizmo(ImVec2 center, bool hovered)
{
    auto &camera       = mScene->GetEditorCamera().transform;
    const auto axes    = EditorViewport::ViewAxes(camera.rotation);
    const float length = EditorUiScale::S(38);
    const float radius = EditorUiScale::S(11);
    const auto point   = [&](const auto &axis) {
        return ImVec2(center.x + axis.local.x * length, center.y - axis.local.y * length);
    };
    auto *draw          = ImGui::GetWindowDrawList();
    const auto &io      = ImGui::GetIO();
    const bool active   = mNavMode == NavMode::ViewGizmo;
    const bool dragging = active && io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] >=
                                        io.MouseDragThreshold * io.MouseDragThreshold;
    const EditorViewport::ViewAxis *hit = nullptr;
    if(hovered || active)
    {
        draw->AddCircleFilled(center, EditorUiScale::S(54), IM_COL32(140, 145, 155, 65));
        if(hovered && !dragging)
        {
            for(const auto &axis: axes)
            {
                const auto p = point(axis);
                if(std::hypot(io.MousePos.x - p.x, io.MousePos.y - p.y) <= radius)
                {
                    hit = &axis;
                }
            }
        }
    }

    constexpr ImU32 colors[]       = {IM_COL32(255, 55, 82, 255), IM_COL32(135, 194, 29, 255),
                                      IM_COL32(49, 140, 232, 255)};
    constexpr const char *labels[] = {"X", "Y", "Z"};
    for(const auto &axis: axes)
    {
        const auto p     = point(axis);
        const auto color = colors[axis.index];
        if(axis.sign > 0)
        {
            draw->AddLine(center, p, color, EditorUiScale::S(3));
            draw->AddCircleFilled(p, radius, color);
            const auto label  = labels[axis.index];
            const float size  = EditorUiScale::S(15);
            const auto extent = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, label);
            draw->AddText(ImGui::GetFont(), size, {p.x - extent.x / 2, p.y - extent.y / 2},
                          IM_COL32(18, 23, 29, 255), label);
        }
        else
        {
            draw->AddCircleFilled(p, radius, IM_COL32(44, 45, 49, 210));
            draw->AddCircle(p, radius, color, 0, EditorUiScale::S(2));
        }
        if(hit == &axis)
        {
            draw->AddCircle(p, radius + EditorUiScale::S(1), IM_COL32_WHITE, 0,
                            EditorUiScale::S(2));
        }
    }
    if(active && hit && ImGui::IsMouseReleased(ImGuiMouseButton_Left))
    {
        const auto direction = hit->direction();
        camera.rotation      = EditorViewport::AxisRotation(direction);
        camera.position      = mOrbitPivot + direction * mOrbitDistance;
    }
}
