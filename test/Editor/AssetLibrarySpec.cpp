#include "Editor/Assets/AssetDatabase.hpp"
#include "Editor/Assets/AssetMove.hpp"
#include "Editor/Assets/AssetReferences.hpp"
#include "Editor/Assets/ThumbnailImage.hpp"

#include <Frigga/Asset/AssetManifest.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>

namespace
{
    using editorassets::AssetType;

    class AssetLibrarySpec: public ::testing::Test
    {
      protected:
        void SetUp() override
        {
            mRoot = std::filesystem::temp_directory_path() /
                    ("frigga-assets-" + std::to_string(std::random_device{}()));
            std::filesystem::create_directories(mRoot / "Resources");
        }

        void TearDown() override
        {
            std::filesystem::remove_all(mRoot);
        }

        std::filesystem::path write(const std::string &relative, const std::string &text = "x")
        {
            const auto file = mRoot / relative;
            std::filesystem::create_directories(file.parent_path());
            std::ofstream(file, std::ios::binary) << text;
            return file;
        }

        std::filesystem::path mRoot;
    };

    std::size_t OpaquePixels(const editorassets::Thumbnail &thumbnail)
    {
        std::size_t count = 0;
        for(std::size_t i = 3; i < thumbnail.rgba.size(); i += 4)
        {
            count += thumbnail.rgba[i] != 0;
        }
        return count;
    }
} // namespace

TEST_F(AssetLibrarySpec, ListsAssetsOnDiskByType)
{
    write("Resources/Models/car.GLB");
    write("Resources/Textures/brick.png");
    write("Resources/Prefabs/Enemy.prefab");
    write("Resources/Audio/Banks/sfx.audiobank.json");
    write("Resources/Models/car.anim-events.json");
    write("Resources/Models/car.mtl");
    write("Resources/.frigga-assets.json");
    write("Resources/Materials/library.json");
    std::filesystem::create_directories(mRoot / "Resources/Empty");

    editorassets::AssetDatabase database;
    ASSERT_TRUE(database.Refresh(mRoot / "Resources"));

    ASSERT_EQ(database.Records().size(), 4u);
    EXPECT_EQ(database.Find("Models/car.GLB")->type, AssetType::Model);
    EXPECT_EQ(database.Find("Textures/brick.png")->type, AssetType::Texture);
    EXPECT_EQ(database.Find("Prefabs/Enemy.prefab")->name, "Enemy");
    EXPECT_EQ(database.Find("Audio/Banks/sfx.audiobank.json")->type, AssetType::Bank);
    EXPECT_NE(std::ranges::find(database.Folders(), std::string("Empty")),
              database.Folders().end());
}

TEST_F(AssetLibrarySpec, RescansWhenInvalidated)
{
    write("Resources/a.png");
    editorassets::AssetDatabase database;
    ASSERT_TRUE(database.Refresh(mRoot / "Resources"));
    EXPECT_FALSE(database.Refresh(mRoot / "Resources"));

    write("Resources/b.png");
    database.Invalidate();
    EXPECT_TRUE(database.Refresh(mRoot / "Resources"));
    EXPECT_EQ(database.Records().size(), 2u);
}

TEST_F(AssetLibrarySpec, SearchFiltersByTypeAndWords)
{
    const auto query = editorassets::SearchQuery::Parse("t:tex BRICK wall");

    EXPECT_TRUE(query.Matches(AssetType::Texture, "brick.png", "Textures/wall/brick.png"));
    EXPECT_FALSE(query.Matches(AssetType::Model, "brick.glb", "Models/wall/brick.glb"));
    EXPECT_FALSE(query.Matches(AssetType::Texture, "brick.png", "Textures/brick.png"));
    EXPECT_FALSE(
        editorassets::SearchQuery::Parse("t:nothing").Matches(AssetType::Texture, "a.png"));
}

TEST_F(AssetLibrarySpec, FindsWholePathReferences)
{
    write("Scenes/main.json", R"({"texture":"Textures/brick.png"})");
    write("Scenes/other.json", R"({"texture":"Textures/brick.png.bak"})");
    write("Resources/Prefabs/car.prefab", R"({"guid":"model:Models/car.glb#0"})");

    const auto brick = editorassets::FindReferences(mRoot, "Textures/brick.png");
    const auto car   = editorassets::FindReferences(mRoot, "Models/car.glb");

    EXPECT_EQ(brick, std::vector<std::string>{"Scenes/main.json"});
    EXPECT_EQ(car, std::vector<std::string>{"Resources/Prefabs/car.prefab"});
    EXPECT_TRUE(editorassets::FindReferences(mRoot, "brick.png").empty());
}

TEST_F(AssetLibrarySpec, DownscalesImagesKeepingAspect)
{
    // 512 x 256, 24 bit TGA, solid red (stored as BGR).
    std::string tga(18, '\0');
    tga[2]  = 2;
    tga[13] = 2;
    tga[15] = 1;
    tga[16] = 24;
    for(int i = 0; i < 512 * 256; ++i)
    {
        tga.append("\0\0\xff", 3);
    }

    const auto thumbnail = editorassets::MakeImageThumbnail(write("Resources/red.tga", tga));

    ASSERT_TRUE(thumbnail);
    EXPECT_EQ(thumbnail->width, 128u);
    EXPECT_EQ(thumbnail->height, 64u);
    EXPECT_EQ(thumbnail->info.width, 512u);
    EXPECT_EQ(thumbnail->rgba[0], 255);
    EXPECT_EQ(thumbnail->rgba[2], 0);
}

TEST_F(AssetLibrarySpec, RendersAModelWithoutLoadingIt)
{
    const auto file = write("Resources/tri.obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");

    const auto thumbnail = editorassets::MakeModelThumbnail(file);

    ASSERT_TRUE(thumbnail);
    EXPECT_EQ(thumbnail->info.triangles, 1u);
    EXPECT_GT(OpaquePixels(*thumbnail), 1000u);
    EXPECT_LT(OpaquePixels(*thumbnail), 128u * 128u);
}

TEST_F(AssetLibrarySpec, BrokenFilesHaveNoThumbnail)
{
    EXPECT_FALSE(editorassets::MakeImageThumbnail(write("Resources/bad.png", "not a png")));
    EXPECT_FALSE(editorassets::MakeModelThumbnail(write("Resources/bad.glb", "not a model")));
}

TEST_F(AssetLibrarySpec, CacheRoundTripsAndRejectsTruncation)
{
    auto thumbnail       = editorassets::MakeWaveformThumbnail(std::vector{0.2f, 1.0f}, 1.5f);
    thumbnail.info.clips = {"Run", "Walk"};
    const auto file      = mRoot / "cache" / editorassets::ThumbnailCacheName("a.wav", 10, 20);

    ASSERT_TRUE(editorassets::SaveThumbnail(file, thumbnail));
    const auto loaded = editorassets::LoadThumbnail(file);
    ASSERT_TRUE(loaded);
    EXPECT_EQ(loaded->rgba, thumbnail.rgba);
    EXPECT_EQ(loaded->info.clips, thumbnail.info.clips);
    EXPECT_FLOAT_EQ(loaded->info.durationSec, 1.5f);

    std::filesystem::resize_file(file, std::filesystem::file_size(file) - 1);
    EXPECT_FALSE(editorassets::LoadThumbnail(file));
    EXPECT_NE(editorassets::ThumbnailCacheName("a.wav", 10, 20),
              editorassets::ThumbnailCacheName("a.wav", 10, 21));
}

TEST_F(AssetLibrarySpec, MovingAnAssetRewritesReferencesAndKeepsItsGuid)
{
    write("Resources/Textures/brick.png");
    write("Resources/Textures/old_brick.png");
    write("Scenes/Main.json",
          R"({"albedo":"Textures/brick.png","other":"Textures/old_brick.png"})");
    write("Resources/Prefabs/Wall.prefab", R"({"albedo":"Resources/Textures/brick.png"})");
    write("Modules/Game/Game.cpp", R"(load("Textures/brick.png");)");

    fg::AssetManifest manifest;
    ASSERT_TRUE(manifest.Load(mRoot / "Resources"));
    const auto guid = manifest.GetOrCreate("Textures/brick.png", "texture");
    ASSERT_TRUE(manifest.Save(mRoot / "Resources"));

    editorassets::MoveReport report;
    std::string error;
    ASSERT_TRUE(editorassets::MoveAsset(mRoot, "Textures/brick.png", "Textures/Walls/red.png",
                                        report, error))
        << error;

    EXPECT_TRUE(std::filesystem::exists(mRoot / "Resources/Textures/Walls/red.png"));
    EXPECT_FALSE(std::filesystem::exists(mRoot / "Resources/Textures/brick.png"));
    EXPECT_EQ(editorassets::ReadText(mRoot / "Scenes/Main.json"),
              R"({"albedo":"Textures/Walls/red.png","other":"Textures/old_brick.png"})");
    EXPECT_EQ(editorassets::ReadText(mRoot / "Resources/Prefabs/Wall.prefab"),
              R"({"albedo":"Resources/Textures/Walls/red.png"})");
    EXPECT_EQ(report.updated.size(), 2u);
    EXPECT_EQ(report.sources, std::vector<std::string>{"Modules/Game/Game.cpp"});

    ASSERT_TRUE(manifest.Load(mRoot / "Resources"));
    const auto *record = manifest.Find("Textures/Walls/red.png", "texture");
    ASSERT_NE(record, nullptr);
    EXPECT_EQ(record->guid, guid);
    // A new file at the old path must not share the guid of the renamed one.
    EXPECT_NE(manifest.GetOrCreate("Textures/brick.png", "texture"), guid);
}

TEST_F(AssetLibrarySpec, RenamingAModelTakesItsSidecarsAndMaterials)
{
    write("Resources/Models/car.glb");
    write("Resources/Models/car.anim-events.json", R"({"sound":"Audio/step.wav"})");
    write("Resources/Materials/library.json", R"({"guid":"model:Models/car.glb#0"})");

    editorassets::MoveReport report;
    std::string error;
    ASSERT_TRUE(editorassets::MoveAsset(mRoot, "Models/car.glb", "Models/truck.glb", report, error))
        << error;

    EXPECT_TRUE(std::filesystem::exists(mRoot / "Resources/Models/truck.anim-events.json"));
    EXPECT_EQ(editorassets::ReadText(mRoot / "Resources/Materials/library.json"),
              R"({"guid":"model:Models/truck.glb#0"})");
}

TEST_F(AssetLibrarySpec, RefusesMovesThatWouldBreakTheAsset)
{
    write("Resources/Models/house.gltf", R"({"images":[{"uri":"house%20wood.png"}]})");
    write("Resources/Models/house wood.png");
    write("Resources/Textures/a.png");
    write("Resources/Textures/b.png");
    write("Resources/Textures/sky.hdr");
    write("Resources/Fonts/OpenSans.ttf");
    write("graphics.json", R"({"environment":"./Resources/Textures/sky.hdr"})");

    const auto check = [&](std::string_view from, std::string_view to) {
        return editorassets::CheckMove(mRoot, from, to);
    };
    EXPECT_EQ(check("Textures/a.png", "Textures/c.png"), "");
    EXPECT_NE(check("Textures/a.png", "Textures/b.png"), "");
    EXPECT_NE(check("Textures/a.png", "Textures/a.jpg"), "");
    EXPECT_NE(check("Textures/a.png", "../a.png"), "");
    EXPECT_NE(check("Textures/a.png", "Materials/a.png"), "");
    EXPECT_NE(check("Textures/sky.hdr", "Textures/day.hdr"), "");
    EXPECT_NE(check("Fonts/OpenSans.ttf", "Fonts/Sans.ttf"), "");
    EXPECT_NE(check("Models/house wood.png", "Textures/wood.png"), "");
    EXPECT_NE(check("Models/house.gltf", "Other/house.gltf"), "");
    EXPECT_EQ(check("Models/house.gltf", "Models/cabin.gltf"), "");
}

TEST_F(AssetLibrarySpec, BankNamesKeepTheirCompoundSuffix)
{
    EXPECT_EQ(editorassets::AssetSuffix("Audio/sfx.audiobank.json"), ".audiobank.json");
    EXPECT_EQ(editorassets::AssetSuffix("Textures/a.b.PNG"), ".PNG");
}

TEST_F(AssetLibrarySpec, FailedMoveRestoresDocumentsAndManifest)
{
    write("Resources/Textures/brick.png");
    write("Resources/Blocked");
    const auto scene = write("Scenes/Main.json", R"({"texture":"Textures/brick.png"})");
    fg::AssetManifest manifest;
    ASSERT_TRUE(manifest.Load(mRoot / "Resources"));
    const auto guid = manifest.GetOrCreate("Textures/brick.png", "texture");
    ASSERT_TRUE(manifest.Save(mRoot / "Resources"));

    editorassets::MoveReport report;
    std::string error;
    EXPECT_FALSE(
        editorassets::MoveAsset(mRoot, "Textures/brick.png", "Blocked/brick.png", report, error));
    EXPECT_FALSE(error.empty());
    EXPECT_TRUE(report.updated.empty());
    EXPECT_TRUE(std::filesystem::exists(mRoot / "Resources/Textures/brick.png"));
    EXPECT_FALSE(std::filesystem::exists(mRoot / ".frigga-move"));
    EXPECT_EQ(editorassets::ReadText(scene), R"({"texture":"Textures/brick.png"})");
    ASSERT_TRUE(manifest.Load(mRoot / "Resources"));
    ASSERT_NE(manifest.Find("Textures/brick.png", "texture"), nullptr);
    EXPECT_EQ(manifest.Find("Textures/brick.png", "texture")->guid, guid);
}

TEST_F(AssetLibrarySpec, RefusesSidecarCollisionInAnotherFolder)
{
    write("Resources/Models/car.glb");
    write("Resources/Models/car.anim-events.json");
    write("Resources/Other/car.anim-events.json");
    EXPECT_FALSE(editorassets::CheckMove(mRoot, "Models/car.glb", "Other/car.glb").empty());
}

TEST_F(AssetLibrarySpec, HandlesEscapedPathsWithoutChangingKeysOrProse)
{
    std::string text = R"({"a":"T\/a.png","b":"T\\a.png","T/a.png":"note:T/a.png"})";
    EXPECT_TRUE(editorassets::RewriteReferences(text, "T/a.png", "T/b.png"));
    EXPECT_EQ(text, R"({"a":"T/b.png","b":"T/b.png","T/a.png":"note:T/a.png"})");
}

TEST_F(AssetLibrarySpec, RewritesAssetPathsInsideSharedSceneTables)
{
    // v18 scenes keep materials and rigid bodies once under "shared"; their texture paths must
    // still be found by Find References and by rename.
    std::string text =
        R"({"version":18,"shared":{"materials":[{"albedo":"Textures/a.png"}]},)"
        R"("entities":[{"name":"A","materialRef":0}]})";
    EXPECT_TRUE(editorassets::RewriteReferences(text, "Textures/a.png", "Textures/b.png"));
    EXPECT_EQ(text, R"({"version":18,"shared":{"materials":[{"albedo":"Textures/b.png"}]},)"
                    R"("entities":[{"name":"A","materialRef":0}]})");
}

TEST_F(AssetLibrarySpec, UpdatesDependenciesWithoutAnImportRecordForTheMovedAsset)
{
    const auto model = write("Resources/car.glb");
    write("Resources/Textures/a.png");
    fg::AssetManifest manifest;
    ASSERT_TRUE(manifest.Load(mRoot / "Resources"));
    (void)manifest.RecordImport("car.glb", "model", model, {}, {"Textures/a.png"});
    ASSERT_TRUE(manifest.Save(mRoot / "Resources"));
    editorassets::MoveReport report;
    std::string error;
    ASSERT_TRUE(editorassets::MoveAsset(mRoot, "Textures/a.png", "Textures/b.png", report, error))
        << error;
    ASSERT_TRUE(manifest.Load(mRoot / "Resources"));
    ASSERT_NE(manifest.Find("car.glb", "model"), nullptr);
    EXPECT_EQ(manifest.Find("car.glb", "model")->dependencies,
              std::vector<std::string>{"Textures/b.png"});
}

TEST_F(AssetLibrarySpec, TypeIndexAndPathShareRecordsAcrossSortedInsertions)
{
    const auto root = mRoot / "Resources";
    write("Resources/Textures/z.png");
    editorassets::AssetDatabase database;
    ASSERT_TRUE(database.Refresh(root));
    ASSERT_EQ(database.ByType(AssetType::Texture).size(), 1u);
    const auto handle = database.ByType(AssetType::Texture).front();
    EXPECT_EQ(database.Resolve(handle), database.Find("Textures/z.png"));

    write("Resources/Textures/a.png");
    write("Resources/Models/model.glb");
    write("Resources/Textures/z.png", "new data");
    database.Invalidate();
    ASSERT_TRUE(database.Refresh(root));
    const auto textures = database.ByType(AssetType::Texture);
    ASSERT_EQ(textures.size(), 2u);
    EXPECT_EQ(textures.back(), handle);
    EXPECT_EQ(database.Resolve(handle)->size, 8u);
    EXPECT_EQ(database.Resolve(textures.front())->path, "Textures/a.png");
    EXPECT_EQ(database.ByType(AssetType::Model).size(), 1u);
}

TEST_F(AssetLibrarySpec, StaleHandlesRejectReusedSlotsAndProjectSwitches)
{
    const auto root = mRoot / "Resources";
    const auto old  = write("Resources/a.png");
    editorassets::AssetDatabase database;
    database.Refresh(root);
    const auto original = *database.Find("a.png");
    std::filesystem::remove(old);
    write("Resources/b.png");
    database.Invalidate();
    database.Refresh(root);
    const auto replacement = database.Find("b.png")->handle;
    EXPECT_EQ(original.handle.index, replacement.index);
    EXPECT_NE(original.handle.generation, replacement.generation);
    EXPECT_EQ(database.Resolve(original.handle), nullptr);
    EXPECT_FALSE(database.HandleOf(original));
    EXPECT_EQ(database.Resolve({}), nullptr);

    write("Other/Resources/b.png");
    database.Refresh(mRoot / "Other/Resources");
    EXPECT_EQ(database.Resolve(replacement), nullptr);
    ASSERT_EQ(database.ByType(AssetType::Texture).size(), 1u);
    EXPECT_NE(database.ByType(AssetType::Texture).front(), replacement);
}

TEST_F(AssetLibrarySpec, EditorMovePreservesHandleAndUpdatesDisplayName)
{
    const auto root = mRoot / "Resources";
    write("Resources/z.prefab");
    write("Resources/m.prefab");
    editorassets::AssetDatabase database;
    database.Refresh(root);
    const auto handle = database.Find("z.prefab")->handle;
    editorassets::MoveReport report;
    std::string error;
    ASSERT_TRUE(editorassets::MoveAsset(mRoot, "z.prefab", "a.prefab", report, error)) << error;
    database.NotifyMove("z.prefab", "a.prefab");
    ASSERT_TRUE(database.Refresh(root));
    EXPECT_EQ(database.Find("z.prefab"), nullptr);
    ASSERT_NE(database.Resolve(handle), nullptr);
    EXPECT_EQ(database.Resolve(handle), database.Find("a.prefab"));
    EXPECT_EQ(database.Resolve(handle)->name, "a");
    EXPECT_EQ(database.ByType(AssetType::Prefab).front(), handle);
}

TEST_F(AssetLibrarySpec, RuntimeIdentitiesSurviveRenamesButExpireOnCatalogReset)
{
    using editorassets::AssetRecord;
    editorassets::AssetDatabase database;
    const auto root = mRoot / "Resources";
    database.Refresh(root);
    const AssetRecord cube{.type = AssetType::Primitive, .name = "Cube"};
    const auto material = AssetRecord::Material(0, "Default");
    database.SetVirtual({cube, material, AssetRecord::Material(7, "Metal"), material}, true);
    const auto primitive = database.HandleOf(cube);
    const auto first     = database.HandleOf(material);
    const auto removed   = database.HandleOf(AssetRecord::Material(7, ""));
    EXPECT_NE(primitive, first);
    database.Invalidate();
    database.Refresh(root);
    ASSERT_EQ(database.ByType(AssetType::Material).size(), 2u);
    database.SetVirtual({cube, AssetRecord::Material(0, "Stone")}, false);
    EXPECT_EQ(database.Resolve(removed), nullptr);
    ASSERT_NE(database.Resolve(first), nullptr);
    EXPECT_EQ(database.Resolve(first)->name, "Stone");
    EXPECT_EQ(database.HandleOf(cube), primitive);
    database.SetVirtual({cube, material}, true);
    EXPECT_EQ(database.Resolve(first), nullptr);
    EXPECT_EQ(database.Resolve(primitive), nullptr);
    EXPECT_NE(database.HandleOf(material), first);
}

TEST_F(AssetLibrarySpec, DatabaseHandleAcquiresLoadedAsset)
{
    write("Resources/sfx.audiobank.json", R"({"events":[]})");
    editorassets::AssetDatabase database;
    database.Refresh(mRoot / "Resources");
    const auto *record = database.Find("sfx.audiobank.json");
    ASSERT_NE(record, nullptr);
    const auto handle = record->handle;

    auto registry =
        skr::MakeArc<FRIGGA_NAMESPACE::AssetRegistry>(FRIGGA_NAMESPACE::AssetRegistry::Catalog);
    registry->SetResourcesRoot(mRoot / "elsewhere");
    EXPECT_FALSE(database.AcquireBank(handle, *registry)); // another project
    registry->SetResourcesRoot(mRoot / "Resources");
    EXPECT_FALSE(database.AcquireModel(handle, *registry)); // wrong type

    const auto loaded = database.AcquireBank(handle, *registry);
    ASSERT_TRUE(loaded);
    EXPECT_EQ(database.AcquireBank(handle, *registry), loaded);

    registry->ClearCatalog();
    const auto reloaded = database.AcquireBank(handle, *registry);
    EXPECT_NE(reloaded, loaded);
    EXPECT_NE(registry->Resolve(reloaded), nullptr);
}
