#pragma once

// The three steps of loading a scene. Parsing needs no scene and runs on any thread; building
// resolves assets without touching the entities, so a bad file leaves the scene alone;
// instantiating creates the entities and cannot fail.

#include "SceneSerializationData.hpp"
#include <Frigga/ECS/Components/TerrainComponent.hpp>

#include <Frigga/Scene/SceneSerializer.hpp>

#include "Frigga/ECS/Components/AnimatorComponent.hpp"
#include "Frigga/ECS/Components/AudioSourceComponent.hpp"
#include "Frigga/ECS/Components/BillboardComponent.hpp"
#include "Frigga/ECS/Components/BillboardTextComponent.hpp"
#include "Frigga/ECS/Components/CameraComponent.hpp"
#include "Frigga/ECS/Components/HealthBarComponent.hpp"
#include "Frigga/ECS/Components/LightComponent.hpp"
#include "Frigga/ECS/Components/MaterialComponent.hpp"
#include "Frigga/ECS/Components/MeshComponent.hpp"
#include "Frigga/ECS/Components/NameComponent.hpp"
#include "Frigga/ECS/Components/ParticleEmitterComponent.hpp"
#include "Frigga/ECS/Components/NavigationComponents.hpp"
#include "Frigga/ECS/Components/PhysicsJointComponent.hpp"
#include "Frigga/ECS/Components/PostProcessComponent.hpp"
#include "Frigga/ECS/Components/RigidBodyComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/Components/UserDataComponent.hpp"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    struct EntityBlueprint
    {
        NameComponent                           name;
        std::optional<TransformComponent>       transform;
        std::optional<MeshComponent>            mesh;
        std::optional<MaterialComponent>        material;
        std::optional<CameraComponent>          camera;
        std::optional<LightComponent>           light;
        std::optional<RigidBodyComponent>       rigidBody;
        std::optional<AnimatorComponent>        animator;
        std::optional<AudioSourceComponent>     audioSource;
        std::optional<AudioListenerComponent>   audioListener;
        std::optional<AudioZoneComponent>       audioZone;
        std::optional<NavMeshSurfaceComponent> navMeshSurface;
        std::optional<NavAgentComponent> navAgent;
        std::optional<NavFollowComponent> navFollow;
        std::optional<NavPatrolComponent> navPatrol;
        std::optional<PhysicsJointComponent> physicsJoint;
        std::optional<TerrainComponent> terrain;
        std::optional<BillboardComponent>       billboard;
        std::optional<ParticleEmitterComponent> particles;
        std::optional<HealthBarComponent>       healthBar;
        std::optional<BillboardTextComponent>   billboardText;
        std::optional<PostProcessComponent>     postProcess;
        std::vector<UserComponentInstance>      userComponents;
        std::string                             prefabSource;
        std::string                             editorLayer;
        /// Index of the parent in SceneBlueprint::entities.
        std::optional<std::size_t> parent;
    };

    struct SceneBlueprint
    {
        EditorCamera                           editorCamera;
        std::optional<std::vector<SceneLayer>> layers;
        std::vector<EntityBlueprint>           entities;
    };

    /// Resource files a document refers to, relative to Resources/.
    struct SceneAssetList
    {
        struct Model
        {
            std::string path;
            /// Used by an entity with a Mesh collider, whose hull needs the vertices on the CPU.
            bool collider = false;
        };
        std::vector<Model>       models;
        std::vector<std::string> textures;
        /// Prefabs a terrain places; see CollectPrefabAssets.
        std::vector<std::string> prefabs;
    };

    namespace SceneSerializationDetail
    {
        /// Migrates, parses and validates. Any thread. False with @p error set on failure.
        /// @p directory is the scene's folder: terrain named by a sidecar is read from there
        /// before validation. A sidecar name without a directory is an error.
        [[nodiscard]] bool ParseScene(std::string_view json, SceneDocument &document,
                                      std::string &error,
                                      const std::filesystem::path &directory = {});

        [[nodiscard]] SceneAssetList CollectAssets(const SceneDocument &document);

        /// Adds what the prefab saved as @p json refers to and @p list does not have yet. A
        /// prefab that cannot be read adds nothing.
        void CollectPrefabAssets(std::string_view json, SceneAssetList &list);
    } // namespace SceneSerializationDetail
} // namespace FRIGGA_NAMESPACE
