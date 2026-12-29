#pragma once

#include "Editor/Preferences/EditorPreferences.hpp"
#include "Editor/Selection/MaterialSelectionContext.hpp"
#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/Asset/PrimitiveMeshFactory.hpp"
#include "Frigga/Scene/Scene.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"
#include "Workflow.hpp"

#include <Freya/Freya.hpp>
#include <Freyr/Freyr.hpp>

class AssetLibrary;
class SelectionContext;

class ShadingWorkflow: public Workflow
{
  public:
    ShadingWorkflow(skr::Arc<fg::AssetRegistry> assets,
                    skr::Arc<fg::PrimitiveMeshFactory> primitives,
                    skr::Arc<MaterialSelectionContext> materialSelection,
                    skr::Arc<fra::Renderer> renderer, skr::Arc<fra::MeshPool> meshPool,
                    skr::Arc<fr::Registry> registry, skr::Arc<fg::Scene> scene,
                    skr::Arc<EditorPreferences> preferences,
                    skr::Arc<fg::SceneSimulationState> simulation, skr::Arc<fra::Window> window,
                    skr::Arc<AssetLibrary> library, skr::Arc<SelectionContext> selection);

    ~ShadingWorkflow() = default;

    [[nodiscard]] const char *LayoutVersion() const override
    {
        return "v4";
    }

    void buildDefaultDockLayout(ImGuiID dockspaceId) override;
};
