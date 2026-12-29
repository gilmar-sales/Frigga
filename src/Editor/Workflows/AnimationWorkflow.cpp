#include "AnimationWorkflow.hpp"

#include "Editor/App/DockLayout.hpp"
#include "Editor/Panels/AnimationClipsLayer.hpp"
#include "Editor/Ui/AssetLibrary.hpp"
#include "Editor/Panels/AnimationMasksLayer.hpp"
#include "Editor/Panels/AnimationPreviewLayer.hpp"
#include "Editor/Panels/AnimationTimelineLayer.hpp"
#include "Editor/Panels/AnimatorPanelLayer.hpp"
#include "Editor/Panels/AnimGraphEditorLayer.hpp"
#include "Editor/Ui/HistoryShortcut.hpp"

#include <imgui_internal.h>

#include <string_view>

AnimationWorkflow::AnimationWorkflow(skr::Arc<HierarchyLayer> hierarchy,
                                     skr::Arc<GameplayLayer> gameplay,
                                     skr::Arc<fg::AssetRegistry> assets,
                                     skr::Arc<SelectionContext> selection,
                                     skr::Arc<fr::Registry> registry,
                                     skr::Arc<fg::SceneSimulationState> simulation,
                                     skr::Arc<fra::Renderer> renderer,
                                     skr::Arc<fra::MeshPool> meshPool, skr::Arc<fg::Scene> scene,
                                     skr::Arc<EditorPreferences> preferences,
                                     skr::Arc<fg::AnimationController> controller,
                                     skr::Arc<AnimationMaskContext> maskContext,
                                     skr::Arc<AssetLibrary> library,
                                     skr::Arc<CommandHistory> history)
    : Workflow("Animation",
               {
                   hierarchy,
                   // One of the two shows at a time: the game while playing, else the preview.
                   gameplay,
                   skr::MakeArc<AnimationPreviewLayer>(renderer, registry, meshPool, selection,
                                                       scene, preferences, simulation, assets,
                                                       controller, maskContext),
                   skr::MakeArc<AnimationTimelineLayer>(assets, selection, registry, simulation,
                                                        history),
                   skr::MakeArc<AnimationMasksLayer>(assets, selection, registry, simulation,
                                                     controller, maskContext),
                   // After Masks: the last window to appear is the selected tab of its dock.
                   skr::MakeArc<AnimatorPanelLayer>(assets, selection, registry, simulation,
                                                    library),
                   skr::MakeArc<AnimGraphEditorLayer>(assets, selection, registry, simulation,
                                                      controller),
                   skr::MakeArc<AnimationClipsLayer>(assets, selection, registry, simulation, library),
               }),
      mHistory(history)
{
}

void AnimationWorkflow::onGuiEnd()
{
    Workflow::onGuiEnd();

    // Undo and redo from any panel of this workflow, the graph and the preview included.
    const auto *focused = ImGui::GetCurrentContext()->NavWindow;
    if(focused != nullptr && !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() &&
       std::string_view(focused->RootWindow->Name).contains("###Animation_"))
    {
        if(const auto step = PollHistoryShortcut(); step != HistoryStep::None)
        {
            mHistory->RequestStep(step);
        }
    }
}

void AnimationWorkflow::buildDefaultDockLayout(ImGuiID dockspaceId)
{
    ImGui::DockBuilderRemoveNode(dockspaceId);
    ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspaceId, ImGui::GetMainViewport()->WorkSize);

    // Hierarchy left, Animator right, Timeline and Clips below, and the preview beside the graph
    // so an edit can be watched while it is made.
    ImGuiID mainId  = dockspaceId;
    ImGuiID leftId  = ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Left, 0.14f, nullptr, &mainId);
    ImGuiID rightId = ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Right, 0.23f, nullptr, &mainId);
    ImGuiID bottomId = ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Down, 0.34f, nullptr, &mainId);
    ImGuiID clipsId =
        ImGui::DockBuilderSplitNode(bottomId, ImGuiDir_Right, 0.32f, nullptr, &bottomId);
    ImGuiID previewId =
        ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Left, 0.38f, nullptr, &mainId);

    const auto dock = [](const char *title, ImGuiID node) {
        ImGui::DockBuilderDockWindow(EditorDock::WindowId(title).c_str(), node);
    };
    dock("Hierarchy", leftId);
    dock("Components", rightId);
    dock("Masks", rightId);
    dock("Animator", rightId);
    dock("Preview", previewId);
    dock("Gameplay", previewId);
    dock("Anim Graph", mainId);
    dock("Timeline", bottomId);
    dock("Animation Clips", clipsId);

    ImGui::DockBuilderFinish(dockspaceId);
}
