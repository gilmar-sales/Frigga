#include <Frigga/Gui/DragCursorLock.hpp>

#include <SDL3/SDL.h>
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

    void EndFrame(SDL_Window *window)
    {
        State &state       = GetState();
        ImGuiIO &io        = ImGui::GetIO();
        const bool focused = window != nullptr && SDL_GetKeyboardFocus() == window;
        const bool want    = std::exchange(state.requested, false) && focused;

        if(want && !state.locked)
        {
            // Already relative: gameplay owns the cursor.
            if(!SDL_GetWindowRelativeMouseMode(window) &&
               SDL_SetWindowRelativeMouseMode(window, true))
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
                // In relative mode this only moves SDL's position, where the cursor reappears.
                SDL_WarpMouseInWindow(window, state.origin.x, state.origin.y);
            }
            SDL_SetWindowRelativeMouseMode(window, false);
            if(focused)
            {
                io.AddMousePosEvent(state.origin.x, state.origin.y);
            }
        }
    }
} // namespace FRIGGA_NAMESPACE::DragCursorLock
