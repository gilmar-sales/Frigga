#pragma once

#include "Editor/Selection/MaterialSelectionContext.hpp"
#include "Editor/Shading/ShaderGraph.hpp"
#include "Editor/Ui/ShaderGraphEditor.hpp"
#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Core/Layer.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

class ShaderGraphLayer final: public fg::Layer
{
  public:
    ShaderGraphLayer(skr::Arc<fg::AssetRegistry> assets,
                     skr::Arc<MaterialSelectionContext> selection,
                     skr::Arc<fg::SceneSimulationState> simulation);
    void onGui() override;

  private:
    void load(unsigned slot);
    bool compile();
    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<MaterialSelectionContext> mSelection;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    ShaderGraph mGraph;
    ShaderGraphCanvas mCanvas;
    std::filesystem::path mFile;
    std::uint64_t mGeneration = 0;
    unsigned mSlot            = 1;
    bool mDirty               = false;
    bool mGlobalsDirty        = false;
    bool mLoadFailed          = false;
    std::string mError;
    std::string mStatus;
};
