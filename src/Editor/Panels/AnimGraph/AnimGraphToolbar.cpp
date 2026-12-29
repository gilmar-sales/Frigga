#include "AnimGraphToolbar.hpp"

#include "AnimGraphWidgets.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/Ui/AnimationWidgets.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>

#include <algorithm>
#include <cmath>
#include <format>

namespace animgraph::ui
{
    namespace
    {
        /// Places the next toolbar item on the same row when it fits.
        void Flow(float width)
        {
            ImGui::SameLine();
            if(ImGui::GetContentRegionAvail().x < width)
            {
                ImGui::NewLine();
            }
        }

        float TextButtonWidth(const char *label)
        {
            return ImGui::CalcTextSize(label, nullptr, true).x +
                   ImGui::GetStyle().FramePadding.x * 2.0f;
        }

        void FindNext(Context &ctx)
        {
            const auto &states = ctx.graph.states;
            const int count    = static_cast<int>(states.size());
            int start          = -1;
            if(!ctx.view.selection.states.empty())
            {
                start = fg::FindAnimGraphStateIndex(ctx.graph, ctx.view.selection.states.back());
            }
            for(int i = 1; i <= count; ++i)
            {
                const auto &name =
                    states[static_cast<std::size_t>((start + i + count) % count)].name;
                if(AnimationUi::MatchesSearch(name, ctx.session.search))
                {
                    ctx.view.selection.Set(name);
                    ctx.session.center = name;
                    return;
                }
            }
            ctx.Hint(std::format("No state matches \"{}\".", ctx.session.search));
        }

        void DrawAddMenu(Context &ctx)
        {
            auto &menu      = ctx.session.menu;
            const auto from = ctx.session.linkFrom;
            if(!from.empty())
            {
                Carbon::Label("Transition to a new state");
            }
            if(ImGui::MenuItem("Clip state"))
            {
                AddStateAt(ctx, "Clip", menu.world, from);
            }
            if(ImGui::MenuItem("1D blend state"))
            {
                AddStateAt(ctx, "Blend1D", menu.world, from);
            }
            if(ImGui::MenuItem("2D blend state"))
            {
                AddStateAt(ctx, "Blend2D", menu.world, from);
            }
            const bool clips = ctx.model != nullptr && !ctx.model->clips.empty();
            if(ImGui::BeginMenu("Clip state from", clips))
            {
                for(const auto &clip: ctx.model->clips)
                {
                    if(ImGui::MenuItem(clip.name.c_str()))
                    {
                        AddClipStateAt(ctx, clip.name, menu.world, from);
                    }
                }
                ImGui::EndMenu();
            }
            if(!from.empty())
            {
                return;
            }
            ImGui::Separator();
            if(ImGui::MenuItem("Any State node", nullptr, false, !ctx.showAnyState))
            {
                ctx.view.showAnyState = true;
                ctx.view.selection.Set(fg::kAnimGraphAnyState);
                ctx.session.frame = FrameRequest::All;
            }
            ImGui::Separator();
            if(ImGui::MenuItem("Create from clips…", nullptr, false, clips))
            {
                RequestCreateFromClips(ctx);
            }
            if(ImGui::MenuItem("Add missing clips", nullptr, false, clips))
            {
                AddClipsNotUsed(ctx);
            }
        }

        void DrawStateMenu(Context &ctx, const std::string &name)
        {
            const bool any   = name == fg::kAnimGraphAnyState;
            const bool edit  = !ctx.readOnly;
            const bool multi = ctx.view.selection.Count() > 1;
            if(multi)
            {
                ImGui::TextDisabled("%zu selected", ctx.view.selection.Count());
            }
            else
            {
                ImGui::TextDisabled("%s", any ? "Any State" : name.c_str());
                if(ImGui::MenuItem("Make transition", nullptr, false, edit))
                {
                    StartTransition(ctx, name);
                }
                if(!any)
                {
                    if(ImGui::MenuItem("Set as entry", nullptr, ctx.graph.entry == name, edit))
                    {
                        SetEntryState(ctx, name);
                    }
                    if(ImGui::MenuItem("Play this state", nullptr, false,
                                       ctx.animator.useAnimGraph))
                    {
                        PlayState(ctx, name);
                    }
                }
                ImGui::Separator();
            }
            if(!any && ImGui::MenuItem("Duplicate", "Ctrl+D", false, edit))
            {
                DuplicateSelection(ctx);
            }
            if(ImGui::MenuItem("Delete", "Del", false, edit))
            {
                DeleteSelection(ctx);
            }
        }

        void DrawContextMenu(Context &ctx)
        {
            const auto &target = ctx.session.menu;
            if(target.transition)
            {
                const auto &key = *target.transition;
                const auto from =
                    key.from == fg::kAnimGraphAnyState ? std::string{"Any State"} : key.from;
                ImGui::TextDisabled("%s → %s", from.c_str(), key.to.c_str());
                if(ImGui::MenuItem("Delete", "Del", false, !ctx.readOnly))
                {
                    DeleteSelection(ctx);
                }
                return;
            }
            if(!target.state.empty())
            {
                DrawStateMenu(ctx, target.state);
                return;
            }
            if(!ctx.readOnly && ImGui::BeginMenu("Add state"))
            {
                DrawAddMenu(ctx);
                ImGui::EndMenu();
            }
            if(ImGui::MenuItem("Select all", "Ctrl+A"))
            {
                ctx.view.selection.Clear();
                for(const auto &state: ctx.graph.states)
                {
                    ctx.view.selection.states.push_back(state.name);
                }
            }
            if(ImGui::MenuItem("Frame all", "A"))
            {
                ctx.session.frame = FrameRequest::All;
            }
            if(ImGui::MenuItem("Auto layout", nullptr, false, !ctx.readOnly))
            {
                AutoArrange(ctx);
            }
        }

        void DrawProblems(Context &ctx)
        {
            Carbon::Heading("Problems", 14.0f);
            if(ctx.issues.empty())
            {
                AnimationUi::Hint("The graph has no problems.");
                return;
            }
            ImGui::Separator();
            for(std::size_t i = 0; i < ctx.issues.size(); ++i)
            {
                const auto &issue = ctx.issues[i];
                ImGui::PushID(static_cast<int>(i));
                const ImVec2 start = ImGui::GetCursorPos();
                const float indent = ImGui::GetFontSize() + Carbon::Px(8.0f);
                const float width  = ImGui::GetContentRegionAvail().x;
                const float height =
                    ImGui::CalcTextSize(issue.message.c_str(), nullptr, false, width - indent).y;
                if(ImGui::Selectable("##issue", false, 0, ImVec2{0.0f, height}))
                {
                    RevealIssue(ctx, issue);
                }
                const ImVec2 next = ImGui::GetCursorPos();
                ImGui::SetCursorPos(start);
                ImGui::TextColored(IssueColor(issue.severity), "%s", IssueIcon(issue.severity));
                ImGui::SetCursorPos(ImVec2{start.x + indent, start.y});
                ImGui::PushTextWrapPos(start.x + width);
                ImGui::TextUnformatted(issue.message.c_str());
                ImGui::PopTextWrapPos();
                ImGui::SetCursorPos(next);
                ImGui::PopID();
            }
            ImGui::Dummy({0.0f, 0.0f});
        }

        void DrawCreateDialog(Context &ctx)
        {
            const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
            ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2{0.5f, 0.5f});
            ImGui::SetNextWindowSize(ImVec2{Carbon::Px(440.0f), 0.0f});
            if(!ImGui::BeginPopupModal("Create states from clips###createFromClips", nullptr,
                                       ImGuiWindowFlags_NoSavedSettings))
            {
                return;
            }
            const auto text = std::format(
                "Replacing removes the {} states and {} transitions of this graph. Parameters "
                "stay. Adding keeps the graph and creates states only for clips it does not use.",
                ctx.graph.states.size(), ctx.graph.transitions.size());
            ImGui::TextWrapped("%s", text.c_str());
            ImGui::Dummy(ImVec2{0.0f, Carbon::Px(8.0f)});
            if(Carbon::Button("Cancel", Carbon::ButtonKind::Ghost) ||
               ImGui::IsKeyPressed(ImGuiKey_Escape))
            {
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if(Carbon::Button("Replace graph", Carbon::ButtonKind::Danger))
            {
                CreateFromClips(ctx);
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if(Carbon::Button("Add missing clips", Carbon::ButtonKind::Primary))
            {
                AddClipsNotUsed(ctx);
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        void DrawDeleteParamDialog(Context &ctx)
        {
            const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
            ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2{0.5f, 0.5f});
            ImGui::SetNextWindowSize(ImVec2{Carbon::Px(400.0f), 0.0f});
            if(!ImGui::BeginPopupModal("Delete parameter###deleteParam", nullptr,
                                       ImGuiWindowFlags_NoSavedSettings))
            {
                return;
            }
            const auto &name = ctx.session.deleteParam;
            const auto text  = std::format(
                "\"{}\" is used {} time(s). Deleting it also removes the conditions and blend "
                "axes that read it.",
                name, ParamUseCount(ctx.graph, name));
            ImGui::TextWrapped("%s", text.c_str());
            ImGui::Dummy(ImVec2{0.0f, Carbon::Px(8.0f)});
            if(Carbon::Button("Cancel", Carbon::ButtonKind::Ghost) ||
               ImGui::IsKeyPressed(ImGuiKey_Escape))
            {
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if(Carbon::Button("Delete parameter", Carbon::ButtonKind::Danger))
            {
                ctx.EditValues([&ctx, name] {
                    for(int i = 0; i < static_cast<int>(ctx.graph.params.size()); ++i)
                    {
                        if(ctx.graph.params[static_cast<std::size_t>(i)].name == name)
                        {
                            DeleteParam(ctx.graph, i);
                            break;
                        }
                    }
                });
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    } // namespace

    void DrawToolbar(Context &ctx)
    {
        auto &session    = ctx.session;
        const float icon = ImGui::GetFrameHeight();

        const bool on = ctx.animator.useAnimGraph;
        ImGui::BeginDisabled(ctx.readOnly);
        ImGui::PushStyleColor(ImGuiCol_Text,
                              on ? Carbon::Color().supportSuccess : Carbon::Color().textSecondary);
        if(ImGui::Button(on ? ICON_FG_CHECK_CIRCLE " Graph on###graph"
                            : ICON_FG_POWER " Graph off###graph"))
        {
            ctx.animator.useAnimGraph = !on;
        }
        ImGui::PopStyleColor();
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("Use Anim Graph: the graph picks what the Animator plays");

        const char *add = ICON_FG_CHEVRON_DOWN " Add state";
        Flow(TextButtonWidth(add));
        ImGui::BeginDisabled(ctx.readOnly);
        if(ImGui::Button(add))
        {
            session.openAddMenu = true;
            session.linkFrom.clear();
            session.menu = {.world = session.canvasCenter};
        }
        ImGui::EndDisabled();

        Flow(icon);
        if(AnimationUi::IconButton(ICON_FG_FIT, "frame", "Frame all (A). F frames the selection",
                                   !ctx.graph.states.empty()))
        {
            session.frame = FrameRequest::All;
        }
        Flow(icon);
        if(AnimationUi::IconButton(ICON_FG_SHAPES, "layout", "Auto layout from the entry state",
                                   !ctx.readOnly && !ctx.graph.states.empty()))
        {
            AutoArrange(ctx);
        }
        Flow(icon);
        if(AnimationUi::IconButton(ICON_FG_GRID, "snap",
                                   session.snap ? "Snap to grid: on" : "Snap to grid: off", true,
                                   session.snap))
        {
            session.snap = !session.snap;
        }

        const auto errors   = std::ranges::count(ctx.issues, fg::AnimGraphIssueSeverity::Error,
                                                 &fg::AnimGraphIssue::severity);
        const auto warnings = static_cast<std::ptrdiff_t>(ctx.issues.size()) - errors;
        const auto severity =
            errors > 0 ? fg::AnimGraphIssueSeverity::Error : fg::AnimGraphIssueSeverity::Warning;
        const auto problems = ctx.issues.empty()
                                  ? std::string{ICON_FG_CHECK_CIRCLE " 0"}
                                  : std::format("{} {}", IssueIcon(severity), ctx.issues.size());
        const auto zoom     = std::format("{}%###zoom", std::lround(ctx.view.view.zoom * 100.0f));

        const float zoomWidth     = TextButtonWidth("200%");
        const float problemsWidth = TextButtonWidth(problems.c_str());
        const float spacing       = ImGui::GetStyle().ItemSpacing.x;
        const float tail          = zoomWidth + problemsWidth + spacing * 2.0f;

        Flow(Carbon::Px(96.0f) + tail);
        ImGui::SetNextItemWidth(std::clamp(ImGui::GetContentRegionAvail().x - tail,
                                           Carbon::Px(96.0f), Carbon::Px(220.0f)));
        if(ImGui::InputTextWithHint("##findState", ICON_FG_SEARCH " Find state", session.search,
                                    sizeof(session.search), ImGuiInputTextFlags_EnterReturnsTrue))
        {
            FindNext(ctx);
            ImGui::SetKeyboardFocusHere(-1);
        }
        ImGui::SetItemTooltip("Enter selects and centres the next match");

        Flow(zoomWidth);
        if(ImGui::Button(zoom.c_str(), ImVec2{zoomWidth, 0.0f}))
        {
            auto &view        = ctx.view.view;
            const Vec2 center = view.ToScreen(session.canvasCenter);
            view.ZoomAt(center, 1.0f);
        }
        ImGui::SetItemTooltip("Zoom (mouse wheel). Click to reset to 100%%");

        Flow(problemsWidth);
        ImGui::PushStyleColor(ImGuiCol_Text, ctx.issues.empty() ? Carbon::Color().supportSuccess
                                                                : IssueColor(severity));
        if(ImGui::Button(std::format("{}###problems", problems).c_str()))
        {
            session.openProblems = true;
        }
        ImGui::PopStyleColor();
        ImGui::SetItemTooltip("Problems: %td error(s), %td warning(s)", errors, warnings);
    }

    void DrawPopups(Context &ctx)
    {
        auto &session = ctx.session;
        if(std::exchange(session.openAddMenu, false))
        {
            ImGui::OpenPopup("##addState");
        }
        if(std::exchange(session.openContextMenu, false))
        {
            ImGui::OpenPopup("##graphContext");
        }
        if(std::exchange(session.openProblems, false))
        {
            ImGui::OpenPopup("##problemList");
        }
        if(std::exchange(session.openCreate, false))
        {
            ImGui::OpenPopup("###createFromClips");
        }
        // The parameter list asks by name.
        if(!session.deleteParam.empty() && !ImGui::IsPopupOpen("###deleteParam"))
        {
            if(FindParam(ctx.graph, session.deleteParam) == nullptr)
            {
                session.deleteParam.clear();
            }
            else
            {
                ImGui::OpenPopup("###deleteParam");
            }
        }

        if(ImGui::BeginPopup("##addState"))
        {
            DrawAddMenu(ctx);
            ImGui::EndPopup();
        }
        if(ImGui::BeginPopup("##graphContext"))
        {
            DrawContextMenu(ctx);
            ImGui::EndPopup();
        }
        const float width = std::min(Carbon::Px(380.0f), ImGui::GetWindowWidth());
        ImGui::SetNextWindowSizeConstraints(ImVec2{width, 0.0f}, ImVec2{width, Carbon::Px(360.0f)});
        if(ImGui::BeginPopup("##problemList"))
        {
            DrawProblems(ctx);
            ImGui::EndPopup();
        }
        DrawCreateDialog(ctx);
        DrawDeleteParamDialog(ctx);
        if(!ImGui::IsPopupOpen("###deleteParam"))
        {
            session.deleteParam.clear();
        }
    }
} // namespace animgraph::ui
