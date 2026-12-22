#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"

#include <Freya/Core/BillboardDraw.hpp>
#include <Freyr/Freyr.hpp>

#include <Freya/Math/Math.hpp>

namespace FRIGGA_NAMESPACE
{

    struct FRI_API HealthBarComponent
    {
        float fill   = 1.0f;
        float width  = 0.85f;
        float height = 0.08f;
        fra::Vec3 offset{0.0f, 1.25f, 0.0f};
        fra::Vec4 background{0.08f, 0.08f, 0.08f, 0.85f};
        fra::Vec4 foreground{0.25f, 0.85f, 0.35f, 1.0f};
        fra::BillboardAlign align = fra::BillboardAlign::Cylindrical;
    };

} // namespace FRIGGA_NAMESPACE
