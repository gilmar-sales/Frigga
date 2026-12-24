#include "AnimationMasksLayer.hpp"
#include "Editor/Theme/Carbon.hpp"
#include <Frigga/Asset/AssetRegistry.hpp>

#include "Editor/App/DockLayout.hpp"
#include "Editor/Theme/UiScale.hpp"
#include "Frigga/ECS/Components/AnimatorComponent.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <cstdio>

namespace
{
    constexpr const char *kNamePopup   = "Mask name";
    constexpr const char *kDeletePopup = "Delete mask?";

    [[nodiscard]] std::string UniqueMaskName(const fg::AnimationMaskMap &masks,
                                             const std::string &base)
    {
        std::string name = base;
        for(int i = 2; masks.contains(name); ++i)
        {
            name = base + " " + std::to_string(i);
        }
        return name;
    }

    /// SameLine only when a widget of @p width still fits: the panel is often narrow.
    void SameLineIfFits(float width)
    {
        const float right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
        if(ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width <= right)
        {
            ImGui::SameLine();
        }
    }

    [[nodiscard]] float ButtonWidth(const char *label)
    {
        return ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0f;
    }
} // namespace

AnimationMasksLayer::AnimationMasksLayer(skr::Arc<fg::AssetRegistry> assets,
                                         skr::Arc<SelectionContext> selection,
                                         skr::Arc<fr::Registry> registry,
                                         skr::Arc<fg::SceneSimulationState> simulation,
                                         skr::Arc<fg::AnimationController> controller,
                                         skr::Arc<AnimationMaskContext> context)
    : Layer("Masks"), mAssets(std::move(assets)), mSelection(std::move(selection)),
      mRegistry(std::move(registry)), mSimulation(std::move(simulation)),
      mController(std::move(controller)), mContext(std::move(context))
{
}

const fg::ModelAsset *AnimationMasksLayer::selectedModel() const
{
    const fg::ModelAsset *model = nullptr;
    if(mSelection->HasSelection())
    {
        mRegistry->TryGetComponents<fg::AnimatorComponent>(
            mSelection->Get(), [&](fg::AnimatorComponent &animator) {
                model = mAssets->FindModel(animator.modelSource);
            });
    }
    return model != nullptr && model->skinned && model->skeleton.JointCount() > 0 ? model
                                                                                  : nullptr;
}

void AnimationMasksLayer::onUpdate()
{
    // Runs even when the panel is hidden behind another tab: the preview follows the selection
    // and must never leak into Play.
    const auto *model = mSimulation->IsPlaying() ? nullptr : selectedModel();
    syncTarget(model);
    syncPreview(model);
    mContext->entity       = model != nullptr ? mSelection->Get() : fr::NullEntity;
    mContext->showSkeleton = model != nullptr && mShowSkeleton && (mWindowVisible || mPreviewEnabled);
}

void AnimationMasksLayer::onSuspend()
{
    stopPreview();
    mWindowVisible         = false;
    mContext->showSkeleton = false;
}

void AnimationMasksLayer::syncTarget(const fg::ModelAsset *model)
{
    const std::string path = model != nullptr ? model->relativePath : std::string {};
    if(path != mModelPath || (model != nullptr && mChildren.size() != model->skeleton.JointCount()))
    {
        mModelPath = path;
        mError.clear();
        mPreviewClip.clear();
        mContext->mask.clear();
        mContext->SelectJoint(-1, false);
        mChildren.clear();
        mRoots.clear();
        if(model != nullptr)
        {
            const auto count = model->skeleton.JointCount();
            mChildren.resize(count);
            for(std::uint32_t joint = 0; joint < count; ++joint)
            {
                const auto parent = model->skeleton.parents[joint];
                if(parent >= 0 && static_cast<std::uint32_t>(parent) < count)
                {
                    mChildren[static_cast<std::size_t>(parent)].push_back(joint);
                }
                else
                {
                    mRoots.push_back(joint);
                }
            }
        }
    }

    if(model != nullptr && !model->masks.contains(mContext->mask))
    {
        mContext->mask = model->masks.empty() ? std::string {} : model->masks.begin()->first;
    }
}

void AnimationMasksLayer::stopPreview()
{
    if(mPreviewEntity != fr::NullEntity)
    {
        mController->StopLayer(mPreviewEntity, 0.0f);
        mPreviewEntity = fr::NullEntity;
    }
}

void AnimationMasksLayer::syncPreview(const fg::ModelAsset *model)
{
    const bool active =
        mPreviewEnabled && model != nullptr && !mContext->mask.empty() && !mPreviewClip.empty();
    if(!active || mPreviewEntity != mSelection->Get())
    {
        stopPreview();
    }
    if(!active)
    {
        return;
    }

    const auto entity = mSelection->Get();
    const auto *layer = mController->GetLayer(entity);
    if(layer == nullptr || layer->clip != mPreviewClip || layer->mask != mContext->mask)
    {
        if(mController->PlayLayer(entity, mPreviewClip, mContext->mask, 0.0f, true))
        {
            mPreviewEntity = entity;
        }
    }
}

void AnimationMasksLayer::save()
{
    mError.clear();
    if(!mAssets->SaveAnimationMasks(mModelPath, &mError) && mError.empty())
    {
        mError = "Unable to save masks";
    }
}

void AnimationMasksLayer::onGui()
{
    // Projects with a saved layout do not know this window yet: open it next to the Animator.
    if(const auto *animator =
           ImGui::FindWindowByName(EditorDock::WindowId("Animator").c_str());
       animator != nullptr && animator->DockId != 0)
    {
        ImGui::SetNextWindowDockID(animator->DockId, ImGuiCond_FirstUseEver);
    }

    const auto title = EditorDock::WindowId(getName().c_str());
    mWindowVisible   = ImGui::Begin(title.c_str());
    if(!mWindowVisible)
    {
        ImGui::End();
        return;
    }

    const auto *model = selectedModel();
    // onUpdate has not seen a selection made this frame yet.
    if(model == nullptr || model->relativePath != mModelPath || mSimulation->IsPlaying())
    {
        ImGui::TextWrapped("Select an entity with an Animator and a skinned model to edit its "
                           "animation masks.");
        ImGui::End();
        return;
    }

    ImGui::TextDisabled("%s", model->relativePath.c_str());
    drawMaskSelector(*model);

    if(!mError.empty())
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4 {1.0f, 0.4f, 0.4f, 1.0f});
        ImGui::TextWrapped("Not saved: %s", mError.c_str());
        ImGui::PopStyleColor();
        if(ImGui::Button("Retry save"))
        {
            save();
        }
    }

    if(model->masks.empty())
    {
        ImGui::Spacing();
        ImGui::TextWrapped("A mask chooses which joints an animation layer controls. Create one, "
                           "then give weight 1 to the joints the layer should move (for example, "
                           "the spine and everything above it to throw while walking).");
    }
    else
    {
        drawPreviewControls(*model);
    }
    ImGui::Separator();
    drawJointTable(*model);

    ImGui::End();
}

void AnimationMasksLayer::drawMaskSelector(const fg::ModelAsset &model)
{
    const bool hasMask = !mContext->mask.empty();

    ImGui::BeginDisabled(!hasMask);
    ImGui::SetNextItemWidth(-FLT_MIN);
    if(ImGui::BeginCombo("##mask", hasMask ? mContext->mask.c_str() : "No masks"))
    {
        for(const auto &[name, weights] : model.masks)
        {
            if(ImGui::Selectable(name.c_str(), name == mContext->mask))
            {
                mContext->mask = name;
            }
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();

    std::optional<NameAction> action;
    if(ImGui::Button("New"))
    {
        action = NameAction::Create;
    }
    ImGui::BeginDisabled(!hasMask);
    SameLineIfFits(ButtonWidth("Duplicate"));
    if(ImGui::Button("Duplicate"))
    {
        action = NameAction::Duplicate;
    }
    SameLineIfFits(ButtonWidth("Rename"));
    if(ImGui::Button("Rename"))
    {
        action = NameAction::Rename;
    }
    SameLineIfFits(ButtonWidth("Delete"));
    if(ImGui::Button("Delete"))
    {
        ImGui::OpenPopup(kDeletePopup);
    }
    ImGui::EndDisabled();

    if(action)
    {
        mNameAction = *action;
        const auto suggestion =
            *action == NameAction::Create ? UniqueMaskName(model.masks, "UpperBody")
            : *action == NameAction::Duplicate ? UniqueMaskName(model.masks, mContext->mask)
                                               : mContext->mask;
        std::snprintf(mNameBuffer, sizeof(mNameBuffer), "%s", suggestion.c_str());
        ImGui::OpenPopup(kNamePopup);
    }
    drawNamePopup(model);
    drawDeletePopup(model);
}

void AnimationMasksLayer::drawNamePopup(const fg::ModelAsset &model)
{
    if(!ImGui::BeginPopupModal(kNamePopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        return;
    }

    if(ImGui::IsWindowAppearing())
    {
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(EditorUiScale::S(260.0f));
    const bool submitted =
        ImGui::InputText("##name", mNameBuffer, sizeof(mNameBuffer),
                         ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);

    const std::string name = mNameBuffer;
    const bool unchanged   = mNameAction == NameAction::Rename && name == mContext->mask;
    const bool taken       = !unchanged && model.masks.contains(name);
    const bool valid       = !taken && name.find_first_not_of(' ') != std::string::npos;
    if(taken)
    {
        ImGui::TextColored(ImVec4 {1.0f, 0.4f, 0.4f, 1.0f}, "A mask with this name exists.");
    }
    if(mNameAction == NameAction::Rename)
    {
        ImGui::TextDisabled("Code that plays this mask by name must be updated.");
    }

    ImGui::BeginDisabled(!valid);
    const bool confirmed = ImGui::Button("OK") || (submitted && valid);
    ImGui::EndDisabled();
    ImGui::SameLine();
    if(ImGui::Button("Cancel"))
    {
        ImGui::CloseCurrentPopup();
    }

    if(confirmed)
    {
        if(!unchanged)
        {
            auto masks = model.masks;
            fg::AnimationMaskWeights weights;
            if(mNameAction != NameAction::Create)
            {
                weights = masks[mContext->mask];
            }
            if(mNameAction == NameAction::Rename)
            {
                masks.erase(mContext->mask);
            }
            masks[name] = std::move(weights);
            mAssets->SetAnimationMasks(mModelPath, std::move(masks));
            mContext->mask = name;
            save();
        }
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void AnimationMasksLayer::drawDeletePopup(const fg::ModelAsset &model)
{
    if(!ImGui::BeginPopupModal(kDeletePopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        return;
    }
    ImGui::Text("Delete \"%s\"? This cannot be undone.", mContext->mask.c_str());
    if(ImGui::Button("Delete"))
    {
        auto masks = model.masks;
        masks.erase(mContext->mask);
        mContext->mask = masks.empty() ? std::string {} : masks.begin()->first;
        mAssets->SetAnimationMasks(mModelPath, std::move(masks));
        save();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if(ImGui::Button("Cancel"))
    {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void AnimationMasksLayer::drawPreviewControls(const fg::ModelAsset &model)
{
    ImGui::SeparatorText("Preview");
    Carbon::Checkbox("Play layer", &mPreviewEnabled);
    ImGui::SetItemTooltip("Plays the clip below through this mask. The Animator clip keeps "
                          "driving the other joints.");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-FLT_MIN);
    if(ImGui::BeginCombo("##layerClip",
                         mPreviewClip.empty() ? "Choose a clip" : mPreviewClip.c_str()))
    {
        for(const auto &clip : model.clips)
        {
            if(ImGui::Selectable(clip.name.c_str(), clip.name == mPreviewClip))
            {
                mPreviewClip    = clip.name;
                mPreviewEnabled = true;
            }
        }
        ImGui::EndCombo();
    }

    if(!mPreviewEnabled)
    {
        return;
    }
    mRegistry->TryGetComponents<fg::AnimatorComponent>(
        mSelection->Get(), [&](fg::AnimatorComponent &animator) {
            if(animator.playing && animator.previewInEdit)
            {
                return;
            }
            ImGui::TextDisabled("The Animator is paused.");
            SameLineIfFits(ButtonWidth("Resume"));
            if(ImGui::SmallButton("Resume"))
            {
                animator.playing       = true;
                animator.previewInEdit = true;
            }
        });
}

void AnimationMasksLayer::drawJointTable(const fg::ModelAsset &model)
{
    Carbon::Checkbox("Show skeleton", &mShowSkeleton);
    ImGui::SetItemTooltip("Draws the joints in Preview, colored by weight. Click one to select it.");
    SameLineIfFits(ImGui::GetFrameHeight() + ButtonWidth("Include children"));
    Carbon::Checkbox("Include children", &mIncludeChildren);
    ImGui::SetItemTooltip("Changing a weight also changes every joint below it.");
    mFilter.Draw("##filter", -FLT_MIN);

    if(ImGui::BeginTable("##joints", 2,
                         ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
                             ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV))
    {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Joint", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Weight", ImGuiTableColumnFlags_WidthFixed,
                                EditorUiScale::S(72.0f));
        ImGui::TableHeadersRow();
        // Skeletons are deep and this panel is narrow.
        ImGui::PushStyleVar(ImGuiStyleVar_IndentSpacing, EditorUiScale::S(6.0f));

        const auto mask = model.masks.find(mContext->mask);
        static const fg::AnimationMaskWeights kNoWeights;
        const auto &weights = mask != model.masks.end() ? mask->second : kNoWeights;
        if(mFilter.IsActive())
        {
            for(std::uint32_t joint = 0; joint < model.skeleton.JointCount(); ++joint)
            {
                if(mFilter.PassFilter(model.skeleton.names[joint].c_str()))
                {
                    drawJoint(model, weights, joint);
                }
            }
        }
        else
        {
            for(const auto root : mRoots)
            {
                drawJoint(model, weights, root);
            }
        }
        ImGui::PopStyleVar();
        ImGui::EndTable();
    }
    mContext->revealJoint = false;

    // The table reads the registry's map, so changes wait until it is drawn.
    if(mEdit)
    {
        auto masks = model.masks;
        if(const auto it = masks.find(mContext->mask); it != masks.end())
        {
            fg::SetAnimationMaskWeight(it->second, model.skeleton, mEdit->joint, mEdit->weight,
                                       mIncludeChildren);
            mAssets->SetAnimationMasks(mModelPath, std::move(masks));
        }
        mEdit.reset();
    }
    if(mSaveRequested)
    {
        mSaveRequested = false;
        save();
    }
}

void AnimationMasksLayer::drawJoint(const fg::ModelAsset &model,
                                    const fg::AnimationMaskWeights &weights, std::uint32_t joint)
{
    const auto &name     = model.skeleton.names[joint];
    const auto &children = mChildren[joint];
    const bool filtered  = mFilter.IsActive();
    const bool selected  = mContext->joint == static_cast<std::int32_t>(joint);

    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::PushID(static_cast<int>(joint));

    // Keep the path to a joint picked in Preview open.
    if(mContext->revealJoint && !filtered)
    {
        auto ancestor = mContext->joint;
        for(std::size_t steps = 0; ancestor >= 0 && steps < mChildren.size(); ++steps)
        {
            ancestor = model.skeleton.parents[static_cast<std::size_t>(ancestor)];
            if(ancestor == static_cast<std::int32_t>(joint))
            {
                ImGui::SetNextItemOpen(true);
                break;
            }
        }
    }

    auto flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick |
                 ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth;
    if(selected)
    {
        flags |= ImGuiTreeNodeFlags_Selected;
    }
    const bool leaf = filtered || children.empty();
    if(leaf)
    {
        flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    }
    ImGui::AlignTextToFramePadding();
    // "##joint": the open state belongs to the PushID scope, whatever the joint is called.
    const bool open = ImGui::TreeNodeEx("##joint", flags, "%s", name.c_str());
    if(ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
    {
        mContext->SelectJoint(static_cast<std::int32_t>(joint), false);
    }
    ImGui::SetItemTooltip("%s", name.c_str());
    if(selected && mContext->revealJoint)
    {
        ImGui::SetScrollHereY();
    }

    ImGui::TableNextColumn();
    const auto it = weights.find(name);
    float weight  = it != weights.end() ? it->second : 0.0f;
    ImGui::BeginDisabled(mContext->mask.empty());
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, AnimationMaskContext::WeightColor(weight));
    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, AnimationMaskContext::WeightColor(weight));
    ImGui::SetNextItemWidth(-FLT_MIN);
    if(ImGui::SliderFloat("##weight", &weight, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp))
    {
        mEdit = WeightEdit {.joint = joint, .weight = weight};
        mContext->SelectJoint(static_cast<std::int32_t>(joint), false);
    }
    mSaveRequested |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::PopStyleColor(2);
    ImGui::EndDisabled();
    ImGui::PopID();

    if(!leaf && open)
    {
        ImGui::PushID(static_cast<int>(joint));
        for(const auto child : children)
        {
            drawJoint(model, weights, child);
        }
        ImGui::PopID();
        ImGui::TreePop();
    }
}
