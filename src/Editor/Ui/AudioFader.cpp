#include "AudioFader.hpp"

#include "Editor/Assets/AudioMixerEdit.hpp"
#include "Editor/Theme/Carbon.hpp"

#include "Frigga/Audio/AudioMath.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace
{
    constexpr float kFineDrag = 0.1f;
    /// Half width of the unity detent, in fader travel.
    constexpr float kDetent = 0.015f;
} // namespace

bool AudioFader(const char *id, float &db, ImVec2 size)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if(window->SkipItems)
    {
        return false;
    }
    ImGuiContext &g      = *ImGui::GetCurrentContext();
    const ImGuiID itemId = window->GetID(id);
    const ImVec2 origin  = window->DC.CursorPos;
    const ImRect bounds(origin, ImVec2(origin.x + size.x, origin.y + size.y));
    ImGui::ItemSize(bounds);
    if(!ImGui::ItemAdd(bounds, itemId, &bounds, ImGuiItemFlags_Inputable))
    {
        return false;
    }

    const bool hovered = ImGui::ItemHoverable(bounds, itemId, g.LastItemData.ItemFlags);
    bool typing        = ImGui::TempInputIsActive(itemId);
    bool changed       = false;
    ImGuiStorage *storage = ImGui::GetStateStorage();

    if(!typing && hovered && ImGui::IsMouseClicked(0, ImGuiInputFlags_None, itemId))
    {
        ImGui::SetKeyOwner(ImGuiKey_MouseLeft, itemId);
        if(g.IO.KeyCtrl)
        {
            typing = true;
        }
        else if(g.IO.MouseClickedCount[0] == 2)
        {
            changed = db != 0.0f;
            db      = 0.0f;
        }
        else
        {
            ImGui::SetActiveID(itemId, window);
            ImGui::SetFocusID(itemId, window);
            ImGui::FocusWindow(window);
            // The travel is tracked apart from the value, so the detent does not trap the drag.
            storage->SetFloat(itemId, editorassets::FaderPosition(db));
        }
    }

    const float grip    = Carbon::Px(8.0f);
    const float top     = bounds.Min.y + grip;
    const float travel  = std::max(1.0f, size.y - grip * 2.0f);
    const auto yOf      = [&](float level) {
        return top + (1.0f - editorassets::FaderPosition(level)) * travel;
    };

    if(typing)
    {
        const float line = ImGui::GetFrameHeight();
        const float y    = std::clamp(yOf(db) - line * 0.5f, bounds.Min.y, bounds.Max.y - line);
        const ImRect field(ImVec2(bounds.Min.x, y), ImVec2(bounds.Max.x, y + line));
        const float low = fg::kSilenceDb, high = editorassets::kFaderMaxDb;
        return ImGui::TempInputScalar(field, itemId, id, ImGuiDataType_Float, &db, "%.1f", &low,
                                      &high);
    }

    const bool active = g.ActiveId == itemId;
    if(active)
    {
        if(!ImGui::IsMouseDown(0))
        {
            ImGui::ClearActiveID();
        }
        else if(g.IO.MouseDelta.y != 0.0f)
        {
            const bool fine = g.IO.KeyShift;
            const float position =
                std::clamp(storage->GetFloat(itemId) -
                               g.IO.MouseDelta.y / travel * (fine ? kFineDrag : 1.0f),
                           0.0f, 1.0f);
            storage->SetFloat(itemId, position);
            const bool detent =
                !fine && std::abs(position - editorassets::FaderPosition(0.0f)) < kDetent;
            const float next = detent ? 0.0f : editorassets::FaderDb(position);
            changed          = next != db;
            db               = next;
        }
    }

    const Carbon::Tokens &t = Carbon::Color();
    ImDrawList *draw        = window->DrawList;
    const float centre      = std::floor((bounds.Min.x + bounds.Max.x) * 0.5f);
    for(const float mark: {12.0f, 6.0f, 0.0f, -6.0f, -12.0f, -24.0f, -40.0f, -60.0f})
    {
        const float y = std::floor(yOf(mark));
        draw->AddLine(ImVec2(bounds.Min.x, y), ImVec2(bounds.Max.x, y),
                      Carbon::U32(mark == 0.0f ? t.borderStrong : t.borderSubtle),
                      Carbon::Px(mark == 0.0f ? 2.0f : 1.0f));
    }
    draw->AddRectFilled(ImVec2(centre - Carbon::Px(2.0f), top),
                        ImVec2(centre + Carbon::Px(2.0f), top + travel), Carbon::U32(t.field));

    const float y = std::floor(yOf(db));
    const ImVec2 min(bounds.Min.x + Carbon::Px(2.0f), y - grip);
    const ImVec2 max(bounds.Max.x - Carbon::Px(2.0f), y + grip);
    draw->AddRectFilled(min, max,
                        Carbon::U32(active || hovered ? t.interactive : t.buttonSecondary));
    draw->AddLine(ImVec2(min.x, y), ImVec2(max.x, y), Carbon::U32(t.textOnColor),
                  Carbon::Px(1.0f));

    if(hovered || active)
    {
        ImGui::SetTooltip("%.1f dB\nShift: fine  Double-click: 0 dB  Ctrl+click: type", db);
    }
    return changed;
}
