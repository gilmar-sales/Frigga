#include "AnimGraphEditorLayer.hpp"

#include "Editor/App/DockLayout.hpp"
#include "Editor/Panels/AnimGraph/AnimGraphCanvas.hpp"
#include "Editor/Panels/AnimGraph/AnimGraphInspector.hpp"
#include "Editor/Panels/AnimGraph/AnimGraphParameters.hpp"
#include "Editor/Panels/AnimGraph/AnimGraphToolbar.hpp"
#include "Editor/Panels/AnimGraph/AnimGraphWidgets.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/Ui/AnimationWidgets.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>

#include <algorithm>
#include <format>

using animgraph::ui::Context;

AnimGraphEditorLayer::AnimGraphEditorLayer(skr::Arc<fg::AssetRegistry> assets,
                                           skr::Arc<SelectionContext> selection,
                                           skr::Arc<fr::Registry> registry,
                                           skr::Arc<fg::SceneSimulationState> simulation,
                                           skr::Arc<fg::AnimationController> controller)
    : Layer("Anim Graph"), mAssets(std::move(assets)), mSelection(std::move(selection)),
      mRegistry(std::move(registry)), mSimulation(std::move(simulation)),
      mController(std::move(controller))
{
}

void AnimGraphEditorLayer::onGui()
{
    const auto title = EditorDock::WindowId(getName().c_str());
    if(!ImGui::Begin(title.c_str(), nullptr,
                     ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
    {
        ImGui::End();
        return;
    }

    const fr::Entity selection = mSelection->Get();
    if(selection != mTrackedEntity)
    {
        mTrackedEntity = selection;
        // Nothing in progress carries over to another entity.
        const auto previous     = std::move(mSession);
        mSession                = {};
        mSession.snap           = previous.snap;
        mSession.parametersOpen = previous.parametersOpen;
        mSession.inspectorOpen  = previous.inspectorOpen;
        mSession.liveValues     = previous.liveValues;
    }

    if(selection == SelectionContext::Invalid || !mRegistry->IsAlive(selection))
    {
        AnimationUi::EmptyState("No entity selected",
                                "Select a character with an Animator to edit its anim graph.");
    }
    else if(!mRegistry->HasComponent<fg::AnimatorComponent>(selection))
    {
        drawNoAnimator(selection);
    }
    else
    {
        mRegistry->TryGetComponents<fg::AnimatorComponent>(
            selection, [&](fg::AnimatorComponent &animator) { drawGraph(selection, animator); });
    }
    ImGui::End();
}

void AnimGraphEditorLayer::drawNoAnimator(fr::Entity entity)
{
    const bool playing = mSimulation->IsPlaying();
    const auto name    = AnimationUi::EntityName(*mRegistry, entity);
    const auto text    = std::format("{} has no Animator. An anim graph lives in one.{}", name,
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
        AnimationUi::Hint("A related entity already has one:");
        const auto label = std::format("Select {}", AnimationUi::EntityName(*mRegistry, related));
        if(Carbon::Button(label.c_str(), Carbon::ButtonKind::Ghost))
        {
            mSelection->Select(related);
        }
    }
}

void AnimGraphEditorLayer::readLive(Context &ctx) const
{
    const auto &animator = ctx.animator;
    const bool running   = ctx.readOnly || (animator.previewInEdit && animator.playing);
    const auto *runtime  = mController->TryGetRuntime(ctx.entity);
    if(!animator.useAnimGraph || !running || runtime == nullptr || !runtime->animGraph)
    {
        return;
    }
    const auto &evaluator = runtime->evaluator;
    auto &live            = ctx.live;
    live.active           = true;
    live.state            = evaluator.State();
    live.previous         = evaluator.PreviousState();
    live.normalized       = evaluator.NormalizedTime();
    live.transitioning    = evaluator.InTransition();
    if(!live.transitioning)
    {
        return;
    }
    float duration = 0.2f;
    // The state's own transition from the previous one, else one of Any State.
    for(const auto from: {live.previous, fg::kAnimGraphAnyState})
    {
        for(int i = 0; i < static_cast<int>(ctx.graph.transitions.size()); ++i)
        {
            const auto &transition = ctx.graph.transitions[static_cast<std::size_t>(i)];
            if(live.transition < 0 && transition.from == from && transition.to == live.state)
            {
                live.transition = i;
                duration        = transition.blendDuration;
            }
        }
    }
    live.blend =
        duration > 0.0f ? std::clamp(evaluator.ElapsedSeconds() / duration, 0.0f, 1.0f) : 1.0f;
}

void AnimGraphEditorLayer::drawGraph(fr::Entity entity, fg::AnimatorComponent &animator)
{
    auto &view = mViews[entity];
    if(view.generation != mRegistry->GetGeneration(entity))
    {
        view            = {};
        view.generation = mRegistry->GetGeneration(entity);
    }
    const auto *model = AnimationUi::FindOrLoadModel(*mAssets, animator.modelSource);
    auto &graph       = animator.animGraph;
    if(!mHasValidation || model != mValidatedModel || graph != mValidated)
    {
        mValidated      = graph;
        mValidatedModel = model;
        mHasValidation  = true;
        // An empty graph has its own empty state, not a problem to fix.
        mIssues = graph.states.empty() ? std::vector<fg::AnimGraphIssue>{}
                                       : fg::ValidateAnimGraph(graph, model);
    }
    // Undo, another panel or a reload may have removed what was selected.
    view.selection.Prune(graph);

    Context ctx{.entity     = entity,
                .animator   = animator,
                .graph      = graph,
                .model      = model,
                .controller = *mController,
                .session    = mSession,
                .view       = view,
                .issues     = mIssues};
    ctx.readOnly  = mSimulation->IsPlaying();
    ctx.positions = animgraph::DisplayPositions(graph);
    ctx.anyState  = animgraph::AnyStatePosition(ctx.positions);
    ctx.showAnyState =
        view.showAnyState || view.selection.Has(fg::kAnimGraphAnyState) ||
        std::ranges::find(graph.transitions, fg::kAnimGraphAnyState,
                          &fg::AnimGraphTransitionDef::from) != graph.transitions.end();
    readLive(ctx);
    mSession.name.seen = false;

    animgraph::ui::DrawToolbar(ctx);
    if(ctx.readOnly)
    {
        AnimationUi::Notice("Playing: the structure is read-only. Parameters and triggers work.",
                            Carbon::Color().supportInfo);
    }
    else if(!animator.useAnimGraph && !graph.states.empty())
    {
        AnimationUi::Notice(
            "The graph is off, so the Animator plays a single clip. Press Graph off "
            "to use it.",
            Carbon::Color().supportWarning);
    }
    else if(model == nullptr && !graph.states.empty())
    {
        AnimationUi::Notice("The model is missing, so clips cannot be checked. Pick one in the "
                            "Animator panel.",
                            Carbon::Color().supportWarning);
    }

    drawBody(ctx);
    animgraph::ui::DrawPopups(ctx);

    // The field of a pending name is gone, for example because the selection moved.
    if(mSession.name.active && (mSession.name.done || !mSession.name.seen))
    {
        animgraph::ui::CommitName(ctx);
    }
    ctx.Apply();
}

void AnimGraphEditorLayer::drawBody(Context &ctx)
{
    const ImVec2 start     = ImGui::GetCursorScreenPos();
    const ImVec2 available = ImGui::GetContentRegionAvail();
    if(available.x < 1.0f || available.y < 1.0f)
    {
        return;
    }
    const float rail = Carbon::Px(32.0f);
    // Narrow windows give the room to the canvas unless the user asked for a panel.
    const bool parameters = mSession.parametersOpen.value_or(available.x >= Carbon::Px(760.0f));
    // Too narrow for both: opening one closes the other.
    const bool narrow    = available.x < Carbon::Px(700.0f);
    const bool inspector = mSession.inspectorOpen.value_or(available.x >= Carbon::Px(480.0f)) &&
                           !(narrow && parameters);

    const float leftWidth = parameters ? std::min(Carbon::Px(208.0f), available.x * 0.36f) : rail;
    const float rightWidth =
        inspector
            ? std::clamp(available.x * 0.26f, std::min(Carbon::Px(232.0f), available.x * 0.45f),
                         Carbon::Px(320.0f))
            : rail;
    const float canvasWidth = std::max(available.x - leftWidth - rightWidth, 1.0f);

    const auto panel = [&](const char *id, float x, float width, bool open, const auto &body,
                           const char *icon, const char *tooltip, std::optional<bool> &state,
                           std::optional<bool> &other) {
        ImGui::SetCursorScreenPos({x, start.y});
        ImGui::PushStyleColor(ImGuiCol_ChildBg, Carbon::Color().background);
        const float padding = open ? Carbon::Px(8.0f) : 0.0f;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {padding, padding});
        const bool visible =
            ImGui::BeginChild(id, {width, available.y}, ImGuiChildFlags_AlwaysUseWindowPadding,
                              open ? 0 : ImGuiWindowFlags_NoScrollbar);
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        if(visible)
        {
            if(open)
            {
                body(ctx);
            }
            else if(AnimationUi::IconButton(icon, "open", tooltip))
            {
                state = true;
                if(narrow)
                {
                    other = false;
                }
            }
        }
        ImGui::EndChild();
    };

    // The side panels come first, so a name being typed is read before the canvas moves the
    // selection.
    panel("##parameters", start.x, leftWidth, parameters, animgraph::ui::DrawParameters,
          ICON_FG_CHEVRON_RIGHT, "Show parameters", mSession.parametersOpen,
          mSession.inspectorOpen);
    panel("##inspector", start.x + leftWidth + canvasWidth, rightWidth, inspector,
          animgraph::ui::DrawInspector, ICON_FG_CHEVRON_LEFT, "Show inspector",
          mSession.inspectorOpen, mSession.parametersOpen);

    ImGui::SetCursorScreenPos({start.x + leftWidth, start.y});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.0f, 0.0f});
    if(ImGui::BeginChild("##canvas", {canvasWidth, available.y}, ImGuiChildFlags_Borders,
                         ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                             ImGuiWindowFlags_NoMove))
    {
        ImGui::PopStyleVar();
        animgraph::ui::DrawCanvas(ctx);
    }
    else
    {
        ImGui::PopStyleVar();
    }
    ImGui::EndChild();
}
