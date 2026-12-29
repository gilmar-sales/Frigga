#include "AnimGraphInspector.hpp"

#include "AnimGraphBlendEditor.hpp"
#include "AnimGraphWidgets.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/Theme/UiScale.hpp"
#include "Editor/Ui/AnimationWidgets.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>

#include <algorithm>
#include <cmath>
#include <format>

namespace animgraph::ui
{
    namespace
    {
        std::string DisplayName(std::string_view state)
        {
            return state == fg::kAnimGraphAnyState ? std::string{"Any State"} : std::string{state};
        }

        void Title(Context &ctx, const std::string &text)
        {
            const float chevron = ImGui::GetFrameHeight();
            const float width =
                ImGui::GetContentRegionAvail().x - chevron - ImGui::GetStyle().ItemSpacing.x;
            ImFont *font = Carbon::HeadingFont();
            ImGui::PushFont(font, ImGui::GetStyle().FontSizeBase);
            const auto elided = Elide(font, ImGui::GetFontSize(), text, width);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(elided.c_str());
            ImGui::PopFont();
            if(elided != text)
            {
                ImGui::SetItemTooltip("%s", text.c_str());
            }
            ImGui::SameLine();
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                                 std::max(0.0f, ImGui::GetContentRegionAvail().x - chevron));
            if(AnimationUi::IconButton(ICON_FG_CHEVRON_RIGHT, "collapse", "Hide inspector"))
            {
                ctx.session.inspectorOpen = false;
            }
        }

        void Issues(const Context &ctx, int state, int transition)
        {
            for(const auto &issue: ctx.issues)
            {
                if((state >= 0 && issue.state == state) ||
                   (transition >= 0 && issue.transition == transition))
                {
                    AnimationUi::Notice(issue.message.c_str(), IssueColor(issue.severity));
                }
            }
        }

        // --- Transitions of a state -------------------------------------------------------------

        void DrawOutgoing(Context &ctx, const std::string &state)
        {
            AnimationUi::SectionHeading("Transitions out");
            const auto list = OutgoingTransitions(ctx.graph, state);
            if(list.empty())
            {
                AnimationUi::Hint(ctx.readOnly ? "None."
                                               : "None. Drag from the edge of the node to another "
                                                 "state, or use Make transition.");
            }
            else
            {
                AnimationUi::Hint("Checked from the top: the first one that holds wins.");
            }
            const float arrow   = ImGui::GetFrameHeight();
            const float spacing = ImGui::GetStyle().ItemSpacing.x;
            for(int position = 0; position < static_cast<int>(list.size()); ++position)
            {
                const int index        = list[static_cast<std::size_t>(position)];
                const auto &transition = ctx.graph.transitions[static_cast<std::size_t>(index)];
                ImGui::PushID(index);
                const float width  = ImGui::GetContentRegionAvail().x - arrow * 2 - spacing * 2;
                const ImVec2 start = ImGui::GetCursorScreenPos();
                const float line   = ImGui::GetTextLineHeight();
                if(ImGui::Selectable("##row", ctx.live.active && ctx.live.transition == index, 0,
                                     {width, line * 2.0f}))
                {
                    ctx.view.selection.Set(KeyOf(ctx.graph, index));
                }
                ImGui::SetItemTooltip("Edit this transition");
                auto *draw = ImGui::GetWindowDrawList();
                const bool fromAny =
                    transition.from == fg::kAnimGraphAnyState && state != fg::kAnimGraphAnyState;
                const auto target =
                    std::format("{}. {}→ {}", position + 1, fromAny ? "Any " : "", transition.to);
                auto summary = TransitionSummary(transition);
                draw->AddText(start, Carbon::U32(Carbon::Color().textPrimary),
                              Elide(ImGui::GetFont(), ImGui::GetFontSize(), target, width).c_str());
                draw->AddText({start.x + Carbon::Px(16.0f), start.y + line},
                              Carbon::U32(Carbon::Color().textSecondary),
                              Elide(ImGui::GetFont(), ImGui::GetFontSize(), summary,
                                    width - Carbon::Px(16.0f))
                                  .c_str());

                const auto move = [&](const char *id, ImGuiDir direction, int step,
                                      const char *tooltip, bool enabled) {
                    ImGui::SameLine();
                    ImGui::BeginDisabled(!enabled || ctx.readOnly);
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0, 0, 0, 0});
                    if(ImGui::ArrowButton(id, direction))
                    {
                        ctx.Edit([&ctx, state, position, step] {
                            (void)MoveTransition(ctx.graph, state, position, step);
                        });
                    }
                    ImGui::PopStyleColor();
                    ImGui::EndDisabled();
                    ImGui::SetItemTooltip("%s", tooltip);
                };
                move("up", ImGuiDir_Up, -1, "Raise priority", position > 0);
                move("down", ImGuiDir_Down, 1, "Lower priority",
                     position + 1 < static_cast<int>(list.size()));
                ImGui::PopID();
            }
        }

        // --- State ------------------------------------------------------------------------------

        void DrawClipState(Context &ctx, int index)
        {
            auto &state = ctx.graph.states[static_cast<std::size_t>(index)];
            ImGui::BeginDisabled(ctx.readOnly);
            Carbon::Label("Clip");
            if(ctx.model != nullptr && !ctx.model->clips.empty())
            {
                ImGui::BeginGroup();
                std::string picked;
                if(AnimationUi::ClipPicker("clip", *ctx.model, state.clip, picked))
                {
                    state.clip = picked;
                }
                ImGui::EndGroup();
                if(const auto drop = AnimationUi::AcceptClipDrop();
                   drop && !ctx.readOnly && ctx.animator.modelSource == drop->modelPath)
                {
                    state.clip = drop->clipName;
                }
            }
            else
            {
                AnimationUi::Hint("No clips: the model is missing or has none.");
            }
            Carbon::Checkbox("Loop", &state.loop);
            Carbon::Label("Speed");
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::DragFloat("##speed", &state.playbackSpeed, 0.01f, 0.0f, 8.0f, "%.2fx",
                             ImGuiSliderFlags_AlwaysClamp);
            ImGui::EndDisabled();
        }

        void DrawState(Context &ctx, int index)
        {
            const auto name = ctx.graph.states[static_cast<std::size_t>(index)].name;
            Title(ctx, name);
            Issues(ctx, index, -1);

            ImGui::BeginDisabled(ctx.readOnly);
            Carbon::Label("Name");
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::PushID(name.c_str());
            NameField(ctx, "##stateName", name, false);
            ImGui::PopID();
            ImGui::EndDisabled();
            const auto &edit = ctx.session.name;
            if(edit.active && !edit.param && edit.target == name &&
               CheckStateName(ctx.graph, name, edit.text) != NameError::None)
            {
                ImGui::TextColored(Carbon::Color().supportError, "%s",
                                   Message(CheckStateName(ctx.graph, name, edit.text)));
            }
            else if(!ctx.session.nameError.empty() && ctx.session.nameErrorTarget == name)
            {
                ImGui::PushStyleColor(ImGuiCol_Text, Carbon::Color().supportError);
                ImGui::TextWrapped("%s", ctx.session.nameError.c_str());
                ImGui::PopStyleColor();
            }

            auto &state = ctx.graph.states[static_cast<std::size_t>(index)];
            static constexpr const char *kKinds[]  = {"Clip", "1D blend", "2D blend"};
            static constexpr const char *kValues[] = {"Clip", "Blend1D", "Blend2D"};
            int kind = state.kind == "Blend1D" ? 1 : state.kind == "Blend2D" ? 2 : 0;
            ImGui::BeginDisabled(ctx.readOnly);
            Carbon::Label("Kind");
            if(Segmented("kind", kKinds, kind, ImGui::GetContentRegionAvail().x))
            {
                ctx.Edit([&ctx, index, value = std::string{kValues[kind]}] {
                    ConvertState(ctx.graph, index, value);
                });
            }
            if(ctx.graph.entry == name)
            {
                AnimationUi::Hint("Entry state: the graph starts here.");
            }
            else if(Carbon::Button("Set as entry", Carbon::ButtonKind::Ghost, -1.0f,
                                   Carbon::kSizeSm))
            {
                SetEntryState(ctx, name);
            }
            ImGui::EndDisabled();

            if(state.kind == "Clip")
            {
                DrawClipState(ctx, index);
            }
            else
            {
                DrawBlendEditor(ctx, index);
            }
            DrawOutgoing(ctx, name);
        }

        // --- Transition -------------------------------------------------------------------------

        void DrawCondition(Context &ctx, int transition, int index)
        {
            auto &condition = ctx.graph.transitions[static_cast<std::size_t>(transition)]
                                  .conditions[static_cast<std::size_t>(index)];
            ImGui::PushID(index);
            const float spacing = ImGui::GetStyle().ItemSpacing.x;
            const float trash   = ImGui::GetFrameHeight();
            const float width   = ImGui::GetContentRegionAvail().x;

            std::string picked;
            if(ParamCombo("##param", ctx.graph, {}, condition.param, picked,
                          width - trash - spacing))
            {
                SetConditionParam(ctx.graph, condition, picked);
            }
            ImGui::SameLine();
            if(AnimationUi::IconButton(ICON_FG_TRASH, "remove", "Remove condition", !ctx.readOnly))
            {
                ctx.Edit(
                    [&ctx, transition, index] { RemoveCondition(ctx.graph, transition, index); });
            }

            const auto *param = FindParam(ctx.graph, condition.param);
            const auto kinds  = ConditionKindsFor(param != nullptr ? std::string_view{param->kind}
                                                                   : ParamKindFor(condition.kind));
            const bool number = ParamKindFor(condition.kind) == "Float";
            const float half  = (width - trash - spacing * 2.0f) * 0.5f;
            ImGui::SetNextItemWidth(number ? half : width - trash - spacing);
            if(ImGui::BeginCombo("##operator", OperatorLabel(condition.kind)))
            {
                for(const auto *value: kinds)
                {
                    if(ImGui::Selectable(OperatorLabel(value), condition.kind == value))
                    {
                        condition.kind = value;
                    }
                }
                ImGui::EndCombo();
            }
            if(number)
            {
                ImGui::SameLine();
                ImGui::SetNextItemWidth(half);
                ImGui::DragFloat("##threshold", &condition.threshold, 0.02f, 0.0f, 0.0f, "%.2f");
            }
            if(ctx.live.active && ctx.readOnly && param != nullptr)
            {
                float value = 0.0f;
                if(param->kind == "Bool")
                {
                    value = ctx.controller.GetBool(ctx.entity, param->name, param->defaultBool);
                }
                else if(param->kind == "Float")
                {
                    value = ctx.controller.GetFloat(ctx.entity, param->name, param->defaultFloat);
                }
                if(param->kind != "Trigger")
                {
                    const bool holds = Holds(condition, value);
                    ImGui::TextColored(holds ? Carbon::Color().supportSuccess
                                             : Carbon::Color().textHelper,
                                       "%s", holds ? "true now" : "false now");
                }
            }
            ImGui::Dummy({0.0f, Carbon::Px(4.0f)});
            ImGui::PopID();
        }

        /// One play of the source state (or as many as the exit time needs), with the exit point
        /// and the blend that follows it.
        void DrawExitBar(const Context &ctx, const fg::AnimGraphTransitionDef &transition)
        {
            float duration = 0.0f;
            const int from = fg::FindAnimGraphStateIndex(ctx.graph, transition.from);
            if(from >= 0 && ctx.model != nullptr)
            {
                const auto &state = ctx.graph.states[static_cast<std::size_t>(from)];
                const auto add    = [&](const std::string &clip, float speed) {
                    if(const auto *found = AnimationUi::ResolveClip(*ctx.model, clip))
                    {
                        duration =
                            std::max(duration, speed > 0.0f ? found->duration / speed : 0.0f);
                    }
                };
                if(state.kind == "Clip")
                {
                    add(state.clip, state.playbackSpeed);
                }
                else
                {
                    for(const auto &sample: state.blendSamples)
                    {
                        add(sample.clip, 1.0f);
                    }
                }
            }
            const auto &tokens = Carbon::Color();
            const float plays  = std::max(1.0f, std::ceil(transition.exitTime));
            const float blend  = duration > 0.0f ? transition.blendDuration / duration : 0.0f;
            const float width  = ImGui::GetContentRegionAvail().x;
            const float height = Carbon::Px(16.0f);
            const ImVec2 min   = ImGui::GetCursorScreenPos();
            const auto x       = [&](float at) {
                return min.x + std::clamp(at / plays, 0.0f, 1.0f) * width;
            };
            auto *draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(min, {min.x + width, min.y + height}, Carbon::U32(tokens.layer02));
            draw->AddRectFilled(min, {x(transition.exitTime), min.y + height},
                                Carbon::U32(tokens.borderStrong));
            draw->AddRectFilled({x(transition.exitTime), min.y},
                                {x(transition.exitTime + blend), min.y + height},
                                Carbon::U32(tokens.interactive));
            for(int i = 1; i < static_cast<int>(plays); ++i)
            {
                draw->AddLine({x(static_cast<float>(i)), min.y},
                              {x(static_cast<float>(i)), min.y + height},
                              Carbon::U32(tokens.background));
            }
            draw->AddLine({x(transition.exitTime), min.y - 2.0f},
                          {x(transition.exitTime), min.y + height + 2.0f},
                          Carbon::U32(tokens.textPrimary), Carbon::Px(2.0f));
            ImGui::Dummy({width, height + Carbon::Px(4.0f)});
            const auto text =
                duration > 0.0f
                    ? std::format("Leaves at {:.2f} s, blends for {:.2f} s",
                                  transition.exitTime * duration, transition.blendDuration)
                    : std::string{"Exit point and blend within a play of the source"};
            AnimationUi::Hint(text.c_str());
        }

        void DrawTransition(Context &ctx, int index)
        {
            auto &transition   = ctx.graph.transitions[static_cast<std::size_t>(index)];
            const bool fromAny = transition.from == fg::kAnimGraphAnyState;
            Title(ctx, std::format("{} → {}", DisplayName(transition.from), transition.to));
            Issues(ctx, -1, index);
            if(Carbon::Button(std::format("Show {}###from", DisplayName(transition.from)).c_str(),
                              Carbon::ButtonKind::Ghost, -1.0f, Carbon::kSizeSm))
            {
                ctx.view.selection.Set(transition.from);
                return;
            }

            ImGui::BeginDisabled(ctx.readOnly);
            if(NeverFires(transition))
            {
                if(!fromAny && Carbon::Button("Fix: leave at the end", Carbon::ButtonKind::Tertiary,
                                              -1.0f, Carbon::kSizeSm))
                {
                    ctx.Edit([&ctx, index] {
                        ctx.graph.transitions[static_cast<std::size_t>(index)].hasExitTime = true;
                    });
                }
                if(fromAny && Carbon::Button("Fix: add a trigger", Carbon::ButtonKind::Tertiary,
                                             -1.0f, Carbon::kSizeSm))
                {
                    ctx.Edit([&ctx, index] {
                        auto name = std::string{};
                        for(const auto &param: ctx.graph.params)
                        {
                            if(param.kind == "Trigger")
                            {
                                name = param.name;
                                break;
                            }
                        }
                        if(name.empty())
                        {
                            name = AddParam(ctx.graph, "Trigger");
                        }
                        fg::AnimGraphConditionDef condition;
                        condition.param = name;
                        ctx.graph.transitions[static_cast<std::size_t>(index)].conditions.push_back(
                            std::move(condition));
                    });
                }
            }

            AnimationUi::SectionHeading("Conditions");
            if(transition.conditions.empty())
            {
                AnimationUi::Hint("No conditions.");
            }
            else if(transition.conditions.size() > 1)
            {
                AnimationUi::Hint("All conditions must be true.");
            }
            for(int i = 0; i < static_cast<int>(transition.conditions.size()); ++i)
            {
                DrawCondition(ctx, index, i);
            }
            if(ctx.graph.params.empty())
            {
                AnimationUi::Hint("Conditions read parameters, and there are none yet.");
                if(Carbon::Button("Add parameter", Carbon::ButtonKind::Tertiary, -1.0f,
                                  Carbon::kSizeSm))
                {
                    ctx.EditValues([&ctx] { AddParam(ctx.graph, "Float"); });
                    ctx.session.parametersOpen = true;
                }
            }
            else if(Carbon::Button("Add condition", Carbon::ButtonKind::Tertiary, -1.0f,
                                   Carbon::kSizeSm))
            {
                ctx.Edit([&ctx, index] { (void)AddCondition(ctx.graph, index); });
            }

            AnimationUi::SectionHeading("Timing");
            Carbon::Checkbox("Wait for exit time", &transition.hasExitTime);
            ImGui::SetItemTooltip("Do not leave before the source state has played this far");
            if(transition.hasExitTime)
            {
                float percent = transition.exitTime * 100.0f;
                ImGui::SetNextItemWidth(-FLT_MIN);
                if(ImGui::DragFloat("##exit", &percent, 1.0f, 0.0f, 1000.0f, "exit at %.0f%%",
                                    ImGuiSliderFlags_AlwaysClamp))
                {
                    transition.exitTime = percent / 100.0f;
                }
                DrawExitBar(ctx, transition);
            }
            Carbon::Label("Blend duration");
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::DragFloat("##blend", &transition.blendDuration, 0.01f, 0.0f, 5.0f, "%.2f s",
                             ImGuiSliderFlags_AlwaysClamp);
            ImGui::Dummy({0.0f, Carbon::Px(8.0f)});
            if(Carbon::Button("Delete transition", Carbon::ButtonKind::DangerGhost, -1.0f,
                              Carbon::kSizeSm))
            {
                DeleteSelection(ctx);
            }
            ImGui::EndDisabled();
        }

        // --- Nothing or many --------------------------------------------------------------------

        void Shortcut(const char *keys, const char *what)
        {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(keys);
            ImGui::TableNextColumn();
            AnimationUi::Hint(what);
        }

        void DrawSummary(Context &ctx)
        {
            Title(ctx, "Graph");
            const auto count = [](std::size_t number, const char *noun) {
                return std::format("{} {}{}", number, noun, number == 1 ? "" : "s");
            };
            ImGui::TextUnformatted(
                std::format("{}, {}", count(ctx.graph.states.size(), "state"),
                            count(ctx.graph.transitions.size(), "transition"))
                    .c_str());
            if(!ctx.graph.states.empty())
            {
                Carbon::Label("Entry state");
                ImGui::BeginDisabled(ctx.readOnly);
                ImGui::SetNextItemWidth(-FLT_MIN);
                if(ImGui::BeginCombo("##entry", ctx.graph.entry.empty() ? "First state"
                                                                        : ctx.graph.entry.c_str()))
                {
                    for(const auto &state: ctx.graph.states)
                    {
                        if(ImGui::Selectable(state.name.c_str(), ctx.graph.entry == state.name))
                        {
                            SetEntryState(ctx, state.name);
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::EndDisabled();
            }
            AnimationUi::SectionHeading("Mouse and keys");
            if(ImGui::BeginTable("##shortcuts", 2, ImGuiTableFlags_SizingStretchProp))
            {
                ImGui::TableSetupColumn("keys", ImGuiTableColumnFlags_WidthStretch, 0.45f);
                ImGui::TableSetupColumn("what", ImGuiTableColumnFlags_WidthStretch, 0.55f);
                Shortcut("Double-click", "Add a state");
                Shortcut("Drag edge", "Make a transition");
                Shortcut("Right-click", "Menu");
                Shortcut("Wheel", "Zoom");
                Shortcut("Right drag", "Pan (also middle)");
                Shortcut("Shift / Ctrl", "Select several");
                Shortcut("F / A", "Frame selection / all");
                Shortcut("Del, Ctrl+D", "Delete, duplicate");
                Shortcut("Esc", "Cancel");
                ImGui::EndTable();
            }
        }

        void DrawMany(Context &ctx)
        {
            const auto &selection = ctx.view.selection;
            Title(ctx, std::format("{} selected", selection.Count()));
            ImGui::Text("%zu states, %zu transitions", selection.states.size(),
                        selection.transitions.size());
            ImGui::BeginDisabled(ctx.readOnly);
            if(!selection.states.empty() &&
               Carbon::Button("Duplicate", Carbon::ButtonKind::Tertiary, -1.0f, Carbon::kSizeSm))
            {
                DuplicateSelection(ctx);
            }
            if(Carbon::Button("Delete", Carbon::ButtonKind::DangerGhost, -1.0f, Carbon::kSizeSm))
            {
                DeleteSelection(ctx);
            }
            ImGui::EndDisabled();
        }
    } // namespace

    void DrawInspector(Context &ctx)
    {
        const auto &selection = ctx.view.selection;
        if(selection.Empty())
        {
            DrawSummary(ctx);
        }
        else if(selection.Count() > 1)
        {
            DrawMany(ctx);
        }
        else if(!selection.transitions.empty())
        {
            if(const int index = IndexOf(ctx.graph, selection.transitions.front()); index >= 0)
            {
                ImGui::PushID(index);
                DrawTransition(ctx, index);
                ImGui::PopID();
            }
        }
        else if(selection.states.front() == fg::kAnimGraphAnyState)
        {
            Title(ctx, "Any State");
            AnimationUi::Hint("Its transitions are checked whatever state is playing, except "
                              "toward the state already playing.");
            DrawOutgoing(ctx, std::string{fg::kAnimGraphAnyState});
        }
        else if(const int index = fg::FindAnimGraphStateIndex(ctx.graph, selection.states.front());
                index >= 0)
        {
            DrawState(ctx, index);
        }
    }
} // namespace animgraph::ui
