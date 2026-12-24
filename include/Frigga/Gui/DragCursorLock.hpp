#pragma once

#include <Frigga/Export.hpp>

union SDL_Event;

/// Hides and locks the OS cursor while an ImGui drag field is being dragged, so the edit is not
/// limited by the window or screen edges. The cursor comes back where the drag started.
namespace FRIGGA_NAMESPACE::DragCursorLock
{
    /// What the lock needs from the window that owns the ImGui context.
    class Pointer
    {
      public:
        virtual ~Pointer() = default;

        [[nodiscard]] virtual bool HasKeyboardFocus() const    = 0;
        [[nodiscard]] virtual bool IsRelativeMouseMode() const = 0;
        virtual void SetRelativeMouseMode(bool enabled)        = 0;
        virtual void WarpMouse(float x, float y)               = 0;
    };

    /// Call every frame right after a DragFloat/DragInt widget. Only a mouse drag locks; typing a
    /// value into the field (double click or Ctrl+click) does not.
    FRI_API void HoldForLastItem();

    /// Feeds ImGui an unbounded position while locked (SDL clamps its own to the window).
    /// Returns true when the event was consumed.
    FRI_API bool ProcessEvent(const SDL_Event &event);

    /// Applies this frame's request. The lock is dropped as soon as no widget holds it, which
    /// also covers the field disappearing mid-drag, or when the window loses focus.
    FRI_API void EndFrame(Pointer *pointer);
} // namespace FRIGGA_NAMESPACE::DragCursorLock
