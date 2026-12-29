#include "Frigga/Input/Input.hpp"

#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Freya/Events/EventManager.hpp>
#include <Freya/Events/Gamepad.hpp>
#include <Freya/Events/Keyboard.hpp>
#include <Freya/Events/Mouse.hpp>

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace FRIGGA_NAMESPACE
{

    Input::Input(const skr::Arc<fra::EventManager> &events,
                 const skr::Arc<SceneSimulationState> &simulation)
        : mEvents(events), mSimulation(simulation)
    {
        ResetToDefaults();
        subscribe();
    }

    Input::~Input() = default;

    void Input::subscribe()
    {
        if(!mEvents)
        {
            return;
        }

        mEvents->Subscribe<fra::KeyPressedEvent>([this](const fra::KeyPressedEvent &event) {
            mKeysDown.insert(event.key);
        });
        mEvents->Subscribe<fra::KeyReleasedEvent>([this](const fra::KeyReleasedEvent &event) {
            mKeysDown.erase(event.key);
        });
        mEvents->Subscribe<fra::MouseButtonPressedEvent>(
            [this](const fra::MouseButtonPressedEvent &event) { mMouseDown.insert(event.button); });
        mEvents->Subscribe<fra::MouseButtonReleasedEvent>(
            [this](const fra::MouseButtonReleasedEvent &event) { mMouseDown.erase(event.button); });
        mEvents->Subscribe<fra::GamepadButtonPressedEvent>(
            [this](const fra::GamepadButtonPressedEvent &event) {
                mGamepadDown.insert(event.button);
            });
        mEvents->Subscribe<fra::GamepadButtonReleasedEvent>(
            [this](const fra::GamepadButtonReleasedEvent &event) {
                mGamepadDown.erase(event.button);
            });
        mEvents->Subscribe<fra::GamepadAxisMotionEvent>(
            [this](const fra::GamepadAxisMotionEvent &event) {
                mGamepadAxes[event.axis] = static_cast<float>(event.value);
            });
        mEvents->Subscribe<fra::MouseMoveEvent>([this](const fra::MouseMoveEvent &event) {
            mMouseDeltaX += event.deltaX;
            mMouseDeltaY += event.deltaY;
        });
    }

    bool Input::IsDown(std::string_view action) const
    {
        const auto it = mActions.find(std::string(action));
        return it != mActions.end() && it->second.down;
    }

    bool Input::WasPressed(std::string_view action) const
    {
        const auto it = mActions.find(std::string(action));
        return it != mActions.end() && it->second.pressed;
    }

    bool Input::WasReleased(std::string_view action) const
    {
        const auto it = mActions.find(std::string(action));
        return it != mActions.end() && it->second.released;
    }

    bool Input::WasPressedThisTick(std::string_view action) const
    {
        if(!mSimulation)
        {
            return false;
        }
        const auto it = mPressedTick.find(std::string(action));
        return it != mPressedTick.end() && it->second == mSimulation->GetTick();
    }

    float Input::GetAxis(std::string_view axis) const
    {
        const auto it = mAxes.find(std::string(axis));
        return it != mAxes.end() ? it->second : 0.0f;
    }

    void Input::SetCursorLocked(bool locked)
    {
        mCursorLocked = locked;
    }

    void Input::ToggleCursorLocked()
    {
        mCursorLocked = !mCursorLocked;
    }

    void Input::BeginFrame(float deltaTime)
    {
        if(keyboardMouseAllowed() && ImGui::GetCurrentContext() != nullptr)
        {
            mMouseScroll += ImGui::GetIO().MouseWheel;
        }

        const float dt = std::max(deltaTime, 0.0f);
        const bool playing = mSimulation && mSimulation->IsPlaying();
        // The game's own pause keeps input alive, so its menu can read it.
        const bool editorPaused = mSimulation && mSimulation->IsPaused();

        if(!playing || editorPaused)
        {
            mCursorLocked = false;
            if(!playing)
            {
                mSimulatedFrames = 0;
            }
            for(auto &[name, state] : mActions)
            {
                state.pressed  = false;
                state.released = state.down;
                state.down     = false;
            }
            mPressedTick.clear();
            for(const auto &[name, binding] : mMap.axes)
            {
                (void)binding;
                mAxes[name] = 0.0f;
            }
            mMouseDeltaX = 0.0f;
            mMouseDeltaY = 0.0f;
            mMouseScroll = 0.0f;
            return;
        }

        const bool simulated = mSimulatedFrames > 0;
        for(const auto &[name, binding] : mMap.actions)
        {
            const bool raw =
                evaluateAction(binding) || (simulated && mSimulatedActions.contains(name));
            auto &state    = mActions[name];
            state.pressed  = raw && !state.down;
            state.released = !raw && state.down;
            state.down     = raw;
            if(state.pressed)
            {
                // The next tick to run is the first one that can read this press.
                mPressedTick[name] = mSimulation->GetTick();
            }
        }

        for(const auto &[name, binding] : mMap.axes)
        {
            mAxes[name] = evaluateAxis(binding, dt);
        }

        if(simulated)
        {
            for(const auto &[name, value] : mSimulatedAxes)
            {
                mAxes[name] = value;
            }
            --mSimulatedFrames;
        }

        mMouseDeltaX = 0.0f;
        mMouseDeltaY = 0.0f;
        mMouseScroll = 0.0f;
    }

    void Input::LoadBindings(const InputMap &map)
    {
        mMap = map;
        const auto defaults = MakeDefaultInputMap();
        for(const auto &[name, binding] : defaults.actions)
        {
            if(!mMap.actions.contains(name))
            {
                mMap.actions.emplace(name, binding);
            }
        }
        for(const auto &[name, binding] : defaults.axes)
        {
            if(!mMap.axes.contains(name))
            {
                mMap.axes.emplace(name, binding);
            }
        }
        mActions.clear();
        mAxes.clear();
        for(const auto &[name, binding] : mMap.actions)
        {
            (void)binding;
            mActions[name] = {};
        }
        for(const auto &[name, binding] : mMap.axes)
        {
            (void)binding;
            mAxes[name] = 0.0f;
        }
    }

    void Input::ResetToDefaults()
    {
        LoadBindings(MakeDefaultInputMap());
    }

    void Input::InjectKey(fra::KeyCode key, bool down)
    {
        if(down)
        {
            mKeysDown.insert(key);
        }
        else
        {
            mKeysDown.erase(key);
        }
    }

    void Input::InjectMouseButton(fra::MouseButton button, bool down)
    {
        if(down)
        {
            mMouseDown.insert(button);
        }
        else
        {
            mMouseDown.erase(button);
        }
    }

    void Input::InjectGamepadButton(fra::GamepadButton button, bool down)
    {
        if(down)
        {
            mGamepadDown.insert(button);
        }
        else
        {
            mGamepadDown.erase(button);
        }
    }

    void Input::InjectGamepadAxis(fra::GamepadAxis axis, float value)
    {
        mGamepadAxes[axis] = value;
    }

    void Input::InjectMouseDelta(float deltaX, float deltaY)
    {
        mMouseDeltaX += deltaX;
        mMouseDeltaY += deltaY;
    }

    void Input::InjectMouseScroll(float scroll)
    {
        mMouseScroll += scroll;
    }

    void Input::Simulate(std::unordered_map<std::string, float> axes,
                         std::unordered_set<std::string> actions, std::uint32_t frames)
    {
        mSimulatedAxes    = std::move(axes);
        mSimulatedActions = std::move(actions);
        mSimulatedFrames  = frames;
    }

    std::uint32_t Input::GetSimulatedFramesLeft() const
    {
        return mSimulatedFrames;
    }

    bool Input::keyboardMouseAllowed() const
    {
        if(mGameplayViewportHovered)
        {
            return true;
        }

        if(ImGui::GetCurrentContext() == nullptr)
        {
            return true;
        }

        const ImGuiIO &io = ImGui::GetIO();
        if(io.WantCaptureKeyboard || io.WantCaptureMouse)
        {
            return false;
        }
        return true;
    }

    bool Input::isKeyDown(fra::KeyCode key) const
    {
        return mKeysDown.contains(key);
    }

    bool Input::isMouseDown(fra::MouseButton button) const
    {
        return mMouseDown.contains(button);
    }

    bool Input::isGamepadDown(fra::GamepadButton button) const
    {
        return mGamepadDown.contains(button);
    }

    float Input::gamepadAxisValue(fra::GamepadAxis axis) const
    {
        const auto it = mGamepadAxes.find(axis);
        return it != mGamepadAxes.end() ? it->second : 0.0f;
    }

    bool Input::evaluateAction(const InputActionBinding &binding) const
    {
        const bool allowKm = keyboardMouseAllowed();
        if(allowKm)
        {
            for(const auto key : binding.keys)
            {
                if(isKeyDown(key))
                {
                    return true;
                }
            }
            for(const auto button : binding.mouseButtons)
            {
                if(isMouseDown(button))
                {
                    return true;
                }
            }
        }

        for(const auto button : binding.gamepadButtons)
        {
            if(isGamepadDown(button))
            {
                return true;
            }
        }
        return false;
    }

    float Input::mouseAxisValue(MouseMotionAxis axis) const
    {
        switch(axis)
        {
        case MouseMotionAxis::DeltaX:
            return mMouseDeltaX;
        case MouseMotionAxis::DeltaY:
            return mMouseDeltaY;
        case MouseMotionAxis::Scroll:
            return mMouseScroll;
        }
        return 0.0f;
    }

    float Input::evaluateAxis(const InputAxisBinding &binding, float deltaTime) const
    {
        float analog = 0.0f;
        const bool allowKm = keyboardMouseAllowed();
        if(allowKm)
        {
            bool neg = false;
            bool pos = false;
            for(const auto key : binding.negativeKeys)
            {
                neg = neg || isKeyDown(key);
            }
            for(const auto key : binding.positiveKeys)
            {
                pos = pos || isKeyDown(key);
            }
            if(pos)
            {
                analog += 1.0f;
            }
            if(neg)
            {
                analog -= 1.0f;
            }
        }

        if(binding.gamepadAxis)
        {
            float stick = gamepadAxisValue(*binding.gamepadAxis);
            if(binding.invertGamepad)
            {
                stick = -stick;
            }
            if(std::abs(stick) < binding.deadzone)
            {
                stick = 0.0f;
            }
            if(std::abs(stick) > std::abs(analog))
            {
                analog = stick;
            }
        }

        analog = std::clamp(analog, -1.0f, 1.0f) * binding.scale;

        float mouse = 0.0f;
        if(binding.mouseAxis && allowKm)
        {
            mouse = mouseAxisValue(*binding.mouseAxis);
            if(binding.invertMouse)
            {
                mouse = -mouse;
            }
            mouse *= binding.mouseScale;
        }

        if(binding.mouseAxis)
        {
            // Stick/keys are rates (units/sec); mouse is a per-frame delta.
            return analog * deltaTime + mouse;
        }

        return std::clamp(analog, -1.0f, 1.0f);
    }

} // namespace FRIGGA_NAMESPACE
