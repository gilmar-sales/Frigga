#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"
#include "Frigga/Input/InputMap.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

#ifndef FREYA_NAMESPACE
#    define FREYA_NAMESPACE fra
#endif

namespace FREYA_NAMESPACE
{
    class EventManager;
}

namespace FRIGGA_NAMESPACE
{
    class SceneSimulationState;

    class FRI_API Input
    {
      public:
        Input(const skr::Arc<fra::EventManager> &events,
              const skr::Arc<SceneSimulationState> &simulation);
        ~Input();

        Input(const Input &)            = delete;
        Input &operator=(const Input &) = delete;

        [[nodiscard]] bool IsDown(std::string_view action) const;
        [[nodiscard]] bool WasPressed(std::string_view action) const;
        [[nodiscard]] bool WasReleased(std::string_view action) const;
        /// Press edge for code in the Simulation pipeline, where WasPressed (per rendered frame)
        /// is lost on frames without a tick and repeated on frames with two. True during exactly
        /// one tick: the first that runs after the press. Read it in PreUpdate or Update.
        [[nodiscard]] bool WasPressedThisTick(std::string_view action) const;
        [[nodiscard]] float GetAxis(std::string_view axis) const;

        /// Recompute action edges + axes for this frame (call before Freyr Update).
        void BeginFrame(float deltaTime = 1.0f / 60.0f);

        void LoadBindings(const InputMap &map);
        void ResetToDefaults();

        void SetGameplayViewportHovered(bool hovered)
        {
            mGameplayViewportHovered = hovered;
        }

        /// Relative mouse / cursor lock for gameplay cameras (published Runtime + Editor).
        void SetCursorLocked(bool locked);
        void ToggleCursorLocked();
        [[nodiscard]] bool IsCursorLocked() const
        {
            return mCursorLocked;
        }

        /// Test / tooling: inject device state without SDL.
        void InjectKey(fra::KeyCode key, bool down);
        void InjectMouseButton(fra::MouseButton button, bool down);
        void InjectGamepadButton(fra::GamepadButton button, bool down);
        void InjectGamepadAxis(fra::GamepadAxis axis, float value);
        void InjectMouseDelta(float deltaX, float deltaY);
        void InjectMouseScroll(float scroll);

        /// Tooling: for the next `frames` running frames, hold `actions` down and make GetAxis
        /// return `axes`, whatever the devices and the viewport focus say. Replaces a previous
        /// simulation; zero frames cancels it. Ends when play stops.
        void Simulate(std::unordered_map<std::string, float> axes,
                      std::unordered_set<std::string> actions, std::uint32_t frames);
        [[nodiscard]] std::uint32_t GetSimulatedFramesLeft() const;

        [[nodiscard]] const InputMap &GetBindings() const
        {
            return mMap;
        }

      private:
        struct FRI_API EnumHash
        {
            template <typename E>
            std::size_t operator()(E value) const noexcept
            {
                return static_cast<std::size_t>(value);
            }
        };

        struct FRI_API ActionFrame
        {
            bool down     = false;
            bool pressed  = false;
            bool released = false;
        };

        void subscribe();
        [[nodiscard]] bool keyboardMouseAllowed() const;
        [[nodiscard]] bool evaluateAction(const InputActionBinding &binding) const;
        [[nodiscard]] float evaluateAxis(const InputAxisBinding &binding, float deltaTime) const;
        [[nodiscard]] bool isKeyDown(fra::KeyCode key) const;
        [[nodiscard]] bool isMouseDown(fra::MouseButton button) const;
        [[nodiscard]] bool isGamepadDown(fra::GamepadButton button) const;
        [[nodiscard]] float gamepadAxisValue(fra::GamepadAxis axis) const;
        [[nodiscard]] float mouseAxisValue(MouseMotionAxis axis) const;

        skr::Arc<fra::EventManager> mEvents;
        skr::Arc<SceneSimulationState> mSimulation;
        InputMap mMap {};

        std::unordered_set<fra::KeyCode, EnumHash> mKeysDown;
        std::unordered_set<fra::MouseButton, EnumHash> mMouseDown;
        std::unordered_set<fra::GamepadButton, EnumHash> mGamepadDown;
        std::unordered_map<fra::GamepadAxis, float, EnumHash> mGamepadAxes;

        std::unordered_map<std::string, ActionFrame> mActions;
        std::unordered_map<std::string, float> mAxes;

        float mMouseDeltaX = 0.0f;
        float mMouseDeltaY = 0.0f;
        float mMouseScroll = 0.0f;

        bool mGameplayViewportHovered = false;
        bool mCursorLocked            = false;

        // Keep last: gameplay modules inline accessors of the members above.
        std::unordered_map<std::string, float> mSimulatedAxes;
        std::unordered_set<std::string> mSimulatedActions;
        std::uint32_t mSimulatedFrames = 0;
        /// Tick each action's latest press belongs to.
        std::unordered_map<std::string, std::uint64_t> mPressedTick;
    };

} // namespace FRIGGA_NAMESPACE
