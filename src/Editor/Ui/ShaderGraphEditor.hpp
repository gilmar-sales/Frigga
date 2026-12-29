#pragma once

#include "Editor/AnimGraph/AnimGraphGeometry.hpp"

struct ShaderGraph;
namespace FRIGGA_NAMESPACE
{
    struct MaterialParameterCollection;
}

/// Canvas state kept between frames. Reset it when another document is loaded.
struct ShaderGraphCanvas
{
    enum class Mode
    {
        Idle,
        Pan,
        Move,
        Link
    };

    animgraph::View view;
    Mode mode    = Mode::Idle;
    int selected = -1;
    /// Source node of the link being dragged.
    int linkFrom = -1;
    animgraph::Vec2 addAt;
    bool framed = false;
};

/// Returns true when the graph changed. globalsChanged reports edits to the project's globals.
bool DrawShaderGraphEditor(ShaderGraph &graph, ShaderGraphCanvas &canvas,
                           fg::MaterialParameterCollection &globals, bool &globalsChanged);
