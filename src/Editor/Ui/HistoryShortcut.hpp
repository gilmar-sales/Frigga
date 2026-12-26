#pragma once

#include "Editor/History/CommandHistory.hpp"

#include <imgui.h>

/// Ctrl+Z (undo), Ctrl+Y and Ctrl+Shift+Z (redo) for the frame. Reads the key state only; the
/// caller decides where it applies and queues the step with CommandHistory::RequestStep.
/// Call it while the panel that owns the shortcut has focus.
[[nodiscard]] inline HistoryStep PollHistoryShortcut()
{
    const ImGuiIO &io = ImGui::GetIO();
    if(!io.KeyCtrl)
    {
        return HistoryStep::None;
    }
    if(ImGui::IsKeyPressed(ImGuiKey_Z, false))
    {
        return io.KeyShift ? HistoryStep::Redo : HistoryStep::Undo;
    }
    if(!io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Y, false))
    {
        return HistoryStep::Redo;
    }
    return HistoryStep::None;
}
