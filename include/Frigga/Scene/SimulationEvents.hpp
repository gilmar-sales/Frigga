#pragma once

#include <Frigga/Export.hpp>

#include <Frigga/Macro.hpp>

#include <Freyr/Freyr.hpp>

#include <cstdint>

namespace FRIGGA_NAMESPACE
{
    /// Sent once a play session has started: physics bodies exist and IsPlaying() is true.
    /// Not sent by Pause, Resume, Step, a repeated Play or a scene switch.
    ///
    /// Listen with `registry->AddEventListener<fg::PlayStarted>(...)` and keep the returned
    /// handle. Events report changes, not state: a system created or a module loaded after Play
    /// started does not get this one, so read SceneSimulationState::IsPlaying() for the initial
    /// value. Both events are sent on the main thread with no system running.
    struct FRI_API PlayStarted: fr::Event
    {
        std::uint64_t session = 0; ///< SceneSimulationState::PlaySession()
    };

    /// Sent once Stop has restored the edit scene and IsPlaying() is false. Closing the
    /// application during Play does not stop the session first, so it may never be sent.
    struct FRI_API PlayStopped: fr::Event
    {
        std::uint64_t session = 0; ///< SceneSimulationState::PlaySession()
    };
} // namespace FRIGGA_NAMESPACE
