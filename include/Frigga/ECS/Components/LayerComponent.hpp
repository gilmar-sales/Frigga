#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"

#include <Freyr/Freyr.hpp>

#include <string>

namespace FRIGGA_NAMESPACE
{

    /// Editor layer of a top-level entity; its descendants follow it (see SceneLayers.hpp).
    /// Organizes the Editor only: the game renders and simulates every layer.
    struct FRI_API LayerComponent
    {
        /// SceneLayer::name in Scene::GetLayers().
        std::string layer;
        /// Runtime state written by SceneLayers::Refresh; not serialized and false while playing.
        bool hidden = false;
    };

} // namespace FRIGGA_NAMESPACE
