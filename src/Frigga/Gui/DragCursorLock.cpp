#include <Frigga/Gui/DragCursorLock.hpp>

#include <SDL3/SDL_events.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <utility>

namespace FRIGGA_NAMESPACE::DragCursorLock
{
    namespace
    {
        struct State
        {
            bool requested = false;
            bool locked    = false;
            ImVec2 origin;     // where the button went down; the cursor is restored here
            ImVec2 virtualPos; // position reported to ImGui, free to leave the window
        };

        State &GetState()
        {
            static State state;
            return state;
        }
    } // namespace

    void HoldForLastItem()
    {
        const ImGuiContext &g = *ImGui::GetCurrentContext();
        const bool typing     = g.TempInputId != 0 && g.TempInputId == g.ActiveId;
        if(ImGui::IsItemActive() && !typing && g.ActiveIdSource == ImGuiInputSource_Mouse &&
           g.IO.MouseSource == ImGuiMouseSource_Mouse &&
           ImGui::IsMouseDragging(ImGuiMouseButton_Left))
        {
            GetState().requested = true;
        }
    }

    bool ProcessEvent(const SDL_Event &event)
    {
        State &state = GetState();
        if(!state.locked || event.type != SDL_EVENT_MOUSE_MOTION)
        {
            return false;
        }
        state.virtualPos.x += event.motion.xrel;
        state.virtualPos.y += event.motion.yrel;
        ImGui::GetIO().AddMousePosEvent(state.virtualPos.x, state.virtualPos.y);
        return true;
    }

    void EndFrame(Pointer *pointer)
    {
        State &state       = GetState();
        ImGuiIO &io        = ImGui::GetIO();
        const bool focused = pointer != nullptr && pointer->HasKeyboardFocus();
        const bool want    = std::exchange(state.requested, false) && focused;

        if(want && !state.locked)
        {
            // Already relative: gameplay owns the cursor.
            if(!pointer->IsRelativeMouseMode() &&
               (pointer->SetRelativeMouseMode(true), pointer->IsRelativeMouseMode()))
            {
                state.locked     = true;
                state.origin     = io.MouseClickedPos[ImGuiMouseButton_Left];
                state.virtualPos = io.MousePos;
            }
        }
        else if(!want && state.locked)
        {
            state.locked = false;
            if(focused)
            {
                // In relative mode this only moves the stored position, where the cursor reappears.
                pointer->WarpMouse(state.origin.x, state.origin.y);
            }
            pointer->SetRelativeMouseMode(false);
            if(focused)
            {
                io.AddMousePosEvent(state.origin.x, state.origin.y);
            }
        }
    }
} // namespace FRIGGA_NAMESPACE::DragCursorLock
