#include "Editor/Audio/AudioCodegen.hpp"

#include "Frigga/Audio/AudioBankIO.hpp"

#include "TempDir.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <sstream>

using namespace editoraudio;

namespace
{
    bool Contains(const std::string &text, std::string_view needle)
    {
        return text.find(needle) != std::string::npos;
    }

    std::string Read(const std::filesystem::path &path)
    {
        std::ifstream file(path, std::ios::binary);
        std::ostringstream out;
        out << file.rdbuf();
        return out.str();
    }
} // namespace

TEST(AudioCodegenSpec, IdentifiersAreValidCpp)
{
    EXPECT_EQ(MakeIdentifier("gun shot"), "GunShot");
    EXPECT_EQ(MakeIdentifier("footstep_grass-02"), "FootstepGrass02");
    EXPECT_EQ(MakeIdentifier("Explosão à noite"), "ExplosaoANoite");
    EXPECT_EQ(MakeIdentifier("9mm"), "_9mm");
    EXPECT_EQ(MakeIdentifier("NULL"), "NULL_");
    EXPECT_EQ(MakeIdentifier("__"), "Unnamed");
    EXPECT_EQ(MakeIdentifier("雨"), "U96E8");
}

TEST(AudioCodegenSpec, EventsFollowTheirFoldersAndCollisionsGetSuffixes)
{
    const auto text = GenerateAudioHeader({
        .events     = {"event:/SFX/Gunshot", "event:/SFX/gun shot", "event:/SFX/Gun Shot",
                       "event:/SFX/Door", "event:/SFX/Door/Close", "event:/Bus/Horn"},
        .buses      = {"bus:/SFX", "bus:/SFX/Weapons"},
        .parameters = {"rpm"},
        .snapshots  = {"Paused"}
    });

    EXPECT_TRUE(Contains(text, "namespace SFX"));
    EXPECT_TRUE(Contains(text, "::fg::AudioEventRef Gunshot{\"event:/SFX/Gunshot\"};"));
    EXPECT_TRUE(Contains(text, "::fg::AudioEventRef GunShot{\"event:/SFX/Gun Shot\"};"));
    EXPECT_TRUE(Contains(text, "::fg::AudioEventRef GunShot_2{\"event:/SFX/gun shot\"};"));
    // The folder keeps the plain name, the event next to it gives way.
    EXPECT_TRUE(Contains(text, "::fg::AudioEventRef Door_2{\"event:/SFX/Door\"};"));
    EXPECT_TRUE(Contains(text, "namespace BusEvents"));
    EXPECT_TRUE(Contains(text, "SFX_Weapons{\"bus:/SFX/Weapons\"}"));
    EXPECT_TRUE(Contains(text, "Rpm{\"rpm\"}"));
    EXPECT_TRUE(Contains(text, "Paused{\"Paused\"}"));
}

TEST(AudioCodegenSpec, OrderOfTheInputDoesNotMatter)
{
    const AudioCodeInput one{
        .events = {"event:/b", "event:/a", "event:/a"}
    };
    const AudioCodeInput two{
        .events = {"event:/a", "event:/b"}
    };
    EXPECT_EQ(GenerateAudioHeader(one), GenerateAudioHeader(two));
}

TEST(AudioCodegenSpec, WritesTheProjectHeaderOnlyWhenItChanges)
{
    const auto root = frigga_test::UniqueTempPath("frigga-audio-codegen");
    std::filesystem::remove_all(root);
    const auto resources = root / "Resources";
    fg::AudioBankDefinition bank;
    bank.events.push_back({.path = "event:/SFX/Gunshot"});
    ASSERT_TRUE(fg::SaveAudioBankFile(resources / "Audio/Banks/main.audiobank.json", bank));

    const auto header = root / kAudioHeaderRelativePath;
    EXPECT_EQ(WriteAudioHeader(root, resources), CodegenResult::Written);
    EXPECT_TRUE(Contains(Read(header), "event:/SFX/Gunshot"));
    // Without a mixer file, the default buses.
    EXPECT_TRUE(Contains(Read(header), "bus:/Master"));
    EXPECT_EQ(WriteAudioHeader(root, resources), CodegenResult::Unchanged);

    // A broken bank must not erase the names gameplay code already uses.
    const auto before = Read(header);
    std::ofstream(resources / "Audio/Banks/broken.audiobank.json") << "{";
    EXPECT_EQ(WriteAudioHeader(root, resources), CodegenResult::Failed);
    EXPECT_EQ(Read(header), before);
    std::filesystem::remove_all(root);
}
