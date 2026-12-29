#include "ShaderGraphLayer.hpp"

#include "Editor/App/DockLayout.hpp"
#include "Editor/Shading/ShaderGraphCompiler.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Ui/ShaderGraphEditor.hpp"
#include <Freya/Asset/ShaderCompiler.hpp>
#include <Frigga/Graphics/ShaderGraphSlots.hpp>
#include <format>
#include <imgui.h>

ShaderGraphLayer::ShaderGraphLayer(skr::Arc<fg::AssetRegistry> assets,
                                   skr::Arc<MaterialSelectionContext> selection,
                                   skr::Arc<fg::SceneSimulationState> simulation)
    : Layer("Shader Graph"), mAssets(std::move(assets)), mSelection(std::move(selection)),
      mSimulation(std::move(simulation))
{
}

void ShaderGraphLayer::load(unsigned slot)
{
    mGeneration = mAssets->CatalogGeneration();
    mSlot       = slot;
    mFile       = fg::ShaderGraphSlots::File(mAssets->ResourcesRoot(), slot);
    mGraph      = {};
    mCanvas     = {};
    mDirty      = false;
    mError.clear();
    mStatus.clear();
    std::error_code ec;
    const auto path = mFile.string() + ".json";
    mLoadFailed     = std::filesystem::exists(path, ec) && !mGraph.Load(path, mError);
    if(ec)
    {
        mError      = ec.message();
        mLoadFailed = true;
    }
}

bool ShaderGraphLayer::compile()
{
    mStatus.clear();
    std::vector<std::uint32_t> words;
    if(!CompileShaderGraph(mGraph, fg::AssetRegistry::EngineResourcesRoot() / "ShaderGraph", words,
                           mError))
    {
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(mFile.parent_path(), ec);
    if(ec)
    {
        mError = ec.message();
        return false;
    }
    const auto binary  = mFile.string() + ".frag.spv";
    const auto staging = binary + ".tmp";
    if(!fra::ShaderCompiler::WriteSpirv(staging, words))
    {
        mError = "Cannot write compiled shader.";
        return false;
    }
    if(!mGraph.Save(mFile.string() + ".json", mError))
    {
        std::filesystem::remove(staging, ec);
        return false;
    }
    std::filesystem::rename(staging, binary, ec);
    if(ec)
    {
        mError = ec.message();
        std::filesystem::remove(staging, ec);
        return false;
    }
    mDirty  = false;
    mStatus = std::format("Graph {} compiled. All materials using this slot will update.", mSlot);
    return true;
}

void ShaderGraphLayer::onGui()
{
    if(!ImGui::Begin(EditorDock::WindowId("Shader Graph").c_str()))
    {
        ImGui::End();
        return;
    }
    const auto id        = mSelection->Get();
    auto material        = mAssets->GetMaterialCreateInfo(id);
    constexpr auto count = fg::ShaderGraphSlots::Count;
    if(mFile.empty() || mGeneration != mAssets->CatalogGeneration())
    {
        load(material.techniqueId && material.techniqueId <= count ? material.techniqueId : 1);
    }
    const auto guid     = mAssets->GetMaterialGuid(id);
    const bool editable = id && !guid.empty() && !guid.starts_with("model:") &&
                          mAssets->MaterialModelSource(id).empty();
    ImGui::BeginDisabled(mSimulation->IsPlaying());
    ImGui::BeginDisabled(mDirty);
    ImGui::SetNextItemWidth(Carbon::Px(128));
    if(ImGui::BeginCombo("##Slot", std::format("Graph {}", mSlot).c_str()))
    {
        for(unsigned i = 1; i <= count; ++i)
        {
            if(ImGui::Selectable(std::format("Graph {}", i).c_str(), i == mSlot)) load(i);
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if(Carbon::Button(mDirty ? "Discard edits" : "Reload", Carbon::ButtonKind::Ghost)) load(mSlot);
    ImGui::BeginDisabled(mLoadFailed);
    if(Carbon::Button("Save and compile")) compile();
    ImGui::SameLine();
    ImGui::BeginDisabled(!editable || material.alphaMode == fra::AlphaMode::Blend);
    if(Carbon::Button("Compile and assign", Carbon::ButtonKind::Primary) && compile())
    {
        material.techniqueId = mSlot;
        mAssets->UpdateMaterial(id, material);
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    if(editable)
    {
        if(material.techniqueId)
        {
            ImGui::Text("Selected material uses graph %u", material.techniqueId);
            if(Carbon::Button("Use stock PBR", Carbon::ButtonKind::Ghost))
            {
                material.techniqueId = 0;
                mAssets->UpdateMaterial(id, material);
            }
        }
        else
            ImGui::TextDisabled("Selected material uses stock PBR.");
    }
    if(!editable || material.alphaMode == fra::AlphaMode::Blend)
        ImGui::TextWrapped("Select an opaque or masked library material to assign a graph.");
    if(!mError.empty())
        ImGui::TextWrapped("%s", mError.c_str());
    else if(!mStatus.empty())
        ImGui::TextWrapped("%s", mStatus.c_str());
    auto globals        = mAssets->MaterialParameters();
    bool globalsChanged = false;
    if(!mLoadFailed && DrawShaderGraphEditor(mGraph, mCanvas, globals, globalsChanged))
    {
        mDirty = true;
        mStatus.clear();
        mError.clear();
    }
    if(globalsChanged)
    {
        mAssets->SetMaterialParameters(std::move(globals));
        mGlobalsDirty = true;
    }
    // Values apply while dragging; the file is written once the widget is released.
    if(mGlobalsDirty && !ImGui::IsAnyItemActive())
    {
        mGlobalsDirty = false;
        std::string error;
        const auto file = fg::MaterialParameterCollection::File(mAssets->ResourcesRoot());
        if(!mAssets->MaterialParameters().Save(file, error))
            mError = error;
        else
            mError.clear();
    }
    ImGui::EndDisabled();
    ImGui::End();
}
