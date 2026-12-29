#include "AnimationClipsLayer.hpp"

#include "Editor/App/DockLayout.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/Ui/AnimationWidgets.hpp"
#include "Editor/Ui/AssetLibrary.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>

#include <algorithm>
#include <format>

#include <imgui_internal.h>

namespace
{
    constexpr const char *kGraphPrompt = "Turn off the Anim Graph?";

    void Play(fg::AnimatorComponent &animator, const fg::ModelAsset &model, const std::string &clip)
    {
        AnimationUi::AssignClip(animator, model, clip);
        animator.playing       = true;
        animator.previewInEdit = true;
    }
} // namespace

AnimationClipsLayer::AnimationClipsLayer(skr::Arc<fg::AssetRegistry> assets,
                                         skr::Arc<SelectionContext> selection,
                                         skr::Arc<fr::Registry> registry,
                                         skr::Arc<fg::SceneSimulationState> simulation,
                                         skr::Arc<AssetLibrary> library)
    : Layer("Animation Clips"), mAssets(std::move(assets)), mSelection(std::move(selection)),
      mRegistry(std::move(registry)), mSimulation(std::move(simulation)),
      mLibrary(std::move(library))
{
}

void AnimationClipsLayer::onGui()
{
    const auto title = EditorDock::WindowId(getName().c_str());
    if(!ImGui::Begin(title.c_str()))
    {
        ImGui::End();
        return;
    }

    AnimationUi::SearchField("##search", mSearch, sizeof(mSearch));

    fr::Entity entity = mSelection->Get();
    if(entity != SelectionContext::Invalid && !mRegistry->IsAlive(entity))
    {
        entity = SelectionContext::Invalid;
    }
    drawTarget(entity);

    std::string source;
    bool hasAnimator = false;
    if(entity != SelectionContext::Invalid)
    {
        mRegistry->TryGetComponents<fg::AnimatorComponent>(entity,
                                                           [&](fg::AnimatorComponent &animator) {
                                                               hasAnimator = true;
                                                               source      = animator.modelSource;
                                                           });
    }
    // Loading may move the registry's models, so it happens before the list is taken.
    (void)AnimationUi::FindOrLoadModel(*mAssets, source);

    auto models = mAssets->GetSkinnedModelsWithClips();
    std::ranges::stable_partition(
        models, [&](const fg::ModelAsset *model) { return model->relativePath == source; });

    const bool canPlay = hasAnimator && !mSimulation->IsPlaying();
    for(const auto *model: models)
    {
        drawModel(*model, hasAnimator ? entity : SelectionContext::Invalid, canPlay);
    }
    drawGraphPrompt();
    // Last: loading a model invalidates the list above.
    drawLoadModel(models.empty());

    ImGui::End();
}

void AnimationClipsLayer::drawTarget(fr::Entity entity)
{
    if(mSimulation->IsPlaying())
    {
        AnimationUi::Hint("Stop the game to play clips from here.");
        return;
    }
    if(entity == SelectionContext::Invalid)
    {
        AnimationUi::Hint("Select an entity with an Animator to play clips on it.");
        return;
    }
    const auto name = AnimationUi::EntityName(*mRegistry, entity);
    if(!mRegistry->HasComponent<fg::AnimatorComponent>(entity))
    {
        AnimationUi::Hint(std::format("{} has no Animator.", name).c_str());
        if(Carbon::Button("Add Animator", Carbon::ButtonKind::Tertiary, 0.0f, Carbon::kSizeSm))
        {
            mRegistry->AddComponents(
                entity, fg::AnimatorComponent{.modelSource = AnimationUi::ResolveModelSource(
                                                  *mAssets, *mRegistry, entity)});
        }
        return;
    }
    bool graph = false;
    mRegistry->TryGetComponents<fg::AnimatorComponent>(
        entity, [&](fg::AnimatorComponent &animator) { graph = animator.useAnimGraph; });
    if(graph)
    {
        // As tall as the hint below: the first clip dropped on a graph turns it on, and the list
        // must not move while more clips are being dragged.
        AnimationUi::Hint("Drag clips to the Anim Graph, which is on.");
    }
    else
    {
        AnimationUi::Hint(std::format("Double-click a clip to play it on {}.", name).c_str());
    }
}

void AnimationClipsLayer::drawModel(const fg::ModelAsset &model, fr::Entity animator, bool canPlay)
{
    const bool searching    = mSearch[0] != '\0';
    const bool modelMatches = AnimationUi::MatchesSearch(model.label, mSearch);
    const auto matches      = [&](const fra::AnimationClip &clip) {
        return modelMatches || AnimationUi::MatchesSearch(clip.name, mSearch);
    };
    if(searching && std::ranges::none_of(model.clips, matches))
    {
        return;
    }

    const fra::AnimationClip *inUse = nullptr;
    if(animator != SelectionContext::Invalid)
    {
        mRegistry->TryGetComponents<fg::AnimatorComponent>(
            animator, [&](fg::AnimatorComponent &component) {
                if(!component.useAnimGraph && component.modelSource == model.relativePath)
                {
                    inUse = AnimationUi::ResolveClip(model, component.clipName);
                }
            });
    }

    ImGui::PushID(model.relativePath.c_str());
    const bool open = ImGui::CollapsingHeader(
        std::format("{}  ({})###model", model.label, model.clips.size()).c_str(),
        ImGuiTreeNodeFlags_DefaultOpen);
    ImGui::SetItemTooltip("%s\n%u joints", model.relativePath.c_str(), model.skeleton.JointCount());
    // The names matter most: the events column goes first in a narrow panel.
    const bool showEvents = ImGui::GetContentRegionAvail().x >= Carbon::Px(320.0f);
    if(open && ImGui::BeginTable("##clips", showEvents ? 4 : 3, ImGuiTableFlags_RowBg))
    {
        ImGui::TableSetupColumn("##play", ImGuiTableColumnFlags_WidthFixed,
                                ImGui::GetFrameHeight());
        ImGui::TableSetupColumn("Clip", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Length", ImGuiTableColumnFlags_WidthFixed, Carbon::Px(56.0f));
        if(showEvents)
        {
            ImGui::TableSetupColumn("Events", ImGuiTableColumnFlags_WidthFixed, Carbon::Px(56.0f));
        }
        for(const auto &clip: model.clips)
        {
            if(searching && !matches(clip))
            {
                continue;
            }
            ImGui::PushID(&clip);
            ImGui::TableNextRow(ImGuiTableRowFlags_None, ImGui::GetFrameHeight());
            const bool used = inUse == &clip;

            ImGui::TableNextColumn();
            if(AnimationUi::IconButton(ICON_FG_PLAY, "play",
                                       canPlay ? "Play on the selected entity (double-click)"
                                               : "Select an entity with an Animator to play",
                                       canPlay))
            {
                play(model, clip.name);
            }

            ImGui::TableNextColumn();
            if(used)
            {
                ImGui::PushStyleColor(ImGuiCol_Text, Carbon::Color().interactive);
            }
            // The whole row can be grabbed, not only the text. A Selectable starts at the text
            // baseline of the row, so go back to the top of the cell.
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() -
                                 ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset);
            ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2{0.0f, 0.5f});
            const auto label =
                used ? std::format("{} {}", ICON_FG_CHECK_CIRCLE, clip.name) : clip.name;
            if(ImGui::Selectable(label.c_str(), used, ImGuiSelectableFlags_AllowDoubleClick,
                                 ImVec2{0.0f, ImGui::GetFrameHeight()}) &&
               canPlay && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            {
                play(model, clip.name);
            }
            ImGui::PopStyleVar();
            if(used)
            {
                ImGui::PopStyleColor();
            }
            ImGui::SetItemTooltip("%s%s\nDrag onto the Animator, Timeline or Anim Graph",
                                  clip.name.c_str(), used ? " (in use)" : "");
            AnimationUi::ClipDragSource(model.relativePath, clip);

            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%.2f s", clip.duration);
            if(showEvents)
            {
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                if(clip.events.empty())
                {
                    ImGui::TextDisabled("-");
                }
                else
                {
                    ImGui::Text("%zu ev", clip.events.size());
                    ImGui::SetItemTooltip("%zu event markers", clip.events.size());
                }
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::PopID();
}

void AnimationClipsLayer::play(const fg::ModelAsset &model, const std::string &clip)
{
    const auto entity = mSelection->Get();
    mRegistry->TryGetComponents<fg::AnimatorComponent>(entity,
                                                       [&](fg::AnimatorComponent &animator) {
                                                           if(animator.useAnimGraph)
                                                           {
                                                               mPendingEntity = entity;
                                                               mPendingModel  = model.relativePath;
                                                               mPendingClip   = clip;
                                                               mOpenPrompt    = true;
                                                           }
                                                           else
                                                           {
                                                               Play(animator, model, clip);
                                                           }
                                                       });
}

void AnimationClipsLayer::drawGraphPrompt()
{
    if(std::exchange(mOpenPrompt, false))
    {
        ImGui::OpenPopup(kGraphPrompt);
    }
    if(!ImGui::BeginPopupModal(kGraphPrompt, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        return;
    }
    ImGui::Text("The Anim Graph drives %s, so \"%s\" would not play.",
                AnimationUi::EntityName(*mRegistry, mPendingEntity).c_str(), mPendingClip.c_str());
    ImGui::TextDisabled("The graph is kept; turn it on again in the Animator. Ctrl+Z undoes.");
    ImGui::Dummy(ImVec2{0.0f, Carbon::Px(8.0f)});
    if(Carbon::Button("Turn off and play", Carbon::ButtonKind::Primary))
    {
        const auto *model = mAssets->FindModel(mPendingModel);
        if(model != nullptr && mRegistry->IsAlive(mPendingEntity) && !mSimulation->IsPlaying())
        {
            mRegistry->TryGetComponents<fg::AnimatorComponent>(
                mPendingEntity, [&](fg::AnimatorComponent &animator) {
                    animator.useAnimGraph = false;
                    Play(animator, *model, mPendingClip);
                });
        }
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if(Carbon::Button("Cancel", Carbon::ButtonKind::Secondary) ||
       ImGui::IsKeyPressed(ImGuiKey_Escape))
    {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void AnimationClipsLayer::drawLoadModel(bool empty)
{
    if(empty)
    {
        AnimationUi::EmptyState("No clips yet",
                                "Load a skinned model with animations below, or import a glTF or "
                                "FBX file with bones in Resources.");
    }
    else if(mSearch[0] != '\0')
    {
        return;
    }
    ImGui::Dummy(ImVec2{0.0f, Carbon::Px(8.0f)});
    if(empty)
    {
        ImGui::SetNextItemOpen(true, ImGuiCond_Appearing);
    }
    if(!ImGui::CollapsingHeader("Load another model"))
    {
        return;
    }
    // Models on disk are listed here; picking one loads it.
    AssetItem picked;
    if(mLibrary->Field("Animated model", editorassets::MaskOf(editorassets::AssetType::Model), {},
                       picked, {.allowNone = false, .onlyAnimated = true}) &&
       !picked.Empty())
    {
        (void)mLibrary->Database().AcquireModel(picked.handle, *mAssets);
    }
}
