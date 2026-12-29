#include "EmptyApp.hpp"

#include <Editor/History/ApplyHistory.hpp>
#include <Editor/History/AssignCommands.hpp>
#include <Editor/History/CommandHistory.hpp>
#include <Editor/History/ComponentStateCommand.hpp>
#include <Editor/History/ComponentTracker.hpp>
#include <Editor/History/CreateEntitiesCommand.hpp>
#include <Editor/History/DeleteEntitiesCommand.hpp>
#include <Editor/History/RenameCommand.hpp>
#include <Editor/History/ReparentCommand.hpp>
#include <Editor/History/TransformCommand.hpp>
#include <Editor/Selection/SelectionContext.hpp>

#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/ECS/Components/AnimatorComponent.hpp>
#include <Frigga/ECS/Components/BillboardComponent.hpp>
#include <Frigga/ECS/Components/BillboardTextComponent.hpp>
#include <Frigga/ECS/Components/CameraComponent.hpp>
#include <Frigga/ECS/Components/HealthBarComponent.hpp>
#include <Frigga/ECS/Components/ParticleEmitterComponent.hpp>
#include <Frigga/ECS/Components/PhysicsJointComponent.hpp>
#include <Frigga/ECS/Components/PostProcessComponent.hpp>
#include <Frigga/ECS/Components/TerrainComponent.hpp>
#include <Frigga/ECS/Components/WorldTransformComponent.hpp>
#include <Frigga/ECS/Components/NavigationComponents.hpp>
#include <Frigga/ECS/Components/EntityRef.hpp>
#include <Frigga/ECS/Components/AudioSourceComponent.hpp>
#include <Frigga/ECS/Components/LightComponent.hpp>
#include <Frigga/ECS/Components/LayerComponent.hpp>
#include <Frigga/ECS/Components/MaterialComponent.hpp>
#include <Frigga/ECS/Components/MeshComponent.hpp>
#include <Frigga/ECS/Components/NameComponent.hpp>
#include <Frigga/ECS/Components/PrefabComponent.hpp>
#include <Frigga/ECS/Components/RigidBodyComponent.hpp>
#include <Frigga/ECS/Components/TransformComponent.hpp>
#include <Frigga/ECS/TransformPolicy.hpp>
#include <Frigga/ECS/TransformUtil.hpp>
#include <Frigga/ECS/UserComponentReflection.hpp>
#include <Frigga/ECS/UserComponentRegistry.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneLayers.hpp>
#include <Frigga/Scene/SceneSerializer.hpp>
#include <Freya/Terrain/TerrainData.hpp>

#include <Freya/Core/Renderer.hpp>
#include <Freyr/Freyr.hpp>
#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

// Types are in an anonymous namespace: SceneSerializerSpec.cpp has its own, different types.
namespace
{
    struct HistHealth
    {
        float current = 100.0f;
        float max     = 100.0f;
    };

    struct HistOrbit
    {
        fg::EntityRef target {};
        float         distance = 6.0f;
    };

    /// Counts undo/redo calls; `ok` decides what they return.
    struct FakeCommand final: ICommand
    {
        int *undos = nullptr;
        int *redos = nullptr;
        bool ok    = true;

        bool Undo() override
        {
            ++*undos;
            return ok;
        }

        bool Redo() override
        {
            ++*redos;
            return ok;
        }
    };
} // namespace

class CommandHistorySpec: public ::testing::Test
{
  protected:
    void SetUp() override
    {
        mApp = skr::ApplicationBuilder()
                   .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                       // The same components as FriggaExtension (src/Frigga/Frigga.cpp).
                       freyr.WithComponent<fg::NameComponent>()
                           .WithComponent<fg::MeshComponent>()
                           .WithComponent<fg::MaterialComponent>()
                           .WithComponent<fg::CameraComponent>()
                           .WithComponent<fg::LightComponent>()
                           .WithComponent<fg::RigidBodyComponent>()
                           .WithComponent<fg::BillboardComponent>()
                           .WithComponent<fg::TerrainComponent>()
                           .WithComponent<fg::BillboardTextComponent>()
                           .WithComponent<fg::HealthBarComponent>()
                           .WithComponent<fg::ParticleEmitterComponent>()
                           .WithComponent<fg::PostProcessComponent>()
                           .WithComponent<fg::AnimatorComponent>()
                           .WithComponent<fg::AudioSourceComponent>()
                           .WithComponent<fg::AudioListenerComponent>()
                           .WithComponent<fg::AudioZoneComponent>()
                           .WithComponent<fg::PrefabComponent>()
                           .WithComponent<fg::LayerComponent>()
                           .WithComponent<fg::PhysicsJointComponent>()
                           .WithComponent<fg::NavMeshSurfaceComponent>()
                           .WithComponent<fg::NavAgentComponent>()
                           .WithComponent<fg::NavFollowComponent>()
                           .WithComponent<fg::NavPatrolComponent>()
                           .WithHierarchyPropagation<fg::TransformPolicy>();
                   })
                   .Build<EmptyApp>();

        mRegistry   = mApp->GetRootServiceProvider()->GetService<fr::Registry>();
        mLogger     = skr::MakeArc<skr::Logger<fg::Scene>>(skr::MakeArc<skr::LoggerOptions>());
        mDeleteLogger = skr::MakeArc<skr::Logger<DeleteEntitiesCommand>>(
            skr::MakeArc<skr::LoggerOptions>());
        mPrimitives = skr::MakeArc<fg::PrimitiveMeshFactory>(fg::PrimitiveMeshFactory::Catalog);
        mAssets     = skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);
        mUserComponents = skr::MakeArc<fg::UserComponentRegistry>();
        mScene = skr::MakeArc<fg::Scene>(skr::Arc<fra::Renderer> {}, skr::Arc<fra::Window> {},
                                         mLogger, mRegistry, mPrimitives, mAssets, mUserComponents);
        mHistory = skr::MakeArc<CommandHistory>();
    }

    void TearDown() override
    {
        if(mUserComponents && mRegistry)
        {
            mUserComponents->DetachAll(*mRegistry);
        }
        mHistory.reset();
        mScene.reset();
        mUserComponents.reset();
        mAssets.reset();
        mPrimitives.reset();
        mDeleteLogger.reset();
        mLogger.reset();
        mRegistry.reset();
        mApp.reset();
    }

    /// A named cube under @p parent (local transform kept).
    fr::Entity Spawn(std::string name, fr::Entity parent = fr::NullEntity,
                     fg::TransformComponent transform = {})
    {
        const auto entity = mRegistry->CreateEntity(
            fg::NameComponent {.name = std::move(name)}, transform,
            fg::MeshComponent {.meshId = mPrimitives->GetMesh(fg::PrimitiveType::Cube)},
            fg::MaterialComponent {.materialId = mPrimitives->GetDefaultMaterial()});
        mRegistry->ExecuteTasks();
        if(parent != fr::NullEntity)
        {
            EXPECT_TRUE(fg::TransformUtil::Reparent(*mRegistry, entity, parent, false));
            fg::TransformUtil::Flush(*mRegistry);
        }
        return entity;
    }

    std::vector<fr::Entity> Named(std::string_view name)
    {
        std::vector<fr::Entity> found;
        mRegistry->CreateMutation()->Each([&](fr::Entity entity, fg::NameComponent &component) {
            if(component.name == name)
            {
                found.push_back(entity);
            }
        });
        return found;
    }

    /// The single live entity named @p name, or NullEntity.
    fr::Entity One(std::string_view name)
    {
        const auto found = Named(name);
        EXPECT_EQ(found.size(), 1u) << "expected exactly one '" << name << "'";
        return found.empty() ? fr::NullEntity : found.front();
    }

    std::vector<std::string> ChildNames(fr::Entity parent)
    {
        std::vector<std::string> names;
        for(const auto child: mRegistry->Children(parent))
        {
            mRegistry->TryGetComponents<fg::NameComponent>(
                child, [&](fg::NameComponent &name) { names.push_back(name.name); });
        }
        return names;
    }

    /// Deletes one entity through the real command path and pushes it, as the hierarchy does.
    void DeleteAndPush(fr::Entity entity)
    {
        const std::vector<fr::EntityHandle> handles {mRegistry->HandleOf(entity)};
        auto command = DeleteEntitiesCommand::Execute(mScene, mRegistry, mDeleteLogger,
                                                      mHistory->Remap(), handles);
        ASSERT_NE(command.get(), nullptr);
        mHistory->Push(std::move(command));
    }

    /// Runs the tracker the way HierarchyLayer does, over the current history revision.
    std::unique_ptr<ComponentStateCommand> TrackSelection(ComponentTracker &tracker,
                                                          std::vector<fr::EntityHandle> selection,
                                                          bool playing     = false,
                                                          bool interacting = false)
    {
        return tracker.Update(mScene, mRegistry, mUserComponents, mHistory->Remap(), selection,
                              mHistory->Revision(), playing, interacting);
    }

    /// The component's JSON as CopyComponent writes it; empty when absent.
    std::string ComponentJson(fr::Entity entity, std::string_view kind)
    {
        std::string json;
        if(!fg::SceneSerializer::CopyComponent(*mScene, entity, kind, json))
        {
            return {};
        }
        return json;
    }

    /// Adds @p value to a fresh entity and checks the tracker records it as one entry, which undo
    /// removes and redo restores.
    template <typename Component>
    void ExpectAddRoundTrip(std::string_view kind, Component value)
    {
        ComponentTracker tracker;
        const auto entity = Spawn("Adder");
        const auto handle = mRegistry->HandleOf(entity);
        ASSERT_EQ(TrackSelection(tracker, {handle}), nullptr);

        mRegistry->AddComponents(entity, value);
        mRegistry->ExecuteTasks();
        auto command = TrackSelection(tracker, {handle});
        ASSERT_NE(command.get(), nullptr) << kind;
        mHistory->Push(std::move(command));

        ASSERT_TRUE(mHistory->Undo()) << kind;
        EXPECT_FALSE(mRegistry->HasComponent<Component>(entity)) << kind;
        ASSERT_TRUE(mHistory->Redo()) << kind;
        EXPECT_TRUE(mRegistry->HasComponent<Component>(entity)) << kind;
    }

    skr::Arc<EmptyApp> mApp;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<skr::Logger<fg::Scene>> mLogger;
    skr::Arc<skr::Logger<DeleteEntitiesCommand>> mDeleteLogger;
    skr::Arc<fg::PrimitiveMeshFactory> mPrimitives;
    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<fg::UserComponentRegistry> mUserComponents;
    skr::Arc<fg::Scene> mScene;
    skr::Arc<CommandHistory> mHistory;

    /// Scene's constructor makes a primary default camera: clear the flags for the camera tests.
    void ClearCameraFlags()
    {
        mRegistry->CreateMutation()->Each([](fr::Entity, fg::CameraComponent &camera) {
            camera.primary = false;
            camera.locked  = false;
        });
    }

    /// Deletes and undoes an entity carrying @p components, then checks every component is back
    /// and the serialized prefab is identical.
    template <typename... Components>
    void ExpectSurvivesUndo(Components... components)
    {
        const auto probe = mRegistry->CreateEntity(
            fg::NameComponent {.name = "Probe"},
            fg::TransformComponent {.position = {1.0f, 2.0f, 3.0f}}, components...);
        mRegistry->ExecuteTasks();
        std::string before;
        ASSERT_TRUE(fg::SceneSerializer::SerializePrefab(*mScene, probe, before));

        DeleteAndPush(probe);
        ASSERT_TRUE(mHistory->Undo());

        const auto restored = One("Probe");
        ASSERT_NE(restored, fr::NullEntity);
        EXPECT_TRUE((mRegistry->HasComponent<Components>(restored) && ...));
        std::string after;
        ASSERT_TRUE(fg::SceneSerializer::SerializePrefab(*mScene, restored, after));
        EXPECT_EQ(after, before);
    }
};

// --- Requirements -------------------------------------------------------------------------------

TEST_F(CommandHistorySpec, Undo_RestoresNameComponentsUserComponentsAndParent_RedoDeletesAgain)
{
    fg::FriRegisterUserComponent<HistHealth>(*mRegistry, *mUserComponents, "HistHealth");
    const auto pivot = Spawn("Pivot");
    const auto crate = Spawn("Crate", pivot, fg::TransformComponent {.position = {3.0f, 0, 0}});
    mRegistry->AddComponents(crate, fg::RigidBodyComponent {}, HistHealth {.current = 42.5f});
    mRegistry->ExecuteTasks();

    DeleteAndPush(crate);
    ASSERT_TRUE(Named("Crate").empty());
    ASSERT_TRUE(mHistory->CanUndo());

    ASSERT_TRUE(mHistory->Undo());
    const auto restored = One("Crate");
    ASSERT_NE(restored, fr::NullEntity);
    EXPECT_EQ(mRegistry->GetParent(restored), One("Pivot"));
    mRegistry->TryGetComponents<fg::TransformComponent>(restored, [](fg::TransformComponent &t) {
        EXPECT_NEAR(t.position.x, 3.0f, 1e-4f);
    });
    EXPECT_TRUE(mRegistry->HasComponent<fg::MeshComponent>(restored));
    EXPECT_TRUE(mRegistry->HasComponent<fg::MaterialComponent>(restored));
    EXPECT_TRUE(mRegistry->HasComponent<fg::RigidBodyComponent>(restored));
    float health = 0.0f;
    mRegistry->TryGetComponents<HistHealth>(
        restored, [&](HistHealth &component) { health = component.current; });
    EXPECT_NEAR(health, 42.5f, 1e-4f);

    ASSERT_TRUE(mHistory->Redo());
    EXPECT_TRUE(Named("Crate").empty());
    EXPECT_TRUE(mHistory->CanUndo());
    EXPECT_FALSE(mHistory->CanRedo());

    ASSERT_TRUE(mHistory->Undo());
    EXPECT_EQ(Named("Crate").size(), 1u);
}

TEST_F(CommandHistorySpec, Undo_RestoresChildrenWithTheirLocalTransforms)
{
    const auto enemy = Spawn("Enemy", fr::NullEntity, fg::TransformComponent {.position = {10, 0, 0}});
    Spawn("Gun", enemy, fg::TransformComponent {.position = {1, 2, 3}});
    mRegistry->ExecuteTasks();

    DeleteAndPush(enemy);
    ASSERT_TRUE(mHistory->Undo());

    const auto restored = One("Enemy");
    ASSERT_EQ(ChildNames(restored), std::vector<std::string> {"Gun"});
    const auto gun = One("Gun");
    mRegistry->TryGetComponents<fg::TransformComponent>(gun, [](fg::TransformComponent &t) {
        EXPECT_NEAR(t.position.x, 1.0f, 1e-4f);
        EXPECT_NEAR(t.position.y, 2.0f, 1e-4f);
        EXPECT_NEAR(t.position.z, 3.0f, 1e-4f);
    });
}

TEST_F(CommandHistorySpec, Undo_RestoresEditorLayerAndPrefabLinksOnRootAndDescendants)
{
    fg::SceneLayer layer;
    layer.name = "Props";
    mScene->GetLayers().push_back(layer);

    const auto crate = Spawn("Crate");
    const auto bolt  = Spawn("Bolt", crate);
    mRegistry->AddComponents(crate, fg::LayerComponent {.layer = "Props"},
                             fg::PrefabComponent {.source = "Prefabs/Crate.prefab"});
    mRegistry->AddComponents(bolt, fg::PrefabComponent {.source = "Prefabs/Bolt.prefab"});
    mRegistry->ExecuteTasks();

    DeleteAndPush(crate);
    ASSERT_TRUE(mHistory->Undo());

    const auto restored = One("Crate");
    std::string layerName;
    mRegistry->TryGetComponents<fg::LayerComponent>(
        restored, [&](fg::LayerComponent &component) { layerName = component.layer; });
    EXPECT_EQ(layerName, "Props");

    std::string rootSource;
    mRegistry->TryGetComponents<fg::PrefabComponent>(
        restored, [&](fg::PrefabComponent &component) { rootSource = component.source; });
    EXPECT_EQ(rootSource, "Prefabs/Crate.prefab");

    std::string boltSource;
    mRegistry->TryGetComponents<fg::PrefabComponent>(
        One("Bolt"), [&](fg::PrefabComponent &component) { boltSource = component.source; });
    EXPECT_EQ(boltSource, "Prefabs/Bolt.prefab");
}

TEST_F(CommandHistorySpec, Undo_LeavesOtherEntitiesAlone)
{
    const auto crate = Spawn("Crate");
    const auto other = Spawn("Other");
    mRegistry->AddComponents(crate, fg::PrefabComponent {.source = "Prefabs/Crate.prefab"});
    mRegistry->ExecuteTasks();

    DeleteAndPush(crate);
    ASSERT_TRUE(mHistory->Undo());
    EXPECT_EQ(Named("Other").size(), 1u);
    EXPECT_TRUE(mRegistry->IsAlive(other));
    EXPECT_EQ(Named("Crate").size(), 1u);
}

TEST_F(CommandHistorySpec, ChildThenParent_UndoUndo_RestoresChildUnderReCreatedParent)
{
    const auto enemy = Spawn("Enemy");
    const auto gun   = Spawn("Gun", enemy);
    mRegistry->ExecuteTasks();

    DeleteAndPush(gun);   // cmd 1: child
    DeleteAndPush(enemy); // cmd 2: parent (no longer holds the gun)
    ASSERT_TRUE(Named("Enemy").empty());

    ASSERT_TRUE(mHistory->Undo()); // parent comes back, without the gun
    EXPECT_EQ(Named("Enemy").size(), 1u);
    EXPECT_TRUE(ChildNames(One("Enemy")).empty());

    // The child's captured parent is the old Enemy handle; the remap resolves it to the new one.
    ASSERT_TRUE(mHistory->Undo());
    EXPECT_EQ(mRegistry->GetParent(One("Gun")), One("Enemy"));
    EXPECT_EQ(ChildNames(One("Enemy")), std::vector<std::string> {"Gun"});

    // Redo both, then undo both again through the same chain.
    ASSERT_TRUE(mHistory->Redo());
    ASSERT_TRUE(mHistory->Redo());
    EXPECT_TRUE(Named("Gun").empty());
    EXPECT_TRUE(Named("Enemy").empty());

    ASSERT_TRUE(mHistory->Undo());
    ASSERT_TRUE(mHistory->Undo());
    EXPECT_EQ(mRegistry->GetParent(One("Gun")), One("Enemy"));
}

TEST_F(CommandHistorySpec, Delete_WithAnUncapturableRoot_DeletesEverythingButPushesNothing)
{
    const auto named     = Spawn("Named");
    const auto unnamed   = mRegistry->CreateEntity(fg::TransformComponent {});
    mRegistry->ExecuteTasks();

    const std::vector<fr::EntityHandle> handles {mRegistry->HandleOf(named),
                                                 mRegistry->HandleOf(unnamed)};
    auto command = DeleteEntitiesCommand::Execute(mScene, mRegistry, mDeleteLogger,
                                                  mHistory->Remap(), handles);
    EXPECT_EQ(command.get(), nullptr);
    EXPECT_TRUE(Named("Named").empty());
    EXPECT_FALSE(mRegistry->IsAlive(unnamed));
    EXPECT_FALSE(mHistory->CanUndo());
}

TEST_F(CommandHistorySpec, Delete_OfOnlyDeadHandles_PushesNothing)
{
    const auto crate = Spawn("Crate");
    const std::vector<fr::EntityHandle> handles {mRegistry->HandleOf(crate)};
    DeleteAndPush(crate);
    ASSERT_TRUE(mHistory->CanUndo());
    mHistory->Clear();

    // The handle is already dead: nothing to capture, so nothing to undo.
    auto gone = DeleteEntitiesCommand::Execute(mScene, mRegistry, mDeleteLogger,
                                               mHistory->Remap(), handles);
    EXPECT_EQ(gone.get(), nullptr);
    EXPECT_FALSE(mHistory->CanUndo());
}

// --- History mechanics --------------------------------------------------------------------------

TEST_F(CommandHistorySpec, Push_ClearsRedo)
{
    int undos = 0;
    int redos = 0;
    auto a = std::make_unique<FakeCommand>();
    a->undos = &undos;
    a->redos = &redos;
    mHistory->Push(std::move(a));
    ASSERT_TRUE(mHistory->Undo());
    EXPECT_TRUE(mHistory->CanRedo());

    auto b = std::make_unique<FakeCommand>();
    b->undos = &undos;
    b->redos = &redos;
    mHistory->Push(std::move(b));
    EXPECT_FALSE(mHistory->CanRedo());
    EXPECT_FALSE(mHistory->Redo());
    EXPECT_EQ(redos, 0);
}

TEST_F(CommandHistorySpec, Capacity_KeepsTheNewest256)
{
    int undos = 0;
    int redos = 0;
    for(int i = 0; i < 270; ++i)
    {
        auto command = std::make_unique<FakeCommand>();
        command->undos = &undos;
        command->redos = &redos;
        mHistory->Push(std::move(command));
    }
    int undone = 0;
    while(mHistory->Undo())
    {
        ++undone;
    }
    EXPECT_EQ(undone, 256);
    EXPECT_EQ(CommandHistory::kCapacity, 256u);
}

TEST_F(CommandHistorySpec, FailedUndo_DropsTheWholeHistory)
{
    int undos = 0;
    int redos = 0;
    auto good = std::make_unique<FakeCommand>();
    good->undos = &undos;
    good->redos = &redos;
    mHistory->Push(std::move(good));
    auto bad = std::make_unique<FakeCommand>();
    bad->undos = &undos;
    bad->redos = &redos;
    bad->ok    = false;
    mHistory->Push(std::move(bad));

    EXPECT_FALSE(mHistory->Undo());
    EXPECT_FALSE(mHistory->CanUndo());
    EXPECT_FALSE(mHistory->CanRedo());
    EXPECT_EQ(undos, 1);
}

TEST_F(CommandHistorySpec, Clear_DropsBothStacksAndTheRemap)
{
    const auto crate    = Spawn("Crate");
    const auto oldHandle = mRegistry->HandleOf(crate);
    DeleteAndPush(crate);
    ASSERT_TRUE(mHistory->Undo());
    // Undo has recorded oldHandle -> the restored entity.
    ASSERT_TRUE(mHistory->Remap()->Resolve(*mRegistry, oldHandle).has_value());

    mHistory->Clear();
    EXPECT_FALSE(mHistory->CanUndo());
    EXPECT_FALSE(mHistory->CanRedo());
    EXPECT_FALSE(mHistory->Remap()->Resolve(*mRegistry, oldHandle).has_value());
}

TEST_F(CommandHistorySpec, EntityRemap_FollowsChainsToTheLiveEntity)
{
    const auto a = Spawn("A");
    const auto b = Spawn("B");
    EntityRemap remap;
    remap.Record(mRegistry->HandleOf(a), mRegistry->HandleOf(b));
    EXPECT_EQ(remap.Resolve(*mRegistry, mRegistry->HandleOf(a)), b);
    EXPECT_EQ(remap.Resolve(*mRegistry, mRegistry->HandleOf(b)), b);
}

// --- Not preserved by undo (these document the current losses) ----------------------------------

TEST_F(CommandHistorySpec, NotPreserved_EntityIdsChange)
{
    const auto crate = Spawn("Crate");
    const auto oldHandle = mRegistry->HandleOf(crate);
    DeleteAndPush(crate);
    ASSERT_TRUE(mHistory->Undo());

    const auto restored = One("Crate");
    EXPECT_NE(mRegistry->HandleOf(restored), oldHandle);
    EXPECT_FALSE(mRegistry->IsAlive(oldHandle));
}

TEST_F(CommandHistorySpec, NotPreserved_SiblingOrder)
{
    const auto parent = Spawn("Parent");
    Spawn("A", parent);
    Spawn("B", parent);
    Spawn("C", parent);
    mRegistry->ExecuteTasks();
    ASSERT_EQ(ChildNames(parent), (std::vector<std::string> {"A", "B", "C"}));

    DeleteAndPush(One("A"));
    ASSERT_TRUE(mHistory->Undo());
    // Restored children are appended, so A moves from first to last.
    EXPECT_EQ(ChildNames(One("Parent")), (std::vector<std::string> {"B", "C", "A"}));
}

TEST_F(CommandHistorySpec, NotPreserved_ExternalReferenceFromDeletedEntityBecomesNull)
{
    fg::FriRegisterUserComponent<HistOrbit>(*mRegistry, *mUserComponents, "HistOrbit");
    const auto survivor = Spawn("Survivor");
    const auto crate    = Spawn("Crate");
    mRegistry->AddComponents(crate, HistOrbit {.target = {survivor}});
    mRegistry->ExecuteTasks();

    DeleteAndPush(crate);
    ASSERT_TRUE(mHistory->Undo());

    fr::Entity target = 0;
    mRegistry->TryGetComponents<HistOrbit>(
        One("Crate"), [&](HistOrbit &orbit) { target = orbit.target.id; });
    EXPECT_EQ(target, fr::NullEntity);
}

TEST_F(CommandHistorySpec, NotPreserved_SurvivorReferenceToDeletedEntityDangles)
{
    fg::FriRegisterUserComponent<HistOrbit>(*mRegistry, *mUserComponents, "HistOrbit");
    const auto crate    = Spawn("Crate");
    const auto survivor = Spawn("Survivor");
    mRegistry->AddComponents(survivor, HistOrbit {.target = {crate}});
    mRegistry->ExecuteTasks();
    const auto oldHandle = mRegistry->HandleOf(crate);

    DeleteAndPush(crate);
    ASSERT_TRUE(mHistory->Undo());

    // The survivor is not relinked: it still holds the dead id, and the restored crate is new.
    fr::Entity target = 0;
    mRegistry->TryGetComponents<HistOrbit>(
        One("Survivor"), [&](HistOrbit &orbit) { target = orbit.target.id; });
    EXPECT_EQ(target, oldHandle.entity);
    EXPECT_NE(mRegistry->HandleOf(One("Crate")), oldHandle);
    EXPECT_FALSE(mRegistry->IsAlive(oldHandle));
}

TEST_F(CommandHistorySpec, NotPreserved_InternalReferenceInsideSubtreeIsKept)
{
    // Not a loss: references between entities of the same subtree are remapped.
    fg::FriRegisterUserComponent<HistOrbit>(*mRegistry, *mUserComponents, "HistOrbit");
    const auto root = Spawn("Root");
    const auto leaf = Spawn("Leaf", root);
    const auto orbiter = Spawn("Orbiter", root);
    mRegistry->AddComponents(orbiter, HistOrbit {.target = {leaf}});
    mRegistry->ExecuteTasks();

    DeleteAndPush(root);
    ASSERT_TRUE(mHistory->Undo());

    const auto restoredLeaf = One("Leaf");
    fr::Entity target = 0;
    mRegistry->TryGetComponents<HistOrbit>(
        One("Orbiter"), [&](HistOrbit &orbit) { target = orbit.target.id; });
    EXPECT_EQ(target, restoredLeaf);
}

TEST_F(CommandHistorySpec, NotPreserved_SharedCustomMaterialIdentity)
{
    // An unnamed material created at runtime, shared by a survivor and the deleted entity.
    const auto custom = mPrimitives->CreateMaterial();
    const auto survivor = Spawn("Survivor");
    const auto crate    = Spawn("Crate");
    mRegistry->ExecuteTasks();
    mRegistry->TryGetComponents<fg::MaterialComponent>(
        survivor, [&](fg::MaterialComponent &m) { m.materialId = custom; });
    mRegistry->TryGetComponents<fg::MaterialComponent>(
        crate, [&](fg::MaterialComponent &m) { m.materialId = custom; });
    mRegistry->ExecuteTasks();

    DeleteAndPush(crate);
    ASSERT_TRUE(mHistory->Undo());

    std::uint32_t survivorMaterial = 0;
    std::uint32_t restoredMaterial = 0;
    mRegistry->TryGetComponents<fg::MaterialComponent>(
        survivor, [&](fg::MaterialComponent &m) { survivorMaterial = m.materialId; });
    mRegistry->TryGetComponents<fg::MaterialComponent>(
        One("Crate"), [&](fg::MaterialComponent &m) { restoredMaterial = m.materialId; });
    EXPECT_EQ(survivorMaterial, custom);
    // Not preserved: the restored entity gets its own material with the same values.
    EXPECT_NE(restoredMaterial, custom);
}

// --- Cameras: primary and locked come back unless another camera holds them ----------------------

TEST_F(CommandHistorySpec, Camera_PrimaryAndLockedComeBackWhenNoOtherCameraHoldsThem)
{
    ClearCameraFlags();
    const auto camera = Spawn("Cam");
    mRegistry->AddComponents(camera, fg::CameraComponent {.primary = true, .locked = true});
    mRegistry->ExecuteTasks();

    DeleteAndPush(camera);
    ASSERT_TRUE(mHistory->Undo());

    bool primary = false;
    bool locked  = false;
    mRegistry->TryGetComponents<fg::CameraComponent>(One("Cam"), [&](fg::CameraComponent &cam) {
        primary = cam.primary;
        locked  = cam.locked;
    });
    EXPECT_TRUE(primary);
    EXPECT_TRUE(locked);
}

TEST_F(CommandHistorySpec, Camera_RestoredPrimaryYieldsToAnotherCameraThatBecamePrimary)
{
    ClearCameraFlags();
    const auto first = Spawn("First");
    mRegistry->AddComponents(first, fg::CameraComponent {.primary = true});
    mRegistry->ExecuteTasks();
    DeleteAndPush(first);

    // Meanwhile another camera takes over as primary.
    const auto second = Spawn("Second");
    mRegistry->AddComponents(second, fg::CameraComponent {.primary = true});
    mRegistry->ExecuteTasks();

    ASSERT_TRUE(mHistory->Undo());
    bool firstPrimary  = true;
    bool secondPrimary = false;
    mRegistry->TryGetComponents<fg::CameraComponent>(One("First"), [&](fg::CameraComponent &cam) {
        firstPrimary = cam.primary;
    });
    mRegistry->TryGetComponents<fg::CameraComponent>(One("Second"), [&](fg::CameraComponent &cam) {
        secondPrimary = cam.primary;
    });
    EXPECT_FALSE(firstPrimary);
    EXPECT_TRUE(secondPrimary);
}

TEST_F(CommandHistorySpec, Camera_RestoredLockYieldsToAnotherLockedCamera)
{
    ClearCameraFlags();
    const auto first = Spawn("First");
    mRegistry->AddComponents(first, fg::CameraComponent {.locked = true});
    mRegistry->ExecuteTasks();
    DeleteAndPush(first);

    const auto second = Spawn("Second");
    mRegistry->AddComponents(second, fg::CameraComponent {.locked = true});
    mRegistry->ExecuteTasks();

    ASSERT_TRUE(mHistory->Undo());
    bool firstLocked  = true;
    bool secondLocked = false;
    mRegistry->TryGetComponents<fg::CameraComponent>(One("First"), [&](fg::CameraComponent &cam) {
        firstLocked = cam.locked;
    });
    mRegistry->TryGetComponents<fg::CameraComponent>(One("Second"), [&](fg::CameraComponent &cam) {
        secondLocked = cam.locked;
    });
    EXPECT_FALSE(firstLocked);
    EXPECT_TRUE(secondLocked);
}

// --- Terrain: exact in-memory state (the prefab JSON would quantise heights to 16 bits) -----------

TEST_F(CommandHistorySpec, Terrain_HeightsWeightsHolesLayersAndFoliageComeBackExactly)
{
    // "Ground" is taken by the default scene.
    const auto ground = Spawn("TerrainProbe");
    mRegistry->AddComponents(ground, fg::TerrainComponent {});
    mRegistry->ExecuteTasks();
    fg::TerrainComponent before {};
    mRegistry->TryGetComponents<fg::TerrainComponent>(ground, [&](fg::TerrainComponent &t) {
        // Values the 16-bit prefab quantisation (step ~0.0039 m over 256 m) cannot represent.
        t.data.SetHeight(3, 5, 0.123456789f);
        t.data.SetHeight(10, 10, -37.3125f);
        fra::TerrainWeights weights {};
        weights[0] = 55;
        weights[1] = 200;
        t.data.SetWeights(3, 5, weights);
        t.data.SetCellHole(7, 7, true);
        t.layers[0].tileSize = 7.25f;
        t.antiTiling         = 0.37f;
        t.macroVariation     = 0.21f;
        t.castShadows        = false;
        t.collision          = false;
        t.foliageTypes.push_back({.name = "Tree", .asset = "Cone", .minScale = 0.31f});
        t.foliage.push_back({.type = 0, .x = 12.345f, .z = 6.789f, .yaw = 0.1234567f,
                             .scale = 1.0123f});
        t.foliageRevision = 9;
        before            = t;
    });

    DeleteAndPush(ground);
    ASSERT_TRUE(mHistory->Undo());

    fg::TerrainComponent after {};
    mRegistry->TryGetComponents<fg::TerrainComponent>(One("TerrainProbe"),
                                                      [&](fg::TerrainComponent &t) { after = t; });
    ASSERT_EQ(after.data.Desc().resolution, before.data.Desc().resolution);
    std::size_t mismatches = 0;
    const auto side        = before.data.Desc().resolution;
    for(std::uint32_t z = 0; z < side; ++z)
    {
        for(std::uint32_t x = 0; x < side; ++x)
        {
            mismatches += after.data.Height(x, z) != before.data.Height(x, z);
        }
    }
    EXPECT_EQ(mismatches, 0u);
    EXPECT_EQ(after.data.Height(3, 5), 0.123456789f);
    EXPECT_EQ(after.data.Weights(3, 5), before.data.Weights(3, 5));
    EXPECT_TRUE(after.data.CellHole(7, 7));
    EXPECT_EQ(after.layers, before.layers);
    EXPECT_EQ(after.foliageTypes, before.foliageTypes);
    EXPECT_EQ(after.foliage, before.foliage);
    EXPECT_EQ(after.foliageRevision, 9u);
    EXPECT_EQ(after.antiTiling, 0.37f);
    EXPECT_EQ(after.macroVariation, 0.21f);
    EXPECT_FALSE(after.castShadows);
    EXPECT_FALSE(after.collision);
}

// --- Every component registered by FriggaExtension ---------------------------------------------

TEST_F(CommandHistorySpec, Survives_Transform) { ExpectSurvivesUndo(); }

TEST_F(CommandHistorySpec, Survives_Mesh)
{
    // With a material: the loader gives a mesh without one the default material.
    ExpectSurvivesUndo(fg::MeshComponent {
                           .meshId      = mPrimitives->GetMesh(fg::PrimitiveType::Sphere),
                           .castShadows = false},
                       fg::MaterialComponent {.materialId = mPrimitives->GetDefaultMaterial()});
}

TEST_F(CommandHistorySpec, Survives_Material)
{
    ExpectSurvivesUndo(fg::MaterialComponent {.materialId = mPrimitives->GetDefaultMaterial()});
}

TEST_F(CommandHistorySpec, Survives_Camera)
{
    ExpectSurvivesUndo(fg::CameraComponent {.fovDegrees = 35.0f});
}

TEST_F(CommandHistorySpec, Survives_Light)
{
    ExpectSurvivesUndo(fg::LightComponent {.radius = 9.0f, .intensity = 12.0f});
}

TEST_F(CommandHistorySpec, Survives_RigidBody)
{
    ExpectSurvivesUndo(fg::RigidBodyComponent {.mass = 3.0f});
}

TEST_F(CommandHistorySpec, Survives_Billboard)
{
    ExpectSurvivesUndo(fg::BillboardComponent {.sdf = true, .clipMax = 0.5f});
}

TEST_F(CommandHistorySpec, Survives_BillboardText)
{
    ExpectSurvivesUndo(fg::BillboardTextComponent {.text = "Hi"});
}

TEST_F(CommandHistorySpec, Survives_HealthBar)
{
    ExpectSurvivesUndo(fg::HealthBarComponent {.fill = 0.4f});
}

TEST_F(CommandHistorySpec, Survives_ParticleEmitter)
{
    ExpectSurvivesUndo(fg::ParticleEmitterComponent {});
}

TEST_F(CommandHistorySpec, Survives_PostProcess)
{
    ExpectSurvivesUndo(fg::PostProcessComponent {.name = "Glow", .bands = 2.0f});
}

TEST_F(CommandHistorySpec, Survives_Animator)
{
    ExpectSurvivesUndo(fg::AnimatorComponent {.modelSource = "Models/Probe.glb",
                                              .clipName    = "Walk",
                                              .speed       = 2.0f});
}

TEST_F(CommandHistorySpec, Delete_AnimatorWithoutModel_IsDeletedButNotUndoable)
{
    // The loader rejects it, so undo could not bring it back. Delete still happens; nothing is
    // pushed and the entity is not lost to a failed undo later.
    const auto probe = mRegistry->CreateEntity(
        fg::NameComponent {.name = "NoModel"}, fg::TransformComponent {},
        fg::AnimatorComponent {.clipName = "Walk"});
    mRegistry->ExecuteTasks();
    const std::vector<fr::EntityHandle> handles {mRegistry->HandleOf(probe)};
    auto command = DeleteEntitiesCommand::Execute(mScene, mRegistry, mDeleteLogger,
                                                  mHistory->Remap(), handles);
    EXPECT_EQ(command.get(), nullptr);
    EXPECT_TRUE(Named("NoModel").empty());
    EXPECT_FALSE(mHistory->CanUndo());
}

TEST_F(CommandHistorySpec, Survives_AudioSource)
{
    ExpectSurvivesUndo(fg::AudioSourceComponent {.eventPath = "Audio/Step", .volume = 0.5f,
                                                 .loop = true});
}

TEST_F(CommandHistorySpec, Survives_AudioListener)
{
    ExpectSurvivesUndo(fg::AudioListenerComponent {});
}

TEST_F(CommandHistorySpec, Survives_AudioZone)
{
    ExpectSurvivesUndo(fg::AudioZoneComponent {.priority = 2, .snapshot = "Cave"});
}

TEST_F(CommandHistorySpec, Survives_Prefab)
{
    ExpectSurvivesUndo(fg::PrefabComponent {.source = "Prefabs/Probe.prefab"});
}

TEST_F(CommandHistorySpec, Survives_Layer)
{
    fg::SceneLayer layer;
    layer.name = "Props";
    mScene->GetLayers().push_back(layer);
    ExpectSurvivesUndo(fg::LayerComponent {.layer = "Props"});
}

TEST_F(CommandHistorySpec, Survives_PhysicsJoint)
{
    ExpectSurvivesUndo(fg::PhysicsJointComponent {});
}

TEST_F(CommandHistorySpec, Survives_NavMeshSurface)
{
    ExpectSurvivesUndo(fg::NavMeshSurfaceComponent {});
}

TEST_F(CommandHistorySpec, Survives_NavAgent)
{
    ExpectSurvivesUndo(fg::NavAgentComponent {});
}

TEST_F(CommandHistorySpec, Survives_NavFollow)
{
    ExpectSurvivesUndo(fg::NavFollowComponent {});
}

TEST_F(CommandHistorySpec, Survives_NavPatrol)
{
    ExpectSurvivesUndo(fg::NavPatrolComponent {});
}

TEST_F(CommandHistorySpec, Survives_Terrain)
{
    ExpectSurvivesUndo(fg::TerrainComponent {});
}

TEST_F(CommandHistorySpec, NotPreserved_SceneMainCameraPointerIsNotRepointed)
{
    // Scene::mMainCameraEntity has no public setter. Undo restores the camera's flags but the
    // scene's pointer keeps its old value, so it does not name the restored camera.
    ClearCameraFlags();
    const auto camera = Spawn("Cam");
    mRegistry->AddComponents(camera, fg::CameraComponent {.primary = true});
    mRegistry->ExecuteTasks();

    DeleteAndPush(camera);
    ASSERT_TRUE(mHistory->Undo());

    EXPECT_NE(mScene->GetMainCameraEntity(), One("Cam"));
}

// --- Shared request and selection (ApplyPendingHistory) -----------------------------------------

TEST_F(CommandHistorySpec, Request_NewestWinsAndIsTakenOnce)
{
    EXPECT_EQ(mHistory->TakeRequest(), HistoryStep::None);
    mHistory->RequestStep(HistoryStep::Undo);
    mHistory->RequestStep(HistoryStep::Redo);
    EXPECT_EQ(mHistory->TakeRequest(), HistoryStep::Redo);
    EXPECT_EQ(mHistory->TakeRequest(), HistoryStep::None);
}

TEST_F(CommandHistorySpec, Apply_UndoRunsOnceAndRestoresTheDeletedEntity)
{
    SelectionContext selection;
    const auto crate = Spawn("Crate");
    DeleteAndPush(crate);
    ASSERT_TRUE(Named("Crate").empty());

    // Two panels may both request the same key press: only one undo runs.
    mHistory->RequestStep(HistoryStep::Undo);
    mHistory->RequestStep(HistoryStep::Undo);
    EXPECT_TRUE(ApplyPendingHistory(*mHistory, selection, *mRegistry, false));
    EXPECT_EQ(Named("Crate").size(), 1u);
    // The second request was merged into the first, so nothing is left to run.
    EXPECT_FALSE(ApplyPendingHistory(*mHistory, selection, *mRegistry, false));
    EXPECT_FALSE(mHistory->CanUndo());
    EXPECT_TRUE(mHistory->CanRedo());
}

TEST_F(CommandHistorySpec, Apply_WhilePlaying_ConsumesTheRequestWithoutRunningIt)
{
    SelectionContext selection;
    const auto crate = Spawn("Crate");
    DeleteAndPush(crate);

    mHistory->RequestStep(HistoryStep::Undo);
    EXPECT_FALSE(ApplyPendingHistory(*mHistory, selection, *mRegistry, true));
    EXPECT_TRUE(Named("Crate").empty());
    EXPECT_TRUE(mHistory->CanUndo());
    EXPECT_EQ(mHistory->TakeRequest(), HistoryStep::None);
}

TEST_F(CommandHistorySpec, Apply_KeepsSurvivingSelectionAndDropsDeletedEntities)
{
    SelectionContext selection;
    const auto keep  = Spawn("Keep");
    const auto crate = Spawn("Crate");
    mRegistry->ExecuteTasks();
    DeleteAndPush(crate);
    ASSERT_TRUE(mHistory->Undo());
    // Undo re-created the crate under a new handle; the old selection must not follow it.
    selection.Select(keep);
    selection.Add(crate);

    mHistory->RequestStep(HistoryStep::Redo);
    ASSERT_TRUE(ApplyPendingHistory(*mHistory, selection, *mRegistry, false));

    EXPECT_TRUE(selection.Contains(keep));
    EXPECT_EQ(selection.Count(), 1u);
    EXPECT_EQ(selection.Get(), keep);
}

TEST_F(CommandHistorySpec, Apply_SelectionOfAnEntityThatUndoRecreatesIsNotRevivedByItsOldId)
{
    SelectionContext selection;
    const auto crate = Spawn("Crate");
    mRegistry->ExecuteTasks();
    // The selection still holds the crate when it is deleted (the Hierarchy normally drops it).
    selection.Select(crate);
    DeleteAndPush(crate);

    mHistory->RequestStep(HistoryStep::Undo);
    ASSERT_TRUE(ApplyPendingHistory(*mHistory, selection, *mRegistry, false));
    const auto restored = One("Crate");
    ASSERT_NE(restored, fr::NullEntity);
    EXPECT_FALSE(selection.Contains(restored));
    EXPECT_FALSE(selection.HasSelection());
}

// --- Transform edits (TransformCommand) ---------------------------------------------------------

namespace
{
    /// Moves @p entity to @p to the way a finished gizmo drag leaves it, and returns the entry
    /// (start pose captured first).
    TransformCommand::Entry MoveEntry(fr::Registry &registry, fr::Entity entity, fra::Vec3 to)
    {
        TransformCommand::Entry entry{.handle = registry.HandleOf(entity)};
        registry.TryGetComponents<fg::TransformComponent>(
            entity, [&](fg::TransformComponent &local) { entry.before = local; });
        registry.TryGetComponents<fg::TransformComponent>(entity,
                                                          [&](fg::TransformComponent &local) {
                                                              local.position = to;
                                                              entry.after    = local;
                                                          });
        fg::TransformUtil::Flush(registry);
        return entry;
    }

    /// Local x of @p entity, or -999 when it has no transform.
    float LocalX(fr::Registry &registry, fr::Entity entity)
    {
        float x = -999.0f;
        registry.TryGetComponents<fg::TransformComponent>(
            entity, [&](fg::TransformComponent &local) { x = local.position.x; });
        return x;
    }
} // namespace

TEST_F(CommandHistorySpec, Transform_UndoRestoresTheStartPoseAndRedoReappliesTheEnd)
{
    const auto crate = Spawn("Crate");
    auto command     = TransformCommand::Make(mRegistry, mHistory->Remap(),
                                              {MoveEntry(*mRegistry, crate, {5.0f, 0.0f, 0.0f})});
    ASSERT_NE(command.get(), nullptr);
    mHistory->Push(std::move(command));

    ASSERT_TRUE(mHistory->Undo());
    EXPECT_NEAR(LocalX(*mRegistry, crate), 0.0f, 1e-4f);
    ASSERT_TRUE(mHistory->Redo());
    EXPECT_NEAR(LocalX(*mRegistry, crate), 5.0f, 1e-4f);
}

TEST_F(CommandHistorySpec, Transform_MultiSelection_OneUndoRestoresEveryEntity)
{
    const auto a = Spawn("A");
    const auto b = Spawn("B", fr::NullEntity,
                         fg::TransformComponent{
                             .position = {1.0f, 0, 0}
    });
    mRegistry->ExecuteTasks();
    auto command = TransformCommand::Make(mRegistry, mHistory->Remap(),
                                          {MoveEntry(*mRegistry, a, {4.0f, 0.0f, 0.0f}),
                                           MoveEntry(*mRegistry, b, {6.0f, 0.0f, 0.0f})});
    ASSERT_NE(command.get(), nullptr);
    mHistory->Push(std::move(command));

    ASSERT_TRUE(mHistory->Undo());
    EXPECT_NEAR(LocalX(*mRegistry, a), 0.0f, 1e-4f);
    EXPECT_NEAR(LocalX(*mRegistry, b), 1.0f, 1e-4f);
}

TEST_F(CommandHistorySpec, Transform_WithoutRealChange_PushesNothing)
{
    const auto crate = Spawn("Crate");
    TransformCommand::Entry still{.handle = mRegistry->HandleOf(crate)};
    mRegistry->TryGetComponents<fg::TransformComponent>(crate, [&](fg::TransformComponent &local) {
        still.before = local;
        still.after  = local;
    });
    // Re-decomposing a matrix can move a float by rounding: that is not an edit.
    still.after.position.x += 1e-9f;

    EXPECT_EQ(TransformCommand::Make(mRegistry, mHistory->Remap(), {still}).get(), nullptr);
}

TEST_F(CommandHistorySpec, Transform_FollowsAnEntityThatAnEarlierUndoRecreated)
{
    const auto crate = Spawn("Crate");
    auto move        = TransformCommand::Make(mRegistry, mHistory->Remap(),
                                              {MoveEntry(*mRegistry, crate, {5.0f, 0.0f, 0.0f})});
    ASSERT_NE(move.get(), nullptr);
    mHistory->Push(std::move(move));
    DeleteAndPush(crate);

    // Undo the delete first: the crate comes back under a new handle, still at the moved pose.
    ASSERT_TRUE(mHistory->Undo());
    EXPECT_NEAR(LocalX(*mRegistry, One("Crate")), 5.0f, 1e-4f);

    // The move's entry still holds the old handle; the remap leads it to the restored crate.
    ASSERT_TRUE(mHistory->Undo());
    EXPECT_NEAR(LocalX(*mRegistry, One("Crate")), 0.0f, 1e-4f);
}

TEST_F(CommandHistorySpec, Transform_OneEntityGone_UndoChangesNothing)
{
    const auto a = Spawn("A");
    const auto b = Spawn("B");
    mRegistry->ExecuteTasks();
    auto command = TransformCommand::Make(mRegistry, mHistory->Remap(),
                                          {MoveEntry(*mRegistry, a, {4.0f, 0.0f, 0.0f}),
                                           MoveEntry(*mRegistry, b, {6.0f, 0.0f, 0.0f})});
    ASSERT_NE(command.get(), nullptr);

    mRegistry->DestroyEntity(b);
    fg::TransformUtil::Flush(*mRegistry);

    // All or nothing: the surviving entity keeps its edited pose.
    EXPECT_FALSE(command->Undo());
    EXPECT_NEAR(LocalX(*mRegistry, a), 4.0f, 1e-4f);
}

// --- Creation (CreateEntitiesCommand, CommitPendingCreations) -----------------------------------

TEST_F(CommandHistorySpec, Create_UndoDeletesAndRedoRestores)
{
    const auto crate = Spawn("Crate");
    mRegistry->ExecuteTasks();
    const std::vector<fr::EntityHandle> roots{mRegistry->HandleOf(crate)};
    auto command =
        CreateEntitiesCommand::Make(mScene, mRegistry, mDeleteLogger, mHistory->Remap(), roots);
    ASSERT_NE(command.get(), nullptr);
    mHistory->Push(std::move(command));

    ASSERT_TRUE(mHistory->Undo());
    EXPECT_TRUE(Named("Crate").empty());
    ASSERT_TRUE(mHistory->Redo());
    ASSERT_EQ(Named("Crate").size(), 1u);
    EXPECT_TRUE(mRegistry->HasComponent<fg::MeshComponent>(One("Crate")));
}

TEST_F(CommandHistorySpec, Create_UndoThenRedoKeepsEditsMadeBeforeTheUndo)
{
    const auto crate = Spawn("Crate");
    mRegistry->ExecuteTasks();
    const std::vector<fr::EntityHandle> roots{mRegistry->HandleOf(crate)};
    mHistory->Push(
        CreateEntitiesCommand::Make(mScene, mRegistry, mDeleteLogger, mHistory->Remap(), roots));

    // The user moves the new crate before undoing the creation.
    mRegistry->TryGetComponents<fg::TransformComponent>(
        crate, [](fg::TransformComponent &local) { local.position.x = 7.0f; });
    fg::TransformUtil::Flush(*mRegistry);

    ASSERT_TRUE(mHistory->Undo());
    ASSERT_TRUE(mHistory->Redo());
    EXPECT_NEAR(LocalX(*mRegistry, One("Crate")), 7.0f, 1e-4f);
}

TEST_F(CommandHistorySpec, Create_ChildrenComeBackUnderTheirRestoredParent)
{
    const auto enemy = Spawn("Enemy");
    Spawn("Gun", enemy);
    mRegistry->ExecuteTasks();
    const std::vector<fr::EntityHandle> roots{mRegistry->HandleOf(enemy)};
    mHistory->Push(
        CreateEntitiesCommand::Make(mScene, mRegistry, mDeleteLogger, mHistory->Remap(), roots));

    ASSERT_TRUE(mHistory->Undo());
    EXPECT_TRUE(Named("Gun").empty());
    ASSERT_TRUE(mHistory->Redo());
    EXPECT_EQ(ChildNames(One("Enemy")), std::vector<std::string>{"Gun"});
}

TEST_F(CommandHistorySpec, Create_UnnamedRoot_PushesNothing)
{
    const auto unnamed = mRegistry->CreateEntity(fg::TransformComponent{});
    mRegistry->ExecuteTasks();
    const std::vector<fr::EntityHandle> roots{mRegistry->HandleOf(unnamed)};

    EXPECT_EQ(
        CreateEntitiesCommand::Make(mScene, mRegistry, mDeleteLogger, mHistory->Remap(), roots)
            .get(),
        nullptr);
}

TEST_F(CommandHistorySpec, Commit_OneUserActionIsOneEntry_AndPlayingDropsCreations)
{
    const auto a = Spawn("A");
    const auto b = Spawn("B");
    mRegistry->ExecuteTasks();
    mHistory->RecordCreated(mRegistry->HandleOf(a));
    mHistory->RecordCreated(mRegistry->HandleOf(b));

    EXPECT_TRUE(CommitPendingCreations(*mHistory, mScene, mRegistry, mDeleteLogger, false));
    ASSERT_TRUE(mHistory->Undo());
    EXPECT_TRUE(Named("A").empty());
    EXPECT_TRUE(Named("B").empty());
    EXPECT_FALSE(mHistory->CanUndo());

    // A creation made while playing is not recorded, and is not committed later either.
    const auto c = Spawn("C");
    mRegistry->ExecuteTasks();
    mHistory->RecordCreated(mRegistry->HandleOf(c));
    EXPECT_FALSE(CommitPendingCreations(*mHistory, mScene, mRegistry, mDeleteLogger, true));
    EXPECT_FALSE(mHistory->CanUndo());
    EXPECT_FALSE(CommitPendingCreations(*mHistory, mScene, mRegistry, mDeleteLogger, false));
}

// --- Reparent and rename ------------------------------------------------------------------------

TEST_F(CommandHistorySpec, Reparent_UndoRestoresOldParentPoseAndLayer_RedoMovesAgain)
{
    fg::SceneLayer layer;
    layer.name = "Props";
    mScene->GetLayers().push_back(layer);
    const auto oldParent = Spawn("Old");
    const auto newParent = Spawn("New");
    const auto child     = Spawn("Child", oldParent,
                                 fg::TransformComponent{
                                     .position = {1, 2, 3}
    });
    mRegistry->ExecuteTasks();
    fg::SceneLayers::Assign(*mRegistry, {child}, "Props");
    fg::TransformUtil::Flush(*mRegistry);
    const auto before = ReparentCommand::Capture(*mRegistry, child);

    fg::TransformUtil::Reparent(*mRegistry, child, newParent, false);
    fg::TransformUtil::Flush(*mRegistry);
    auto command =
        ReparentCommand::Make(mRegistry, mHistory->Remap(),
                              {
                                  {.handle = mRegistry->HandleOf(child),
                                   .before = before,
                                   .after  = ReparentCommand::Capture(*mRegistry, child)}
    });
    ASSERT_NE(command.get(), nullptr);
    mHistory->Push(std::move(command));
    ASSERT_EQ(mRegistry->GetParent(child), newParent);

    ASSERT_TRUE(mHistory->Undo());
    EXPECT_EQ(mRegistry->GetParent(child), oldParent);
    EXPECT_NEAR(LocalX(*mRegistry, child), 1.0f, 1e-4f);
    EXPECT_EQ(fg::SceneLayers::LayerOf(*mRegistry, child), "Props");

    ASSERT_TRUE(mHistory->Redo());
    EXPECT_EQ(mRegistry->GetParent(child), newParent);
}

TEST_F(CommandHistorySpec, Reparent_WithoutRealChange_PushesNothing)
{
    const auto parent = Spawn("Parent");
    const auto child  = Spawn("Child");
    mRegistry->ExecuteTasks();
    const auto pose = ReparentCommand::Capture(*mRegistry, child);
    EXPECT_EQ(ReparentCommand::Make(
                  mRegistry, mHistory->Remap(),
                  {
                      {.handle = mRegistry->HandleOf(child), .before = pose, .after = pose}
    })
                  .get(),
              nullptr);
    (void)parent;
}

TEST_F(CommandHistorySpec, Reparent_OldParentGone_UndoFailsAndChangesNothing)
{
    const auto oldParent = Spawn("Old");
    const auto newParent = Spawn("New");
    const auto child     = Spawn("Child", oldParent);
    mRegistry->ExecuteTasks();
    const auto before = ReparentCommand::Capture(*mRegistry, child);
    fg::TransformUtil::Reparent(*mRegistry, child, newParent, false);
    fg::TransformUtil::Flush(*mRegistry);
    auto command =
        ReparentCommand::Make(mRegistry, mHistory->Remap(),
                              {
                                  {.handle = mRegistry->HandleOf(child),
                                   .before = before,
                                   .after  = ReparentCommand::Capture(*mRegistry, child)}
    });
    ASSERT_NE(command.get(), nullptr);

    mRegistry->DestroyEntity(oldParent);
    fg::TransformUtil::Flush(*mRegistry);
    EXPECT_FALSE(command->Undo());
    EXPECT_EQ(mRegistry->GetParent(child), newParent);
}

TEST_F(CommandHistorySpec, Reparent_OldParentRecreatedByAnEarlierUndo_IsFoundThroughTheRemap)
{
    const auto oldParent = Spawn("Old");
    const auto newParent = Spawn("New");
    const auto child     = Spawn("Child", oldParent);
    mRegistry->ExecuteTasks();
    const auto before = ReparentCommand::Capture(*mRegistry, child);
    fg::TransformUtil::Reparent(*mRegistry, child, newParent, false);
    fg::TransformUtil::Flush(*mRegistry);
    mHistory->Push(
        ReparentCommand::Make(mRegistry, mHistory->Remap(),
                              {
                                  {.handle = mRegistry->HandleOf(child),
                                   .before = before,
                                   .after  = ReparentCommand::Capture(*mRegistry, child)}
    }));
    DeleteAndPush(oldParent);

    ASSERT_TRUE(mHistory->Undo()); // the old parent comes back under a new handle
    ASSERT_TRUE(mHistory->Undo()); // the move goes back under it
    EXPECT_EQ(mRegistry->GetParent(One("Child")), One("Old"));
}

TEST_F(CommandHistorySpec, Rename_UndoRestoresTheName_RedoAppliesIt)
{
    const auto crate = Spawn("Crate");
    mRegistry->ExecuteTasks();
    fg::TransformUtil::Flush(*mRegistry);
    auto command = RenameCommand::Make(mRegistry, mHistory->Remap(), mRegistry->HandleOf(crate),
                                       "Crate", "Box");
    ASSERT_NE(command.get(), nullptr);
    mRegistry->TryGetComponents<fg::NameComponent>(
        crate, [](fg::NameComponent &name) { name.name = "Box"; });
    mHistory->Push(std::move(command));

    ASSERT_TRUE(mHistory->Undo());
    EXPECT_EQ(Named("Crate").size(), 1u);
    EXPECT_TRUE(Named("Box").empty());
    ASSERT_TRUE(mHistory->Redo());
    EXPECT_EQ(Named("Box").size(), 1u);
}

TEST_F(CommandHistorySpec, Rename_SameName_PushesNothing)
{
    const auto crate = Spawn("Crate");
    EXPECT_EQ(RenameCommand::Make(mRegistry, mHistory->Remap(), mRegistry->HandleOf(crate), "Crate",
                                  "Crate")
                  .get(),
              nullptr);
}

TEST_F(CommandHistorySpec, Rename_EntityGone_UndoFails)
{
    const auto crate = Spawn("Crate");
    mRegistry->ExecuteTasks();
    auto command = RenameCommand::Make(mRegistry, mHistory->Remap(), mRegistry->HandleOf(crate),
                                       "Crate", "Box");
    ASSERT_NE(command.get(), nullptr);
    mRegistry->DestroyEntity(crate);
    fg::TransformUtil::Flush(*mRegistry);
    EXPECT_FALSE(command->Undo());
}

// --- Component edits (ComponentTracker, ComponentStateCommand) -----------------------------------

TEST_F(CommandHistorySpec, Component_AddedKinds_UndoRemovesAndRedoRestores)
{
    ExpectAddRoundTrip("light", fg::LightComponent {});
    ExpectAddRoundTrip("healthBar", fg::HealthBarComponent {});
    ExpectAddRoundTrip("billboard", fg::BillboardComponent {});
    ExpectAddRoundTrip("billboardText", fg::BillboardTextComponent {.text = "Label"});
    ExpectAddRoundTrip("particles", fg::ParticleEmitterComponent {});
    ExpectAddRoundTrip("postProcess", fg::PostProcessComponent {});
    ExpectAddRoundTrip("audioSource", fg::AudioSourceComponent {});
}

TEST_F(CommandHistorySpec, Component_RemovedKind_UndoRestoresTheExactJson)
{
    ComponentTracker tracker;
    const auto entity = Spawn("Remover");
    const auto handle = mRegistry->HandleOf(entity);
    mRegistry->AddComponents(entity, fg::LightComponent {.intensity = 3.0f});
    mRegistry->ExecuteTasks();
    ASSERT_EQ(TrackSelection(tracker, {handle}), nullptr);
    const auto before = ComponentJson(entity, "light");
    ASSERT_FALSE(before.empty());

    ASSERT_TRUE(fg::SceneSerializer::RemoveComponent(*mScene, entity, "light"));
    auto command = TrackSelection(tracker, {handle});
    ASSERT_NE(command.get(), nullptr);
    mHistory->Push(std::move(command));
    EXPECT_FALSE(mRegistry->HasComponent<fg::LightComponent>(entity));

    ASSERT_TRUE(mHistory->Undo());
    EXPECT_EQ(ComponentJson(entity, "light"), before);
}

TEST_F(CommandHistorySpec, Component_FieldEdit_IsOneEntryAndRoundTripsExactly)
{
    ComponentTracker tracker;
    const auto entity = Spawn("Editable", fr::NullEntity, {.position = {1.0f, 0.0f, 0.0f}});
    const auto handle = mRegistry->HandleOf(entity);
    mRegistry->AddComponents(entity, fg::HealthBarComponent {});
    mRegistry->ExecuteTasks();
    ASSERT_EQ(TrackSelection(tracker, {handle}), nullptr);
    const auto beforeHealth = ComponentJson(entity, "healthBar");
    const auto beforeTransform = ComponentJson(entity, "transform");

    mRegistry->TryGetComponents<fg::HealthBarComponent>(
        entity, [](fg::HealthBarComponent &bar) { bar.offset = {0.0f, 2.0f, 0.0f}; });
    mRegistry->TryGetComponents<fg::TransformComponent>(
        entity, [](fg::TransformComponent &local) { local.position = {5.0f, 0.0f, 0.0f}; });
    auto command = TrackSelection(tracker, {handle});
    ASSERT_NE(command.get(), nullptr);
    mHistory->Push(std::move(command));
    const auto afterHealth = ComponentJson(entity, "healthBar");
    const auto afterTransform = ComponentJson(entity, "transform");
    ASSERT_NE(afterHealth, beforeHealth);

    // Both components in one entry: one undo puts both back.
    ASSERT_TRUE(mHistory->Undo());
    EXPECT_EQ(ComponentJson(entity, "healthBar"), beforeHealth);
    EXPECT_EQ(ComponentJson(entity, "transform"), beforeTransform);
    EXPECT_FALSE(mHistory->CanUndo());
    ASSERT_TRUE(mHistory->Redo());
    EXPECT_EQ(ComponentJson(entity, "healthBar"), afterHealth);
    EXPECT_EQ(ComponentJson(entity, "transform"), afterTransform);
}

TEST_F(CommandHistorySpec, Component_WhileInteracting_NothingIsRecordedUntilItSettles)
{
    ComponentTracker tracker;
    const auto entity = Spawn("Dragged");
    const auto handle = mRegistry->HandleOf(entity);
    ASSERT_EQ(TrackSelection(tracker, {handle}), nullptr);

    mRegistry->TryGetComponents<fg::TransformComponent>(
        entity, [](fg::TransformComponent &local) { local.position.x = 1.0f; });
    EXPECT_EQ(TrackSelection(tracker, {handle}, false, true), nullptr);
    mRegistry->TryGetComponents<fg::TransformComponent>(
        entity, [](fg::TransformComponent &local) { local.position.x = 2.0f; });
    EXPECT_EQ(TrackSelection(tracker, {handle}, false, true), nullptr);

    // Settled: one entry for the whole drag, not one per frame.
    auto command = TrackSelection(tracker, {handle});
    ASSERT_NE(command.get(), nullptr);
    mHistory->Push(std::move(command));
    ASSERT_TRUE(mHistory->Undo());
    EXPECT_FALSE(mHistory->CanUndo());
    fg::TransformComponent local {};
    mRegistry->TryGetComponents<fg::TransformComponent>(
        entity, [&](fg::TransformComponent &value) { local = value; });
    EXPECT_FLOAT_EQ(local.position.x, 0.0f);
}

TEST_F(CommandHistorySpec, Component_GizmoTransformAlreadyPushed_IsNotRecordedAgain)
{
    ComponentTracker tracker;
    const auto entity = Spawn("Gizmo");
    const auto handle = mRegistry->HandleOf(entity);
    ASSERT_EQ(TrackSelection(tracker, {handle}), nullptr);

    // What EditorLayer does when a gizmo drag ends: the pose changes and TransformCommand records
    // it. The tracker must not record the same pose a second time.
    fg::TransformComponent start {};
    mRegistry->TryGetComponents<fg::TransformComponent>(
        entity, [&](fg::TransformComponent &local) { start = local; });
    fg::TransformComponent end = start;
    end.position               = {4.0f, 0.0f, 0.0f};
    mRegistry->TryGetComponents<fg::TransformComponent>(
        entity, [&](fg::TransformComponent &local) { local.position = end.position; });
    fg::TransformUtil::MarkDirty(*mRegistry, entity);
    fg::TransformUtil::Flush(*mRegistry);

    auto transform = TransformCommand::Make(
        mRegistry, mHistory->Remap(), {TransformCommand::Entry {.handle = handle, .before = start,
                                                                .after  = end}});
    ASSERT_NE(transform.get(), nullptr);
    mHistory->Push(std::move(transform));

    EXPECT_EQ(TrackSelection(tracker, {handle}), nullptr);
    ASSERT_TRUE(mHistory->Undo());
    EXPECT_FALSE(mHistory->CanUndo());
}

TEST_F(CommandHistorySpec, Component_SelectionChangeKeepsTheEditOfTheOldEntity)
{
    ComponentTracker tracker;
    const auto first  = Spawn("First");
    const auto second = Spawn("Second");
    const auto a      = mRegistry->HandleOf(first);
    const auto b      = mRegistry->HandleOf(second);
    ASSERT_EQ(TrackSelection(tracker, {a}), nullptr);

    mRegistry->AddComponents(first, fg::LightComponent {});
    mRegistry->ExecuteTasks();
    // The click that edits and moves the selection lands in the same update.
    auto command = TrackSelection(tracker, {b});
    ASSERT_NE(command.get(), nullptr);
    mHistory->Push(std::move(command));
    ASSERT_TRUE(mHistory->Undo());
    EXPECT_FALSE(mRegistry->HasComponent<fg::LightComponent>(first));
}

TEST_F(CommandHistorySpec, Component_WhilePlaying_NothingIsRecorded)
{
    ComponentTracker tracker;
    const auto entity = Spawn("Playing");
    const auto handle = mRegistry->HandleOf(entity);
    ASSERT_EQ(TrackSelection(tracker, {handle}), nullptr);
    mRegistry->AddComponents(entity, fg::LightComponent {});
    mRegistry->ExecuteTasks();
    EXPECT_EQ(TrackSelection(tracker, {handle}, true), nullptr);
    EXPECT_EQ(TrackSelection(tracker, {handle}), nullptr);
    EXPECT_FALSE(mHistory->CanUndo());
}

TEST_F(CommandHistorySpec, Component_EditOfADeletedThenRecreatedEntity_UndoesThroughTheRemap)
{
    ComponentTracker tracker;
    const auto entity = Spawn("Recreated", fr::NullEntity, {.position = {1.0f, 0.0f, 0.0f}});
    const auto handle = mRegistry->HandleOf(entity);
    ASSERT_EQ(TrackSelection(tracker, {handle}), nullptr);

    mRegistry->TryGetComponents<fg::TransformComponent>(
        entity, [](fg::TransformComponent &local) { local.position = {5.0f, 0.0f, 0.0f}; });
    auto edit = TrackSelection(tracker, {handle});
    ASSERT_NE(edit.get(), nullptr);
    mHistory->Push(std::move(edit));

    DeleteAndPush(entity);
    ASSERT_TRUE(mHistory->Undo());   // re-creates the entity under a new handle
    ASSERT_TRUE(mHistory->Undo());   // the edit, through the remap
    const auto restored = One("Recreated");
    ASSERT_NE(restored, fr::NullEntity);
    fg::TransformComponent local {};
    mRegistry->TryGetComponents<fg::TransformComponent>(
        restored, [&](fg::TransformComponent &value) { local = value; });
    EXPECT_FLOAT_EQ(local.position.x, 1.0f);
}

// --- Material and layer assignment (AssignCommands) ---------------------------------------------

TEST_F(CommandHistorySpec, Material_AssignUndoRestoresTheOldIdAndRedoAppliesIt)
{
    const auto entity = Spawn("Painted");
    const auto handle = mRegistry->HandleOf(entity);
    const auto original = mPrimitives->GetDefaultMaterial();
    // Any other id: the command only swaps it, it does not look the material up.
    constexpr std::uint32_t kOther = 42;

    auto command = MaterialAssignCommand::Make(mRegistry, mHistory->Remap(), handle, original,
                                               kOther);
    ASSERT_NE(command.get(), nullptr);
    mRegistry->TryGetComponents<fg::MaterialComponent>(
        entity, [&](fg::MaterialComponent &material) { material.materialId = kOther; });
    mHistory->Push(std::move(command));

    ASSERT_TRUE(mHistory->Undo());
    mRegistry->TryGetComponents<fg::MaterialComponent>(
        entity, [&](fg::MaterialComponent &material) { EXPECT_EQ(material.materialId, original); });
    ASSERT_TRUE(mHistory->Redo());
    mRegistry->TryGetComponents<fg::MaterialComponent>(
        entity, [&](fg::MaterialComponent &material) { EXPECT_EQ(material.materialId, kOther); });
}

TEST_F(CommandHistorySpec, Material_SameId_PushesNothing)
{
    const auto entity = Spawn("Same");
    const auto id     = mPrimitives->GetDefaultMaterial();
    EXPECT_EQ(MaterialAssignCommand::Make(mRegistry, mHistory->Remap(),
                                          mRegistry->HandleOf(entity), id, id),
              nullptr);
}

TEST_F(CommandHistorySpec, Material_AddedByTheAssignment_UndoRemovesIt)
{
    const auto entity = Spawn("Bare");
    mRegistry->RemoveComponent<fg::MaterialComponent>(entity);
    mRegistry->ExecuteTasks();
    ASSERT_FALSE(mRegistry->HasComponent<fg::MaterialComponent>(entity));

    auto command = MaterialAssignCommand::Make(mRegistry, mHistory->Remap(),
                                               mRegistry->HandleOf(entity), std::nullopt, 42u);
    ASSERT_NE(command.get(), nullptr);
    mRegistry->AddComponents(entity, fg::MaterialComponent {.materialId = 42u});
    mRegistry->ExecuteTasks();
    mHistory->Push(std::move(command));

    ASSERT_TRUE(mHistory->Undo());
    EXPECT_FALSE(mRegistry->HasComponent<fg::MaterialComponent>(entity));
    ASSERT_TRUE(mHistory->Redo());
    EXPECT_TRUE(mRegistry->HasComponent<fg::MaterialComponent>(entity));
}

TEST_F(CommandHistorySpec, Layer_AssignUndoRemovesAndRedoRestores)
{
    const auto entity = Spawn("Layered");
    const auto handle = mRegistry->HandleOf(entity);
    auto command      = LayerAssignCommand::Make(
        mRegistry, mHistory->Remap(),
        {LayerChange {.entity = handle, .before = std::nullopt, .after = std::string {"Props"}}});
    ASSERT_NE(command.get(), nullptr);
    mRegistry->AddComponents(entity, fg::LayerComponent {.layer = "Props"});
    mRegistry->ExecuteTasks();
    mHistory->Push(std::move(command));

    ASSERT_TRUE(mHistory->Undo());
    EXPECT_FALSE(mRegistry->HasComponent<fg::LayerComponent>(entity));
    ASSERT_TRUE(mHistory->Redo());
    mRegistry->TryGetComponents<fg::LayerComponent>(
        entity, [&](fg::LayerComponent &layer) { EXPECT_EQ(layer.layer, "Props"); });
}

TEST_F(CommandHistorySpec, Layer_NoChange_PushesNothing)
{
    const auto entity = Spawn("Still");
    const auto handle = mRegistry->HandleOf(entity);
    EXPECT_EQ(LayerAssignCommand::Make(
                  mRegistry, mHistory->Remap(),
                  {LayerChange {.entity = handle, .before = std::string {"A"},
                                .after  = std::string {"A"}}}),
              nullptr);
}
