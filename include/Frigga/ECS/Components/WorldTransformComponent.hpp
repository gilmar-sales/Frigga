#pragma once

#include <Frigga/Export.hpp>

#include <Frigga/Macro.hpp>

#include <Freyr/Freyr.hpp>
#include <Freya/Math/Math.hpp>

namespace FRIGGA_NAMESPACE
{

    /// World matrix derived from TransformComponent through the Freyr hierarchy (PostUpdate).
    /// Read-only for gameplay code: write TransformComponent (or TransformUtil::SetWorld*).
    struct FRI_API WorldTransformComponent
    {
        fra::Mat4 matrix{1.0f};
    };

} // namespace FRIGGA_NAMESPACE
