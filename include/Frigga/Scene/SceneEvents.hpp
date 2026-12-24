#pragma once

#include <Frigga/Export.hpp>

#include <Frigga/Macro.hpp>

#include <Freyr/Freyr.hpp>

#include <filesystem>

namespace FRIGGA_NAMESPACE
{
    /// Sent before every entity of the scene is destroyed: opening or switching scenes, and Stop,
    /// which recreates the edit scene. Entity ids are recycled, so systems that keep ids or other
    /// per-scene state between frames must drop them here.
    ///
    /// Listen with `registry->AddEventListener<fg::SceneUnloading>(...)` and keep the returned
    /// handle. Both events are sent on the main thread with no system running.
    struct FRI_API SceneUnloading: fr::Event
    {
        /// File of the scene being unloaded; empty when it was never saved.
        std::filesystem::path scene;
    };

    /// Sent once the new entities exist. After a SceneLoader switch their physics bodies do too.
    struct FRI_API SceneLoaded: fr::Event
    {
        std::filesystem::path scene;
    };
} // namespace FRIGGA_NAMESPACE
