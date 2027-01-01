#include <Editor/Project/ModuleContents.hpp>

#include "TempDir.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

namespace
{
    namespace fs = std::filesystem;
} // namespace

TEST(ModuleContentsSpec, ReadsEveryKindOfRegistration)
{
    ModuleContents contents;
    ParseModuleRegistrations(R"cpp(
        FRI_MODULE(module)
        {
            module.Component<Health>()
                .Component<game::Mana>("ManaComponent", "Mana (points)", DrawMana)
                .Component<Tag>(fg::UserComponentDetachPolicy::Unregister)
                .System<RegenSystem>()
                .System<CameraSystem>("Simulation")
                .Singleton<Config>()
                .Scoped<Session>()
                .Transient<Query>();
        }
    )cpp",
                             contents);

    EXPECT_EQ(contents.components,
              (std::vector<ModuleComponentInfo>{
                  {"Health",     ""             },
                  {"game::Mana", "Mana (points)"},
                  {"Tag",        ""             }
    }));
    EXPECT_EQ(contents.systems, (std::vector<ModuleSystemInfo>{
                                    {"RegenSystem",  "Main"      },
                                    {"CameraSystem", "Simulation"}
    }));
    EXPECT_EQ(contents.services,
              (std::vector<ModuleServiceInfo>{
                  {"Config",  "Singleton"},
                  {"Session", "Scoped"   },
                  {"Query",   "Transient"}
    }));
}

TEST(ModuleContentsSpec, IgnoresCommentsStringsAndCodeOutsideTheMacro)
{
    ModuleContents contents;
    ParseModuleRegistrations(R"cpp(
        // FRI_MODULE(module) { module.System<Commented>(); }
        void other(Builder &b) { b.System<Outside>(); }

        FRI_MODULE(module)
        {
            /* module.System<Blocked>(); */
            const char *note = "} .System<Quoted>()";
            const int big = 1'000;
            module.System<Real>();
        }
    )cpp",
                             contents);

    EXPECT_EQ(contents.systems, (std::vector<ModuleSystemInfo>{
                                    {"Real", "Main"}
    }));
}

TEST(ModuleContentsSpec, ScansModuleSourcesSkippingTestsAndBuild)
{
    const auto root  = frigga_test::UniqueTempPath("frigga-module-contents");
    const auto write = [&](const char *relative, const char *text) {
        fs::create_directories((root / relative).parent_path());
        std::ofstream(root / relative, std::ios::binary) << text;
    };
    write("src/Module.cpp", "FRI_MODULE(m) { m.System<Move>(); }");
    write("src/systems/Move.hpp", "class Move {};");
    write("tests/MoveSpec.cpp", "FRI_MODULE(m) { m.System<Fake>(); }");
    write("build/generated.cpp", "FRI_MODULE(m) { m.System<Fake>(); }");
    write("module.json", "{}");

    const auto contents = ScanModuleContents(root);
    fs::remove_all(root);

    EXPECT_EQ(contents.sources,
              (std::vector<std::string>{"src/Module.cpp", "src/systems/Move.hpp"}));
    EXPECT_EQ(contents.systems, (std::vector<ModuleSystemInfo>{
                                    {"Move", "Main"}
    }));
}

TEST(ModuleContentsSpec, ReadsTheBundledThirdPersonCamera)
{
    const auto contents = ScanModuleContents(fs::path(FRIGGA_SOURCE_ROOT) /
                                             "src/Editor/Resources/Modules/thirdpersoncamera");

    EXPECT_EQ(contents.components, (std::vector<ModuleComponentInfo>{
                                       {"ThirdPersonCameraComponent", "Third Person Camera"}
    }));
    EXPECT_EQ(contents.systems, (std::vector<ModuleSystemInfo>{
                                    {"ThirdPersonCameraSystem", "Main"}
    }));
}
