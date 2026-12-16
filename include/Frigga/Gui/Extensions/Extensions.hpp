#pragma once

#include <Frigga/Export.hpp>

#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui.h>
#include <imgui_internal.h>

namespace FRIGGA_NAMESPACE {

FRI_API void ToggleButton(const char *str_id = nullptr, bool *v = nullptr);

}
