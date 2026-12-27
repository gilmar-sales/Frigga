#include "EmptyApp.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/ECS/Components/CameraComponent.hpp>
#include <Frigga/ECS/Components/LayerComponent.hpp>
#include <Frigga/ECS/Components/LightComponent.hpp>
#include <Frigga/ECS/Components/MaterialComponent.hpp>
#include <Frigga/ECS/Components/MeshComponent.hpp>
#include <Frigga/ECS/Components/NameComponent.hpp>
#include <Frigga/ECS/Components/PostProcessComponent.hpp>
#include <Frigga/ECS/Components/PrefabComponent.hpp>
#include <Frigga/ECS/Components/TerrainComponent.hpp>
#include <Frigga/ECS/Components/TransformComponent.hpp>
#include <Frigga/ECS/TransformPolicy.hpp>
#include <Frigga/ECS/UserComponentRegistry.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneSerializer.hpp>
#include <Frigga/Scene/SceneSidecar.hpp>

#include <Freyr/Freyr.hpp>
#include <Skirnir/Logging/Logger.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace
{
    constexpr std::string_view kCubeTransform =
        R"("transform":{"position":[0,0,0],"scale":[1,1,1],"rotation":[1,0,0,0]})";

    /// A terrain with sculpted heights, painted weights, holes and two foliage instances.
    fg::TerrainComponent MakeTerrain()
    {
        fg::TerrainComponent terrain;
        terrain.data = fra::TerrainData({.resolution = 257,
                                         .chunkSize  = 64,
                                         .width      = 256.0f,
                                         .depth      = 256.0f,
                                         .minHeight  = -64.0f,
                                         .maxHeight  = 192.0f});
        terrain.data.SetHeight(42, 42, 150.25f);
        terrain.data.SetHeight(7, 15, -3.5f);
        terrain.data.SetWeights(10, 10, fra::TerrainWeights{10, 200, 0, 0, 0, 0, 0, 55});
        terrain.data.SetCellHole(3, 4, true);
        terrain.data.SetCellHole(255, 255, true);
        terrain.foliageTypes = {
            {.name = "Bush", .asset = "Prefabs/Bush.prefab"}
        };
        terrain.foliage = {
            {.type = 0, .x = 2.0f,  .z = -3.0f, .yaw = 1.0f,  .scale = 1.25f},
            {.type = 0, .x = 80.0f, .z = 9.5f,  .yaw = 0.25f, .scale = 0.5f }
        };
        return terrain;
    }

    [[nodiscard]] std::string ReadFile(const fs::path &path)
    {
        std::ifstream input(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(input), {}};
    }

    void WriteFile(const fs::path &path, const std::string &text)
    {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << text;
    }

    /// The sidecars (*.fgterrain) in @p folder, by file name.
    [[nodiscard]] std::vector<std::string> Sidecars(const fs::path &folder)
    {
        std::vector<std::string> names;
        std::error_code ec;
        for(const auto &entry: fs::directory_iterator(folder, ec))
        {
            if(entry.path().extension() == ".fgterrain")
            {
                names.push_back(entry.path().filename().string());
            }
        }
        std::sort(names.begin(), names.end());
        return names;
    }

    [[nodiscard]] bool IsHex16(std::string_view text)
    {
        return text.size() == 16 && std::all_of(text.begin(), text.end(), [](char c) {
                   return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
               });
    }
} // namespace

class SceneSidecarSpec: public ::testing::Test
{
  protected:
    void SetUp() override
    {
        mApp             = skr::ApplicationBuilder()
                               .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                       freyr.WithComponent<fg::NameComponent>()
                           .WithHierarchyPropagation<fg::TransformPolicy>()
                           .WithComponent<fg::MeshComponent>()
                           .WithComponent<fg::MaterialComponent>()
                           .WithComponent<fg::CameraComponent>()
                           .WithComponent<fg::LightComponent>()
                           .WithComponent<fg::TerrainComponent>()
                           .WithComponent<fg::PostProcessComponent>()
                           .WithComponent<fg::PrefabComponent>()
                           .WithComponent<fg::LayerComponent>();
                               })
                               .Build<EmptyApp>();
        const auto *test = ::testing::UnitTest::GetInstance()->current_test_info();
        mRoot = fs::temp_directory_path() / (std::string("frigga-sidecar-") + test->name());
        fs::remove_all(mRoot);
        fs::create_directories(mRoot / "Scenes");

        mRegistry       = mApp->GetRootServiceProvider()->GetService<fr::Registry>();
        mLogger         = skr::MakeArc<skr::Logger<fg::Scene>>(skr::MakeArc<skr::LoggerOptions>());
        mPrimitives     = skr::MakeArc<fg::PrimitiveMeshFactory>(fg::PrimitiveMeshFactory::Catalog);
        mAssets         = skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);
        mUserComponents = skr::MakeArc<fg::UserComponentRegistry>();
        mScene = skr::MakeArc<fg::Scene>(skr::Arc<fra::Renderer>{}, skr::Arc<fra::Window>{},
                                         mLogger, mRegistry, mPrimitives, mAssets, mUserComponents);
    }

    void TearDown() override
    {
        if(mUserComponents && mRegistry)
        {
            mUserComponents->DetachAll(*mRegistry);
        }
        mScene.reset();
        mUserComponents.reset();
        mAssets.reset();
        mPrimitives.reset();
        mLogger.reset();
        mRegistry.reset();
        mApp.reset();
    }

    /// One named entity carrying @p terrain.
    void AddTerrainScene(const fg::TerrainComponent &terrain)
    {
        ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
        mRegistry->CreateEntity(fg::NameComponent{.name = "Ground"}, fg::TransformComponent{},
                                terrain);
        mRegistry->ExecuteTasks();
    }

    /// The terrain of the single terrain entity in the live scene.
    [[nodiscard]] std::vector<fg::TerrainComponent> LiveTerrains()
    {
        std::vector<fg::TerrainComponent> out;
        mRegistry->CreateMutation()->Each(
            [&](fr::Entity, fg::TerrainComponent &terrain) { out.push_back(terrain); });
        return out;
    }

    [[nodiscard]] std::size_t NamedEntities()
    {
        std::size_t count = 0;
        mRegistry->CreateMutation()->Each([&](fg::NameComponent &) { ++count; });
        return count;
    }

    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<fg::PrimitiveMeshFactory> mPrimitives;
    skr::Arc<skr::Logger<fg::Scene>> mLogger;
    skr::Arc<fg::UserComponentRegistry> mUserComponents;
    skr::Arc<fg::Scene> mScene;
    skr::Arc<EmptyApp> mApp;
    fs::path mRoot;
};

TEST_F(SceneSidecarSpec, SaveWritesSidecarAndJsonWithoutInlineTerrain)
{
    const auto terrain = MakeTerrain();
    AddTerrainScene(terrain);
    const auto path = mRoot / "Scenes" / "main.json";
    ASSERT_TRUE(fg::SceneSerializer::Save(*mScene, path));

    const auto sidecars = Sidecars(path.parent_path());
    ASSERT_EQ(sidecars.size(), 1u);
    const auto &name = sidecars.front();
    ASSERT_TRUE(name.starts_with("main."));
    EXPECT_TRUE(IsHex16(name.substr(5, 16))) << name;
    EXPECT_TRUE(fg::IsSceneSidecarFileName(name, "main"));

    const auto json = ReadFile(path);
    EXPECT_NE(json.find("\"file\": \"" + name + "\""), std::string::npos) << json;
    EXPECT_EQ(json.find("\"data\""), std::string::npos) << json;
    EXPECT_EQ(json.find("\"foliage\""), std::string::npos) << json;
}

TEST_F(SceneSidecarSpec, SerializeKeepsTheTerrainInlineForMemoryUse)
{
    AddTerrainScene(MakeTerrain());
    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, json));
    EXPECT_NE(json.find("\"data\": \""), std::string::npos);
    EXPECT_EQ(json.find("\"file\""), std::string::npos);
}

TEST_F(SceneSidecarSpec, LoadRestoresHeightsWeightsHolesAndFoliage)
{
    const auto terrain = MakeTerrain();
    AddTerrainScene(terrain);
    const auto path = mRoot / "Scenes" / "main.json";
    ASSERT_TRUE(fg::SceneSerializer::Save(*mScene, path));

    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
    ASSERT_TRUE(fg::SceneSerializer::Load(*mScene, path));
    const auto loaded = LiveTerrains();
    ASSERT_EQ(loaded.size(), 1u);
    // The oracle: the restored terrain serializes to the same bytes as the original.
    EXPECT_EQ(loaded.front().data.Serialize(), terrain.data.Serialize());
    EXPECT_EQ(loaded.front().foliage, terrain.foliage);
    EXPECT_EQ(loaded.front().foliageTypes, terrain.foliageTypes);
}

TEST_F(SceneSidecarSpec, SavingTwiceWithoutChangesKeepsTheSidecarName)
{
    AddTerrainScene(MakeTerrain());
    const auto path = mRoot / "Scenes" / "main.json";
    ASSERT_TRUE(fg::SceneSerializer::Save(*mScene, path));
    const auto first = Sidecars(path.parent_path());
    ASSERT_TRUE(fg::SceneSerializer::Save(*mScene, path));
    EXPECT_EQ(Sidecars(path.parent_path()), first);
    ASSERT_EQ(first.size(), 1u);
}

TEST_F(SceneSidecarSpec, EditingTerrainReplacesTheSidecarAndRemovesTheOld)
{
    auto terrain = MakeTerrain();
    AddTerrainScene(terrain);
    const auto path = mRoot / "Scenes" / "main.json";
    ASSERT_TRUE(fg::SceneSerializer::Save(*mScene, path));
    const auto before = Sidecars(path.parent_path());
    ASSERT_EQ(before.size(), 1u);

    terrain.data.SetHeight(100, 100, 12.5f);
    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
    AddTerrainScene(terrain);
    ASSERT_TRUE(fg::SceneSerializer::Save(*mScene, path));

    const auto after = Sidecars(path.parent_path());
    ASSERT_EQ(after.size(), 1u);
    EXPECT_NE(after, before);
    EXPECT_NE(ReadFile(path).find("\"file\": \"" + after.front() + "\""), std::string::npos);

    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
    ASSERT_TRUE(fg::SceneSerializer::Load(*mScene, path));
    EXPECT_EQ(LiveTerrains().front().data.Serialize(), terrain.data.Serialize());
}

TEST_F(SceneSidecarSpec, SidecarNamedByACopiedJsonIsKept)
{
    auto terrain = MakeTerrain();
    AddTerrainScene(terrain);
    const auto path = mRoot / "Scenes" / "main.json";
    ASSERT_TRUE(fg::SceneSerializer::Save(*mScene, path));
    const auto shared = Sidecars(path.parent_path());
    ASSERT_EQ(shared.size(), 1u);

    // A copy of the scene in the same folder names the same sidecar.
    const auto copy = mRoot / "Scenes" / "copy.json";
    fs::copy_file(path, copy);

    // Editing and saving main.json leaves the copy's sidecar alone.
    terrain.data.SetHeight(100, 100, 12.5f);
    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
    AddTerrainScene(terrain);
    ASSERT_TRUE(fg::SceneSerializer::Save(*mScene, path));

    const auto now = Sidecars(path.parent_path());
    EXPECT_EQ(now.size(), 2u);
    EXPECT_TRUE(std::find(now.begin(), now.end(), shared.front()) != now.end());

    // The copy still loads with its original terrain.
    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
    ASSERT_TRUE(fg::SceneSerializer::Load(*mScene, copy));
    const auto loaded = LiveTerrains();
    ASSERT_EQ(loaded.size(), 1u);
    EXPECT_NE(loaded.front().data.Serialize(), terrain.data.Serialize());
}

TEST_F(SceneSidecarSpec, MissingSidecarFailsAndLeavesTheSceneUntouched)
{
    AddTerrainScene(MakeTerrain());
    const auto path = mRoot / "Scenes" / "main.json";
    ASSERT_TRUE(fg::SceneSerializer::Save(*mScene, path));

    // A different scene is live when the broken file is loaded.
    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[{"name":"Keep",)" +
                                        std::string(kCubeTransform) + "}]}"));
    for(const auto &name: Sidecars(path.parent_path()))
    {
        fs::remove(path.parent_path() / name);
    }
    EXPECT_FALSE(fg::SceneSerializer::Load(*mScene, path));
    EXPECT_EQ(NamedEntities(), 1u);
    int kept = 0;
    mRegistry->CreateMutation()->Each([&](fg::NameComponent &name) {
        if(name.name == "Keep")
        {
            ++kept;
        }
    });
    EXPECT_EQ(kept, 1);
}

TEST_F(SceneSidecarSpec, CorruptSidecarFailsAndLeavesTheSceneUntouched)
{
    AddTerrainScene(MakeTerrain());
    const auto path = mRoot / "Scenes" / "main.json";
    ASSERT_TRUE(fg::SceneSerializer::Save(*mScene, path));
    const auto sidecar = path.parent_path() / Sidecars(path.parent_path()).front();
    auto bytes         = ReadFile(sidecar);
    bytes.resize(bytes.size() / 2);
    WriteFile(sidecar, bytes);

    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[{"name":"Keep",)" +
                                        std::string(kCubeTransform) + "}]}"));
    EXPECT_FALSE(fg::SceneSerializer::Load(*mScene, path));
    EXPECT_EQ(NamedEntities(), 1u);
}

TEST_F(SceneSidecarSpec, SidecarNamesOutsideTheSceneFolderAreRejected)
{
    AddTerrainScene(MakeTerrain());
    const auto path = mRoot / "Scenes" / "main.json";
    ASSERT_TRUE(fg::SceneSerializer::Save(*mScene, path));
    const auto sidecarName = Sidecars(path.parent_path()).front();
    // A valid sidecar one folder up, so only the name can make the load fail.
    fs::copy_file(path.parent_path() / sidecarName, mRoot / sidecarName);
    const auto json = ReadFile(path);

    for(const auto *reference: {"../", "/", "..\\", "sub/", "C:"})
    {
        auto escaped  = json;
        const auto at = escaped.find(sidecarName);
        ASSERT_NE(at, std::string::npos);
        escaped.insert(at, reference);
        const auto badPath = mRoot / "Scenes" / "bad.json";
        WriteFile(badPath, escaped);
        ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
        EXPECT_FALSE(fg::SceneSerializer::Load(*mScene, badPath)) << reference;
        EXPECT_EQ(NamedEntities(), 0u) << reference;
    }

    // "..": the sidecar that exists one folder up does not count either.
    auto up = json;
    up.replace(up.find(sidecarName), sidecarName.size(), "../" + sidecarName);
    WriteFile(mRoot / "Scenes" / "up.json", up);
    EXPECT_FALSE(fg::SceneSerializer::Load(*mScene, mRoot / "Scenes" / "up.json"));
}

TEST_F(SceneSidecarSpec, DocumentNamingASidecarNeedsAFolder)
{
    AddTerrainScene(MakeTerrain());
    const auto path = mRoot / "Scenes" / "main.json";
    ASSERT_TRUE(fg::SceneSerializer::Save(*mScene, path));
    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
    EXPECT_FALSE(fg::SceneSerializer::Deserialize(*mScene, ReadFile(path)));
    EXPECT_EQ(NamedEntities(), 0u);
}

TEST_F(SceneSidecarSpec, InlineTerrainLoadsAndSaveConvertsIt)
{
    const auto terrain = MakeTerrain();
    AddTerrainScene(terrain);
    std::string inlineJson;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, inlineJson));
    const auto path = mRoot / "Scenes" / "old.json";
    WriteFile(path, inlineJson);

    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
    ASSERT_TRUE(fg::SceneSerializer::Load(*mScene, path));
    EXPECT_EQ(LiveTerrains().front().data.Serialize(), terrain.data.Serialize());

    ASSERT_TRUE(fg::SceneSerializer::Save(*mScene, path));
    const auto converted = ReadFile(path);
    EXPECT_EQ(converted.find("\"data\""), std::string::npos);
    EXPECT_EQ(Sidecars(path.parent_path()).size(), 1u);
}

TEST_F(SceneSidecarSpec, FailedWriteKeepsThePreviousSceneAndSidecar)
{
    auto terrain = MakeTerrain();
    AddTerrainScene(terrain);
    const auto path = mRoot / "Scenes" / "main.json";
    ASSERT_TRUE(fg::SceneSerializer::Save(*mScene, path));
    const auto json    = ReadFile(path);
    const auto sidecar = Sidecars(path.parent_path());
    ASSERT_EQ(sidecar.size(), 1u);

    // Editing the terrain makes Save write a new sidecar first. A directory where the JSON's
    // temporary file goes makes the JSON write fail after that.
    terrain.data.SetHeight(100, 100, 12.5f);
    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
    AddTerrainScene(terrain);
    fs::create_directories(path.string() + ".tmp");
    EXPECT_FALSE(fg::SceneSerializer::Save(*mScene, path));

    EXPECT_EQ(ReadFile(path), json);
    EXPECT_TRUE(fs::exists(path.parent_path() / sidecar.front()));

    fs::remove(path.string() + ".tmp");
    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
    ASSERT_TRUE(fg::SceneSerializer::Load(*mScene, path));
    EXPECT_NE(LiveTerrains().front().data.Serialize(), terrain.data.Serialize());
}

TEST_F(SceneSidecarSpec, RenamedSceneDropsTheSidecarNamedByItsOldStem)
{
    auto terrain = MakeTerrain();
    AddTerrainScene(terrain);
    const auto folder = mRoot / "Scenes";
    ASSERT_TRUE(fg::SceneSerializer::Save(*mScene, folder / "main.json"));
    const auto before = Sidecars(folder);
    ASSERT_EQ(before.size(), 1u);

    // A rename inside the folder keeps the sidecar's name, which still says "main".
    fs::rename(folder / "main.json", folder / "level.json");
    terrain.data.SetHeight(100, 100, 12.5f);
    AddTerrainScene(terrain);
    ASSERT_TRUE(fg::SceneSerializer::Save(*mScene, folder / "level.json"));

    const auto after = Sidecars(folder);
    ASSERT_EQ(after.size(), 1u);
    EXPECT_TRUE(after.front().starts_with("level."));
    EXPECT_EQ(std::find(after.begin(), after.end(), before.front()), after.end());
}
