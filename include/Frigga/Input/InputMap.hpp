#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"

#ifndef FREYA_NAMESPACE
#    define FREYA_NAMESPACE fra
#endif

#include <cstdint>
#include <type_traits>

#include <Freya/Events/Gamepad.hpp>
#include <Freya/Events/KeyCode.hpp>
#include <Freya/Events/Mouse.hpp>

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    struct FRI_API InputActionBinding
    {
        std::vector<fra::KeyCode> keys;
        std::vector<fra::MouseButton> mouseButtons;
        std::vector<fra::GamepadButton> gamepadButtons;
    };

    enum class MouseMotionAxis : std::uint8_t
    {
        DeltaX = 0,
        DeltaY,
        Scroll,
    };

    struct FRI_API InputAxisBinding
    {
        std::vector<fra::KeyCode> negativeKeys;
        std::vector<fra::KeyCode> positiveKeys;
        std::optional<fra::GamepadAxis> gamepadAxis;
        std::optional<MouseMotionAxis> mouseAxis;
        float deadzone = 0.15f;
        float scale    = 1.0f;
        float mouseScale = 1.0f;
        bool invertGamepad = false;
        bool invertMouse   = false;
    };

    struct FRI_API InputMap
    {
        int version = 1;
        std::unordered_map<std::string, InputActionBinding> actions;
        std::unordered_map<std::string, InputAxisBinding> axes;
    };

    [[nodiscard]] FRI_API InputMap MakeDefaultInputMap();

} // namespace FRIGGA_NAMESPACE
