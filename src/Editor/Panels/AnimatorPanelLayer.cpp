#include "AnimatorPanelLayer.hpp"

#include "Editor/App/DockLayout.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Ui/AnimationWidgets.hpp"
#include "Editor/Ui/AssetLibrary.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>

#include <algorithm>
#include <cstdio>
#include <format>

AnimatorPanelLayer::AnimatorPanelLayer(skr::Arc<fg::AssetRegistry> assets,
                                       skr::Arc<SelectionContext> selection,
                                       skr::Arc<fr::Registry> registry,
                                       skr::Arc<fg::SceneSimulationState> simulation,
                                       skr::Arc<AssetLibrary> library)
    : Layer("Animator"), mAssets(std::move(assets)), mSelection(std::move(selection)),
      mRegistry(std::move(registry)), mSimulation(std::move(simulation)),
      mLibrary(std::move(library))
{
}

void AnimatorPanelLayer::onGui()
{
    const auto title = EditorDock::WindowId(getName().c_str());
    if(!ImGui::Begin(title.c_str()))
    {
        ImGui::End();
        return;
    }

    const fr::Entity selection = mSelection->Get();
    if(selection == SelectionContext::Invalid || !mRegistry->IsAlive(selection))
    {
        AnimationUi::EmptyState("No entity selected",
                                "Select a character in the Hierarchy or in the Preview.");
    }
    else if(!mRegistry->HasComponent<fg::AnimatorComponent>(selection))
    {
        drawNoAnimator(selection);
    }
    else
    {
        const auto name = AnimationUi::EntityName(*mRegistry, selection);
        Carbon::Heading(name.c_str(), 16.0f);
        mRegistry->TryGetComponents<fg::AnimatorComponent>(
            selection, [&](fg::AnimatorComponent &animator) {
                const bool playing = mSimulation->IsPlaying();
                if(playing)
                {
                    drawLiveState(animator);
                }
                ImGui::PushID(static_cast<int>(selection));
                ImGui::BeginDisabled(playing);
                drawSource(animator);
                drawPlayback(animator);
                drawGraph(animator);
                drawEvents(animator);
                ImGui::EndDisabled();
                drawAdvanced(animator);
                ImGui::PopID();
            });
    }

    ImGui::End();
}

void AnimatorPanelLayer::drawNoAnimator(fr::Entity entity)
{
    const bool playing = mSimulation->IsPlaying();
    const auto name    = AnimationUi::EntityName(*mRegistry, entity);
    const auto text    = std::format(
        "{} has no Animator. Add one to play skeletal clips on it and its child meshes.{}", name,
        playing ? " Stop the game first." : "");
    if(AnimationUi::EmptyState("No Animator", text.c_str(), "Add Animator",
                               Carbon::ButtonKind::Primary, !playing))
    {
        mRegistry->AddComponents(
            entity, fg::AnimatorComponent{.modelSource = AnimationUi::ResolveModelSource(
                                              *mAssets, *mRegistry, entity)});
    }

    const auto related = AnimationUi::FindRelatedAnimator(*mRegistry, entity);
    if(related != fr::NullEntity)
    {
        ImGui::Dummy(ImVec2{0.0f, Carbon::Px(8.0f)});
        const auto label = std::format("Select {}", AnimationUi::EntityName(*mRegistry, related));
        AnimationUi::Hint("A related entity already has one:");
        if(Carbon::Button(label.c_str(), Carbon::ButtonKind::Ghost))
        {
            mSelection->Select(related);
        }
    }
}

void AnimatorPanelLayer::drawLiveState(const fg::AnimatorComponent &animator)
{
    AnimationUi::Notice("Playing: read-only. Stop to edit.", Carbon::Color().supportInfo);

    const auto *model = mAssets->FindModel(animator.modelSource);
    const auto *clip  = model ? AnimationUi::ResolveClip(*model, animator.clipName) : nullptr;
    const auto &name  = animator.useAnimGraph ? animator.clipName
                        : clip                ? clip->name
                                              : animator.clipName;
    ImGui::Text("%s: %s", animator.useAnimGraph ? "State" : "Clip",
                name.empty() ? "none" : name.c_str());
    if(clip != nullptr && !animator.useAnimGraph && clip->duration > 0.0f)
    {
        const auto overlay = std::format("{:.2f} / {:.2f} s", animator.timeSec, clip->duration);
        ImGui::ProgressBar(std::clamp(animator.timeSec / clip->duration, 0.0f, 1.0f),
                           ImVec2{-FLT_MIN, 0.0f}, overlay.c_str());
    }
}

void AnimatorPanelLayer::drawSource(fg::AnimatorComponent &animator)
{
    AnimationUi::SectionHeading("Source");

    AssetItem current;
    if(const auto *record = mLibrary->Database().Find(animator.modelSource))
    {
        current = *record;
    }
    else
    {
        current.name = animator.modelSource;
    }
    AssetItem picked;
    if(mLibrary->Field("Model", editorassets::MaskOf(editorassets::AssetType::Model), current,
                       picked, {.allowNone = true, .onlyAnimated = true}) &&
       !mSimulation->IsPlaying())
    {
        if(!picked.Empty())
        {
            (void)mLibrary->Database().AcquireModel(picked.handle, *mAssets);
        }
        animator.modelSource  = picked.Empty() ? std::string{} : picked.path;
        animator.clipName     = {};
        animator.timeSec      = 0.0f;
        animator.clipTimePrev = 0.0f;
    }

    const auto *model = AnimationUi::FindOrLoadModel(*mAssets, animator.modelSource);
    if(animator.modelSource.empty())
    {
        AnimationUi::Notice("Pick a skinned model with animation clips.",
                            Carbon::Color().supportWarning);
    }
    else if(model == nullptr)
    {
        AnimationUi::Notice("The model could not be loaded. Pick another one.",
                            Carbon::Color().supportError);
    }
    else if(!model->skinned || model->clips.empty())
    {
        AnimationUi::Notice("This model has no animation clips. Pick a model with a skeleton "
                            "and clips, or import one in Resources.",
                            Carbon::Color().supportWarning);
    }
}

void AnimatorPanelLayer::drawPlayback(fg::AnimatorComponent &animator)
{
    AnimationUi::SectionHeading("Playback");

    const auto *model = mAssets->FindModel(animator.modelSource);
    Carbon::Label("Clip");
    if(animator.useAnimGraph)
    {
        AnimationUi::Hint("Chosen by the Anim Graph (below).");
    }
    else if(model == nullptr || model->clips.empty())
    {
        AnimationUi::Hint("No clips available.");
    }
    else
    {
        ImGui::BeginGroup();
        std::string picked;
        if(AnimationUi::ClipPicker("clip", *model, animator.clipName, picked))
        {
            AnimationUi::AssignClip(animator, *model, picked);
        }
        ImGui::EndGroup();
        if(!mSimulation->IsPlaying())
        {
            if(const auto drop = AnimationUi::AcceptClipDrop())
            {
                if(const auto *dropped = AnimationUi::FindOrLoadModel(*mAssets, drop->modelPath))
                {
                    AnimationUi::AssignClip(animator, *dropped, drop->clipName);
                }
            }
        }
    }

    Carbon::Label("Speed");
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::DragFloat("##speed", &animator.speed, 0.01f, 0.0f, 8.0f, "%.2fx",
                     ImGuiSliderFlags_AlwaysClamp);

    Carbon::Checkbox("Playing", &animator.playing);
    Carbon::Checkbox("Loop", &animator.loop);
    Carbon::Checkbox("Preview in Edit", &animator.previewInEdit);
    ImGui::SetItemTooltip("Animate the character while the game is stopped");
}

void AnimatorPanelLayer::drawGraph(fg::AnimatorComponent &animator)
{
    AnimationUi::SectionHeading("Graph");

    Carbon::Checkbox("Use Anim Graph", &animator.useAnimGraph);
    if(!animator.useAnimGraph)
    {
        AnimationUi::Hint("A state machine that picks the clip from parameters.");
        return;
    }

    ImGui::Text("Current state: %s",
                animator.clipName.empty() ? "none" : animator.clipName.c_str());

    const auto issues =
        fg::ValidateAnimGraph(animator.animGraph, mAssets->FindModel(animator.modelSource));
    const auto errors = std::ranges::count(issues, fg::AnimGraphIssueSeverity::Error,
                                           &fg::AnimGraphIssue::severity);
    if(!issues.empty())
    {
        const auto text =
            errors > 0
                ? std::format("{} graph error(s). A graph with errors falls back "
                              "to a single clip. {}",
                              errors, issues.front().message)
                : std::format("{} graph warning(s). {}", issues.size(), issues.front().message);
        AnimationUi::Notice(text.c_str(), errors > 0 ? Carbon::Color().supportError
                                                     : Carbon::Color().supportWarning);
    }

    // Focusing a panel changes nothing, so it stays available while playing.
    ImGui::EndDisabled();
    if(Carbon::Button("Open Anim Graph", Carbon::ButtonKind::Tertiary, -1.0f, Carbon::kSizeSm))
    {
        ImGui::SetWindowFocus(EditorDock::WindowId("Anim Graph").c_str());
    }
    ImGui::BeginDisabled(mSimulation->IsPlaying());
}

void AnimatorPanelLayer::drawEvents(fg::AnimatorComponent &animator)
{
    AnimationUi::SectionHeading("Events");

    Carbon::Checkbox("Route clip events", &animator.routeClipEvents);
    ImGui::SetItemTooltip("Send the markers placed in the Timeline to gameplay and audio");

    ImGui::BeginDisabled(!animator.routeClipEvents);
    char buffer[256];
    std::snprintf(buffer, sizeof(buffer), "%s", animator.footstepEventPath.c_str());
    if(Carbon::TextInput("Footstep audio event", "##footstep", buffer, sizeof(buffer)))
    {
        animator.footstepEventPath = buffer;
    }
    ImGui::EndDisabled();
    AnimationUi::Hint("Markers whose name starts with \"Footstep\" play this audio event.");
}

void AnimatorPanelLayer::drawAdvanced(fg::AnimatorComponent &animator)
{
    ImGui::Dummy(ImVec2{0.0f, Carbon::Px(4.0f)});
    if(!ImGui::CollapsingHeader("Advanced"))
    {
        return;
    }
    ImGui::BeginDisabled(mSimulation->IsPlaying());
    Carbon::Checkbox("GPU skinning", &animator.useGpu);
    ImGui::SetItemTooltip("Prefer the GPU animation pass for this skeleton");
    ImGui::EndDisabled();
    ImGui::TextDisabled("Bone palette offset: %u", animator.boneOffset);
    ImGui::TextDisabled("Bone count: %u", animator.boneCount);
    ImGui::TextDisabled("Pose sampled on: %s", animator.gpuSkinned ? "GPU" : "CPU");
    ImGui::TextDisabled("Time: %.3f s", animator.timeSec);
}
