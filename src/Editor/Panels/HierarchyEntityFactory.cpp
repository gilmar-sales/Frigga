#include <Frigga/ECS/Components/NavigationComponents.hpp>
#include <Frigga/ECS/Components/PhysicsJointComponent.hpp>
#include "HierarchyLayer.hpp"
#include "Editor/Theme/Carbon.hpp"
#include <Frigga/Scene/SceneEvents.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>

#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/App/DockLayout.hpp"
#include "Editor/Panels/ResourcesLayer.hpp"
#include "Editor/Preferences/PreferencesStore.hpp"
#include "Editor/Ui/AudioComponentInspector.hpp"
#include "Editor/Ui/ComponentClipboard.hpp"
#include "Editor/Ui/FontPicker.hpp"
#include "Editor/Ui/MaterialInspector.hpp"
#include "Editor/Theme/UiScale.hpp"
#include "Frigga/Asset/FreyaHandles.hpp"
#include "Frigga/ECS/Components/AnimatorComponent.hpp"
#include "Frigga/ECS/Components/AudioSourceComponent.hpp"
#include "Frigga/ECS/Components/BillboardComponent.hpp"
#include "Frigga/ECS/Components/TerrainComponent.hpp"
#include "Frigga/ECS/Components/BillboardTextComponent.hpp"
#include "Frigga/ECS/Components/CameraComponent.hpp"
#include "Frigga/ECS/Components/EntityRef.hpp"
#include "Frigga/ECS/Components/PostProcessComponent.hpp"
#include "Frigga/ECS/Components/HealthBarComponent.hpp"
#include "Frigga/ECS/Components/LightComponent.hpp"
#include "Frigga/ECS/Components/MaterialComponent.hpp"
#include "Frigga/ECS/Components/MeshComponent.hpp"
#include "Frigga/ECS/Components/NameComponent.hpp"
#include "Frigga/ECS/Components/ParticleEmitterComponent.hpp"
#include "Frigga/ECS/Components/PrefabComponent.hpp"
#include "Frigga/ECS/Components/RigidBodyComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/Components/UserDataComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"
#include "Frigga/Gui/DragCursorLock.hpp"
#include "Frigga/Module/FriComponentInspector.hpp"
#include "Frigga/Module/GameplayTypeIds.hpp"
#include "Frigga/Rendering/PostProcessCatalog.hpp"
#include "Frigga/Scene/Prefab.hpp"
#include "Frigga/Scene/SceneSerializer.hpp"


#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <format>
#include <imgui.h>
#include <map>
#include <sstream>
#include <system_error>
#include <utility>
#include <vector>

namespace
{
    constexpr std::string_view kThirdPersonCameraTypeId   = fg::kThirdPersonCameraTypeId;
    constexpr std::string_view kCharacterControllerTypeId = fg::kCharacterControllerTypeId;

    fra::Quat LookDown()
    {
        return fra::LookRotation(fra::Vec3{0.0f, -1.0f, 0.0f}, fra::Vec3{0.0f, 0.0f, 1.0f});
    }

    /// Adds @p value unless @p entity already has a T.
    template <typename T>
    void ensureComponent(fr::Registry &registry, fr::Entity entity, T value = {})
    {
        if(!registry.HasComponent<T>(entity))
        {
            registry.AddComponents(entity, value);
        }
    }
} // namespace

fg::LightComponent HierarchyLayer::makeDefaultLight(fra::LightType type)
{
    fg::LightComponent light{.type = type};
    switch(type)
    {
    case fra::LightType::Point:
        light.intensity   = 15.0f;
        light.radius      = 30.0f;
        light.castShadows = true;
        break;
    case fra::LightType::Directional:
        light.intensity   = 0.8f;
        light.castShadows = true;
        break;
    case fra::LightType::Spot:
        light.intensity         = 12.0f;
        light.radius            = 40.0f;
        light.innerAngleDegrees = 18.0f;
        light.outerAngleDegrees = 28.0f;
        light.castShadows       = true;
        break;
    case fra::LightType::Area:
        light.intensity  = 3.0f;
        light.color      = {1.0f, 0.95f, 0.9f};
        light.halfWidth  = 0.8f;
        light.halfHeight = 0.8f;
        break;
    }
    return light;
}

fg::TransformComponent HierarchyLayer::makeDefaultLightTransform(fra::LightType type)
{
    switch(type)
    {
    case fra::LightType::Point:
        return fg::TransformComponent{
            .position = {2.0f, 3.0f, 2.0f},
              .scale = {1.0f, 1.0f, 1.0f},
              .rotation = LookDown()
        };
    case fra::LightType::Directional: {
        const fra::Vec3 dir = fra::Normalize(fra::Vec3{-0.4f, -1.0f, -0.3f});
        return fg::TransformComponent{
            .position = {0.0f, 4.0f, 0.0f},
            .scale    = {1.0f, 1.0f, 1.0f},
            .rotation = fra::LookRotation(dir, fra::Vec3{0.0f, 1.0f, 0.0f}
              )
        };
    }
    case fra::LightType::Spot: {
        const fra::Vec3 position{2.0f, 4.0f, 2.0f};
        const fra::Vec3 dir = fra::Normalize(fra::Vec3{0.0f, 0.0f, 0.0f} - position);
        return fg::TransformComponent{
            .position = position,
            .scale    = {1.0f, 1.0f, 1.0f},
            .rotation = fra::LookRotation(dir, fra::Vec3{0.0f, 1.0f, 0.0f}
                 )
        };
    }
    case fra::LightType::Area:
        return fg::TransformComponent{
            .position = {0.0f, 3.5f, 0.0f},
              .scale = {1.0f, 1.0f, 1.0f},
              .rotation = LookDown()
        };
    }
    return fg::TransformComponent{
        .position = {0.0f, 3.0f, 0.0f},
          .scale = {1.0f, 1.0f, 1.0f},
          .rotation = LookDown()
    };
}

fg::RigidBodyComponent HierarchyLayer::makeDefaultRigidBody(fr::Entity entity) const
{
    fg::RigidBodyComponent rigidBody{};
    mRegistry->TryGetComponents<fg::MeshComponent>(entity, [&](fg::MeshComponent &mesh) {
        fg::PrimitiveType primitive = fg::PrimitiveType::Cube;
        if(!mPrimitives->TryFindPrimitive(mesh.meshId, primitive))
        {
            return;
        }

        switch(primitive)
        {
        case fg::PrimitiveType::Cube:
            rigidBody.shape = fg::ColliderShape::Box;
            break;
        case fg::PrimitiveType::Sphere:
            rigidBody.shape  = fg::ColliderShape::Sphere;
            rigidBody.radius = 0.5f;
            break;
        case fg::PrimitiveType::Capsule:
            rigidBody.shape  = fg::ColliderShape::Capsule;
            rigidBody.radius = 0.5f;
            rigidBody.height = 1.0f;
            break;
        case fg::PrimitiveType::Cylinder:
        case fg::PrimitiveType::Cone:
        case fg::PrimitiveType::Plane:
        case fg::PrimitiveType::Quad:
        case fg::PrimitiveType::Count:
            // Use mesh hull so scale matches the rendered primitive (Plane is 10x10, not 1x1).
            rigidBody.shape = fg::ColliderShape::Mesh;
            break;
        }
    });
    return rigidBody;
}

fg::RigidBodyComponent HierarchyLayer::makeDefaultCharacterRigidBody() const
{
    fg::RigidBodyComponent rigidBody{};
    rigidBody.motion            = fg::BodyMotionType::Dynamic;
    rigidBody.shape             = fg::ColliderShape::Capsule;
    rigidBody.radius            = 0.5f;
    rigidBody.height            = 1.0f;
    rigidBody.mass              = 70.0f;
    rigidBody.collisionLayer    = 1;
    rigidBody.collideWithLayers = 0xffff;
    return rigidBody;
}

void HierarchyLayer::ensureCharacterRigidBody(fr::Entity entity)
{
    if(!mRegistry->HasComponent<fg::RigidBodyComponent>(entity))
    {
        mRegistry->AddComponents(entity, makeDefaultCharacterRigidBody());
        fg::TransformUtil::Flush(*mRegistry);
        return;
    }

    mRegistry->TryGetComponents<fg::RigidBodyComponent>(entity, [&](fg::RigidBodyComponent &rb) {
        rb.motion = fg::BodyMotionType::Dynamic;
        if(rb.shape != fg::ColliderShape::Capsule && rb.shape != fg::ColliderShape::Sphere &&
           rb.shape != fg::ColliderShape::Box)
        {
            rb.shape  = fg::ColliderShape::Capsule;
            rb.radius = rb.radius > 0.0f ? rb.radius : 0.5f;
            rb.height = rb.height > 0.0f ? rb.height : 1.0f;
        }
        if(rb.mass <= 0.0f)
        {
            rb.mass = 70.0f;
        }
    });
}

void HierarchyLayer::createEmptyEntity()
{
    if(mSimulation->IsPlaying())
    {
        return;
    }

    mRegistry->CreateEntity(
        [this](auto entity, fg::NameComponent &name) {
            std::stringstream entity_name;
            entity_name << "Empty(" << entity << ")";
            name.name = entity_name.str();
            recordCreated(entity);
            parentNewEntity(entity);
        },
        fg::NameComponent{});
}

void HierarchyLayer::createPrimitiveEntity(fg::PrimitiveType type)
{
    if(mSimulation->IsPlaying())
    {
        return;
    }

    const auto *displayName = fg::PrimitiveMeshFactory::GetDisplayName(type);
    const auto meshId       = mPrimitives->GetMesh(type);
    const auto materialId   = mPrimitives->GetDefaultMaterial();

    const auto entity = mRegistry->CreateEntity(
        fg::NameComponent{.name = displayName}, fg::TransformComponent{},
        fg::MeshComponent{.meshId = meshId}, fg::MaterialComponent{.materialId = materialId});
    recordCreated(entity);
    parentNewEntity(entity);
}

void HierarchyLayer::createCameraEntity()
{
    if(mSimulation->IsPlaying())
    {
        return;
    }

    const auto entity = mRegistry->CreateEntity(
        fg::NameComponent{
            .name = "Camera"
    },
        fg::TransformComponent{.position = {0.0f, 1.5f, -5.0f}}, fg::CameraComponent{});
    recordCreated(entity);
    parentNewEntity(entity);
}

void HierarchyLayer::createAudioSourceEntity()
{
    if(mSimulation->IsPlaying())
    {
        return;
    }

    const auto entity =
        mRegistry->CreateEntity(fg::NameComponent{.name = "Audio Source"}, fg::TransformComponent{},
                                fg::AudioSourceComponent{});
    recordCreated(entity);
    parentNewEntity(entity);
}

void HierarchyLayer::createAudioListenerEntity()
{
    if(mSimulation->IsPlaying())
    {
        return;
    }

    const auto entity =
        mRegistry->CreateEntity(fg::NameComponent{.name = "Audio Listener"},
                                fg::TransformComponent{}, fg::AudioListenerComponent{});
    recordCreated(entity);
    parentNewEntity(entity);
}

void HierarchyLayer::createAudioZoneEntity()
{
    if(mSimulation->IsPlaying())
    {
        return;
    }

    const auto entity = mRegistry->CreateEntity(fg::NameComponent{.name = "Audio Zone"},
                                                fg::TransformComponent{}, fg::AudioZoneComponent{});
    recordCreated(entity);
    parentNewEntity(entity);
}

void HierarchyLayer::createLightEntity(fra::LightType type)
{
    if(mSimulation->IsPlaying())
    {
        return;
    }

    const auto entity =
        mRegistry->CreateEntity(fg::NameComponent{.name = getLightDisplayName(type)},
                                makeDefaultLightTransform(type), makeDefaultLight(type));
    recordCreated(entity);
    parentNewEntity(entity);
}

void HierarchyLayer::createTerrainEntity()
{
    if(mSimulation->IsPlaying()) return;
    const auto entity = mRegistry->CreateEntity(fg::NameComponent{.name = "Terrain"},
                                                fg::TransformComponent{}, fg::TerrainComponent{});
    recordCreated(entity);
    parentNewEntity(entity);
    mSelection->Select(entity);
}

void HierarchyLayer::addTerrainToSelection()
{
    if(mSimulation->IsPlaying() || !mSelection->HasSelection()) return;
    const auto entity = mSelection->Get();
    ensureComponent(*mRegistry, entity, fg::TransformComponent{});
    if(!mRegistry->HasComponent<fg::TerrainComponent>(entity))
    {
        mTerrain->Reset();
        mRegistry->AddComponents(entity, fg::TerrainComponent{});
    }
}

void HierarchyLayer::createBillboardEntity()
{
    if(mSimulation->IsPlaying())
    {
        return;
    }
    const auto entity = mRegistry->CreateEntity(
        fg::NameComponent{
            .name = "Billboard"
    },
        fg::TransformComponent{.position = {0.0f, 1.0f, 0.0f}}, fg::BillboardComponent{});
    recordCreated(entity);
    parentNewEntity(entity);
}

void HierarchyLayer::createParticleEntity()
{
    if(mSimulation->IsPlaying())
    {
        return;
    }
    const auto entity = mRegistry->CreateEntity(
        fg::NameComponent{
            .name = "Particles"
    },
        fg::TransformComponent{.position = {0.0f, 0.5f, 0.0f}}, fg::ParticleEmitterComponent{});
    recordCreated(entity);
    parentNewEntity(entity);
}

void HierarchyLayer::createPostProcessEntity()
{
    if(mSimulation->IsPlaying())
    {
        return;
    }
    fg::PostProcessComponent fx;
    if(mSelection->HasSelection() &&
       mRegistry->HasComponent<fg::CameraComponent>(mSelection->Get()))
    {
        fx.scope = fg::PostProcessScope::Camera;
    }
    const auto entity = mRegistry->CreateEntity(fg::NameComponent{.name = "Post Process"}, fx);
    recordCreated(entity);
    parentNewEntity(entity);
}

void HierarchyLayer::addRigidBodyToSelection()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }

    const auto entity = mSelection->Get();
    ensureComponent(*mRegistry, entity, fg::TransformComponent{});
    // CharacterController requires RigidBody — keep both when CC is present.
    if(!mRegistry->HasComponent<fg::RigidBodyComponent>(entity))
    {
        mRegistry->AddComponents(entity, makeDefaultRigidBody(entity));
    }
}

void HierarchyLayer::addCharacterControllerToSelection()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }

    const auto entity = mSelection->Get();
    ensureComponent(*mRegistry, entity, fg::TransformComponent{});
    ensureCharacterRigidBody(entity);
    if(hasUserComponentType(kCharacterControllerTypeId))
    {
        addUserComponentToEntity(entity, kCharacterControllerTypeId);
    }
}

void HierarchyLayer::addThirdPersonCameraToSelection()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }

    const auto entity = mSelection->Get();
    ensureComponent(*mRegistry, entity, fg::TransformComponent{});
    ensureComponent(*mRegistry, entity, fg::CameraComponent{});
    if(hasUserComponentType(kThirdPersonCameraTypeId))
    {
        addUserComponentToEntity(entity, kThirdPersonCameraTypeId);
    }
}

void HierarchyLayer::addBillboardToSelection()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }
    const auto entity = mSelection->Get();
    ensureComponent(*mRegistry, entity, fg::TransformComponent{});
    ensureComponent(*mRegistry, entity, fg::BillboardComponent{});
}

void HierarchyLayer::addParticleEmitterToSelection()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }
    const auto entity = mSelection->Get();
    ensureComponent(*mRegistry, entity, fg::TransformComponent{});
    ensureComponent(*mRegistry, entity, fg::ParticleEmitterComponent{});
}

void HierarchyLayer::addHealthBarToSelection()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }
    const auto entity = mSelection->Get();
    ensureComponent(*mRegistry, entity, fg::TransformComponent{});
    ensureComponent(*mRegistry, entity, fg::HealthBarComponent{});
}

void HierarchyLayer::addBillboardTextToSelection()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }
    const auto entity = mSelection->Get();
    ensureComponent(*mRegistry, entity, fg::TransformComponent{});
    if(!mRegistry->HasComponent<fg::BillboardTextComponent>(entity))
    {
        fg::BillboardTextComponent label{};
        if(mAssets)
        {
            label.fontId = mAssets->DefaultBillboardFontId();
        }
        mRegistry->AddComponents(entity, label);
    }
}

void HierarchyLayer::addPostProcessToSelection()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }
    addPostProcess(mSelection->Get());
}

void HierarchyLayer::addPostProcess(fr::Entity entity)
{
    if(!mRegistry->HasComponent<fg::PostProcessComponent>(entity))
    {
        fg::PostProcessComponent fx;
        if(mRegistry->HasComponent<fg::CameraComponent>(entity))
        {
            fx.scope = fg::PostProcessScope::Camera;
        }
        else if(mRegistry->HasComponent<fg::MaterialComponent>(entity))
        {
            fx.scope    = fg::PostProcessScope::Highlight;
            fx.kind     = fg::PostProcessKind::Outline;
            fx.fragment = fg::PostProcessFragmentPath(fx.kind, {});
            fx.name     = "Outline";
        }
        mRegistry->AddComponents(entity, fx);
    }
}

void HierarchyLayer::addAudioSourceToSelection()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }
    const auto entity = mSelection->Get();
    ensureComponent(*mRegistry, entity, fg::TransformComponent{});
    ensureComponent(*mRegistry, entity, fg::AudioSourceComponent{});
}

void HierarchyLayer::addAudioListenerToSelection()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }
    const auto entity = mSelection->Get();
    ensureComponent(*mRegistry, entity, fg::TransformComponent{});
    ensureComponent(*mRegistry, entity, fg::AudioListenerComponent{});
}

void HierarchyLayer::addAudioZoneToSelection()
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }
    const auto entity = mSelection->Get();
    ensureComponent(*mRegistry, entity, fg::TransformComponent{});
    ensureComponent(*mRegistry, entity, fg::AudioZoneComponent{});
}

void HierarchyLayer::addLightToSelection(fra::LightType type)
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }

    addLightToEntity(mSelection->Get(), type);
}

void HierarchyLayer::addUserComponentToSelection(std::string_view typeId)
{
    if(!mSelection->HasSelection() || mSimulation->IsPlaying())
    {
        return;
    }
    addUserComponentToEntity(mSelection->Get(), typeId);
}

void HierarchyLayer::addUserComponentToEntity(fr::Entity entity, std::string_view typeId)
{
    if(mSimulation->IsPlaying() || typeId.empty() || !mUserComponents)
    {
        return;
    }

    const auto ops = mUserComponents->Find(typeId);
    if(!ops || !ops->addDefault || !ops->has)
    {
        return;
    }

    if(ops->has(*mRegistry, entity))
    {
        return;
    }

    if(typeId == kCharacterControllerTypeId)
    {
        ensureComponent(*mRegistry, entity, fg::TransformComponent{});
        ensureCharacterRigidBody(entity);
    }
    else if(typeId == kThirdPersonCameraTypeId)
    {
        ensureComponent(*mRegistry, entity, fg::TransformComponent{});
        ensureComponent(*mRegistry, entity, fg::CameraComponent{});
    }

    ops->addDefault(*mRegistry, entity);
    fg::TransformUtil::Flush(*mRegistry);
}

void HierarchyLayer::addLightToEntity(fr::Entity entity, fra::LightType type)
{
    if(mSimulation->IsPlaying())
    {
        return;
    }

    if(!mRegistry->HasComponent<fg::TransformComponent>(entity))
    {
        mRegistry->AddComponents(entity, makeDefaultLightTransform(type));
    }
    if(!mRegistry->HasComponent<fg::LightComponent>(entity))
    {
        mRegistry->AddComponents(entity, makeDefaultLight(type));
    }
    else
    {
        mRegistry->TryGetComponents<fg::LightComponent>(
            entity, [type](fg::LightComponent &light) { light.type = type; });
    }
}

void HierarchyLayer::setPrimaryCamera(fr::Entity entity)
{
    mRegistry->CreateMutation()->Each([entity](fr::Entity candidate, fg::CameraComponent &camera) {
        camera.primary = (candidate == entity);
    });
}
