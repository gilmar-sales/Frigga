#include "AudioCurveEditor.hpp"

#include "Editor/Audio/AudioEventEdit.hpp"
#include "Editor/Theme/Carbon.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace EditorAudioUi
{
    namespace
    {
        float toUnit(const CurveAxis &axis, float value)
        {
            if(axis.logarithmic)
            {
                return std::log(std::max(value, axis.min) / axis.min) /
                       std::log(axis.max / axis.min);
            }
            return axis.max > axis.min ? (value - axis.min) / (axis.max - axis.min) : 0.0f;
        }

        float fromUnit(const CurveAxis &axis, float unit)
        {
            unit = std::clamp(unit, 0.0f, 1.0f);
            return axis.logarithmic ? axis.min * std::pow(axis.max / axis.min, unit)
                                    : std::lerp(axis.min, axis.max, unit);
        }

        struct Frame
        {
            ImVec2 min;
            ImVec2 size;
            const CurveAxis &x;
            const CurveAxis &y;
            bool hovered = false;

            ImVec2 Screen(float vx, float vy) const
            {
                return {min.x + std::clamp(toUnit(x, vx), 0.0f, 1.0f) * size.x,
                        min.y + (1.0f - std::clamp(toUnit(y, vy), 0.0f, 1.0f)) * size.y};
            }

            fg::AudioCurvePoint Value(ImVec2 screen) const
            {
                return {fromUnit(x, (screen.x - min.x) / size.x),
                        fromUnit(y, 1.0f - (screen.y - min.y) / size.y)};
            }
        };

        /// Reserves the canvas and draws grid and axis labels.
        Frame drawFrame(const char *id, const CurveAxis &x, const CurveAxis &y, float height)
        {
            const auto &colors   = Carbon::Color();
            const float line     = ImGui::GetTextLineHeight();
            const float width    = std::max(ImGui::GetContentRegionAvail().x, Carbon::Px(160.0f));
            const ImVec2 origin  = ImGui::GetCursorScreenPos();
            ImDrawList *drawList = ImGui::GetWindowDrawList();
            Frame frame{
                {origin.x, origin.y + line},
                {width,    height         },
                x, y
            };

            char text[96];
            std::snprintf(text, sizeof(text), "%s  %g to %g %s", y.label, y.min, y.max, y.unit);
            drawList->AddText(origin, Carbon::U32(colors.textSecondary), text);

            ImGui::SetCursorScreenPos(frame.min);
            ImGui::InvisibleButton(id, frame.size,
                                   ImGuiButtonFlags_MouseButtonLeft |
                                       ImGuiButtonFlags_MouseButtonRight);
            // Asked here, while the canvas is the last item. The window reports no hover while
            // one of its items is held, which is when the press has to be read.
            frame.hovered = ImGui::IsItemHovered();
            const ImVec2 max{frame.min.x + width, frame.min.y + height};
            drawList->AddRectFilled(frame.min, max, Carbon::U32(colors.field));
            for(int i = 1; i < 4; ++i)
            {
                const float gx = frame.min.x + width * static_cast<float>(i) / 4.0f;
                const float gy = frame.min.y + height * static_cast<float>(i) / 4.0f;
                drawList->AddLine({gx, frame.min.y}, {gx, max.y}, Carbon::U32(colors.borderSubtle));
                drawList->AddLine({frame.min.x, gy}, {max.x, gy}, Carbon::U32(colors.borderSubtle));
            }

            const ImVec2 below{frame.min.x, max.y};
            std::snprintf(text, sizeof(text), "%g", x.min);
            drawList->AddText(below, Carbon::U32(colors.textSecondary), text);
            std::snprintf(text, sizeof(text), "%g %s", x.max, x.unit);
            drawList->AddText({max.x - ImGui::CalcTextSize(text).x, below.y},
                              Carbon::U32(colors.textSecondary), text);
            drawList->AddText(
                {frame.min.x + (width - ImGui::CalcTextSize(x.label).x) * 0.5f, below.y},
                Carbon::U32(colors.textSecondary), x.label);

            ImGui::SetCursorScreenPos({origin.x, max.y});
            ImGui::Dummy({width, line});
            return frame;
        }
    } // namespace

    bool CurveEditor(const char *id, std::vector<fg::AudioCurvePoint> &curve, const CurveAxis &x,
                     const CurveAxis &y, float height)
    {
        ImGui::PushID(id);
        ImGuiStorage *storage = ImGui::GetStateStorage();
        const ImGuiID dragKey = ImGui::GetID("drag");
        const Frame frame     = drawFrame("##canvas", x, y, height);
        const ImGuiID canvas  = ImGui::GetID("##canvas");
        const bool hovered    = frame.hovered;
        const bool active     = ImGui::GetActiveID() == canvas;
        const ImVec2 mouse    = ImGui::GetIO().MousePos;
        bool changed          = false;

        int under     = -1;
        float nearest = Carbon::Px(8.0f);
        for(int i = 0; i < static_cast<int>(curve.size()); ++i)
        {
            const auto &point    = curve[static_cast<std::size_t>(i)];
            const ImVec2 at      = frame.Screen(point.x, point.y);
            const float distance = std::hypot(at.x - mouse.x, at.y - mouse.y);
            if(distance <= nearest)
            {
                nearest = distance;
                under   = i;
            }
        }

        if(hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
        {
            storage->SetInt(dragKey, under);
        }
        if(hovered && under >= 0 &&
           (ImGui::IsMouseClicked(ImGuiMouseButton_Right) ||
            ImGui::IsKeyPressed(ImGuiKey_Delete, false)))
        {
            curve.erase(curve.begin() + under);
            storage->SetInt(dragKey, -1);
            under   = -1;
            changed = true;
        }
        else if(hovered && under < 0 && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
        {
            storage->SetInt(dragKey, editoraudio::InsertCurvePoint(curve, frame.Value(mouse)));
            changed = true;
        }

        const int drag = storage->GetInt(dragKey, -1);
        if(active && drag >= 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f))
        {
            const auto delta = ImGui::GetIO().MouseDelta;
            if(delta.x != 0.0f || delta.y != 0.0f)
            {
                editoraudio::MoveCurvePoint(curve, drag, frame.Value(mouse));
                changed = true;
            }
        }

        ImDrawList *drawList = ImGui::GetWindowDrawList();
        const ImU32 color    = Carbon::U32(Carbon::Color().interactive);
        for(std::size_t i = 0; i < curve.size(); ++i)
        {
            const ImVec2 at = frame.Screen(curve[i].x, curve[i].y);
            // The ends are held flat, as the engine clamps them.
            if(i == 0)
            {
                drawList->AddLine({frame.min.x, at.y}, at, color);
            }
            if(i + 1 == curve.size())
            {
                drawList->AddLine(at, {frame.min.x + frame.size.x, at.y}, color);
            }
            else
            {
                drawList->AddLine(at, frame.Screen(curve[i + 1].x, curve[i + 1].y), color,
                                  Carbon::Px(2.0f));
            }
            drawList->AddCircleFilled(at, Carbon::Px(static_cast<int>(i) == under ? 6.0f : 4.0f),
                                      color);
        }

        const int shown = active && drag >= 0 ? drag : under;
        if((hovered || active) && shown >= 0 && shown < static_cast<int>(curve.size()))
        {
            const auto &point = curve[static_cast<std::size_t>(shown)];
            ImGui::SetTooltip("%s %.3g %s\n%s %.3g %s\nRight-click to remove", x.label, point.x,
                              x.unit, y.label, point.y, y.unit);
        }
        else if(hovered)
        {
            ImGui::SetTooltip("Double-click to add a point");
        }
        ImGui::PopID();
        return changed;
    }

    void CurvePlot(const char *id, const std::function<float(float)> &function, const CurveAxis &x,
                   const CurveAxis &y, float height)
    {
        const Frame frame    = drawFrame(id, x, y, height);
        ImDrawList *drawList = ImGui::GetWindowDrawList();
        constexpr int kSteps = 96;
        ImVec2 previous{};
        for(int i = 0; i <= kSteps; ++i)
        {
            const float value = fromUnit(x, static_cast<float>(i) / kSteps);
            const ImVec2 at   = frame.Screen(value, function(value));
            if(i > 0)
            {
                drawList->AddLine(previous, at, Carbon::U32(Carbon::Color().interactive),
                                  Carbon::Px(2.0f));
            }
            previous = at;
        }
    }
} // namespace EditorAudioUi
