#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Input/InputMap.hpp"

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace FRIGGA_NAMESPACE
{

    [[nodiscard]] FRI_API std::optional<fra::KeyCode> ParseKeyName(std::string_view name);
    [[nodiscard]] FRI_API std::optional<fra::MouseButton> ParseMouseButtonName(std::string_view name);
    [[nodiscard]] FRI_API std::optional<fra::GamepadButton> ParseGamepadButtonName(std::string_view name);
    [[nodiscard]] FRI_API std::optional<fra::GamepadAxis> ParseGamepadAxisName(std::string_view name);
    [[nodiscard]] FRI_API std::optional<MouseMotionAxis> ParseMouseAxisName(std::string_view name);

    [[nodiscard]] FRI_API std::string_view KeyName(fra::KeyCode key);
    [[nodiscard]] FRI_API std::string_view MouseButtonName(fra::MouseButton button);
    [[nodiscard]] FRI_API std::string_view GamepadButtonName(fra::GamepadButton button);
    [[nodiscard]] FRI_API std::string_view GamepadAxisName(fra::GamepadAxis axis);
    [[nodiscard]] FRI_API std::string_view MouseAxisName(MouseMotionAxis axis);

    /// Ordered labels for editor combos (same tokens as JSON).
    [[nodiscard]] FRI_API std::span<const std::string_view> KnownKeyNames();
    [[nodiscard]] FRI_API std::span<const std::string_view> KnownMouseButtonNames();
    [[nodiscard]] FRI_API std::span<const std::string_view> KnownGamepadButtonNames();
    [[nodiscard]] FRI_API std::span<const std::string_view> KnownGamepadAxisNames();
    [[nodiscard]] FRI_API std::span<const std::string_view> KnownMouseAxisNames();

    [[nodiscard]] FRI_API std::string SerializeInputMap(const InputMap &map);
    [[nodiscard]] FRI_API bool ParseInputMap(std::string_view json, InputMap &out, std::string *error = nullptr);
    [[nodiscard]] FRI_API bool LoadInputMapFile(const std::filesystem::path &path, InputMap &out,
                                        std::string *error = nullptr);
    [[nodiscard]] FRI_API bool SaveInputMapFile(const std::filesystem::path &path, const InputMap &map,
                                        std::string *error = nullptr);

} // namespace FRIGGA_NAMESPACE
