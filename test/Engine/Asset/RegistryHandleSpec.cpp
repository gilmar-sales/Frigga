#include <Frigga/Asset/AssetRegistry.hpp>

#include <gtest/gtest.h>

#include <filesystem>
#include <format>
#include <fstream>
#include <random>
#include <string>

namespace
{
    namespace fg = FRIGGA_NAMESPACE;

    /// Banks are the asset type that loads without a GPU or an audio device.
    class RegistryHandleSpec: public ::testing::Test
    {
      protected:
        void SetUp() override
        {
            mRoot = std::filesystem::temp_directory_path() /
                    ("frigga-handles-" + std::to_string(std::random_device{}()));
            std::filesystem::create_directories(mRoot);
            mAssets->SetResourcesRoot(mRoot);
        }

        void TearDown() override
        {
            std::filesystem::remove_all(mRoot);
        }

        void writeBank(const std::string &name)
        {
            std::ofstream(mRoot / name) << R"({"events":[]})";
        }

        std::filesystem::path mRoot;
        skr::Arc<fg::AssetRegistry> mAssets =
            skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);
    };
} // namespace

TEST_F(RegistryHandleSpec, AcquireLoadsOnceAndSurvivesGrowth)
{
    writeBank("first.audiobank.json");
    const auto first = mAssets->AcquireBank("first.audiobank.json");
    ASSERT_TRUE(first);

    for(int i = 0; i < 64; ++i)
    {
        const auto name = std::format("bank{}.audiobank.json", i);
        writeBank(name);
        ASSERT_TRUE(mAssets->AcquireBank(name));
    }

    EXPECT_EQ(mAssets->AcquireBank("first.audiobank.json"), first);
    ASSERT_NE(mAssets->Resolve(first), nullptr);
    EXPECT_EQ(mAssets->Resolve(first), mAssets->FindBank("first.audiobank.json"));
}

TEST_F(RegistryHandleSpec, MissingFileGivesEmptyHandleAndCanBeRetried)
{
    const auto missing = mAssets->AcquireBank("late.audiobank.json");
    EXPECT_FALSE(missing);
    EXPECT_EQ(mAssets->Resolve(missing), nullptr);

    writeBank("late.audiobank.json");
    EXPECT_TRUE(mAssets->AcquireBank("late.audiobank.json"));
}

TEST_F(RegistryHandleSpec, ClearCatalogExpiresHandles)
{
    writeBank("a.audiobank.json");
    const auto before = mAssets->AcquireBank("a.audiobank.json");
    mAssets->ClearCatalog();
    EXPECT_EQ(mAssets->Resolve(before), nullptr);

    const auto after = mAssets->AcquireBank("a.audiobank.json");
    EXPECT_NE(after, before);
    EXPECT_EQ(mAssets->Resolve(before), nullptr);
    EXPECT_NE(mAssets->Resolve(after), nullptr);
}

TEST_F(RegistryHandleSpec, ChangingRootDropsLoadedAssets)
{
    writeBank("a.audiobank.json");
    const auto handle = mAssets->AcquireBank("a.audiobank.json");
    mAssets->SetResourcesRoot(mRoot / "other");

    EXPECT_EQ(mAssets->Resolve(handle), nullptr);
    EXPECT_EQ(mAssets->FindBank("a.audiobank.json"), nullptr);
}

TEST_F(RegistryHandleSpec, HandleDoesNotResolveInAnotherRegistry)
{
    writeBank("a.audiobank.json");
    const auto handle = mAssets->AcquireBank("a.audiobank.json");

    auto other = skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);
    other->SetResourcesRoot(mRoot);
    ASSERT_TRUE(other->AcquireBank("a.audiobank.json"));
    EXPECT_EQ(other->Resolve(handle), nullptr);
}
