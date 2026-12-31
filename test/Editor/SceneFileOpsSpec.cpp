#include <Editor/Assets/SceneFileOps.hpp>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <random>
#include <string>

namespace
{
    namespace fs = std::filesystem;

    constexpr const char *kSidecar = "main.0123456789abcdef.fgterrain";

    class SceneFileOpsSpec: public ::testing::Test
    {
      protected:
        void SetUp() override
        {
            root = fs::temp_directory_path() /
                   ("frigga-scene-file-ops-" + std::to_string(std::random_device{}()));
            fs::create_directories(root);
            Write("main.json",
                  std::string(R"({"entities":[{"terrain":{"file":")") + kSidecar + R"("}}]})");
            Write(kSidecar);
            Write("main.navmesh");
        }

        void TearDown() override
        {
            fs::remove_all(root);
        }

        void Write(std::string_view name, std::string_view text = "x")
        {
            std::ofstream(root / name, std::ios::binary) << text;
        }

        [[nodiscard]] bool Exists(std::string_view name) const
        {
            return fs::exists(root / name);
        }

        fs::path root;
        std::string error;
    };
} // namespace

TEST_F(SceneFileOpsSpec, TypedNamesBecomePlainFileStems)
{
    EXPECT_EQ(editorassets::SceneFileStem(" Level 2 "), "Level_2");
    EXPECT_EQ(editorassets::SceneFileStem("../up"), "up");
    EXPECT_TRUE(editorassets::SceneFileStem("..").empty());
}

TEST_F(SceneFileOpsSpec, DuplicatingNumbersTheCopiesAndCopiesTheNavmesh)
{
    const auto first  = editorassets::DuplicateScene(root / "main.json", error);
    const auto second = editorassets::DuplicateScene(root / "main.json", error);
    ASSERT_TRUE(first && second) << error;
    EXPECT_EQ(first->filename(), "main_copy.json");
    EXPECT_EQ(second->filename(), "main_copy_2.json");
    EXPECT_TRUE(Exists("main_copy.navmesh"));
    EXPECT_TRUE(Exists("main.json"));
}

TEST_F(SceneFileOpsSpec, RenamingTakesTheNavmeshAndKeepsTheSidecar)
{
    const auto renamed = editorassets::RenameScene(root / "main.json", "Level 1", error);
    ASSERT_TRUE(renamed) << error;
    EXPECT_EQ(renamed->filename(), "Level_1.json");
    EXPECT_TRUE(Exists("Level_1.navmesh"));
    EXPECT_TRUE(Exists(kSidecar));
    EXPECT_FALSE(Exists("main.json"));
    EXPECT_FALSE(Exists("main.navmesh"));
}

TEST_F(SceneFileOpsSpec, RenamingNeverOverwritesAnotherScene)
{
    Write("other.json", "keep");
    EXPECT_FALSE(editorassets::RenameScene(root / "main.json", "other", error));
    EXPECT_FALSE(error.empty());
    EXPECT_TRUE(Exists("main.json"));
    EXPECT_EQ(fs::file_size(root / "other.json"), 4u);
}

TEST_F(SceneFileOpsSpec, DeletingKeepsTheSidecarACopyStillNames)
{
    const auto copy = editorassets::DuplicateScene(root / "main.json", error);
    ASSERT_TRUE(copy) << error;

    ASSERT_TRUE(editorassets::DeleteScene(root / "main.json", error)) << error;
    EXPECT_FALSE(Exists("main.json"));
    EXPECT_FALSE(Exists("main.navmesh"));
    EXPECT_TRUE(Exists(kSidecar));

    ASSERT_TRUE(editorassets::DeleteScene(*copy, error)) << error;
    EXPECT_FALSE(Exists(kSidecar));
}
