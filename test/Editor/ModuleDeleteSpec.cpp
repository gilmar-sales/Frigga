#include <Editor/Project/ModuleCatalog.hpp>
#include <Editor/Project/ProjectScaffold.hpp>

#include "TempDir.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <sstream>

namespace
{
    namespace fs = std::filesystem;

    class ModuleDeleteSpec: public ::testing::Test
    {
      protected:
        void SetUp() override
        {
            root = frigga_test::UniqueTempPath("frigga-module-delete");
            fs::create_directories(root);
            std::ofstream(root / "CMakeLists.txt") << "project(game)\n";
            desc.EnsureGameplayModule();
        }

        void TearDown() override
        {
            fs::remove_all(root);
        }

        [[nodiscard]] std::string CMakeText() const
        {
            std::ifstream in(root / "CMakeLists.txt");
            std::ostringstream buffer;
            buffer << in.rdbuf();
            return buffer.str();
        }

        fs::path root;
        ProjectDescriptor desc;
        std::string error;
    };
} // namespace

TEST_F(ModuleDeleteSpec, RemovesTheEntryTheSourcesAndTheCMakeSubdirectory)
{
    ASSERT_TRUE(ProjectScaffold::CreateExtraModule(root, desc, "combat", error)) << error;
    ASSERT_NE(CMakeText().find("Modules/combat"), std::string::npos);

    ASSERT_TRUE(ProjectScaffold::DeleteModule(root, desc, "combat", error)) << error;

    EXPECT_EQ(desc.modules.size(), 1u);
    EXPECT_FALSE(fs::exists(root / "Modules" / "combat"));
    EXPECT_EQ(CMakeText().find("Modules/combat"), std::string::npos);
}

TEST_F(ModuleDeleteSpec, RefusesGameplayUnknownAndEscapingIds)
{
    fs::create_directories(root / "Modules" / "gameplay");
    desc.modules.push_back(ProjectModuleEntry{.id = "..", .target = "escape"});

    EXPECT_FALSE(ProjectScaffold::DeleteModule(root, desc, "gameplay", error));
    EXPECT_FALSE(ProjectScaffold::DeleteModule(root, desc, "missing", error));
    EXPECT_FALSE(ProjectScaffold::DeleteModule(root, desc, "..", error));

    EXPECT_EQ(desc.modules.size(), 2u);
    EXPECT_TRUE(fs::exists(root / "Modules" / "gameplay"));
}

TEST_F(ModuleDeleteSpec, RemovesOnlyModulesDirectlyInsideTheLibrary)
{
    const auto library = root / "library";
    fs::create_directories(library / "combat");
    std::ofstream(library / "combat" / "module.json") << "{}";
    fs::create_directories(root / "elsewhere");
    std::ofstream(root / "elsewhere" / "module.json") << "{}";

    EXPECT_FALSE(ModuleCatalog::RemoveModuleTree(library, root / "elsewhere", error));
    EXPECT_FALSE(ModuleCatalog::RemoveModuleTree(library, library, error));
    EXPECT_TRUE(ModuleCatalog::RemoveModuleTree(library, library / "combat", error)) << error;

    EXPECT_TRUE(fs::exists(root / "elsewhere"));
    EXPECT_FALSE(fs::exists(library / "combat"));
}
