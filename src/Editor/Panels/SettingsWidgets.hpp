#pragma once

#include "Editor/Theme/UiScale.hpp"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cstdint>
#include <cstdio>
#include <string>

/// Rows, combos and labels shared by the Preferences and Project Settings windows.
namespace SettingsWidgets
{
    inline constexpr const char *kQualityLabels = "Low\0Medium\0High\0Ultra\0Off\0";
    inline constexpr const char *kUpscalerLabels = "None\0FSR 3.1\0XeSS\0";
    inline constexpr const char *kUpscalerQualityLabels =
        "Native AA\0Ultra Quality+\0Ultra Quality\0Quality\0Balanced\0Performance\0"
        "Ultra Performance\0";
    inline constexpr const char *kDivisorLabels     = "Full\0Half\0Quarter\0";
    inline constexpr const char *kDepthLabels       = "Low (16-bit)\0Standard (24-bit)\0High (32-bit float)\0";
    inline constexpr const char *kDeferredDebugLabels =
        "Lit\0Albedo\0Normal\0Depth\0Roughness\0Metalness\0Material AO\0Material ID\0Velocity\0"
        "SSAO Blurred\0SSAO Raw\0Shadows\0Emissive\0";

    /// Whether a setting takes effect immediately or only after the editor restarts.
    enum class Apply
    {
        Live,
        Restart
    };

    inline int ClampQuality(int value)
    {
        return std::clamp(value, 0, 4);
    }

    /// Resolution divisors (1, 2, 4) map to combo indices (0, 1, 2).
    inline int DivisorToIndex(int divisor)
    {
        return divisor >= 4 ? 2 : (divisor >= 2 ? 1 : 0);
    }

    inline int IndexToDivisor(int index)
    {
        return index == 0 ? 1 : (index == 1 ? 2 : 4);
    }

    inline bool QualityCombo(const char *id, int &value)
    {
        int quality = ClampQuality(value);
        if(!ImGui::Combo(id, &quality, kQualityLabels))
        {
            return false;
        }
        value = ClampQuality(quality);
        return true;
    }

    /// Two-column grid: label on the left, control on the right. Pair with EndTable.
    inline bool BeginSettings(const char *id)
    {
        if(!ImGui::BeginTable(id, 2, ImGuiTableFlags_PadOuterX))
        {
            return false;
        }
        ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed,
                                EditorUiScale::S(210.0f));
        ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
        return true;
    }

    /// Starts a settings row. @p note is an optional muted line under the label,
    /// used for active-value mismatches. The caller draws the control next.
    inline void Row(const char *label, Apply apply = Apply::Live, const char *tooltip = nullptr,
             const char *note = nullptr)
    {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        if(tooltip != nullptr && ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("%s", tooltip);
        }
        if(apply == Apply::Restart)
        {
            ImGui::SameLine();
            ImGui::TextDisabled("restart");
            if(ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Applied the next time the editor starts.");
            }
        }
        if(note != nullptr)
        {
            ImGui::TextDisabled("%s", note);
        }
        ImGui::TableSetColumnIndex(1);
        ImGui::SetNextItemWidth(-FLT_MIN);
    }

    /// "Active: N" only when the saved value differs from what the renderer uses.
    inline const char *ActiveU32(char (&buffer)[64], std::uint32_t saved, std::uint32_t active)
    {
        if(saved == active)
        {
            return nullptr;
        }
        std::snprintf(buffer, sizeof(buffer), "Active: %u", active);
        return buffer;
    }

    template<std::size_t N>
    const char *ActivePath(char (&buffer)[N], const std::string &saved, const std::string &active)
    {
        if(saved == active)
        {
            return nullptr;
        }
        std::snprintf(buffer, N, "Active: %s", active.c_str());
        return buffer;
    }

    inline const char *ActiveBool(char (&buffer)[64], bool saved, bool active)
    {
        if(saved == active)
        {
            return nullptr;
        }
        std::snprintf(buffer, sizeof(buffer), "Active: %s", active ? "on" : "off");
        return buffer;
    }
} // namespace SettingsWidgets
