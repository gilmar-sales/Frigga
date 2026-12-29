#include "Editor/Assets/AssetDatabase.hpp"
#include "Editor/Assets/AssetMove.hpp"
#include "Editor/Assets/AssetReferences.hpp"

#include <Frigga/Asset/AssetCooker.hpp>
#include <Frigga/Audio/AudioBankIO.hpp>

#include "TempDir.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

namespace
{
    class AudioAssetSpec: public ::testing::Test
    {
      protected:
        void SetUp() override
        {
            const auto *test = ::testing::UnitTest::GetInstance()->current_test_info();
            mRoot = frigga_test::UniqueTempPath(std::string("frigga-audio-assets-") + test->name());
            std::filesystem::remove_all(mRoot);
            std::filesystem::create_directories(mRoot / "Resources/Audio/Banks");
        }

        void TearDown() override
        {
            std::filesystem::remove_all(mRoot);
        }

        void Write(const std::filesystem::path &relative, std::string_view text = "x")
        {
            std::filesystem::create_directories((mRoot / relative).parent_path());
            std::ofstream(mRoot / relative) << text;
        }

        std::filesystem::path mRoot;
    };
} // namespace

TEST_F(AudioAssetSpec, RenamingAClipUpdatesEveryNodeOfABankEvent)
{
    Write("Resources/Audio/Clips/step.wav");
    Write("Resources/Audio/Banks/sfx.audiobank.json",
          R"({"version":2,"events":[{"path":"event:/Step","root":{"kind":"sequence","children":[)"
          R"({"clip":"Audio/Clips/step.wav"},{"kind":"random","children":[)"
          R"({"clip":"Audio/Clips/step.wav"}]}]}}]})");

    EXPECT_EQ(editorassets::FindReferences(mRoot, "Audio/Clips/step.wav").size(), 1u);
    editorassets::MoveReport report;
    std::string              error;
    ASSERT_TRUE(editorassets::MoveAsset(mRoot, "Audio/Clips/step.wav", "Audio/Clips/stone.wav",
                                        report, error))
        << error;

    fg::AudioBankDefinition bank;
    ASSERT_TRUE(fg::LoadAudioBankFile(mRoot / "Resources/Audio/Banks/sfx.audiobank.json", bank,
                                      &error))
        << error << editorassets::ReadText(mRoot / "Resources/Audio/Banks/sfx.audiobank.json");
    const auto &root = bank.events.at(0).root;
    EXPECT_EQ(root.children.at(0).clip, "Audio/Clips/stone.wav");
    EXPECT_EQ(root.children.at(1).children.at(0).clip, "Audio/Clips/stone.wav");
}

TEST_F(AudioAssetSpec, TheMixerHasItsOwnTypeAndStaysWhereTheEngineLooks)
{
    Write("Resources/Audio/mixer.audiomixer.json", "{}");
    editorassets::AssetDatabase database;
    ASSERT_TRUE(database.Refresh(mRoot / "Resources"));
    EXPECT_EQ(database.Find("Audio/mixer.audiomixer.json")->type, editorassets::AssetType::Mixer);
    EXPECT_FALSE(editorassets::CheckMove(mRoot, "Audio/mixer.audiomixer.json",
                                         "Audio/other.audiomixer.json")
                     .empty());
}

TEST_F(AudioAssetSpec, CookingShipsBanksMixerAndClips)
{
    const char *files[] = {"Audio/Banks/sfx.audiobank.json", "Audio/mixer.audiomixer.json",
                           "Audio/Clips/step.wav"};
    for(const auto *file: files)
    {
        Write(std::filesystem::path("Resources") / file, "{}");
    }
    const auto result = fg::AssetCooker::Cook(mRoot / "Resources", mRoot / "Cooked");
    ASSERT_TRUE(result.ok) << result.error;
    for(const auto *file: files)
    {
        EXPECT_TRUE(std::filesystem::exists(mRoot / "Cooked" / file)) << file;
    }
}
