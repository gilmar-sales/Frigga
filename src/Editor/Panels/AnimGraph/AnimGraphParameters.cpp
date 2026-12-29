#include "AnimGraphParameters.hpp"

#include "AnimGraphWidgets.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/Ui/AnimationWidgets.hpp"

#include <algorithm>
#include <format>

namespace animgraph::ui
{
    namespace
    {
        void DrawValue(Context &ctx, fg::AnimGraphParamDef &param, bool live)
        {
            auto &controller = ctx.controller;
            ImGui::SetNextItemWidth(-FLT_MIN);
            if(param.kind == "Trigger")
            {
                if(ImGui::Button("Fire", ImVec2{-FLT_MIN, 0.0f}))
                {
                    controller.SetTrigger(ctx.entity, param.name);
                }
                ImGui::SetItemTooltip("Raise the trigger once on the preview or running graph");
            }
            else if(param.kind == "Bool")
            {
                bool value = live ? controller.GetBool(ctx.entity, param.name, param.defaultBool)
                                  : param.defaultBool;
                if(Carbon::Checkbox(value ? "True###value" : "False###value", &value))
                {
                    if(!live)
                    {
                        param.defaultBool = value;
                    }
                    controller.SetBool(ctx.entity, param.name, value);
                }
            }
            else
            {
                float value = live ? controller.GetFloat(ctx.entity, param.name, param.defaultFloat)
                                   : param.defaultFloat;
                const bool ranged = param.hasRange && param.maxValue > param.minValue;
                const bool edited =
                    ranged ? ImGui::SliderFloat("##value", &value, param.minValue, param.maxValue,
                                                "%.2f")
                           : ImGui::DragFloat("##value", &value, 0.02f, 0.0f, 0.0f, "%.2f");
                if(edited)
                {
                    if(!live)
                    {
                        param.defaultFloat = value;
                    }
                    controller.SetFloat(ctx.entity, param.name, value);
                }
            }
        }

        void DrawSettings(Context &ctx, fg::AnimGraphParamDef &param)
        {
            const int uses  = ParamUseCount(ctx.graph, param.name);
            const auto used = uses == 0 ? std::string{"Unused"}
                                        : std::format("Used {} time{}", uses, uses == 1 ? "" : "s");
            const bool isFloat = param.kind != "Bool" && param.kind != "Trigger";
            if(!isFloat)
            {
                ImGui::TextDisabled("%s", used.c_str());
                return;
            }
            ImGui::PushStyleColor(ImGuiCol_Text, Carbon::Color().textSecondary);
            const bool open = ImGui::TreeNodeEx("##range", ImGuiTreeNodeFlags_SpanAvailWidth,
                                                "Range · %s", used.c_str());
            ImGui::PopStyleColor();
            if(!open)
            {
                return;
            }
            ImGui::BeginDisabled(ctx.readOnly);
            Carbon::Checkbox("Limit to a range", &param.hasRange);
            if(param.hasRange)
            {
                const float half =
                    (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
                ImGui::SetNextItemWidth(half);
                if(ImGui::DragFloat("##min", &param.minValue, 0.05f, 0.0f, 0.0f, "min %.2f"))
                {
                    param.maxValue = std::max(param.maxValue, param.minValue);
                }
                ImGui::SameLine();
                ImGui::SetNextItemWidth(half);
                if(ImGui::DragFloat("##max", &param.maxValue, 0.05f, 0.0f, 0.0f, "max %.2f"))
                {
                    param.minValue = std::min(param.minValue, param.maxValue);
                }
            }
            ImGui::EndDisabled();
            ImGui::TreePop();
        }

        void DrawParameter(Context &ctx, int index, bool live)
        {
            auto &param = ctx.graph.params[static_cast<std::size_t>(index)];
            ImGui::PushID(index);
            const ImVec2 start = ImGui::GetCursorScreenPos();
            const float width  = ImGui::GetContentRegionAvail().x;
            if(ctx.session.flashParam == index && ImGui::GetTime() < ctx.session.flashUntil)
            {
                ImGui::GetWindowDrawList()->AddRectFilled(
                    start, {start.x + width, start.y + ImGui::GetFrameHeight()},
                    Carbon::U32(Carbon::Color().backgroundActive));
                ImGui::SetScrollHereY();
            }

            const char *kind = param.kind == "Bool"      ? "Bool"
                               : param.kind == "Trigger" ? "Trig"
                                                         : "Float";
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", kind);
            ImGui::SameLine(ImGui::CalcTextSize("Float").x + ImGui::GetStyle().ItemSpacing.x);
            const float trash = ImGui::GetFrameHeight();
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - trash -
                                    ImGui::GetStyle().ItemSpacing.x);
            ImGui::BeginDisabled(ctx.readOnly);
            NameField(ctx, "##name", param.name, true);
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("Name (Enter to apply); conditions and blends follow");
            ImGui::SameLine();
            if(AnimationUi::IconButton(ICON_FG_TRASH, "delete", "Delete parameter", !ctx.readOnly))
            {
                if(ParamUseCount(ctx.graph, param.name) > 0)
                {
                    ctx.session.deleteParam = param.name;
                }
                else
                {
                    ctx.EditValues([&ctx, index] { DeleteParam(ctx.graph, index); });
                }
            }
            if(!ctx.session.nameError.empty() && ctx.session.nameErrorTarget == param.name)
            {
                ImGui::PushStyleColor(ImGuiCol_Text, Carbon::Color().supportError);
                ImGui::TextWrapped("%s", ctx.session.nameError.c_str());
                ImGui::PopStyleColor();
            }
            DrawValue(ctx, param, live);
            DrawSettings(ctx, param);
            ImGui::PopID();
            ImGui::Separator();
        }
    } // namespace

    void DrawParameters(Context &ctx)
    {
        ImGui::AlignTextToFramePadding();
        Carbon::Heading("Parameters", 14.0f);
        ImGui::SameLine();
        const float chevron = ImGui::GetFrameHeight();
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                             std::max(0.0f, ImGui::GetContentRegionAvail().x - chevron));
        if(AnimationUi::IconButton(ICON_FG_CHEVRON_LEFT, "collapse", "Hide parameters"))
        {
            ctx.session.parametersOpen = false;
        }

        const bool live = ctx.readOnly || ctx.session.liveValues;
        ImGui::BeginDisabled(ctx.readOnly);
        static constexpr const char *kModes[] = {"Default", "Preview"};
        int mode                              = live ? 1 : 0;
        if(Segmented("mode", kModes, mode, ImGui::GetContentRegionAvail().x))
        {
            ctx.session.liveValues = mode == 1;
        }
        ImGui::EndDisabled();
        AnimationUi::Hint(ctx.readOnly ? "Live values of the running game."
                          : live       ? "Preview values, not saved."
                                       : "Starting values, saved with the scene.");
        ImGui::Separator();

        if(ctx.graph.params.empty())
        {
            AnimationUi::Hint("Parameters are the values gameplay sets to drive the graph.");
        }
        for(int i = 0; i < static_cast<int>(ctx.graph.params.size()); ++i)
        {
            DrawParameter(ctx, i, live);
        }

        ImGui::BeginDisabled(ctx.readOnly);
        if(Carbon::Button(ICON_FG_CHEVRON_DOWN " Add parameter", Carbon::ButtonKind::Ghost, -1.0f,
                          Carbon::kSizeSm))
        {
            ImGui::OpenPopup("##addParam");
        }
        ImGui::EndDisabled();
        if(ImGui::BeginPopup("##addParam"))
        {
            for(const auto *kind: {"Float", "Bool", "Trigger"})
            {
                if(ImGui::MenuItem(kind))
                {
                    ctx.EditValues([&ctx, kind = std::string{kind}] { AddParam(ctx.graph, kind); });
                }
            }
            ImGui::EndPopup();
        }
    }
} // namespace animgraph::ui
