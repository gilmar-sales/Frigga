#include "AudioWidgets.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace EditorAudioUi
{
    bool InputText(const char *label, std::string &value, const char *hint,
                   ImGuiInputTextFlags flags)
    {
        char buffer[512];
        std::snprintf(buffer, sizeof(buffer), "%s", value.c_str());
        const bool changed = ImGui::InputTextWithHint(label, hint, buffer, sizeof(buffer), flags);
        if(changed || (flags & ImGuiInputTextFlags_EnterReturnsTrue))
        {
            value = buffer;
        }
        return changed;
    }

    bool Matches(const std::string &name, const std::string &filter)
    {
        return filter.empty() || !std::ranges::search(name, filter, [](char a, char b) {
                                      return std::tolower(static_cast<unsigned char>(a)) ==
                                             std::tolower(static_cast<unsigned char>(b));
                                  }).empty();
    }

    bool SearchCombo(const char *label, std::string &value, std::span<const std::string> options,
                     const char *empty)
    {
        bool changed = false;
        if(!ImGui::BeginCombo(label, value.empty() ? empty : value.c_str(),
                              ImGuiComboFlags_HeightLarge))
        {
            return false;
        }
        // Only one combo is open at a time.
        static std::string filter;
        if(ImGui::IsWindowAppearing())
        {
            filter.clear();
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(-1.0f);
        InputText("##search", filter, "Search...");
        for(const auto &option: options)
        {
            if(Matches(option, filter) && ImGui::Selectable(option.c_str(), option == value))
            {
                changed = option != value;
                value   = option;
            }
        }
        if(options.empty())
        {
            ImGui::TextDisabled("Nothing to choose from.");
        }
        ImGui::EndCombo();
        return changed;
    }

    void Help(const char *text)
    {
        ImGui::SetItemTooltip("%s", text);
    }
} // namespace EditorAudioUi
