#pragma once

#include "Editor/Panels/HierarchyLayer.hpp"
#include "Editor/Selection/SelectionContext.hpp"
#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/Audio/AudioController.hpp"
#include "Frigga/Audio/IAudioEngine.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"
#include "Workflow.hpp"

#include <Freya/Core/Window.hpp>
#include <Freyr/Freyr.hpp>

class AssetLibrary;

class AudioWorkflow: public Workflow
{
  public:
    AudioWorkflow(skr::Arc<HierarchyLayer> hierarchy, skr::Arc<fg::AssetRegistry> assets,
                  skr::Arc<SelectionContext> selection, skr::Arc<fr::Registry> registry,
                  skr::Arc<fg::SceneSimulationState> simulation,
                  skr::Arc<fg::IAudioEngine> audioEngine, skr::Arc<fg::AudioController> controller,
                  skr::Arc<fra::Window> window, skr::Arc<AssetLibrary> library);

    ~AudioWorkflow() override = default;

    void buildDefaultDockLayout(ImGuiID dockspaceId) override;
    void onGuiEnd() override;
    [[nodiscard]] const char *LayoutVersion() const override
    {
        return "v3"; // Event, Audition and Voices panels replaced the event table.
    }

  private:
    int mFramesToSelectTabs = 0;
};
