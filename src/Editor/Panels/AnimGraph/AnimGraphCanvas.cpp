#include "AnimGraphCanvas.hpp"

#include "AnimGraphCanvasView.hpp"

#include "AnimGraphWidgets.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Theme/UiScale.hpp"
#include "Editor/Ui/AnimationWidgets.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace animgraph::ui
{
    using namespace canvas;

    namespace
    {
        void Frame(Canvas &canvas, bool selectionOnly)
        {
            auto &ctx = canvas.ctx;
            std::vector<Rect> rects;
            if(selectionOnly)
            {
                for(int i = 0; i < static_cast<int>(canvas.nodes.size()); ++i)
                {
                    if(ctx.view.selection.Has(canvas.NameOf(
                           i >= static_cast<int>(ctx.graph.states.size()) ? canvas.AnyIndex() : i)))
                    {
                        rects.push_back(canvas.nodes[static_cast<std::size_t>(i)]);
                    }
                }
                for(const auto &key: ctx.view.selection.transitions)
                {
                    for(const auto &end: {key.from, key.to})
                    {
                        const int index = fg::FindAnimGraphStateIndex(ctx.graph, end);
                        if(index >= 0)
                        {
                            rects.push_back(canvas.nodes[static_cast<std::size_t>(index)]);
                        }
                        else if(end == fg::kAnimGraphAnyState && ctx.showAnyState)
                        {
                            rects.push_back(canvas.nodes.back());
                        }
                    }
                }
            }
            if(rects.empty())
            {
                rects = canvas.nodes;
            }
            const Vec2 size{canvas.size.x, canvas.size.y};
            if(const auto bounds = Bounds(rects))
            {
                canvas.view() = FrameRect(*bounds, size, 20.0f * canvas.unit, canvas.unit);
            }
            else
            {
                canvas.view().zoom = 1.0f;
                canvas.view().CenterOn({kNodeWidth * 0.5f, kNodeHeight * 0.5f}, size);
            }
        }

        void HandleDrop(Canvas &canvas, const Hit &hover, const AnimationClipDragPayload &drop)
        {
            auto &ctx = canvas.ctx;
            if(ctx.readOnly)
            {
                ctx.Hint("Stop the game to edit the graph.");
                return;
            }
            const std::string source = drop.modelPath;
            const std::string clip   = drop.clipName;
            if(!ctx.animator.modelSource.empty() && ctx.animator.modelSource != source)
            {
                ctx.Hint(std::format("\"{}\" is a clip of {}, but this Animator uses {}.", clip,
                                     source, ctx.animator.modelSource));
                return;
            }
            if(ctx.animator.modelSource.empty())
            {
                ctx.EditValues([&ctx, source] { ctx.animator.modelSource = source; });
            }
            const bool onNode = (hover.kind == HitKind::Node || hover.kind == HitKind::Edge) &&
                                hover.index < static_cast<int>(ctx.graph.states.size());
            if(!onNode)
            {
                AddClipStateAt(ctx, clip, canvas.World(ImGui::GetIO().MousePos));
                return;
            }
            ctx.Edit([&ctx, index = static_cast<std::size_t>(hover.index), clip] {
                auto &state = ctx.graph.states[index];
                if(state.kind == "Clip")
                {
                    state.clip = clip;
                }
                else
                {
                    AddBlendSample(state, clip);
                    ctx.session.expandSamples  = true;
                    ctx.session.selectedSample = static_cast<int>(state.blendSamples.size()) - 1;
                }
                ctx.view.selection.Set(state.name);
            });
        }

        void Press(Canvas &canvas, const Hit &hit)
        {
            auto &ctx           = canvas.ctx;
            auto &state         = ctx.session.canvas;
            auto &select        = ctx.view.selection;
            auto &io            = ImGui::GetIO();
            const bool additive = io.KeyCtrl || io.KeyShift;

            if(state.mode == CanvasMode::PlaceLink)
            {
                const auto from = state.node;
                state           = {};
                if(hit.kind == HitKind::Node || hit.kind == HitKind::Edge)
                {
                    Connect(ctx, from, canvas.NameOf(hit.index));
                }
                else
                {
                    state.mode           = CanvasMode::PressAdd;
                    ctx.session.linkFrom = from;
                    ctx.session.menu     = {.world = canvas.World(io.MousePos)};
                }
                return;
            }
            state             = {};
            state.pressScreen = io.MousePos;
            state.button      = ImGuiMouseButton_Left;
            state.additive    = additive;
            if(ImGui::IsKeyDown(ImGuiKey_Space))
            {
                state.mode = CanvasMode::Pan;
                return;
            }
            if(ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !additive)
            {
                if(hit.kind == HitKind::None && !ctx.readOnly)
                {
                    state.mode = CanvasMode::PressAdd;
                    ctx.session.linkFrom.clear();
                    ctx.session.menu = {.world = canvas.World(io.MousePos)};
                    return;
                }
                if((hit.kind == HitKind::Node || hit.kind == HitKind::Edge) &&
                   hit.index < static_cast<int>(ctx.graph.states.size()) &&
                   ctx.graph.states[static_cast<std::size_t>(hit.index)].kind != "Clip")
                {
                    select.Set(canvas.NameOf(hit.index));
                    ctx.session.expandSamples = true;
                    ctx.session.inspectorOpen = true;
                    ctx.session.parametersOpen.reset();
                    return;
                }
            }
            switch(hit.kind)
            {
            case HitKind::Edge:
                if(!ctx.readOnly)
                {
                    state.mode = CanvasMode::DragLink;
                    state.node = canvas.NameOf(hit.index);
                    return;
                }
                [[fallthrough]];
            case HitKind::Node: {
                const auto name = canvas.NameOf(hit.index);
                state.mode      = CanvasMode::PressNode;
                state.node      = name;
                if(additive)
                {
                    select.Toggle(name);
                }
                else if(!select.Has(name))
                {
                    select.Set(name);
                }
                else
                {
                    state.narrowOnRelease = select.Count() > 1;
                }
                return;
            }
            case HitKind::Link: {
                const auto key = KeyOf(ctx.graph, hit.index);
                if(additive)
                {
                    select.Toggle(key);
                }
                else
                {
                    select.Set(key);
                }
                return;
            }
            case HitKind::None:
                state.mode = CanvasMode::BoxSelect;
                return;
            }
        }

        void StartDrag(Canvas &canvas)
        {
            auto &ctx   = canvas.ctx;
            auto &state = ctx.session.canvas;
            if(ctx.readOnly || state.node == fg::kAnimGraphAnyState ||
               !ctx.view.selection.Has(state.node))
            {
                state.mode = CanvasMode::Idle;
                return;
            }
            state.mode     = CanvasMode::DragNodes;
            state.unbaked  = NeedsLayout(ctx.graph);
            state.origin   = ctx.positions;
            state.anyState = ctx.anyState;
            ctx.BakeLayout();
        }

        void MoveNodes(Canvas &canvas)
        {
            auto &ctx         = canvas.ctx;
            auto &state       = ctx.session.canvas;
            const int grabbed = fg::FindAnimGraphStateIndex(ctx.graph, state.node);
            if(grabbed < 0 || state.origin.size() != ctx.graph.states.size())
            {
                state = {};
                return;
            }
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            const float scale  = canvas.view().Scale();
            Vec2 delta{(mouse.x - state.pressScreen.x) / scale,
                       (mouse.y - state.pressScreen.y) / scale};
            if(ctx.session.snap)
            {
                // The grabbed node snaps; the others keep their place relative to it.
                const Vec2 start = state.origin[static_cast<std::size_t>(grabbed)];
                delta            = Snap(start + delta) - start;
            }
            for(std::size_t i = 0; i < ctx.graph.states.size(); ++i)
            {
                auto &node = ctx.graph.states[i];
                if(ctx.view.selection.Has(node.name))
                {
                    const Vec2 to    = state.origin[i] + delta;
                    node.editorX     = to.x;
                    node.editorY     = to.y;
                    ctx.positions[i] = to;
                }
            }
        }

        void CancelInteraction(Canvas &canvas)
        {
            auto &ctx   = canvas.ctx;
            auto &state = ctx.session.canvas;
            if(state.mode == CanvasMode::DragNodes &&
               state.origin.size() == ctx.graph.states.size())
            {
                auto positions = state.origin;
                if(state.unbaked)
                {
                    positions.assign(positions.size(), {});
                }
                ApplyPositions(ctx.graph, positions);
                ctx.positions = state.origin;
            }
            state = {};
        }

        /// Advances the drag in progress. Uses the mouse, not the item, so leaving the canvas
        /// does not lose it.
        void Update(Canvas &canvas, const Hit &hover, bool inside)
        {
            auto &ctx   = canvas.ctx;
            auto &state = ctx.session.canvas;
            auto &io    = ImGui::GetIO();
            // Play may start in the middle of an edit.
            if(ctx.readOnly &&
               (state.mode == CanvasMode::DragNodes || state.mode == CanvasMode::DragLink ||
                state.mode == CanvasMode::PlaceLink))
            {
                state = {};
            }
            if(state.mode == CanvasMode::Idle || state.mode == CanvasMode::PlaceLink)
            {
                return;
            }
            const bool down  = ImGui::IsMouseDown(state.button);
            const float dx   = io.MousePos.x - state.pressScreen.x;
            const float dy   = io.MousePos.y - state.pressScreen.y;
            const bool moved = dx * dx + dy * dy > 16.0f * canvas.unit * canvas.unit;
            switch(state.mode)
            {
            case CanvasMode::Pan:
                canvas.view().pan += FromIm(io.MouseDelta);
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
                break;
            case CanvasMode::PressRight:
                if(moved)
                {
                    state.mode = CanvasMode::Pan;
                    canvas.view().pan += {dx, dy};
                }
                else if(!down)
                {
                    ctx.session.openContextMenu = true;
                }
                break;
            case CanvasMode::PressNode:
                if(down && moved)
                {
                    StartDrag(canvas);
                }
                else if(!down && state.narrowOnRelease)
                {
                    ctx.view.selection.Set(state.node);
                }
                break;
            case CanvasMode::DragNodes:
                MoveNodes(canvas);
                break;
            case CanvasMode::BoxSelect:
                if(down)
                {
                    break;
                }
                if(!state.additive)
                {
                    ctx.view.selection.Clear();
                }
                if(moved)
                {
                    const Rect box =
                        Rect::Of(canvas.World(state.pressScreen), canvas.World(io.MousePos));
                    for(const int node: animgraph::BoxSelect(canvas.nodes, box))
                    {
                        const auto name = canvas.NameOf(
                            node >= static_cast<int>(ctx.graph.states.size()) ? canvas.AnyIndex()
                                                                              : node);
                        if(!ctx.view.selection.Has(name))
                        {
                            ctx.view.selection.states.push_back(name);
                        }
                    }
                    if(ctx.view.selection.states.empty())
                    {
                        for(int i = 0; i < static_cast<int>(canvas.links.size()); ++i)
                        {
                            const auto &link = canvas.links[static_cast<std::size_t>(i)];
                            const Rect area =
                                Rect::Of(FromIm(state.pressScreen), FromIm(io.MousePos));
                            if(link && area.Contains(link->At(0.5f)))
                            {
                                ctx.view.selection.transitions.push_back(KeyOf(ctx.graph, i));
                            }
                        }
                    }
                }
                break;
            case CanvasMode::DragLink:
                if(down)
                {
                    break;
                }
                if(!moved)
                {
                    ctx.view.selection.Set(state.node);
                }
                else if(inside && (hover.kind == HitKind::Node || hover.kind == HitKind::Edge))
                {
                    Connect(ctx, state.node, canvas.NameOf(hover.index));
                }
                else if(inside)
                {
                    ctx.session.openAddMenu = true;
                    ctx.session.linkFrom    = state.node;
                    ctx.session.menu        = {.world = canvas.World(io.MousePos)};
                }
                break;
            case CanvasMode::PressAdd:
                ctx.session.openAddMenu = !down;
                break;
            case CanvasMode::Idle:
            case CanvasMode::PlaceLink:
                break;
            }
            if(!down)
            {
                state = {};
            }
        }

        void Keyboard(Canvas &canvas, bool focused)
        {
            auto &ctx = canvas.ctx;
            auto &io  = ImGui::GetIO();
            // Escape also reaches ImGui's navigation, which releases the item: cancel first.
            if(ctx.session.canvas.mode != CanvasMode::Idle &&
               ImGui::IsKeyPressed(ImGuiKey_Escape, false))
            {
                CancelInteraction(canvas);
                return;
            }
            if(!focused || io.WantTextInput || ctx.session.canvas.mode != CanvasMode::Idle)
            {
                return;
            }
            if(ImGui::IsKeyPressed(ImGuiKey_Delete, false))
            {
                DeleteSelection(ctx);
            }
            else if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false))
            {
                DuplicateSelection(ctx);
            }
            else if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_A, false))
            {
                ctx.view.selection.Clear();
                for(const auto &state: ctx.graph.states)
                {
                    ctx.view.selection.states.push_back(state.name);
                }
            }
            else if(!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false))
            {
                ctx.session.frame = io.KeyShift ? FrameRequest::All : FrameRequest::Selection;
            }
            else if(!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_A, false))
            {
                ctx.session.frame = FrameRequest::All;
            }
            else if(ImGui::IsKeyPressed(ImGuiKey_Escape, false))
            {
                ctx.view.selection.Clear();
            }
        }

        void DrawEmpty(Canvas &canvas)
        {
            auto &ctx         = canvas.ctx;
            const float width = std::min(360.0f * canvas.unit, canvas.size.x - 16.0f * canvas.unit);
            const float x     = canvas.min.x + (canvas.size.x - width) * 0.5f;
            const float y = canvas.min.y + std::max(16.0f * canvas.unit,
                                                    canvas.size.y * 0.5f - 110.0f * canvas.unit);
            ImGui::SetCursorScreenPos({x, y});
            ImGui::BeginChild("##emptyGraph", {width, 0.0f},
                              ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
            const bool clips = ctx.model != nullptr && !ctx.model->clips.empty();
            ImGui::BeginDisabled(ctx.readOnly);
            if(AnimationUi::EmptyState(
                   "No states",
                   clips ? "Create one state per clip of the model, or start with an empty state. "
                           "You can also drag clips here."
                         : "Pick a model with clips in the Animator panel to create states from "
                           "them.",
                   clips ? "Create from clips" : "Show Animator", Carbon::ButtonKind::Primary))
            {
                if(clips)
                {
                    RequestCreateFromClips(ctx);
                }
                else
                {
                    ShowAnimatorPanel();
                }
            }
            if(Carbon::Button("Add empty state", Carbon::ButtonKind::Tertiary))
            {
                AddStateAt(ctx, "Clip",
                           canvas.World({canvas.min.x + canvas.size.x * 0.5f,
                                         canvas.min.y + canvas.size.y * 0.5f}));
            }
            ImGui::EndDisabled();
            ImGui::EndChild();
        }
    } // namespace

    void DrawCanvas(Context &ctx)
    {
        Canvas canvas{.ctx  = ctx,
                      .draw = ImGui::GetWindowDrawList(),
                      .min  = ImGui::GetCursorScreenPos(),
                      .size = ImGui::GetContentRegionAvail(),
                      .unit = EditorUiScale::DisplayScale()};
        if(canvas.size.x < 32.0f || canvas.size.y < 32.0f)
        {
            return;
        }
        auto &session        = ctx.session;
        auto &io             = ImGui::GetIO();
        canvas.view().unit   = canvas.unit;
        session.canvasCenter = canvas.World(
            {canvas.min.x + canvas.size.x * 0.5f, canvas.min.y + canvas.size.y * 0.5f});

        // The nodes only: links depend on the view, which framing may change below.
        for(const auto &position: ctx.positions)
        {
            canvas.nodes.push_back(NodeRect(position));
        }
        if(ctx.showAnyState)
        {
            canvas.nodes.push_back(NodeRect(ctx.anyState));
        }
        if(!ctx.view.framed)
        {
            ctx.view.framed = true;
            Frame(canvas, false);
        }
        if(session.frame != FrameRequest::None)
        {
            Frame(canvas, session.frame == FrameRequest::Selection);
            session.frame = FrameRequest::None;
        }
        if(!session.center.empty())
        {
            const int index = fg::FindAnimGraphStateIndex(ctx.graph, session.center);
            if(index >= 0)
            {
                canvas.view().CenterOn(canvas.nodes[static_cast<std::size_t>(index)].Center(),
                                       {canvas.size.x, canvas.size.y});
            }
            session.center.clear();
        }
        Build(canvas);

        ImGui::InvisibleButton("##graphCanvas", canvas.size,
                               ImGuiButtonFlags_MouseButtonLeft |
                                   ImGuiButtonFlags_MouseButtonMiddle |
                                   ImGuiButtonFlags_MouseButtonRight);
        const bool hovered = ImGui::IsItemHovered();
        const bool inside =
            ImGui::IsMouseHoveringRect(
                canvas.min, {canvas.min.x + canvas.size.x, canvas.min.y + canvas.size.y}) &&
            ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        const Hit hover = inside ? HitTest(canvas, io.MousePos) : Hit{};

        const auto *payload = ImGui::GetDragDropPayload();
        const bool dragging =
            inside && payload != nullptr && payload->IsDataType(kAnimationClipDragPayloadId);
        if(const auto drop = AnimationUi::AcceptClipDrop())
        {
            HandleDrop(canvas, hover, *drop);
        }

        if(hovered)
        {
            ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
            if(io.MouseWheel != 0.0f)
            {
                canvas.view().ZoomAt({io.MousePos.x - canvas.min.x, io.MousePos.y - canvas.min.y},
                                     canvas.view().zoom * std::pow(1.15f, io.MouseWheel));
                Build(canvas);
            }
            if(ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            {
                ImGui::SetWindowFocus();
                Press(canvas, hover);
            }
            else if(ImGui::IsMouseClicked(ImGuiMouseButton_Middle))
            {
                ImGui::SetWindowFocus();
                session.canvas             = {};
                session.canvas.mode        = CanvasMode::Pan;
                session.canvas.button      = ImGuiMouseButton_Middle;
                session.canvas.pressScreen = io.MousePos;
            }
            else if(ImGui::IsMouseClicked(ImGuiMouseButton_Right))
            {
                ImGui::SetWindowFocus();
                if(session.canvas.mode == CanvasMode::PlaceLink)
                {
                    session.canvas = {};
                }
                else
                {
                    session.canvas             = {};
                    session.canvas.mode        = CanvasMode::PressRight;
                    session.canvas.button      = ImGuiMouseButton_Right;
                    session.canvas.pressScreen = io.MousePos;
                    session.menu               = {.world = canvas.World(io.MousePos)};
                    session.linkFrom.clear();
                    // The menu applies to what is under the cursor, so select it.
                    if(hover.kind == HitKind::Node || hover.kind == HitKind::Edge)
                    {
                        session.menu.state = canvas.NameOf(hover.index);
                        if(!ctx.view.selection.Has(session.menu.state))
                        {
                            ctx.view.selection.Set(session.menu.state);
                        }
                    }
                    else if(hover.kind == HitKind::Link)
                    {
                        session.menu.transition = KeyOf(ctx.graph, hover.index);
                        if(!ctx.view.selection.Has(*session.menu.transition))
                        {
                            ctx.view.selection.Set(*session.menu.transition);
                        }
                    }
                }
            }
        }
        // After a click in the parameters or the toolbar, pointing at the canvas is enough.
        const bool focused =
            ImGui::IsWindowFocused() ||
            (hovered && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows));
        Keyboard(canvas, focused);
        Update(canvas, hover, inside);

        if(hover.kind == HitKind::Edge && !ctx.readOnly && session.canvas.mode == CanvasMode::Idle)
        {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }

        // Positions may have moved above.
        ctx.anyState = session.canvas.mode == CanvasMode::DragNodes
                           ? session.canvas.anyState
                           : AnyStatePosition(ctx.positions);
        Build(canvas);
        DrawGraph(canvas, hover, dragging);

        if(ctx.graph.states.empty())
        {
            DrawEmpty(canvas);
        }
    }
} // namespace animgraph::ui
