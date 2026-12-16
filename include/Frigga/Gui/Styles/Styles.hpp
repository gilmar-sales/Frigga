#pragma once

#include <imgui.h>

#include <Frigga/Export.hpp>
#include <Frigga/Macro.hpp>

namespace FRIGGA_NAMESPACE {

/// 0xRRGGBB → ImVec4, so palettes can be written as the hex values they came from.
inline constexpr ImVec4 StyleHex(unsigned int rgb, float alpha = 1.0f)
{
    return ImVec4(static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
                  static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
                  static_cast<float>(rgb & 0xFF) / 255.0f, alpha);
}

FRI_API void StyleModernMetrics(ImGuiStyle *dst = nullptr);
FRI_API void StylePhantomLight(ImGuiStyle *dst = nullptr);
FRI_API void StylePhantomDark(ImGuiStyle *dst = nullptr);

}
