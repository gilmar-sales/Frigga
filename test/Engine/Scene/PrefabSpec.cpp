#include "EmptyApp.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/ECS/Components/LightComponent.hpp>
#include <Frigga/ECS/Components/MaterialComponent.hpp>
#include <Frigga/ECS/Components/MeshComponent.hpp>
#include <Frigga/ECS/Components/NameComponent.hpp>
#include <Frigga/ECS/Components/PrefabComponent.hpp>
#include <Frigga/ECS/Components/RigidBodyComponent.hpp>
#include <Frigga/ECS/Components/TransformComponent.hpp>
#include <Frigga/ECS/TransformUtil.hpp>
#include <Frigga/ECS/UserComponentRegistry.hpp>
#include <Frigga/Scene/Prefab.hpp>
#include <Frigga/ECS/TransformPolicy.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneSerializer.hpp>

#include <Freya/Core/Renderer.hpp>
#include <Freyr/Freyr.hpp>
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

class PrefabSpec: public ::testing::Test
{
  protected:
    void SetUp() override
    {
        mApp = skr::ApplicationBuilder()
                   .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                       freyr.WithComponent<fg::NameComponent>()
                           .WithHierarchyPropagation<fg::TransformPolicy>()
                           .WithComponent<fg::MeshComponent>()
                           .WithComponent<fg::MaterialComponent>()
                           .WithComponent<fg::LightComponent>()
                           .WithComponent<fg::PrefabComponent>()
                           .WithComponent<fg::RigidBodyComponent>();
                   })
                   .Build<EmptyApp>();

        mRegistry   = mApp->GetRootServiceProvider()->GetService<fr::Registry>();
        mLogger     = skr::MakeArc<skr::Logger<fg::Scene>>(skr::MakeArc<skr::LoggerOptions>());
        mPrimitives = skr::MakeArc<fg::PrimitiveMeshFactory>(fg::PrimitiveMeshFactory::Catalog);
        mAssets     = skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);
        mUserComponents = skr::MakeArc<fg::UserComponentRegistry>();
        mScene = skr::MakeArc<fg::Scene>(skr::Arc<fra::Renderer>{}, skr::Arc<fra::Window>{},
                                         mLogger, mRegistry, mPrimitives, mAssets, mUserComponents);
    }

    void TearDown() override
    {
        mScene.reset();
        mUserComponents.reset();
        mAssets.reset();
        mPrimitives.reset();
        mLogger.reset();
        mRegistry.reset();
        mApp.reset();
    }

    skr::Arc<EmptyApp> mApp;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<skr::Logger<fg::Scene>> mLogger;
    skr::Arc<fg::PrimitiveMeshFactory> mPrimitives;
    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<fg::UserComponentRegistry> mUserComponents;
    skr::Arc<fg::Scene> mScene;
};

TEST_F(PrefabSpec, RoundTrip_ParentChildPreservesLocalTransforms)
{
    const auto parent = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Enemy"},
        fg::TransformComponent {.position = {10.0f, 0.0f, 0.0f}},
        fg::MeshComponent {.meshId = mPrimitives->GetMesh(fg::PrimitiveType::Cube)},
        fg::MaterialComponent {.materialId = mPrimitives->GetDefaultMaterial()});
    const auto child = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Weapon"},
        fg::TransformComponent {.position = {1.0f, 2.0f, 3.0f}},
        fg::LightComponent {.type = fra::LightType::Point, .intensity = 12.0f});
    mRegistry->ExecuteTasks();
    ASSERT_TRUE(fg::TransformUtil::Reparent(*mRegistry, child, parent, false));

    std::string json;
    ASSERT_TRUE(fg::Prefab::Serialize(*mScene, parent, json));
    EXPECT_NE(json.find("\"Enemy\""), std::string::npos);
    EXPECT_EQ(json.find("editorCamera"), std::string::npos);

    fr::Entity instance = fr::NullEntity;
    ASSERT_TRUE(fg::Prefab::Instantiate(*mScene, json, fr::NullEntity, instance));
    ASSERT_NE(instance, fr::NullEntity);

    std::string instanceName;
    mRegistry->TryGetComponents<fg::NameComponent>(
        instance, [&](fg::NameComponent &name) { instanceName = name.name; });
    EXPECT_EQ(instanceName, "Enemy");

    const auto children = mRegistry->Children(instance);
    ASSERT_EQ(children.size(), 1u);
    EXPECT_EQ(mRegistry->GetParent(children.front()), instance);

    mRegistry->TryGetComponents<fg::TransformComponent>(
        children.front(), [](fg::TransformComponent &transform) {
            EXPECT_NEAR(transform.position.x, 1.0f, 1e-4f);
            EXPECT_NEAR(transform.position.y, 2.0f, 1e-4f);
            EXPECT_NEAR(transform.position.z, 3.0f, 1e-4f);
        });

    ASSERT_TRUE(mRegistry->TryGetComponents<fg::WorldTransformComponent>(
        children.front(), [](const fg::WorldTransformComponent &world) {
            EXPECT_FLOAT_EQ(world.matrix[3].x, 11.0f);
        }));
    EXPECT_TRUE(mRegistry->HasComponent<fg::LightComponent>(children.front()));
    EXPECT_TRUE(mRegistry->HasComponent<fg::MeshComponent>(instance));
}

TEST_F(PrefabSpec, Instantiate_ParentsRootUnderSelection)
{
    const auto root = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Crate"},
        fg::TransformComponent {.position = {4.0f, 0.0f, 0.0f}},
        fg::MeshComponent {.meshId = mPrimitives->GetMesh(fg::PrimitiveType::Cube)},
        fg::MaterialComponent {.materialId = mPrimitives->GetDefaultMaterial()});
    const auto holder = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Holder"}, fg::TransformComponent {.position = {2.0f, 0.0f, 0.0f}});
    mRegistry->ExecuteTasks();

    std::string json;
    ASSERT_TRUE(fg::Prefab::Serialize(*mScene, root, json));

    fr::Entity instance = fr::NullEntity;
    ASSERT_TRUE(fg::Prefab::Instantiate(*mScene, json, holder, instance));
    EXPECT_EQ(mRegistry->GetParent(instance), holder);
}

TEST_F(PrefabSpec, SaveLoad_AttachesPrefabComponent)
{
    const auto entity = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Prop"},
        fg::TransformComponent {.position = {0.0f, 1.0f, 0.0f}},
        fg::MeshComponent {.meshId = mPrimitives->GetMesh(fg::PrimitiveType::Sphere)},
        fg::MaterialComponent {.materialId = mPrimitives->GetDefaultMaterial()});
    mRegistry->ExecuteTasks();

    const auto path = std::filesystem::temp_directory_path() / "frigga_prefab_spec.prefab";
    std::filesystem::remove(path);
    ASSERT_TRUE(fg::Prefab::Save(*mAssets, *mScene, entity, path));

    fr::Entity instance = fr::NullEntity;
    ASSERT_TRUE(fg::Prefab::Load(*mAssets, *mScene, path, fr::NullEntity, instance));
    ASSERT_TRUE(mRegistry->HasComponent<fg::PrefabComponent>(instance));
    mRegistry->TryGetComponents<fg::PrefabComponent>(instance, [&](fg::PrefabComponent &prefab) {
        EXPECT_FALSE(prefab.source.empty());
        EXPECT_NE(prefab.source.find("frigga_prefab_spec.prefab"), std::string::npos);
    });

    std::string sceneJson;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, sceneJson));
    EXPECT_NE(sceneJson.find("frigga_prefab_spec.prefab"), std::string::npos);

    std::filesystem::remove(path);
}

TEST(PrefabHelpers, SanitizeFileStem)
{
    EXPECT_EQ(fg::Prefab::SanitizeFileStem("Enemy Head").string(), "Enemy_Head");
    EXPECT_EQ(fg::Prefab::SanitizeFileStem("").string(), "Prefab");
    EXPECT_TRUE(fg::Prefab::IsPrefabExtension(".prefab"));
    EXPECT_TRUE(fg::Prefab::IsPrefabExtension(".PREFAB"));
    EXPECT_FALSE(fg::Prefab::IsPrefabExtension(".json"));
}

TEST(AssetRegistryResources, SetResourcesRoot_RetargetsLookups)
{
    const auto dir = std::filesystem::temp_directory_path() / "frigga_project_resources";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir / "Prefabs");
    std::filesystem::create_directories(dir / "Textures");

    auto assets = skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);
    assets->SetResourcesRoot(dir);
    EXPECT_EQ(assets->ResourcesRoot(), dir);
    EXPECT_EQ(fg::Prefab::DefaultDirectory(*assets), dir / "Prefabs");
    EXPECT_EQ(assets->ToAbsoluteResourcePath(std::filesystem::path {"Models"} / "car.glb"),
              dir / "Models" / "car.glb");

    const auto nested = dir / "Textures" / "albedo.png";
    {
        std::ofstream file(nested);
        file << "x";
    }
    EXPECT_EQ(assets->MakeRelativeToResources(nested).generic_string(), "Textures/albedo.png");

    assets->ResetResourcesRoot();
    EXPECT_EQ(assets->ResourcesRoot(), fg::AssetRegistry::EngineResourcesRoot());
    std::filesystem::remove_all(dir);
}

TEST(AssetRegistryResources, ResourcesRootIsPerRegistry)
{
    // Each registry owns its root: retargeting one must not move the other.
    const auto dir = std::filesystem::temp_directory_path() / "frigga_isolated_resources";
    auto first  = skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);
    auto second = skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);

    first->SetResourcesRoot(dir);
    EXPECT_EQ(first->ResourcesRoot(), dir);
    EXPECT_EQ(second->ResourcesRoot(), fg::AssetRegistry::EngineResourcesRoot());
}

TEST(PrefabHelpers, UniqueAssetPathSkipsExisting)
{
    const auto dir = std::filesystem::temp_directory_path() / "frigga_prefab_unique";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);

    const auto first = fg::Prefab::UniqueAssetPath(dir, "Enemy");
    EXPECT_EQ(first.filename().string(), "Enemy.prefab");
    {
        std::ofstream file(first);
        file << "{}\n";
    }
    const auto second = fg::Prefab::UniqueAssetPath(dir, "Enemy");
    EXPECT_EQ(second.filename().string(), "Enemy_2.prefab");

    std::filesystem::remove_all(dir);
}

TEST_F(PrefabSpec, PrefabCache_GetOrLoad_HitsDiskOnce)
{
    const auto path = std::filesystem::temp_directory_path() / "frigga_prefab_cache_hit.prefab";
    std::filesystem::remove(path);

    const auto entity = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Cached"},
        fg::TransformComponent {},
        fg::MeshComponent {.meshId = mPrimitives->GetMesh(fg::PrimitiveType::Cube)},
        fg::MaterialComponent {.materialId = mPrimitives->GetDefaultMaterial()});
    mRegistry->ExecuteTasks();
    ASSERT_TRUE(fg::Prefab::Save(*mAssets, *mScene, entity, path));

    mAssets->InvalidatePrefab(path);
    const auto loadsBefore = mAssets->Prefabs().DiskLoadCount();

    fr::Entity first = fr::NullEntity;
    fr::Entity second = fr::NullEntity;
    ASSERT_TRUE(fg::Prefab::Load(*mAssets, *mScene, path, fr::NullEntity, first));
    ASSERT_TRUE(fg::Prefab::Load(*mAssets, *mScene, path, fr::NullEntity, second));
    EXPECT_EQ(mAssets->Prefabs().DiskLoadCount(), loadsBefore + 1u);
    EXPECT_TRUE(mAssets->Prefabs().Contains(mAssets->PrefabCacheKey(path)));

    std::filesystem::remove(path);
}

TEST_F(PrefabSpec, PrefabCache_Invalidate_ReloadsFromDisk)
{
    const auto path =
        std::filesystem::temp_directory_path() / "frigga_prefab_cache_invalidate.prefab";
    std::filesystem::remove(path);

    const auto entity = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Original"},
        fg::TransformComponent {},
        fg::MeshComponent {.meshId = mPrimitives->GetMesh(fg::PrimitiveType::Cube)},
        fg::MaterialComponent {.materialId = mPrimitives->GetDefaultMaterial()});
    mRegistry->ExecuteTasks();
    ASSERT_TRUE(fg::Prefab::Save(*mAssets, *mScene, entity, path));

    mAssets->InvalidatePrefab(path);

    fr::Entity first = fr::NullEntity;
    ASSERT_TRUE(fg::Prefab::Load(*mAssets, *mScene, path, fr::NullEntity, first));

    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << R"({"version":7,"entities":[{"name":"Rewritten","transform":{"position":[0,0,0],"scale":[1,1,1],"rotation":[1,0,0,0]},"mesh":{"primitive":"Cube"},"material":{"default":true}}]})";
        file << '\n';
    }

    // Stale cache still serves the previous JSON until Invalidate.
    fr::Entity stale = fr::NullEntity;
    ASSERT_TRUE(fg::Prefab::Load(*mAssets, *mScene, path, fr::NullEntity, stale));
    std::string staleName;
    mRegistry->TryGetComponents<fg::NameComponent>(
        stale, [&](fg::NameComponent &name) { staleName = name.name; });
    EXPECT_EQ(staleName, "Original");

    mAssets->InvalidatePrefab(path);
    fr::Entity fresh = fr::NullEntity;
    ASSERT_TRUE(fg::Prefab::Load(*mAssets, *mScene, path, fr::NullEntity, fresh));
    std::string freshName;
    mRegistry->TryGetComponents<fg::NameComponent>(
        fresh, [&](fg::NameComponent &name) { freshName = name.name; });
    EXPECT_EQ(freshName, "Rewritten");

    std::filesystem::remove(path);
}

TEST_F(PrefabSpec, PrefabCache_ClearCatalog_DropsEntries)
{
    const auto path = std::filesystem::temp_directory_path() / "frigga_prefab_cache_clear.prefab";
    std::filesystem::remove(path);

    const auto entity = mRegistry->CreateEntity(
        fg::NameComponent {.name = "ClearMe"},
        fg::TransformComponent {},
        fg::MeshComponent {.meshId = mPrimitives->GetMesh(fg::PrimitiveType::Cube)},
        fg::MaterialComponent {.materialId = mPrimitives->GetDefaultMaterial()});
    mRegistry->ExecuteTasks();
    ASSERT_TRUE(fg::Prefab::Save(*mAssets, *mScene, entity, path));

    mAssets->InvalidatePrefab(path);
    fr::Entity instance = fr::NullEntity;
    ASSERT_TRUE(fg::Prefab::Load(*mAssets, *mScene, path, fr::NullEntity, instance));
    ASSERT_TRUE(mAssets->Prefabs().Contains(mAssets->PrefabCacheKey(path)));

    mAssets->ClearCatalog();
    EXPECT_FALSE(mAssets->Prefabs().Contains(mAssets->PrefabCacheKey(path)));
    EXPECT_EQ(mAssets->Prefabs().Size(), 0u);

    std::filesystem::remove(path);
}

TEST_F(PrefabSpec, SharedMaterial_DedupsIdenticalCreateInfo)
{
    fg::MaterialCreateInfo info {};
    info.albedoFactor    = {0.8f, 0.2f, 0.1f, 1.0f};
    info.roughnessFactor = 0.35f;

    const auto first  = mAssets->GetOrCreateSharedMaterial(info);
    const auto second = mAssets->GetOrCreateSharedMaterial(info);
    EXPECT_EQ(first, second);
    EXPECT_TRUE(mAssets->IsSharedMaterial(first));

    info.roughnessFactor = 0.9f;
    const auto third = mAssets->GetOrCreateSharedMaterial(info);
    EXPECT_NE(third, first);
    EXPECT_TRUE(mAssets->IsSharedMaterial(third));
}

TEST_F(PrefabSpec, Instantiate_SharesNonDefaultMaterials)
{
    constexpr std::string_view kPrefabJson = R"({
        "version": 7,
        "entities": [
            {
                "name": "Painted",
                "transform": {
                    "position": [0.0, 0.0, 0.0],
                    "scale": [1.0, 1.0, 1.0],
                    "rotation": [1.0, 0.0, 0.0, 0.0]
                },
                "mesh": { "primitive": "Cube" },
                "material": {
                    "default": false,
                    "albedoFactor": [0.1, 0.7, 0.2, 1.0],
                    "roughnessFactor": 0.42
                }
            }
        ]
    })";

    fr::Entity a = fr::NullEntity;
    fr::Entity b = fr::NullEntity;
    ASSERT_TRUE(fg::Prefab::Instantiate(*mScene, kPrefabJson, fr::NullEntity, a));
    ASSERT_TRUE(fg::Prefab::Instantiate(*mScene, kPrefabJson, fr::NullEntity, b));
    ASSERT_NE(a, b);

    std::uint32_t materialA = 0;
    std::uint32_t materialB = 0;
    mRegistry->TryGetComponents<fg::MaterialComponent>(
        a, [&](fg::MaterialComponent &material) { materialA = material.materialId; });
    mRegistry->TryGetComponents<fg::MaterialComponent>(
        b, [&](fg::MaterialComponent &material) { materialB = material.materialId; });
    EXPECT_NE(materialA, 0u);
    EXPECT_EQ(materialA, materialB);
    EXPECT_TRUE(mAssets->IsSharedMaterial(materialA));
    EXPECT_NE(materialA, mPrimitives->GetDefaultMaterial());
}

namespace
{
    constexpr std::string_view kProjectPrefab = R"({
        "version": 9,
        "entities": [
            {
                "name": "Prop",
                "transform": {"position": [0.0, 1.0, 0.0], "scale": [1.0, 1.0, 1.0], "rotation": [1.0, 0.0, 0.0, 0.0]},
                "mesh": {"primitive": "Cube"},
                "material": {"default": true}
            },
            {
                "name": "Weapon",
                "childOf": 0,
                "transform": {"position": [1.0, 2.0, 3.0], "scale": [1.0, 1.0, 1.0], "rotation": [1.0, 0.0, 0.0, 0.0]},
                "mesh": {"primitive": "Cube"},
                "material": {"default": true}
            }
        ]
    })";

    constexpr std::string_view kDecoyPrefab = R"({
        "version": 9,
        "entities": [
            {
                "name": "Decoy",
                "transform": {"position": [0.0, 0.0, 0.0], "scale": [1.0, 1.0, 1.0], "rotation": [1.0, 0.0, 0.0, 0.0]},
                "mesh": {"primitive": "Cube"},
                "material": {"default": true}
            }
        ]
    })";

    std::filesystem::path MakeProjectRoot(const std::string &name)
    {
        const auto root = std::filesystem::temp_directory_path() / name;
        std::filesystem::remove_all(root);
        std::filesystem::create_directories(root / "Prefabs");
        return root;
    }

    void WriteText(const std::filesystem::path &file, std::string_view text)
    {
        std::filesystem::create_directories(file.parent_path());
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out << text << '\n';
    }

    std::string NameOf(fr::Registry &registry, fr::Entity entity)
    {
        std::string name;
        registry.TryGetComponents<fg::NameComponent>(
            entity, [&](fg::NameComponent &component) { name = component.name; });
        return name;
    }
} // namespace

TEST_F(PrefabSpec, PrefabLoad_ColdRelativePathResolvesFromResourcesRoot)
{
    // Regression: a relative prefab path used to be read from the process CWD, so a cold
    // cache failed while an earlier absolute load masked the bug by caching the JSON.
    const auto root = MakeProjectRoot("frigga_prefab_cold_relative");
    WriteText(root / "Prefabs" / "Prop.prefab", kProjectPrefab);
    mAssets->SetResourcesRoot(root);

    fr::Entity instance = fr::NullEntity;
    ASSERT_TRUE(fg::Prefab::Load(*mAssets, *mScene, "Prefabs/Prop.prefab", fr::NullEntity, instance));
    ASSERT_NE(instance, fr::NullEntity);
    EXPECT_EQ(NameOf(*mRegistry, instance), "Prop");
    EXPECT_EQ(mRegistry->Children(instance).size(), 1u);

    std::string source;
    mRegistry->TryGetComponents<fg::PrefabComponent>(
        instance, [&](fg::PrefabComponent &prefab) { source = prefab.source; });
    EXPECT_EQ(source, "Prefabs/Prop.prefab");

    std::filesystem::remove_all(root);
}

TEST_F(PrefabSpec, PrefabLoad_AbsoluteAndRelativeConvergeOnOneEntry)
{
    const auto root = MakeProjectRoot("frigga_prefab_converge");
    const auto absolute = root / "Prefabs" / "Prop.prefab";
    WriteText(absolute, kProjectPrefab);
    mAssets->SetResourcesRoot(root);

    fr::Entity first  = fr::NullEntity;
    fr::Entity second = fr::NullEntity;
    ASSERT_TRUE(fg::Prefab::Load(*mAssets, *mScene, absolute, fr::NullEntity, first));
    const auto loadsAfterFirst = mAssets->Prefabs().DiskLoadCount();
    ASSERT_TRUE(fg::Prefab::Load(*mAssets, *mScene, "Prefabs/Prop.prefab", fr::NullEntity, second));

    EXPECT_EQ(mAssets->PrefabCacheKey(absolute), "Prefabs/Prop.prefab");
    EXPECT_EQ(mAssets->Prefabs().DiskLoadCount(), loadsAfterFirst);
    EXPECT_NE(first, second);

    std::filesystem::remove_all(root);
}

TEST_F(PrefabSpec, PrefabLoad_RelativeNeverReadsProcessDirectory)
{
    // A same-named file in the process CWD must not be used for a root-relative path.
    const std::filesystem::path decoyDir = "frigga_test_decoy_cwd";
    WriteText(decoyDir / "Prop.prefab", kDecoyPrefab);
    const auto root = MakeProjectRoot("frigga_prefab_decoy_root");
    WriteText(root / decoyDir / "Prop.prefab", kProjectPrefab);
    mAssets->SetResourcesRoot(root);

    fr::Entity instance = fr::NullEntity;
    const bool loaded = fg::Prefab::Load(*mAssets, *mScene, decoyDir / "Prop.prefab",
                                         fr::NullEntity, instance);
    std::filesystem::remove_all(decoyDir);
    ASSERT_TRUE(loaded);
    EXPECT_EQ(NameOf(*mRegistry, instance), "Prop");

    std::filesystem::remove_all(root);
}

TEST_F(PrefabSpec, PrefabLoad_RejectsEscapeAndMissingAndResetsRoot)
{
    const auto root = MakeProjectRoot("frigga_prefab_reject");
    mAssets->SetResourcesRoot(root);

    fr::Entity out = mRegistry->CreateEntity(fg::NameComponent {.name = "Stale"},
                                             fg::TransformComponent {});
    mRegistry->ExecuteTasks();

    EXPECT_FALSE(fg::Prefab::Load(*mAssets, *mScene, "../outside.prefab", fr::NullEntity, out));
    EXPECT_EQ(out, fr::NullEntity);

    out = mRegistry->CreateEntity(fg::NameComponent {.name = "Stale"}, fg::TransformComponent {});
    mRegistry->ExecuteTasks();
    EXPECT_FALSE(fg::Prefab::Load(*mAssets, *mScene, "Prefabs/Missing.prefab", fr::NullEntity, out));
    EXPECT_EQ(out, fr::NullEntity);

    out = mRegistry->CreateEntity(fg::NameComponent {.name = "Stale"}, fg::TransformComponent {});
    mRegistry->ExecuteTasks();
    EXPECT_FALSE(fg::Prefab::Load(*mAssets, *mScene, root / "Prefabs" / "Missing.prefab",
                                  fr::NullEntity, out));
    EXPECT_EQ(out, fr::NullEntity);

    std::filesystem::remove_all(root);
}

TEST_F(PrefabSpec, PrefabLoad_MissingFileIsRetriedAfterCreation)
{
    const auto root = MakeProjectRoot("frigga_prefab_retry");
    mAssets->SetResourcesRoot(root);

    fr::Entity instance = fr::NullEntity;
    EXPECT_FALSE(fg::Prefab::Load(*mAssets, *mScene, "Prefabs/Late.prefab", fr::NullEntity, instance));

    WriteText(root / "Prefabs" / "Late.prefab", kProjectPrefab);
    ASSERT_TRUE(fg::Prefab::Load(*mAssets, *mScene, "Prefabs/Late.prefab", fr::NullEntity, instance));
    EXPECT_EQ(NameOf(*mRegistry, instance), "Prop");

    std::filesystem::remove_all(root);
}

TEST_F(PrefabSpec, PrefabSave_InvalidatesBothAddressForms)
{
    const auto root = MakeProjectRoot("frigga_prefab_save_invalidate");
    mAssets->SetResourcesRoot(root);
    const auto absolute = root / "Prefabs" / "Saved.prefab";

    const auto first = mRegistry->CreateEntity(fg::NameComponent {.name = "Saved"},
                                               fg::TransformComponent {});
    mRegistry->ExecuteTasks();
    ASSERT_TRUE(fg::Prefab::Save(*mAssets, *mScene, first, absolute));

    fr::Entity instance = fr::NullEntity;
    ASSERT_TRUE(fg::Prefab::Load(*mAssets, *mScene, "Prefabs/Saved.prefab", fr::NullEntity, instance));
    EXPECT_EQ(NameOf(*mRegistry, instance), "Saved");

    // Rewrite through the relative address; the absolute read must see the new JSON.
    const auto second = mRegistry->CreateEntity(fg::NameComponent {.name = "Renamed"},
                                                fg::TransformComponent {});
    mRegistry->ExecuteTasks();
    ASSERT_TRUE(fg::Prefab::Save(*mAssets, *mScene, second, "Prefabs/Saved.prefab"));

    fr::Entity reloaded = fr::NullEntity;
    ASSERT_TRUE(fg::Prefab::Load(*mAssets, *mScene, absolute, fr::NullEntity, reloaded));
    EXPECT_EQ(NameOf(*mRegistry, reloaded), "Renamed");

    std::filesystem::remove_all(root);
}

TEST_F(PrefabSpec, PrefabLoad_RootSwapKeepsSameKeyDistinctContent)
{
    const auto rootA = MakeProjectRoot("frigga_prefab_swap_a");
    const auto rootB = MakeProjectRoot("frigga_prefab_swap_b");
    WriteText(rootA / "Prefabs" / "Shared.prefab", kProjectPrefab);
    WriteText(rootB / "Prefabs" / "Shared.prefab", kDecoyPrefab);

    fr::Entity instance = fr::NullEntity;
    mAssets->SetResourcesRoot(rootA);
    ASSERT_TRUE(fg::Prefab::Load(*mAssets, *mScene, "Prefabs/Shared.prefab", fr::NullEntity, instance));
    EXPECT_EQ(NameOf(*mRegistry, instance), "Prop");

    mAssets->SetResourcesRoot(rootB);
    ASSERT_TRUE(fg::Prefab::Load(*mAssets, *mScene, "Prefabs/Shared.prefab", fr::NullEntity, instance));
    EXPECT_EQ(NameOf(*mRegistry, instance), "Decoy");

    std::filesystem::remove_all(rootA);
    std::filesystem::remove_all(rootB);
}

TEST(AssetRegistryResources, ResolvePrefabAddress_SplitsKeyAndFile)
{
    const auto root = std::filesystem::temp_directory_path() / "frigga_resolve_address";
    auto assets     = skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);
    assets->SetResourcesRoot(root);

    const auto relative = assets->ResolvePrefabAddress("Prefabs/Prop.prefab");
    EXPECT_TRUE(relative.Valid());
    EXPECT_EQ(relative.key, "Prefabs/Prop.prefab");
    EXPECT_EQ(relative.file, root / "Prefabs" / "Prop.prefab");

    const auto absolute = assets->ResolvePrefabAddress(root / "Prefabs" / "Prop.prefab");
    EXPECT_EQ(absolute.key, relative.key);

    EXPECT_FALSE(assets->ResolvePrefabAddress("../escape.prefab").Valid());
    EXPECT_FALSE(assets->ResolvePrefabAddress("").Valid());
}

TEST_F(PrefabSpec, SaveOverExisting_UpdatesUntouchedInstancesOnly)
{
    const auto source = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Prop"},
        fg::TransformComponent {},
        fg::MeshComponent {.meshId = mPrimitives->GetMesh(fg::PrimitiveType::Sphere)},
        fg::MaterialComponent {.materialId = mPrimitives->GetDefaultMaterial()});
    mRegistry->ExecuteTasks();

    const auto path = std::filesystem::temp_directory_path() / "frigga_prefab_sync.prefab";
    std::filesystem::remove(path);
    ASSERT_TRUE(fg::Prefab::Save(*mAssets, *mScene, source, path));

    fr::Entity follower   = fr::NullEntity;
    fr::Entity overridden = fr::NullEntity;
    ASSERT_TRUE(fg::Prefab::Load(*mAssets, *mScene, path, fr::NullEntity, follower));
    ASSERT_TRUE(fg::Prefab::Load(*mAssets, *mScene, path, fr::NullEntity, overridden));
    mRegistry->TryGetComponents<fg::MeshComponent>(overridden, [&](fg::MeshComponent &mesh) {
        mesh.meshId = mPrimitives->GetMesh(fg::PrimitiveType::Capsule);
    });
    mRegistry->TryGetComponents<fg::MeshComponent>(source, [&](fg::MeshComponent &mesh) {
        mesh.meshId = mPrimitives->GetMesh(fg::PrimitiveType::Cube);
    });

    ASSERT_TRUE(fg::Prefab::Save(*mAssets, *mScene, source, path));
    mRegistry->ExecuteTasks();

    const auto meshOf = [&](fr::Entity entity) {
        std::uint32_t id = 0;
        mRegistry->TryGetComponents<fg::MeshComponent>(
            entity, [&](fg::MeshComponent &mesh) { id = mesh.meshId; });
        return id;
    };
    EXPECT_EQ(meshOf(follower), mPrimitives->GetMesh(fg::PrimitiveType::Cube));
    EXPECT_EQ(meshOf(overridden), mPrimitives->GetMesh(fg::PrimitiveType::Capsule));
    std::filesystem::remove(path);
}

TEST_F(PrefabSpec, SaveOverExisting_PropagatesColliderKeepingPoseAndRemovedBodies)
{
    const auto source = mRegistry->CreateEntity(
        fg::NameComponent {.name = "House"},
        fg::TransformComponent {},
        fg::RigidBodyComponent {.halfExtents = {3.1f, 2.2f, 3.1f}});
    mRegistry->ExecuteTasks();

    const auto path = std::filesystem::temp_directory_path() / "frigga_prefab_body.prefab";
    std::filesystem::remove(path);
    ASSERT_TRUE(fg::Prefab::Save(*mAssets, *mScene, source, path));

    fr::Entity follower = fr::NullEntity;
    fr::Entity bodiless = fr::NullEntity;
    ASSERT_TRUE(fg::Prefab::Load(*mAssets, *mScene, path, fr::NullEntity, follower));
    ASSERT_TRUE(fg::Prefab::Load(*mAssets, *mScene, path, fr::NullEntity, bodiless));
    mRegistry->TryGetComponents<fg::TransformComponent>(
        follower, [](fg::TransformComponent &transform) { transform.position = {5.0f, 0.0f, 2.0f}; });
    mRegistry->RemoveComponents<fg::RigidBodyComponent>(bodiless);
    mRegistry->TryGetComponents<fg::RigidBodyComponent>(source, [](fg::RigidBodyComponent &body) {
        body.shape       = fg::ColliderShape::Mesh;
        body.halfExtents = {1.0f, 2.0f, 3.0f};
    });
    mRegistry->ExecuteTasks();

    ASSERT_TRUE(fg::Prefab::Save(*mAssets, *mScene, source, path));
    mRegistry->ExecuteTasks();

    bool checked = false;
    mRegistry->TryGetComponents<fg::RigidBodyComponent, fg::TransformComponent>(
        follower, [&](fg::RigidBodyComponent &body, fg::TransformComponent &transform) {
            EXPECT_EQ(body.shape, fg::ColliderShape::Mesh);
            EXPECT_FLOAT_EQ(body.halfExtents.z, 3.0f);
            EXPECT_FLOAT_EQ(transform.position.x, 5.0f);
            checked = true;
        });
    EXPECT_TRUE(checked);
    EXPECT_FALSE(mRegistry->HasComponent<fg::RigidBodyComponent>(bodiless));
    std::filesystem::remove(path);
}
