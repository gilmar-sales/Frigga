#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/ECS/UserComponentRegistry.hpp>

#include "Frigga/ECS/Components/CameraComponent.hpp"
#include "Frigga/ECS/Components/LightComponent.hpp"
#include "Frigga/ECS/Components/MaterialComponent.hpp"
#include "Frigga/ECS/Components/MeshComponent.hpp"
#include "Frigga/ECS/Components/NameComponent.hpp"
#include "Frigga/ECS/Components/RigidBodyComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"
#include "Frigga/Scene/SceneEvents.hpp"
#include "Frigga/Scene/SceneSerializer.hpp"

#include <vector>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        TransformComponent makeLookAtTransform(const fra::Vec3 &position, const fra::Vec3 &target,
                                               const fra::Vec3 &worldUp = {0.0f, 1.0f, 0.0f})
        {
            const fra::Vec3 forward = fra::Normalize(target - position);
            // Match Freya/OpenGL: camera looks along local -Z.
            return TransformComponent {
                .position = position,
                .scale    = {1.0f, 1.0f, 1.0f},
                .rotation = fra::LookRotation(forward, worldUp),
            };
        }
    } // namespace

    Scene::Scene(const skr::Arc<fra::Renderer> &renderer, const skr::Arc<fra::Window> &window,
                 const skr::Arc<skr::Logger<Scene>> &logger, const skr::Arc<fr::Registry> &ecsRegistry,
                 const skr::Arc<PrimitiveMeshFactory> &primitives,
                 const skr::Arc<AssetRegistry> &assets,
                 const skr::Arc<UserComponentRegistry> &userComponents)
        : mEcsRegistry(ecsRegistry), mRenderer(renderer), mWindow(window), mLogger(logger),
          mPrimitives(primitives), mAssets(assets), mUserComponents(userComponents)
    {
        TransformUtil::InstallObservers(*mEcsRegistry);
        CreateDefaultEntities();
    }

    void Scene::Update(float ts)
    {
        mLogger->LogTrace("scene update");
    }

    void Scene::OnEditorRender(float ts) {}

    void Scene::FlushEcs()
    {
        TransformUtil::Flush(*mEcsRegistry);
    }

    void Scene::notifyLoaded()
    {
        SceneLoaded event;
        event.scene = mPath;
        mEcsRegistry->SendEvent(std::move(event));
    }

    void Scene::ClearEntities()
    {
        SceneUnloading event;
        event.scene = mPath;
        mEcsRegistry->SendEvent(std::move(event));

        if(mUserComponents)
        {
            mUserComponents->ClearDeferred();
        }

        std::vector<fr::Entity> entities;
        mEcsRegistry->CreateMutation()->Each(
            [&](fr::Entity entity, NameComponent &) { entities.push_back(entity); });

        for(const auto entity : entities)
        {
            mEcsRegistry->DestroyEntity(entity);
        }

        FlushEcs();
        mMainCameraEntity = {};
        mLayers.clear();
    }

    void Scene::CreateDefaultEntities()
    {
        CreateDefaultEntities3D();
    }

    void Scene::CreateDefaultEntities3D()
    {
        mEcsRegistry->CreateEntity(
            NameComponent {.name = "Ground"},
            TransformComponent {.position = {0.0f, -0.1f, 0.0f},
                                .scale    = {20.0f, 0.2f, 20.0f},
                                .rotation = {0.0f, 0.0f, 0.0f, 1.0f}},
            MeshComponent {.meshId = mPrimitives->GetMesh(PrimitiveType::Cube)},
            MaterialComponent {.materialId = mPrimitives->GetDefaultMaterial()},
            RigidBodyComponent {.motion         = BodyMotionType::Static,
                                .shape          = ColliderShape::Box,
                                .halfExtents    = {0.5f, 0.5f, 0.5f},
                                .collisionLayer = 0});

        mEcsRegistry->CreateEntity(
            NameComponent {.name = "Cube"},
            TransformComponent {.position = {0.0f, 0.5f, 0.0f}},
            MeshComponent {.meshId = mPrimitives->GetMesh(PrimitiveType::Cube)},
            MaterialComponent {.materialId = mPrimitives->GetDefaultMaterial()},
            RigidBodyComponent {.motion = BodyMotionType::Dynamic, .collisionLayer = 1});

        mEcsRegistry->CreateEntity(
            NameComponent {.name = "Player"},
            TransformComponent {.position = {0.0f, 0.0f, 2.0f},
                                .scale    = {1.0f, 1.0f, 1.0f},
                                .rotation = {0.0f, 0.0f, 0.0f, 1.0f}},
            MeshComponent {.meshId = mPrimitives->GetMesh(PrimitiveType::Capsule)},
            MaterialComponent {.materialId = mPrimitives->GetDefaultMaterial()});

        // Blender-like default framing: elevated 3/4 view looking at the unit cube.
        constexpr fra::Vec3 cubeCenter {0.0f, 0.0f, 0.0f};
        constexpr fra::Vec3 cameraPosition {4.0f, 3.0f, 4.0f};
        const auto          lookAt = makeLookAtTransform(cameraPosition, cubeCenter);

        mEditorCamera = EditorCamera {
            .transform   = lookAt,
            .fovDegrees  = 50.0f,
            .nearPlane   = 0.1f,
            .farPlane    = 1000.0f,
        };

        mMainCameraEntity = mEcsRegistry->CreateEntity(
            NameComponent {.name = "Main Camera"}, lookAt,
            CameraComponent {.fovDegrees = 50.0f,
                             .nearPlane  = 0.1f,
                             .farPlane   = 1000.0f,
                             .primary    = true,
                             .locked     = true});

        // Default key light: elevated, aiming down at the cube (-Y along local -Z).
        mEcsRegistry->CreateEntity(
            NameComponent {.name = "Point Light"},
            TransformComponent {.position = {4.0f, 6.0f, 2.0f},
                                .scale    = {1.0f, 1.0f, 1.0f},
                                .rotation = fra::LookRotation(fra::Vec3 {0.0f, -1.0f, 0.0f},
                                                              fra::Vec3 {0.0f, 0.0f, 1.0f})},
            LightComponent {.type      = fra::LightType::Point,
                            .color     = {1.0f, 1.0f, 1.0f},
                            .radius    = 40.0f,
                            .intensity = 30.0f});

        FlushEcs();
    }

    void Scene::CreateDefaultEntities2D()
    {
        // Top-down gameplay plane (XZ). Perspective camera; treat XZ as the 2D plane.
        mEcsRegistry->CreateEntity(
            NameComponent {.name = "Ground"},
            TransformComponent {.position = {0.0f, -0.05f, 0.0f},
                                .scale    = {8.0f, 0.1f, 8.0f},
                                .rotation = {0.0f, 0.0f, 0.0f, 1.0f}},
            MeshComponent {.meshId = mPrimitives->GetMesh(PrimitiveType::Cube)},
            MaterialComponent {.materialId = mPrimitives->GetDefaultMaterial()},
            RigidBodyComponent {.motion         = BodyMotionType::Static,
                                .shape          = ColliderShape::Box,
                                .halfExtents    = {0.5f, 0.5f, 0.5f},
                                .collisionLayer = 0});

        mEcsRegistry->CreateEntity(
            NameComponent {.name = "Player"},
            TransformComponent {.position = {0.0f, 0.0f, 0.0f},
                                .scale    = {0.75f, 0.75f, 0.75f},
                                .rotation = {0.0f, 0.0f, 0.0f, 1.0f}},
            MeshComponent {.meshId = mPrimitives->GetMesh(PrimitiveType::Quad)},
            MaterialComponent {.materialId = mPrimitives->GetDefaultMaterial()});

        constexpr fra::Vec3 lookTarget {0.0f, 0.0f, 0.0f};
        constexpr fra::Vec3 cameraPosition {0.0f, 12.0f, 0.01f};
        const auto          lookAt = makeLookAtTransform(cameraPosition, lookTarget);

        mEditorCamera = EditorCamera {
            .transform   = lookAt,
            .fovDegrees  = 40.0f,
            .nearPlane   = 0.1f,
            .farPlane    = 1000.0f,
        };

        mMainCameraEntity = mEcsRegistry->CreateEntity(
            NameComponent {.name = "Main Camera"}, lookAt,
            CameraComponent {.fovDegrees = 40.0f,
                             .nearPlane  = 0.1f,
                             .farPlane   = 1000.0f,
                             .primary    = true,
                             .locked     = true});

        mEcsRegistry->CreateEntity(
            NameComponent {.name = "Sun"},
            TransformComponent {.position = {0.0f, 8.0f, 0.0f},
                                .scale    = {1.0f, 1.0f, 1.0f},
                                .rotation = fra::LookRotation(fra::Vec3 {0.0f, -1.0f, 0.0f},
                                                              fra::Vec3 {0.0f, 0.0f, 1.0f})},
            LightComponent {.type      = fra::LightType::Directional,
                            .color     = {1.0f, 1.0f, 1.0f},
                            .radius    = 0.0f,
                            .intensity = 3.0f});

        FlushEcs();
    }

    void Scene::NewScene()
    {
        NewSceneFromTemplate(SceneTemplate::D3);
    }

    void Scene::NewSceneFromTemplate(SceneTemplate sceneTemplate)
    {
        ClearEntities();
        switch(sceneTemplate)
        {
        case SceneTemplate::D2:
            CreateDefaultEntities2D();
            break;
        case SceneTemplate::D3:
        default:
            CreateDefaultEntities3D();
            break;
        }
        mPath.clear();
        PreferEditorCamera();
        ClearRenderIsolation();
        notifyLoaded();
        mLogger->LogInformation("Created new scene (template {})",
                                sceneTemplate == SceneTemplate::D2 ? "2d" : "3d");
    }

    bool Scene::SaveScene(const std::filesystem::path &path)
    {
        if(!SceneSerializer::Save(*this, path))
        {
            return false;
        }
        mPath = path;
        return true;
    }

    void Scene::SetPath(std::filesystem::path path)
    {
        mPath = std::move(path);
    }

    bool Scene::SaveScene()
    {
        if(mPath.empty())
        {
            mLogger->LogWarning("SaveScene called without a path");
            return false;
        }
        return SaveScene(mPath);
    }

    bool Scene::LoadScene(const std::filesystem::path &path)
    {
        ClearEntities();
        if(!SceneSerializer::Load(*this, path))
        {
            CreateDefaultEntities();
            mPath.clear();
            notifyLoaded();
            return false;
        }

        FlushEcs();
        mPath = path;
        PreferEditorCamera();
        ClearRenderIsolation();
        notifyLoaded();
        return true;
    }

    bool Scene::CaptureSnapshot(std::string &outJson)
    {
        FlushEcs();
        return SceneSerializer::Serialize(*this, outJson);
    }

    bool Scene::CaptureSimulationSnapshot(std::string &outJson)
    {
        FlushEcs();
        return SceneSerializer::Serialize(*this, outJson, true);
    }

    bool Scene::RestoreSnapshot(std::string_view json)
    {
        return RestoreSnapshot(json, std::filesystem::path(mPath));
    }

    bool Scene::RestoreSnapshot(std::string_view json, const std::filesystem::path &path)
    {
        // Clear only after a successful deserialize would lose the live edit scene on
        // parse failure — parse into a temporary Scene first isn't cheap, so: reject
        // empty payloads, then clear and restore; if restore fails recreate defaults.
        if(json.empty())
        {
            return false;
        }

        ClearEntities();
        mPath               = path;
        const bool restored = SceneSerializer::Deserialize(*this, json);
        if(!restored)
        {
            CreateDefaultEntities();
        }

        FlushEcs();
        notifyLoaded();
        return restored;
    }

} // namespace FRIGGA_NAMESPACE
