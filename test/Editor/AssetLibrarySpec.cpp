#include "Editor/Assets/AssetDatabase.hpp"
#include "Editor/Assets/ThumbnailImage.hpp"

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
                    ("frigga-assets-" + std::to_string(std::random_device {}()));
            std::filesystem::create_directories(mRoot / "Resources");
        }

        void TearDown() override { std::filesystem::remove_all(mRoot); }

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
    EXPECT_NE(std::ranges::find(database.Folders(), std::string("Empty")), database.Folders().end());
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

    EXPECT_EQ(brick, std::vector<std::string> {"Scenes/main.json"});
    EXPECT_EQ(car, std::vector<std::string> {"Resources/Prefabs/car.prefab"});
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
    auto thumbnail       = editorassets::MakeWaveformThumbnail(std::vector {0.2f, 1.0f}, 1.5f);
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
