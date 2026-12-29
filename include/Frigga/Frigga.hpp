#pragma once

#include <Frigga/Export.hpp>

#include <Freya/Freya.hpp>
#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

#include "Frigga/Animation/AnimationController.hpp"
#include "Frigga/Asset/AssetRegistry.hpp"
#include "Frigga/Audio/AudioController.hpp"
#include "Frigga/ECS/Components/NavigationComponents.hpp"
#include "Frigga/ECS/Components/CharacterComponent.hpp"
#include "Frigga/ECS/Components/PhysicsJointComponent.hpp"
#include "Frigga/Navigation/NavigationController.hpp"
#include "Frigga/Core/AbstractApplication.hpp"

namespace FRIGGA_NAMESPACE
{

    class FRI_API FriggaExtension final: public skr::IExtension
    {
        void Attach(skr::ApplicationBuilder &applicationBuilder) override;
        void ConfigureServices(skr::ServiceCollection &services) override;
    };

} // namespace FRIGGA_NAMESPACE
