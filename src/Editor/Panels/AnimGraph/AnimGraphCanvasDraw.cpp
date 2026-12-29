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

namespace animgraph::ui::canvas
{
    namespace
    {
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
    } // namespace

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
            obstacles.push_back({FromIm(canvas.Screen(node.min)), FromIm(canvas.Screen(node.max))});
        }
        for(std::size_t i = 0; i < canvas.links.size(); ++i)
        {
            if(!canvas.links[i])
            {
                continue;
            }
            const auto &transition = ctx.graph.transitions[i];
            auto &label            = canvas.labels[i];
            label.text = Elide(font, fontSize, TransitionSummary(transition), 200.0f * canvas.unit);
            const ImVec2 text = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, label.text.c_str());
            const Vec2 box{text.x + pad * 2.0f +
                               (LiveTruth(ctx, transition) ? fontSize * 0.8f : 0.0f),
                           text.y + pad};
            const Vec2 center = PlaceLabel(*canvas.links[i], box, 3.0f * canvas.unit, obstacles);
            label.rect        = {center - box * 0.5f, center + box * 0.5f};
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

    void DrawGraph(const Canvas &canvas, const Hit &hover, bool dragging)
    {
        auto &ctx          = canvas.ctx;
        auto &session      = ctx.session;
        auto &io           = ImGui::GetIO();
        const bool linking = session.canvas.mode == CanvasMode::DragLink ||
                             session.canvas.mode == CanvasMode::PlaceLink;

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
    }
} // namespace animgraph::ui::canvas
