#pragma once

#include "AnimGraphContext.hpp"

namespace animgraph::ui
{
    /// The command row above the canvas; wraps at narrow widths.
    void DrawToolbar(Context &ctx);
    /// The add, context, problem and confirmation popups. Call at the root of the window.
    void DrawPopups(Context &ctx);
} // namespace animgraph::ui
