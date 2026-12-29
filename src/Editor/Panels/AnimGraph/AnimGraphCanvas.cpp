#include "AnimGraphCanvas.hpp"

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
    namespace
    {
        enum class HitKind
        {
            None,
            Node,
            Edge,
            Link
        };

        struct Hit
        {
            HitKind kind = HitKind::None;
            /// State index, states.size() for Any State, or transition index.
            int index = -1;
        };

        struct Label
        {
            Rect rect;
            std::string text;
            bool visible = false;
        };

        /// Everything of the canvas that lives one frame.
        struct Canvas
        {
            Context &ctx;
            ImDrawList *draw;
            ImVec2 min;
            ImVec2 size;
            float unit;
            /// World rectangles by state index; the Any State node follows when shown.
            std::vector<Rect> nodes;
            /// Links in screen space.
            std::vector<std::optional<Link>> links;
            std::vector<Label> labels;

            [[nodiscard]] View &view() const
            {
                return ctx.view.view;
            }
            [[nodiscard]] ImVec2 Screen(Vec2 world) const
            {
                const Vec2 local = view().ToScreen(world);
                return {min.x + local.x, min.y + local.y};
            }
            [[nodiscard]] Vec2 World(ImVec2 screen) const
            {
                return view().ToWorld({screen.x - min.x, screen.y - min.y});
            }
            [[nodiscard]] int AnyIndex() const
            {
                return static_cast<int>(ctx.graph.states.size());
            }
            [[nodiscard]] std::string NameOf(int node) const
            {
                return std::string{StateNameOf(ctx.graph, node)};
            }
        };

        ImVec2 Im(Vec2 v)
        {
            return {v.x, v.y};
        }

        Vec2 FromIm(ImVec2 v)
        {
            return {v.x, v.y};
        }

        const fg::AnimGraphIssue *WorstIssue(const Context &ctx, int state, int transition)
        {
            const fg::AnimGraphIssue *worst = nullptr;
            for(const auto &issue: ctx.issues)
            {
                if((state >= 0 && issue.state == state) ||
                   (transition >= 0 && issue.transition == transition))
                {
                    if(worst == nullptr || issue.severity > worst->severity)
                    {
                        worst = &issue;
                    }
                }
            }
            return worst;
        }

        /// Whether all conditions of an outgoing transition of the running state hold now.
        std::optional<bool> LiveTruth(const Context &ctx,
                                      const fg::AnimGraphTransitionDef &transition)
        {
            const bool outgoing =
                transition.from == ctx.live.state ||
                (transition.from == fg::kAnimGraphAnyState && transition.to != ctx.live.state);
            if(!ctx.live.active || !ctx.readOnly || !outgoing || transition.conditions.empty())
            {
                return std::nullopt;
            }
            const auto *runtime = ctx.controller.TryGetRuntime(ctx.entity);
            return std::ranges::all_of(transition.conditions, [&](const auto &condition) {
                const auto *param = FindParam(ctx.graph, condition.param);
                if(param == nullptr)
                {
                    return false;
                }
                float value = 0.0f;
                if(param->kind == "Bool")
                {
                    value = ctx.controller.GetBool(ctx.entity, param->name, param->defaultBool);
                }
                else if(param->kind == "Trigger")
                {
                    if(runtime != nullptr)
                    {
                        const auto it = runtime->triggers.find(std::string_view{param->name});
                        value         = it != runtime->triggers.end() && it->second;
                    }
                }
                else
                {
                    value = ctx.controller.GetFloat(ctx.entity, param->name, param->defaultFloat);
                }
                return Holds(condition, value);
            });
        }

        void Build(Canvas &canvas)
        {
            auto &ctx = canvas.ctx;
            canvas.nodes.clear();
            for(const auto &position: ctx.positions)
            {
                canvas.nodes.push_back(NodeRect(position));
            }
            if(ctx.showAnyState)
            {
                canvas.nodes.push_back(NodeRect(ctx.anyState));
            }

            canvas.links      = RouteLinks(ctx.graph, ctx.positions, ctx.anyState);
            const float scale = canvas.view().Scale();
            for(auto &link: canvas.links)
            {
                if(link)
                {
                    link->start = FromIm(canvas.Screen(link->start));
                    link->end   = FromIm(canvas.Screen(link->end));
                    link->offset *= scale;
                }
            }

            ImFont *font         = ImGui::GetFont();
            const float fontSize = std::max(ImGui::GetFontSize() * 0.85f * canvas.view().zoom,
                                            ImGui::GetFontSize() * 0.7f);
            const float pad      = 4.0f * canvas.unit;
            canvas.labels.assign(canvas.links.size(), {});
            std::vector<Rect> obstacles;
            for(const auto &node: canvas.nodes)
            {
                obstacles.push_back(
                    {FromIm(canvas.Screen(node.min)), FromIm(canvas.Screen(node.max))});
            }
            for(std::size_t i = 0; i < canvas.links.size(); ++i)
            {
                if(!canvas.links[i])
                {
                    continue;
                }
                const auto &transition = ctx.graph.transitions[i];
                auto &label            = canvas.labels[i];
                label.text =
                    Elide(font, fontSize, TransitionSummary(transition), 200.0f * canvas.unit);
                const ImVec2 text =
                    font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, label.text.c_str());
                const Vec2 box{text.x + pad * 2.0f +
                                   (LiveTruth(ctx, transition) ? fontSize * 0.8f : 0.0f),
                               text.y + pad};
                const Vec2 center =
                    PlaceLabel(*canvas.links[i], box, 3.0f * canvas.unit, obstacles);
                label.rect = {center - box * 0.5f, center + box * 0.5f};
                obstacles.push_back(label.rect);
                label.visible = canvas.view().zoom >= 0.5f;
            }
        }

        Hit HitTest(const Canvas &canvas, ImVec2 mouse)
        {
            const Vec2 world = canvas.World(mouse);
            const float band = 7.0f * canvas.unit / canvas.view().Scale();
            for(int i = static_cast<int>(canvas.nodes.size()) - 1; i >= 0; --i)
            {
                const auto &node = canvas.nodes[static_cast<std::size_t>(i)];
                const int index =
                    i >= static_cast<int>(canvas.ctx.graph.states.size()) ? canvas.AnyIndex() : i;
                if(OnNodeEdge(node, world, band))
                {
                    return {HitKind::Edge, index};
                }
                if(node.Contains(world))
                {
                    return {HitKind::Node, index};
                }
            }
            const Vec2 point = FromIm(mouse);
            for(std::size_t i = 0; i < canvas.labels.size(); ++i)
            {
                if(canvas.labels[i].visible && canvas.labels[i].rect.Contains(point))
                {
                    return {HitKind::Link, static_cast<int>(i)};
                }
            }
            const int link = HitLink(canvas.links, point, 7.0f * canvas.unit);
            return link >= 0 ? Hit{HitKind::Link, link} : Hit{};
        }

        void DrawGrid(const Canvas &canvas)
        {
            const ImVec2 max{canvas.min.x + canvas.size.x, canvas.min.y + canvas.size.y};
            canvas.draw->AddRectFilled(canvas.min, max, Carbon::U32(Carbon::Color().background));
            float step = kGridStep * 2.0f * canvas.view().Scale();
            while(step < 16.0f * canvas.unit)
            {
                step *= 2.0f;
            }
            const float dot   = std::max(1.0f, std::round(canvas.unit));
            const ImU32 color = Carbon::U32(Carbon::Color().borderStrong);
            const auto first  = [&](float pan) {
                const float rest = std::fmod(pan, step);
                return rest < 0.0f ? rest + step : rest;
            };
            for(float x = canvas.min.x + first(canvas.view().pan.x); x < max.x; x += step)
            {
                for(float y = canvas.min.y + first(canvas.view().pan.y); y < max.y; y += step)
                {
                    canvas.draw->AddRectFilled({x, y}, {x + dot, y + dot},
                                               (color & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, 110));
                }
            }
        }

        void DrawLinks(const Canvas &canvas, const Hit &hover)
        {
            auto &ctx          = canvas.ctx;
            const auto &tokens = Carbon::Color();
            const float zoom   = std::clamp(canvas.view().zoom, 0.6f, 1.2f);
            for(std::size_t i = 0; i < canvas.links.size(); ++i)
            {
                if(!canvas.links[i])
                {
                    continue;
                }
                const auto &link    = *canvas.links[i];
                const int index     = static_cast<int>(i);
                const bool selected = ctx.view.selection.Has(KeyOf(ctx.graph, index));
                const bool hovered  = hover.kind == HitKind::Link && hover.index == index;
                const bool running  = ctx.live.active && ctx.live.transition == index;
                const auto *issue   = WorstIssue(ctx, -1, index);

                ImVec4 color = tokens.textHelper;
                float width  = 1.5f;
                if(issue != nullptr)
                {
                    color = IssueColor(issue->severity);
                }
                if(hovered)
                {
                    color = issue != nullptr ? color : tokens.textPrimary;
                    width = 3.0f;
                }
                if(selected)
                {
                    color = tokens.interactive;
                    width = 3.0f;
                }
                if(running)
                {
                    color = tokens.supportSuccess;
                    width = 3.5f;
                }
                const ImU32 u32 = Carbon::U32(color);
                canvas.draw->AddLine(Im(link.start), Im(link.end), u32, width * canvas.unit * zoom);
                const auto arrow =
                    ArrowHead(link, (selected || hovered ? 13.0f : 11.0f) * canvas.unit * zoom);
                canvas.draw->AddTriangleFilled(Im(arrow.tip), Im(arrow.left), Im(arrow.right), u32);
                if(running)
                {
                    canvas.draw->AddCircleFilled(Im(link.At(ctx.live.blend)),
                                                 5.0f * canvas.unit * zoom,
                                                 Carbon::U32(tokens.textPrimary));
                }
            }
        }

        void DrawLabel(const Canvas &canvas, std::size_t i, bool hovered)
        {
            auto &ctx            = canvas.ctx;
            const auto &tokens   = Carbon::Color();
            const auto &label    = canvas.labels[i];
            const int index      = static_cast<int>(i);
            const bool selected  = ctx.view.selection.Has(KeyOf(ctx.graph, index));
            const float fontSize = std::max(ImGui::GetFontSize() * 0.85f * canvas.view().zoom,
                                            ImGui::GetFontSize() * 0.7f);
            const float pad      = 4.0f * canvas.unit;
            const auto *issue    = WorstIssue(ctx, -1, index);

            canvas.draw->AddRectFilled(Im(label.rect.min), Im(label.rect.max),
                                       Carbon::U32(hovered ? tokens.layer02 : tokens.layer01));
            const ImVec4 border = selected           ? tokens.interactive
                                  : issue != nullptr ? IssueColor(issue->severity)
                                  : hovered          ? tokens.textPrimary
                                                     : tokens.borderSubtle;
            canvas.draw->AddRect(Im(label.rect.min), Im(label.rect.max), Carbon::U32(border), 0.0f,
                                 0, canvas.unit);
            float x = label.rect.min.x + pad;
            if(const auto truth = LiveTruth(ctx, ctx.graph.transitions[i]))
            {
                const ImVec2 dot{x + fontSize * 0.25f, label.rect.Center().y};
                if(*truth)
                {
                    canvas.draw->AddCircleFilled(dot, fontSize * 0.25f,
                                                 Carbon::U32(tokens.supportSuccess));
                }
                else
                {
                    canvas.draw->AddCircle(dot, fontSize * 0.25f, Carbon::U32(tokens.textHelper));
                }
                x += fontSize * 0.8f;
            }
            canvas.draw->AddText(ImGui::GetFont(), fontSize, {x, label.rect.min.y + pad * 0.5f},
                                 Carbon::U32(tokens.textPrimary), label.text.c_str());
        }

        std::string Subtitle(const fg::AnimGraphStateDef &state)
        {
            if(state.kind == "Blend1D" || state.kind == "Blend2D")
            {
                auto axes =
                    state.blendParam.empty() ? std::string{"no parameter"} : state.blendParam;
                if(state.kind == "Blend2D" && !state.blendParamY.empty())
                {
                    axes += " × " + state.blendParamY;
                }
                return std::format("{} · {} · {}", KindLabel(state.kind), axes,
                                   state.blendSamples.size());
            }
            return std::format("Clip · {}", state.clip.empty() ? "(first clip)" : state.clip);
        }

        void DrawNode(const Canvas &canvas, int node, bool hovered, bool linkTarget)
        {
            auto &ctx          = canvas.ctx;
            const auto &tokens = Carbon::Color();
            const bool any     = node == canvas.AnyIndex();
            const auto &rect   = canvas.nodes[static_cast<std::size_t>(node)];
            const auto *state  = any ? nullptr : &ctx.graph.states[static_cast<std::size_t>(node)];
            const std::string_view name =
                any ? fg::kAnimGraphAnyState : std::string_view{state->name};

            const ImVec2 min  = canvas.Screen(rect.min);
            const ImVec2 max  = canvas.Screen(rect.max);
            const float scale = canvas.view().Scale();
            const float zoom  = canvas.view().zoom;
            const bool live   = ctx.live.active && ctx.live.state == name;
            const bool previous =
                ctx.live.active && ctx.live.transitioning && ctx.live.previous == name && !live;
            const bool selected = ctx.view.selection.Has(name);
            auto *draw          = canvas.draw;

            draw->AddRectFilled(min, max,
                                Carbon::U32(hovered ? tokens.layerHover : tokens.layer01));
            const float stripe = std::max(3.0f * canvas.unit, 4.0f * scale);
            draw->AddRectFilled(min, {max.x, min.y + stripe},
                                KindColor(any ? "Any" : std::string_view{state->kind}));

            ImFont *font        = ImGui::GetFont();
            const bool detailed = zoom >= 0.5f;
            const float pad     = 12.0f * scale;
            const float titleSize =
                std::max(ImGui::GetFontSize() * zoom, ImGui::GetFontSize() * 0.6f);
            const float smallSize = ImGui::GetFontSize() * 0.85f * zoom;
            const bool isEntry    = !any && ctx.graph.entry == name;
            float right           = max.x - pad;

            if(isEntry && detailed)
            {
                const char *tag   = "Entry";
                const ImVec2 text = font->CalcTextSizeA(smallSize, FLT_MAX, 0.0f, tag);
                const ImVec2 boxMin{right - text.x - 8.0f * scale, min.y + 11.0f * scale};
                draw->AddRectFilled(boxMin, {right, boxMin.y + text.y + 2.0f * scale},
                                    Carbon::U32(tokens.buttonPrimary));
                draw->AddText(font, smallSize, {boxMin.x + 4.0f * scale, boxMin.y + scale},
                              Carbon::U32(tokens.textOnColor), tag);
                right = boxMin.x - 4.0f * scale;
            }
            else if(isEntry)
            {
                draw->AddRectFilled({max.x - stripe * 2.0f, min.y + stripe},
                                    {max.x, min.y + stripe * 3.0f},
                                    Carbon::U32(tokens.buttonPrimary));
            }

            const std::string_view title = any ? std::string_view{"Any State"} : name;
            const auto elided            = Elide(font, titleSize, title, right - min.x - pad);
            const float titleY =
                detailed ? min.y + 11.0f * scale : (min.y + max.y - titleSize) * 0.5f + scale;
            draw->AddText(font, titleSize, {min.x + pad, titleY}, Carbon::U32(tokens.textPrimary),
                          elided.c_str());

            const auto *issue   = any ? nullptr : WorstIssue(ctx, node, -1);
            float subtitleRight = max.x - pad;
            if(issue != nullptr)
            {
                const float size =
                    std::max(ImGui::GetFontSize() * 0.9f * zoom, ImGui::GetFontSize() * 0.6f);
                const ImVec2 at{max.x - pad - size * 0.6f, max.y - size - 8.0f * scale};
                draw->AddText(font, size, at, Carbon::U32(IssueColor(issue->severity)),
                              IssueIcon(issue->severity));
                subtitleRight = at.x - 4.0f * scale;
            }
            if(detailed)
            {
                const auto text = any ? std::string{"From every other state"} : Subtitle(*state);
                const auto line = Elide(font, smallSize, text, subtitleRight - min.x - pad);
                draw->AddText(font, smallSize, {min.x + pad, min.y + 36.0f * scale},
                              Carbon::U32(tokens.textSecondary), line.c_str());
            }

            if(live)
            {
                const bool loops     = state != nullptr && (state->kind != "Clip" || state->loop);
                const float progress = loops ? ctx.live.normalized - std::floor(ctx.live.normalized)
                                             : std::clamp(ctx.live.normalized, 0.0f, 1.0f);
                const float height   = std::max(3.0f * canvas.unit, 5.0f * scale);
                draw->AddRectFilled({min.x, max.y - height}, max, Carbon::U32(tokens.layer03));
                draw->AddRectFilled({min.x, max.y - height},
                                    {min.x + (max.x - min.x) * progress, max.y},
                                    Carbon::U32(tokens.supportSuccess));
            }

            ImVec4 border = tokens.borderStrong;
            float width   = 1.0f;
            if(previous)
            {
                border   = tokens.supportSuccess;
                border.w = 0.45f;
                width    = 2.0f;
            }
            if(live)
            {
                border = tokens.supportSuccess;
                width  = 2.0f;
            }
            draw->AddRect(min, max, Carbon::U32(border), 0.0f, 0, width * canvas.unit);
            if(selected || linkTarget)
            {
                // Outside the node, so it stays visible around a live state.
                const float out = 3.0f * canvas.unit;
                draw->AddRect({min.x - out, min.y - out}, {max.x + out, max.y + out},
                              Carbon::U32(tokens.interactive), 0.0f, 0, 2.0f * canvas.unit);
            }
            if(hovered && !ctx.readOnly && ctx.session.canvas.mode == CanvasMode::Idle)
            {
                const float pin = 5.0f * canvas.unit;
                const ImVec2 at{max.x, (min.y + max.y) * 0.5f};
                draw->AddRectFilled({at.x - pin, at.y - pin}, {at.x + pin, at.y + pin},
                                    Carbon::U32(tokens.interactive));
                draw->AddRect({at.x - pin, at.y - pin}, {at.x + pin, at.y + pin},
                              Carbon::U32(tokens.textPrimary), 0.0f, 0, canvas.unit);
            }
        }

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

        void DrawHint(const Canvas &canvas, const char *text)
        {
            const auto &tokens = Carbon::Color();
            const float pad    = 8.0f * canvas.unit;
            const float wrap   = std::max(canvas.size.x - pad * 4.0f, 80.0f * canvas.unit);
            const ImVec2 size  = ImGui::CalcTextSize(text, nullptr, false, wrap);
            const ImVec2 min{canvas.min.x + pad,
                             canvas.min.y + canvas.size.y - size.y - pad * 3.0f};
            const ImVec2 max{min.x + size.x + pad * 2.0f, min.y + size.y + pad * 2.0f};
            canvas.draw->AddRectFilled(min, max, Carbon::U32(tokens.layer02));
            canvas.draw->AddRectFilled(min, {min.x + 3.0f * canvas.unit, max.y},
                                       Carbon::U32(tokens.supportInfo));
            canvas.draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), {min.x + pad, min.y + pad},
                                 Carbon::U32(tokens.textPrimary), text, nullptr, wrap);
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
        const bool focused = ImGui::IsWindowFocused();
        Keyboard(canvas, focused);
        Update(canvas, hover, inside);

        const bool linking = session.canvas.mode == CanvasMode::DragLink ||
                             session.canvas.mode == CanvasMode::PlaceLink;
        if(hover.kind == HitKind::Edge && !ctx.readOnly && session.canvas.mode == CanvasMode::Idle)
        {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }

        // Positions may have moved above.
        ctx.anyState = session.canvas.mode == CanvasMode::DragNodes
                           ? session.canvas.anyState
                           : AnyStatePosition(ctx.positions);
        Build(canvas);

        canvas.draw->PushClipRect(
            canvas.min, {canvas.min.x + canvas.size.x, canvas.min.y + canvas.size.y}, true);
        DrawGrid(canvas);
        DrawLinks(canvas, hover);
        const auto isRaised = [&](std::size_t i) {
            return (hover.kind == HitKind::Link && hover.index == static_cast<int>(i)) ||
                   ctx.view.selection.Has(KeyOf(ctx.graph, static_cast<int>(i)));
        };
        for(std::size_t i = 0; i < canvas.labels.size(); ++i)
        {
            if(canvas.links[i] && canvas.labels[i].visible && !isRaised(i))
            {
                DrawLabel(canvas, i, false);
            }
        }
        for(int i = 0; i < static_cast<int>(canvas.nodes.size()); ++i)
        {
            const int node = i >= static_cast<int>(ctx.graph.states.size()) ? canvas.AnyIndex() : i;
            const bool over =
                (hover.kind == HitKind::Node || hover.kind == HitKind::Edge) && hover.index == node;
            const bool target =
                over && (dragging || (linking && canvas.NameOf(node) != session.canvas.node &&
                                      node != canvas.AnyIndex()));
            DrawNode(canvas, node, over, target);
        }
        // A selected or hovered label reads above the nodes, even when zoomed far out.
        for(std::size_t i = 0; i < canvas.labels.size(); ++i)
        {
            if(canvas.links[i] && isRaised(i))
            {
                DrawLabel(canvas, i,
                          hover.kind == HitKind::Link && hover.index == static_cast<int>(i));
            }
        }

        if(linking)
        {
            const int from = session.canvas.node == fg::kAnimGraphAnyState
                                 ? static_cast<int>(canvas.nodes.size()) - 1
                                 : fg::FindAnimGraphStateIndex(ctx.graph, session.canvas.node);
            if(from >= 0 && from < static_cast<int>(canvas.nodes.size()))
            {
                const auto &node = canvas.nodes[static_cast<std::size_t>(from)];
                const Rect source{FromIm(canvas.Screen(node.min)), FromIm(canvas.Screen(node.max))};
                const Vec2 mouse = FromIm(io.MousePos);
                const Link link  = RouteLink(source, {mouse, mouse}, {}, 0.0f);
                const auto color = Carbon::U32(Carbon::Color().interactive);
                canvas.draw->AddLine(Im(link.start), io.MousePos, color, 2.0f * canvas.unit);
                const auto arrow = ArrowHead(link, 12.0f * canvas.unit);
                canvas.draw->AddTriangleFilled(Im(arrow.tip), Im(arrow.left), Im(arrow.right),
                                               color);
            }
        }
        if(session.canvas.mode == CanvasMode::BoxSelect && ImGui::IsMouseDragging(0, 4.0f))
        {
            auto fill = Carbon::Color().interactive;
            fill.w    = 0.12f;
            canvas.draw->AddRectFilled(session.canvas.pressScreen, io.MousePos, Carbon::U32(fill));
            canvas.draw->AddRect(session.canvas.pressScreen, io.MousePos,
                                 Carbon::U32(Carbon::Color().interactive), 0.0f, 0, canvas.unit);
        }

        // Zoomed out, names get cut and details are hidden.
        if((hover.kind == HitKind::Node || hover.kind == HitKind::Edge) &&
           session.canvas.mode == CanvasMode::Idle && canvas.view().zoom < 0.75f &&
           hover.index < static_cast<int>(ctx.graph.states.size()))
        {
            const auto &state = ctx.graph.states[static_cast<std::size_t>(hover.index)];
            ImGui::SetTooltip("%s\n%s", state.name.c_str(), Subtitle(state).c_str());
        }
        if(ImGui::GetTime() < session.hintUntil)
        {
            DrawHint(canvas, session.hint.c_str());
        }
        else if(session.canvas.mode == CanvasMode::PlaceLink)
        {
            DrawHint(canvas, "Click the target state, or empty space to create one. Esc cancels.");
        }
        canvas.draw->PopClipRect();

        if(ctx.graph.states.empty())
        {
            DrawEmpty(canvas);
        }
    }
} // namespace animgraph::ui
