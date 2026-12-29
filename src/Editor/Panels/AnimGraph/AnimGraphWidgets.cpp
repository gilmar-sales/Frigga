#include "AnimGraphWidgets.hpp"

#include "Editor/Theme/Carbon.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"

#include <algorithm>
#include <cstdio>
#include <format>

namespace animgraph::ui
{
    namespace
    {
        struct KindStyle
        {
            std::string_view kind;
            const char *label;
            ImU32 color;
        };

        // Carbon categorical palette: cyan 50, teal 50, magenta 50, gray 50.
        constexpr KindStyle kKinds[] = {
            {"Clip",    "Clip",      IM_COL32(0x11, 0x92, 0xE8, 255)},
            {"Blend1D", "1D blend",  IM_COL32(0x00, 0x9D, 0x9A, 255)},
            {"Blend2D", "2D blend",  IM_COL32(0xEE, 0x53, 0x96, 255)},
            {"Any",     "Any State", IM_COL32(0x8D, 0x8D, 0x8D, 255)},
        };

        const KindStyle &StyleOf(std::string_view kind)
        {
            for(const auto &style: kKinds)
            {
                if(style.kind == kind)
                {
                    return style;
                }
            }
            return kKinds[0];
        }
    } // namespace

    ImU32 KindColor(std::string_view kind)
    {
        return StyleOf(kind).color;
    }

    const char *KindLabel(std::string_view kind)
    {
        return StyleOf(kind).label;
    }

    const char *IssueIcon(fg::AnimGraphIssueSeverity severity)
    {
        return severity == fg::AnimGraphIssueSeverity::Error ? ICON_FG_CLOSE_CIRCLE : ICON_FG_BELL;
    }

    ImVec4 IssueColor(fg::AnimGraphIssueSeverity severity)
    {
        return severity == fg::AnimGraphIssueSeverity::Error ? Carbon::Color().supportError
                                                             : Carbon::Color().supportWarning;
    }

    std::string Elide(ImFont *font, float fontSize, std::string_view text, float width)
    {
        const auto measure = [&](std::string_view value) {
            return font
                ->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, value.data(), value.data() + value.size())
                .x;
        };
        if(measure(text) <= width)
        {
            return std::string{text};
        }
        constexpr std::string_view kEllipsis = "…";
        const float available                = width - measure(kEllipsis);
        std::size_t length                   = text.size();
        while(length > 0 && measure(text.substr(0, length)) > available)
        {
            --length;
            while(length > 0 && (static_cast<unsigned char>(text[length]) & 0xC0) == 0x80)
            {
                --length;
            }
        }
        return std::string{text.substr(0, length)} + std::string{kEllipsis};
    }

    bool Segmented(const char *id, std::span<const char *const> labels, int &current, float width)
    {
        const auto &tokens = Carbon::Color();
        bool changed       = false;
        const float each   = width / static_cast<float>(labels.size());
        ImGui::PushID(id);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{0.0f, 0.0f});
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{Carbon::Px(2.0f), Carbon::Px(4.0f)});
        for(int i = 0; i < static_cast<int>(labels.size()); ++i)
        {
            const bool on = current == i;
            ImGui::PushStyleColor(ImGuiCol_Button, on ? tokens.textPrimary : tokens.field);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                                  on ? tokens.textPrimary : tokens.fieldHover);
            ImGui::PushStyleColor(ImGuiCol_Text, on ? tokens.background : tokens.textSecondary);
            if(i > 0)
            {
                ImGui::SameLine();
            }
            if(ImGui::Button(labels[static_cast<std::size_t>(i)], ImVec2{each, 0.0f}) && !on)
            {
                current = i;
                changed = true;
            }
            ImGui::PopStyleColor(3);
        }
        ImGui::PopStyleVar(2);
        ImGui::PopID();
        return changed;
    }

    void NameField(Context &ctx, const char *id, const std::string &name, bool param)
    {
        auto &edit = ctx.session.name;
        char buffer[64];
        std::snprintf(buffer, sizeof(buffer), "%s", name.c_str());
        ImGui::InputText(id, buffer, sizeof(buffer), ImGuiInputTextFlags_AutoSelectAll);
        const bool deactivated = ImGui::IsItemDeactivated();
        if(ImGui::IsItemActive() || deactivated)
        {
            if(edit.active && (edit.param != param || edit.target != name))
            {
                CommitName(ctx);
            }
            edit = {.active = true,
                    .param  = param,
                    .seen   = true,
                    .done   = deactivated,
                    .target = name,
                    .text   = buffer};
        }
    }

    void CommitName(Context &ctx)
    {
        auto &edit = ctx.session.name;
        if(!edit.active)
        {
            return;
        }
        edit.active = false;
        if(edit.text == edit.target)
        {
            return;
        }
        const bool param  = edit.param;
        const auto target = edit.target;
        const auto text   = edit.text;
        const auto apply  = [&ctx, param, target, text] {
            const auto error =
                param ? RenameParam(ctx.graph, target, text) : RenameState(ctx.graph, target, text);
            if(error != NameError::None)
            {
                ctx.session.nameErrorTarget = target;
                ctx.session.nameError =
                    std::format("\"{}\" was not applied. {}", text, Message(error));
                return;
            }
            ctx.session.nameError.clear();
            if(!param)
            {
                for(auto &selected: ctx.view.selection.states)
                {
                    if(selected == target)
                    {
                        selected = text;
                    }
                }
                for(auto &key: ctx.view.selection.transitions)
                {
                    key.from = key.from == target ? text : key.from;
                    key.to   = key.to == target ? text : key.to;
                }
            }
        };
        if(param)
        {
            ctx.EditValues(apply);
        }
        else
        {
            ctx.Edit(apply);
        }
    }

    bool ParamCombo(const char *id, const fg::AnimGraphDefinition &graph, std::string_view kind,
                    std::string_view current, std::string &picked, float width)
    {
        bool chosen        = false;
        const auto preview = current.empty() ? std::string{"Select…"} : std::string{current};
        ImGui::SetNextItemWidth(width);
        if(!ImGui::BeginCombo(id, preview.c_str()))
        {
            ImGui::SetItemTooltip("%s", preview.c_str());
            return false;
        }
        bool any = false;
        for(const auto &param: graph.params)
        {
            const bool isFloat = param.kind != "Bool" && param.kind != "Trigger";
            if(param.name.empty() ||
               (!kind.empty() && (kind == "Float" ? !isFloat : param.kind != kind)))
            {
                continue;
            }
            any = true;
            ImGui::PushID(&param);
            if(ImGui::Selectable(param.name.c_str(), current == param.name))
            {
                picked = param.name;
                chosen = true;
            }
            ImGui::PopID();
        }
        if(!any)
        {
            ImGui::TextDisabled("No parameter fits. Add one in Parameters.");
        }
        ImGui::EndCombo();
        return chosen;
    }
} // namespace animgraph::ui
