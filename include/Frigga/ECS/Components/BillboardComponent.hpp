#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"

#include <Freya/Core/BillboardDraw.hpp>
#include <Freyr/Freyr.hpp>

#include <cstdint>
#include <optional>

namespace FRIGGA_NAMESPACE
{

    /// Camera-facing quad submitted to Freya's BillboardDraw each frame.
    struct FRI_API BillboardComponent
    {
        fra::Vec2 size{1.0f, 1.0f};
        fra::Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
        fra::Vec4 uvRect{0.0f, 0.0f, 1.0f, 1.0f};
        std::optional<std::uint32_t> textureId;
        fra::BillboardAlign align = fra::BillboardAlign::Screen;
        fra::BillboardBlend blend = fra::BillboardBlend::Alpha;
        fra::BillboardLayer layer = fra::BillboardLayer::Vfx;
        bool depthTest            = true;
        bool sdf                  = false;
        float clipMax             = 1.0f;
        fra::Vec2 localOffset{0.0f, 0.0f};
    };

} // namespace FRIGGA_NAMESPACE
