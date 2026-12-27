#include <Editor/Assets/AssetFileOps.hpp>
#include <Editor/Assets/AssetMove.hpp>
#include <Editor/Assets/AssetReferences.hpp>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <random>
#include <string>

namespace
{
    namespace fs = std::filesystem;

    constexpr const char *kSidecar = "main.0123456789abcdef.fgterrain";
    constexpr const char *kOther   = "main.fedcba9876543210.fgterrain";

    class SceneSidecarFilesSpec: public ::testing::Test
    {
      protected:
        void SetUp() override
        {
            root = fs::temp_directory_path() /
                   ("frigga-scene-sidecar-files-" + std::to_string(std::random_device{}()));
            fs::create_directories(root / "Resources" / "Levels");
        }

        void TearDown() override
        {
            fs::remove_all(root);
        }

        void Write(std::string_view relative, std::string_view text = "x")
        {
            const auto file = root / "Resources" / relative;
            fs::create_directories(file.parent_path());
            std::ofstream(file, std::ios::binary) << text;
        }

        [[nodiscard]] bool Exists(std::string_view relative) const
        {
            return fs::exists(root / "Resources" / relative);
        }

        /// A scene that names @p sidecar as its terrain file.
        [[nodiscard]] static std::string SceneNaming(std::string_view sidecar)
        {
            return R"({"version":18,"entities":[{"name":"Ground","terrain":{"file":")" +
                   std::string(sidecar) + R"("}}]})";
        }

        fs::path root;
        std::string error;
    };
} // namespace

TEST_F(SceneSidecarFilesSpec, MovingASceneToAnotherFolderMovesItsSidecar)
{
    Write("Levels/a.json", SceneNaming(kSidecar));
    Write(std::string("Levels/") + kSidecar, "terrain");

    editorassets::MoveReport report;
    ASSERT_TRUE(editorassets::MoveAsset(root, "Levels/a.json", "Maps/a.json", report, error))
        << error;
    EXPECT_TRUE(Exists("Maps/a.json"));
    EXPECT_TRUE(Exists(std::string("Maps/") + kSidecar));
    EXPECT_FALSE(Exists(std::string("Levels/") + kSidecar));
}

TEST_F(SceneSidecarFilesSpec, MovingASceneKeepsTheSidecarAnotherSceneStillNames)
{
    Write("Levels/a.json", SceneNaming(kSidecar));
    Write("Levels/b.json", SceneNaming(kSidecar));
    Write(std::string("Levels/") + kSidecar, "terrain");

    editorassets::MoveReport report;
    ASSERT_TRUE(editorassets::MoveAsset(root, "Levels/a.json", "Maps/a.json", report, error))
        << error;
    EXPECT_TRUE(Exists(std::string("Levels/") + kSidecar));
    EXPECT_TRUE(Exists(std::string("Maps/") + kSidecar));
}

TEST_F(SceneSidecarFilesSpec, RenamingASceneInItsFolderKeepsTheSidecar)
{
    Write("Levels/a.json", SceneNaming(kSidecar));
    Write(std::string("Levels/") + kSidecar, "terrain");

    editorassets::MoveReport report;
    ASSERT_TRUE(editorassets::MoveAsset(root, "Levels/a.json", "Levels/b.json", report, error))
        << error;
    EXPECT_TRUE(Exists("Levels/b.json"));
    EXPECT_TRUE(Exists(std::string("Levels/") + kSidecar));
}

TEST_F(SceneSidecarFilesSpec, MoveRefusesASidecarOnItsOwnAndAnExistingLandingFile)
{
    Write("Levels/a.json", SceneNaming(kSidecar));
    Write(std::string("Levels/") + kSidecar, "terrain");
    EXPECT_FALSE(editorassets::CheckMove(root, std::string("Levels/") + kSidecar,
                                         std::string("Maps/") + kSidecar)
                     .empty());

    Write(std::string("Maps/") + kSidecar, "taken");
    EXPECT_FALSE(editorassets::CheckMove(root, "Levels/a.json", "Maps/a.json").empty());
}

TEST_F(SceneSidecarFilesSpec, CopyingASceneToAnotherFolderCopiesItsSidecar)
{
    Write("Levels/a.json", SceneNaming(kSidecar));
    Write(std::string("Levels/") + kSidecar, "terrain");

    const auto copy = editorassets::CopyAsset(root / "Resources", "Levels/a.json", "Maps", error);
    ASSERT_TRUE(copy.has_value()) << error;
    EXPECT_TRUE(Exists(std::string("Maps/") + kSidecar));
    EXPECT_TRUE(Exists(std::string("Levels/") + kSidecar));
}

TEST_F(SceneSidecarFilesSpec, DeletingASceneRemovesOnlyTheSidecarsNoOtherSceneNames)
{
    Write("Levels/a.json", SceneNaming(kSidecar));
    Write("Levels/b.json", SceneNaming(kOther));
    Write("Levels/c.json", SceneNaming(kOther));
    Write(std::string("Levels/") + kSidecar, "terrain");
    Write(std::string("Levels/") + kOther, "terrain");

    ASSERT_TRUE(editorassets::DeleteAsset(root / "Resources", "Levels/a.json", error)) << error;
    EXPECT_FALSE(Exists(std::string("Levels/") + kSidecar));
    EXPECT_TRUE(Exists(std::string("Levels/") + kOther));
    EXPECT_TRUE(Exists("Levels/b.json"));
}

TEST_F(SceneSidecarFilesSpec, DeletingATerrainFileASceneStillNamesIsRefused)
{
    Write("Levels/a.json", SceneNaming(kSidecar));
    Write(std::string("Levels/") + kSidecar, "terrain");

    EXPECT_FALSE(
        editorassets::DeleteAsset(root / "Resources", std::string("Levels/") + kSidecar, error));
    EXPECT_TRUE(Exists(std::string("Levels/") + kSidecar));
    EXPECT_FALSE(error.empty());
}
