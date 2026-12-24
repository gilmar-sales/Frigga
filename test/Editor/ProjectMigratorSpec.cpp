#include "Editor/Project/ProjectMigrator.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <string>

namespace
{
    struct TempProject
    {
        std::filesystem::path root =
            std::filesystem::temp_directory_path() /
            ("frigga-migrate-" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

        TempProject()
        {
            std::filesystem::create_directories(root);
        }
        ~TempProject()
        {
            std::error_code ec;
            std::filesystem::remove_all(root, ec);
        }

        ProjectMigrationResult Migrate()
        {
            ProjectDescriptor desc;
            desc.name          = "Old";
            desc.formatVersion = 5;
            // Tests run from the build directory; the fixtures sit two levels below the sources.
            const auto engine =
                std::filesystem::path(FRIGGA_TEST_FIXTURES_DIR).parent_path().parent_path();
            return ProjectMigrator::Migrate(root / "frigga.project", desc, engine,
                                            std::filesystem::current_path(), false);
        }
    };
} // namespace

TEST(ProjectMigrator, UpgradesAProjectThatAlreadyUsesTheCurrentFolderNames)
{
    TempProject project;
    std::filesystem::create_directories(project.root / "Modules");
    std::filesystem::create_directories(project.root / "Scenes");

    const auto result = project.Migrate();

    EXPECT_TRUE(result.ok) << result.error;
    EXPECT_TRUE(result.migrated);
}

TEST(ProjectMigrator, RenamesLegacyFolders)
{
    TempProject project;
    std::filesystem::create_directories(project.root / "modules");
    std::filesystem::create_directories(project.root / "scenes");

    const auto result = project.Migrate();
    ASSERT_TRUE(result.ok) << result.error;

    for(const auto &entry: std::filesystem::directory_iterator(project.root))
    {
        const auto name = entry.path().filename().string();
        EXPECT_NE(name, "modules");
        EXPECT_NE(name, "scenes");
    }
}
