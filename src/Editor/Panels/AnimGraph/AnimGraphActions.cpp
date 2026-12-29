#include "AnimGraphContext.hpp"

#include "Editor/App/DockLayout.hpp"
#include "Editor/Ui/AnimationWidgets.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>

#include <algorithm>
#include <format>

namespace animgraph::ui
{
    namespace
    {
        /// The first state of a graph turns it on: an off graph would look broken.
        void EnableIfFirst(Context &ctx, bool wasEmpty)
        {
            if(wasEmpty && !ctx.graph.states.empty())
            {
                ctx.animator.useAnimGraph = true;
            }
        }

        Vec2 Place(const Context &ctx, Vec2 world)
        {
            // The node is centred on the cursor, or beside what is already there.
            const Vec2 position = world - Vec2{kNodeWidth * 0.5f, kNodeHeight * 0.5f};
            std::vector<Rect> taken;
            taken.reserve(ctx.positions.size() + 1);
            for(const auto &state: ctx.positions)
            {
                taken.push_back(NodeRect(state));
            }
            if(ctx.showAnyState)
            {
                taken.push_back(NodeRect(ctx.anyState));
            }
            return FreePosition(taken, ctx.session.snap ? Snap(position) : position);
        }

        void Added(Context &ctx, const std::string &name, const std::string &linkFrom)
        {
            ctx.view.selection.Set(name);
            if(!linkFrom.empty())
            {
                const int index = AddTransition(ctx.graph, linkFrom, name);
                if(index >= 0)
                {
                    ctx.view.selection.Set(KeyOf(ctx.graph, index));
                }
            }
        }

        std::vector<std::string> ClipNames(const fg::ModelAsset &model)
        {
            std::vector<std::string> names;
            names.reserve(model.clips.size());
            for(const auto &clip: model.clips)
            {
                names.push_back(clip.name);
            }
            return names;
        }
    } // namespace

    std::string_view StateNameOf(const fg::AnimGraphDefinition &graph, int index)
    {
        if(index >= 0 && index < static_cast<int>(graph.states.size()))
        {
            return graph.states[static_cast<std::size_t>(index)].name;
        }
        return fg::kAnimGraphAnyState;
    }

    void AddStateAt(Context &ctx, std::string kind, Vec2 world, std::string linkFrom)
    {
        const Vec2 position = Place(ctx, world);
        ctx.Edit([&ctx, kind = std::move(kind), position, linkFrom = std::move(linkFrom)] {
            const bool wasEmpty = ctx.graph.states.empty();
            const auto name     = AddState(ctx.graph, kind, position.x, position.y);
            EnableIfFirst(ctx, wasEmpty);
            Added(ctx, name, linkFrom);
        });
    }

    void AddClipStateAt(Context &ctx, std::string clip, Vec2 world, std::string linkFrom)
    {
        const Vec2 position = Place(ctx, world);
        ctx.Edit([&ctx, clip = std::move(clip), position, linkFrom = std::move(linkFrom)] {
            const bool wasEmpty = ctx.graph.states.empty();
            const auto name     = AddClipState(ctx.graph, clip, position.x, position.y);
            EnableIfFirst(ctx, wasEmpty);
            Added(ctx, name, linkFrom);
        });
    }

    void Connect(Context &ctx, std::string from, std::string to)
    {
        if(const auto error = CheckTransition(ctx.graph, from, to); error != LinkError::None)
        {
            ctx.Hint(Message(error));
            return;
        }
        ctx.Edit([&ctx, from = std::move(from), to = std::move(to)] {
            const int index = AddTransition(ctx.graph, from, to);
            if(index >= 0)
            {
                ctx.view.selection.Set(KeyOf(ctx.graph, index));
            }
        });
    }

    void StartTransition(Context &ctx, std::string from)
    {
        ctx.session.canvas      = {};
        ctx.session.canvas.mode = CanvasMode::PlaceLink;
        ctx.session.canvas.node = std::move(from);
    }

    void DeleteSelection(Context &ctx)
    {
        if(ctx.readOnly || ctx.view.selection.Empty())
        {
            return;
        }
        auto selection = ctx.view.selection;
        if(selection.Has(fg::kAnimGraphAnyState))
        {
            // Any State goes away with the transitions that leave it.
            for(int i = 0; i < static_cast<int>(ctx.graph.transitions.size()); ++i)
            {
                if(ctx.graph.transitions[static_cast<std::size_t>(i)].from ==
                   fg::kAnimGraphAnyState)
                {
                    selection.transitions.push_back(KeyOf(ctx.graph, i));
                }
            }
            ctx.view.showAnyState = false;
        }
        ctx.view.selection.Clear();
        ctx.Edit([&ctx, selection = std::move(selection)] { Delete(ctx.graph, selection); });
    }

    void DuplicateSelection(Context &ctx)
    {
        if(ctx.readOnly || ctx.view.selection.states.empty())
        {
            return;
        }
        ctx.Edit([&ctx] {
            const auto names = Duplicate(ctx.graph, ctx.view.selection.states, kGridStep * 2.0f,
                                         kNodeHeight + kGridStep);
            if(!names.empty())
            {
                ctx.view.selection.Clear();
                ctx.view.selection.states = names;
            }
        });
    }

    void SetEntryState(Context &ctx, std::string state)
    {
        ctx.Edit([&ctx, state = std::move(state)] { SetEntry(ctx.graph, state); });
    }

    void PlayState(Context &ctx, const std::string &state)
    {
        if(!ctx.controller.GoToState(ctx.entity, state))
        {
            ctx.Hint("The graph is not running. Turn it on and fix its errors first.");
        }
        else if(!ctx.live.active)
        {
            ctx.Hint("The state plays when the preview runs (Playing and Preview in Edit).");
        }
    }

    void AutoArrange(Context &ctx)
    {
        if(ctx.readOnly || ctx.graph.states.empty())
        {
            return;
        }
        ctx.EditValues([&ctx] {
            ApplyPositions(ctx.graph, AutoLayout(ctx.graph));
            ctx.session.frame = FrameRequest::All;
        });
    }

    void RequestCreateFromClips(Context &ctx)
    {
        if(ctx.readOnly || ctx.model == nullptr || ctx.model->clips.empty())
        {
            return;
        }
        if(ctx.graph.states.empty())
        {
            CreateFromClips(ctx);
        }
        else
        {
            ctx.session.openCreate = true;
        }
    }

    void CreateFromClips(Context &ctx)
    {
        ctx.EditValues([&ctx] {
            fg::PopulateAnimGraphFromClips(ctx.graph, *ctx.model);
            ApplyPositions(ctx.graph, AutoLayout(ctx.graph));
            ctx.animator.useAnimGraph = true;
            ctx.view.selection.Clear();
            ctx.session.frame = FrameRequest::All;
        });
    }

    void AddClipsNotUsed(Context &ctx)
    {
        if(ctx.readOnly || ctx.model == nullptr)
        {
            return;
        }
        ctx.Edit([&ctx] {
            // Below everything there is.
            Vec2 at;
            for(std::size_t i = 0; i < ctx.graph.states.size(); ++i)
            {
                const auto &state = ctx.graph.states[i];
                at.x              = i == 0 ? state.editorX : std::min(at.x, state.editorX);
                at.y              = i == 0 ? state.editorY : std::max(at.y, state.editorY);
            }
            if(!ctx.graph.states.empty())
            {
                at.y += kNodeHeight * 2.0f;
            }
            const bool wasEmpty = ctx.graph.states.empty();
            const auto clips    = ClipNames(*ctx.model);
            const auto added =
                AddMissingClips(ctx.graph, clips, at.x, at.y, kNodeWidth + kGridStep * 4.0f,
                                kNodeHeight + kGridStep * 4.0f);
            EnableIfFirst(ctx, wasEmpty);
            if(added.empty())
            {
                ctx.Hint("Every clip of the model already has a state.");
                return;
            }
            ctx.view.selection.Clear();
            ctx.view.selection.states = added;
            ctx.session.frame         = FrameRequest::All;
        });
    }

    void RevealIssue(Context &ctx, const fg::AnimGraphIssue &issue)
    {
        if(issue.state >= 0 && issue.state < static_cast<int>(ctx.graph.states.size()))
        {
            ctx.view.selection.Set(ctx.graph.states[static_cast<std::size_t>(issue.state)].name);
            ctx.session.frame = FrameRequest::Selection;
        }
        else if(issue.transition >= 0 &&
                issue.transition < static_cast<int>(ctx.graph.transitions.size()))
        {
            ctx.view.selection.Set(KeyOf(ctx.graph, issue.transition));
            ctx.session.frame = FrameRequest::Selection;
        }
        else if(issue.param >= 0)
        {
            ctx.session.parametersOpen = true;
            ctx.session.flashParam     = issue.param;
            ctx.session.flashUntil     = ImGui::GetTime() + 2.0;
        }
    }

    void ShowAnimatorPanel()
    {
        ImGui::SetWindowFocus(EditorDock::WindowId("Animator").c_str());
    }
} // namespace animgraph::ui
