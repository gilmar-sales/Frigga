#include "AudioWorkflow.hpp"

#include "Editor/App/DockLayout.hpp"
#include "Editor/Panels/AudioAuditionLayer.hpp"
#include "Editor/Panels/AudioBanksLayer.hpp"
#include "Editor/Panels/AudioEventLayer.hpp"
#include "Editor/Panels/AudioInspectorLayer.hpp"
#include "Editor/Panels/AudioMixerLayer.hpp"
#include "Editor/Panels/AudioVoicesLayer.hpp"
#include "Editor/Panels/AudioWaveformLayer.hpp"
#include "Editor/Ui/AssetLibrary.hpp"
#include "Editor/Ui/AudioEditorSession.hpp"

#include <imgui_internal.h>

namespace
{
    std::vector<skr::Arc<fg::Layer>> MakeLayers(
        skr::Arc<HierarchyLayer> hierarchy, skr::Arc<fg::AssetRegistry> assets,
        skr::Arc<SelectionContext> selection, skr::Arc<fr::Registry> registry,
        skr::Arc<fg::SceneSimulationState> simulation, skr::Arc<fg::IAudioEngine> audioEngine,
        skr::Arc<fg::AudioController> controller, skr::Arc<fra::Window> window,
        skr::Arc<AssetLibrary> library)
    {
        auto session = skr::MakeArc<AudioEditorSession>(assets, audioEngine, controller, simulation,
                                                        selection, registry, library);
        auto mixer   = skr::MakeArc<AudioMixerLayer>(
            assets, audioEngine, simulation,
            [session](const std::string &bank) { return session->document.Dirty(bank); });
        session->declareParameter = [layer = mixer.get()](const fg::AudioParameterDef &parameter) {
            layer->DeclareParameter(parameter);
        };
        return {
            session, // First: the panels read what it refreshed.
            hierarchy,
            mixer,
            skr::MakeArc<AudioVoicesLayer>(audioEngine),
            skr::MakeArc<AudioBanksLayer>(session, window),
            skr::MakeArc<AudioEventLayer>(session),
            skr::MakeArc<AudioAuditionLayer>(session),
            skr::MakeArc<AudioWaveformLayer>(session),
            skr::MakeArc<AudioInspectorLayer>(assets, selection, registry, simulation, controller,
                                              library),
        };
    }
} // namespace

AudioWorkflow::AudioWorkflow(skr::Arc<HierarchyLayer> hierarchy, skr::Arc<fg::AssetRegistry> assets,
                             skr::Arc<SelectionContext> selection, skr::Arc<fr::Registry> registry,
                             skr::Arc<fg::SceneSimulationState> simulation,
                             skr::Arc<fg::IAudioEngine> audioEngine,
                             skr::Arc<fg::AudioController> controller, skr::Arc<fra::Window> window,
                             skr::Arc<AssetLibrary> library)
    : Workflow("Audio", MakeLayers(hierarchy, assets, selection, registry, simulation, audioEngine,
                                   controller, window, library))
{
}

void AudioWorkflow::buildDefaultDockLayout(ImGuiID dockspaceId)
{
    ImGui::DockBuilderRemoveNode(dockspaceId);
    ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspaceId, ImGui::GetMainViewport()->WorkSize);

    ImGuiID mainId   = dockspaceId;
    ImGuiID leftId   = ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Left, 0.22f, nullptr, &mainId);
    ImGuiID rightId  = ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Right, 0.24f, nullptr, &mainId);
    ImGuiID bottomId = ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Down, 0.36f, nullptr, &mainId);
    ImGuiID waveId =
        ImGui::DockBuilderSplitNode(bottomId, ImGuiDir_Right, 0.6f, nullptr, &bottomId);

    const auto dock = [](const char *title, ImGuiID node) {
        ImGui::DockBuilderDockWindow(EditorDock::WindowId(title).c_str(), node);
    };
    dock("Audio Banks", leftId);
    dock("Hierarchy", leftId);
    dock("Audio Inspector", rightId);
    dock("Components", rightId);
    dock("Event", mainId);
    dock("Mixer", mainId);
    dock("Audition", bottomId);
    dock("Audio Voices", bottomId);
    dock("Waveform", waveId);

    ImGui::DockBuilderFinish(dockspaceId);
    mFramesToSelectTabs = 4;
}

void AudioWorkflow::onGuiEnd()
{
    Workflow::onGuiEnd();
    // The windows of a new layout must have been drawn once before their tabs can be chosen,
    // and a tab bar only follows one focus change per frame. The last one keeps the keyboard.
    static constexpr const char *kFront[] = {"Audition", "Audio Banks", "Event"};
    constexpr int kSteps                  = static_cast<int>(std::size(kFront));
    if(mFramesToSelectTabs > 0 && --mFramesToSelectTabs < kSteps)
    {
        const auto title = EditorDock::WindowId(kFront[kSteps - 1 - mFramesToSelectTabs]);
        ImGui::SetWindowFocus(title.c_str());
    }
}
