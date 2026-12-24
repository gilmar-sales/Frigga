#pragma once

#include <Frigga/Frigga.hpp>

namespace fg
{
    /// The play window while "Play in New Window" is running. The game is rendered once, by the
    /// Editor's main renderer at this window's size, and mirrored there; the Gameplay panel reads
    /// this to stop presenting it and to take the pointer from the window instead.
    struct PlayWindowOutput
    {
        skr::Arc<fra::Window> window;

        [[nodiscard]] bool IsActive() const
        {
            return window && window->IsRunning();
        }
    };
} // namespace fg
