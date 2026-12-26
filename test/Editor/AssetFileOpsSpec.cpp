#include <Editor/Assets/AssetFileOps.hpp>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace
{
    class AssetFileOpsSpec: public ::testing::Test
    {
      protected:
        void SetUp() override
        {
            root = fs::temp_directory_path() /
                   ("frigga_file_ops_" +
                    std::string(::testing::UnitTest::GetInstance()->current_test_info()->name()));
            fs::remove_all(root);
            resources = root / "Resources";
            fs::create_directories(resources);
        }

        void TearDown() override
        {
            fs::remove_all(root);
        }

        void Write(const std::string &path, const std::string &text = "x")
        {
            fs::create_directories((resources / path).parent_path());
            std::ofstream(resources / path, std::ios::binary) << text;
        }

        fs::path root;
        fs::path resources;
        std::string error;
    };
} // namespace

TEST_F(AssetFileOpsSpec, CreatesFoldersAndRefusesBadNames)
{
    EXPECT_EQ(editorassets::CreateFolder(resources, "Textures", "Rocks", error), "Textures/Rocks");
    EXPECT_TRUE(fs::is_directory(resources / "Textures/Rocks"));
    EXPECT_FALSE(editorassets::CreateFolder(resources, "Textures", "Rocks", error));
    EXPECT_FALSE(editorassets::CreateFolder(resources, "", "..", error));
    EXPECT_FALSE(editorassets::CreateFolder(resources, "", "a/b", error));
    EXPECT_FALSE(editorassets::CreateFolder(resources, "", "Shaders", error));
}

TEST_F(AssetFileOpsSpec, CopyNeverOverwrites)
{
    Write("Textures/a.png", "original");
    EXPECT_EQ(editorassets::CopyAsset(resources, "Textures/a.png", "Textures", error),
              "Textures/a_copy.png");
    EXPECT_EQ(editorassets::CopyAsset(resources, "Textures/a.png", "Textures", error),
              "Textures/a_copy_2.png");
    EXPECT_EQ(editorassets::CopyAsset(resources, "Textures/a.png", "Other", error), "Other/a.png");
}

TEST_F(AssetFileOpsSpec, CopiesFoldersButNotIntoThemselves)
{
    Write("Textures/Rocks/a.png");
    EXPECT_EQ(editorassets::CopyAsset(resources, "Textures/Rocks", "Textures", error),
              "Textures/Rocks_copy");
    EXPECT_TRUE(fs::exists(resources / "Textures/Rocks_copy/a.png"));
    EXPECT_FALSE(editorassets::CopyAsset(resources, "Textures", "Textures/Rocks", error));
}

TEST_F(AssetFileOpsSpec, CopiedModelTakesTheFilesItReads)
{
    Write("Models/a.obj", "mtllib a.mtl\n");
    Write("Models/a.mtl", "map_Kd a.png\n");
    Write("Models/a.png");
    EXPECT_EQ(editorassets::CopyAsset(resources, "Models/a.obj", "Props", error), "Props/a.obj");
    EXPECT_TRUE(fs::exists(resources / "Props/a.mtl"));
    EXPECT_TRUE(fs::exists(resources / "Props/a.png"));
}

TEST_F(AssetFileOpsSpec, DeletesFilesAndFoldersInsideResourcesOnly)
{
    Write("Textures/Rocks/a.png");
    Write("Fonts/OpenSans.ttf");
    std::ofstream(root / "keep.txt") << "x";

    EXPECT_FALSE(editorassets::DeleteAsset(resources, "", error));
    EXPECT_FALSE(editorassets::DeleteAsset(resources, "../keep.txt", error));
    EXPECT_FALSE(editorassets::DeleteAsset(resources, "Fonts", error));
    EXPECT_TRUE(fs::exists(root / "keep.txt"));

    EXPECT_TRUE(editorassets::DeleteAsset(resources, "Textures/Rocks", error)) << error;
    EXPECT_FALSE(fs::exists(resources / "Textures/Rocks"));
}

TEST_F(AssetFileOpsSpec, FindsReferencesIntoAFolder)
{
    fs::create_directories(root / "Scenes");
    std::ofstream(root / "Scenes/main.json") << R"({"albedo":"Textures/Rocks/a.png"})";
    EXPECT_EQ(editorassets::FindFolderReferences(root, "Textures/Rocks").size(), 1u);
    EXPECT_TRUE(editorassets::FindFolderReferences(root, "Textures/Roc").empty());
}

TEST_F(AssetFileOpsSpec, FileUriEscapesSpecialCharacters)
{
    EXPECT_EQ(editorassets::FileUri("/home/a b/#1"), "file:///home/a%20b/%231");
}
