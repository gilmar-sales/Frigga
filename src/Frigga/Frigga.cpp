#include <Frigga/Frigga.hpp>

#include <Frigga/Animation/AnimationController.hpp>
#include <Frigga/Animation/AnimationEventRouter.hpp>
#include <Frigga/Animation/GpuAnimBudget.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/Audio/AudioController.hpp>
#include <Frigga/Audio/IAudioEngine.hpp>
#include <Frigga/Audio/MiniaudioEngine.hpp>
#include <Frigga/Core/FrameDispatcher.hpp>
#include <Frigga/Core/LayerStack.hpp>
#include <Frigga/ECS/Components/AnimatorComponent.hpp>
#include <Frigga/ECS/Components/AudioSourceComponent.hpp>
#include <Frigga/ECS/Components/BillboardComponent.hpp>
#include <Frigga/ECS/Components/TerrainComponent.hpp>
#include <Frigga/ECS/Components/BillboardTextComponent.hpp>
#include <Frigga/ECS/Components/CameraComponent.hpp>
#include <Frigga/ECS/Components/PostProcessComponent.hpp>
#include <Frigga/ECS/Components/HealthBarComponent.hpp>
#include <Frigga/ECS/Components/LightComponent.hpp>
#include <Frigga/ECS/Components/MaterialComponent.hpp>
#include <Frigga/ECS/Components/MeshComponent.hpp>
#include <Frigga/ECS/Components/NameComponent.hpp>
#include <Frigga/ECS/Components/NavigationComponents.hpp>
#include <Frigga/ECS/Components/CharacterComponent.hpp>
#include <Frigga/ECS/Components/PhysicsJointComponent.hpp>
#include <Frigga/ECS/Components/ParticleEmitterComponent.hpp>
#include <Frigga/ECS/Components/LayerComponent.hpp>
#include <Frigga/ECS/Components/PrefabComponent.hpp>
#include <Frigga/ECS/Components/RigidBodyComponent.hpp>
#include <Frigga/ECS/Components/TransformComponent.hpp>
#include <Frigga/ECS/Components/WorldTransformComponent.hpp>
#include <Frigga/ECS/Systems/AnimationSystem.hpp>
#include <Frigga/ECS/Systems/AudioSystem.hpp>
#include <Frigga/ECS/Systems/NavigationSystem.hpp>
#include <Frigga/ECS/Systems/PhysicsSystem.hpp>
#include <Frigga/ECS/TransformPolicy.hpp>
#include <Frigga/ECS/UserComponentRegistry.hpp>
#include <Frigga/Input/Input.hpp>
#include <Frigga/Module/GameplayModuleHost.hpp>
#include <Frigga/Navigation/NavigationController.hpp>
#include <Frigga/Navigation/NavigationWorld.hpp>
#include <Frigga/Render/SceneRenderer.hpp>
#include <Frigga/Physics/IPhysicsWorld.hpp>
#include <Frigga/Physics/JoltPhysicsWorld.hpp>
#include <Frigga/Physics/Physics.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneLoader.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>
#include "Terrain/TerrainPrefabCache.hpp"

namespace FRIGGA_NAMESPACE
{
    void FriggaExtension::Attach(skr::ApplicationBuilder &applicationBuilder)
    {
        applicationBuilder
            .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                freyr.WithComponent<NameComponent>()
                    .WithComponent<MeshComponent>()
                    .WithComponent<MaterialComponent>()
                    .WithComponent<CameraComponent>()
                    .WithComponent<LightComponent>()
                    .WithComponent<RigidBodyComponent>()
                    .WithComponent<BillboardComponent>()
                    .WithComponent<TerrainComponent>()
                    .WithComponent<BillboardTextComponent>()
                    .WithComponent<HealthBarComponent>()
                    .WithComponent<ParticleEmitterComponent>()
                    .WithComponent<PostProcessComponent>()
                    .WithComponent<AnimatorComponent>()
                    .WithComponent<AudioSourceComponent>()
                    .WithComponent<AudioListenerComponent>()
                    .WithComponent<PrefabComponent>()
                    .WithComponent<LayerComponent>()
                    .WithComponent<PhysicsJointComponent>()
                    .WithComponent<CharacterComponent>()
                    .WithComponent<NavMeshSurfaceComponent>()
                    .WithComponent<NavAgentComponent>()
                    .WithComponent<NavFollowComponent>()
                    .WithComponent<NavPatrolComponent>()
                    .WithPipeline([](fr::PipelineBuilder &pipeline) {
                        pipeline.WithName("Simulation").WithRate(60).WithSystem<PhysicsSystem>();
                    })
                    .WithPipeline([](fr::PipelineBuilder &pipeline) {
                        pipeline.WithName("Main")
                            .WithSystem<NavigationSystem>()
                            .WithSystem<AudioSystem>();
                    })
                    .WithHierarchyPropagation<TransformPolicy>()
                    .WithPipeline([](fr::PipelineBuilder &pipeline) {
                        pipeline.WithName("Render").WithSystem<AnimationSystem>();
                    });
            })
            .WithExtension<fra::FreyaExtension>([](fra::FreyaExtension &freya) {
                freya.WithOptions([](fra::EngineOptionsBuilder &freyaOptionsBuilder) {
                    freyaOptionsBuilder.SetTitle("Frigga Application")
                        .SetVSync(true)
                        .SetWidth(1280)
                        .SetHeight(720)
                        .SetAnimationQuality(fra::AnimationQuality::High)
                        .SetGpuAnimClipCapacity(kDefaultGpuAnimClipCapacity)
                        .SetGpuAnimBakeBytes(kDefaultGpuAnimBakeBytes);
                });
            });
    }

    void FriggaExtension::ConfigureServices(skr::ServiceCollection &services)
    {
        services.AddSingleton<fg::PrimitiveMeshFactory>();
        services.AddSingleton<fg::AssetRegistry>();
        services.AddSingleton<fg::AnimationController>();
        services.AddSingleton<fg::AnimationEventRouter>();
        services.AddSingleton<fg::IAudioEngine, fg::MiniaudioEngine>();
        services.AddSingleton<fg::AudioController>();
        services.AddSingleton<fg::IPhysicsWorld, fg::JoltPhysicsWorld>();
        services.AddSingleton<fg::Physics>();
        services.AddSingleton<fg::NavigationWorld>();
        services.AddSingleton<fg::NavigationController>();
        services.AddSingleton<fg::Scene>();
        services.AddSingleton<fg::TerrainPrefabCache>();
        services.AddSingleton<fg::SceneSimulationState>();
        services.AddSingleton<fg::SceneLoader>();
        services.AddSingleton<fg::FrameDispatcher>();
        services.AddSingleton<fg::Input>();
        services.AddSingleton<fg::UserComponentRegistry>();
        services.AddSingleton<fg::GameplayModuleHost>();
        services.AddSingleton<fg::SceneRenderer>();
        services.AddScoped<fg::LayerStack>();
        services.AddSingleton<fg::GuiLayer>();
    }
} // namespace FRIGGA_NAMESPACE
