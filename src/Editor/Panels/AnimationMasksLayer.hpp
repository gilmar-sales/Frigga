#pragma once

#include "Editor/Selection/AnimationMaskContext.hpp"
#include "Editor/Selection/SelectionContext.hpp"
#include "Frigga/Animation/AnimationController.hpp"
#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Frigga/Frigga.hpp>

#include <imgui.h>

#include <optional>
#include <string>
#include <vector>

/// Creates and edits the animation masks of the selected animator's model, and previews a clip
/// playing through the mask on top of the current one.
class AnimationMasksLayer: public fg::Layer
{
  public:
    AnimationMasksLayer(skr::Arc<fg::AssetRegistry> assets, skr::Arc<SelectionContext> selection,
                        skr::Arc<fr::Registry> registry,
                        skr::Arc<fg::SceneSimulationState> simulation,
                        skr::Arc<fg::AnimationController> controller,
                        skr::Arc<AnimationMaskContext> context);
    ~AnimationMasksLayer() override = default;

    void onUpdate() override;
    void onSuspend() override;
    void onGui() override;

  private:
    struct WeightEdit
    {
        std::uint32_t joint = 0;
        float weight        = 0.0f;
    };

    enum class NameAction
    {
        Create,
        Duplicate,
        Rename
    };

    [[nodiscard]] const fg::ModelAsset *selectedModel() const;
    void syncTarget(const fg::ModelAsset *model);
    void syncPreview(const fg::ModelAsset *model);
    void stopPreview();
    void save();

    void drawMaskSelector(const fg::ModelAsset &model);
    void drawNamePopup(const fg::ModelAsset &model);
    void drawDeletePopup(const fg::ModelAsset &model);
    void drawPreviewControls(const fg::ModelAsset &model);
    void drawJointTable(const fg::ModelAsset &model);
    void drawJoint(const fg::ModelAsset &model, const fg::AnimationMaskWeights &weights,
                   std::uint32_t joint);

    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<SelectionContext> mSelection;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<fg::AnimationController> mController;
    skr::Arc<AnimationMaskContext> mContext;

    std::string mModelPath;
    std::string mError;

    bool mWindowVisible   = false;
    bool mShowSkeleton    = true;
    bool mIncludeChildren = true;
    ImGuiTextFilter mFilter;
    /// Joint tree of the current model (parents may come after children in the skeleton).
    std::vector<std::vector<std::uint32_t>> mChildren;
    std::vector<std::uint32_t> mRoots;
    /// Weight changed while drawing the table; applied once drawing is done.
    std::optional<WeightEdit> mEdit;
    bool mSaveRequested = false;

    NameAction mNameAction = NameAction::Create;
    char mNameBuffer[64]   = {};

    bool mPreviewEnabled      = false;
    std::string mPreviewClip;
    fr::Entity mPreviewEntity = fr::NullEntity;
};
