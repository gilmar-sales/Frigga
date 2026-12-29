#include <Frigga/Audio/AudioMixerDefinition.hpp>

#include "TempDir.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <set>

namespace
{
    fg::AudioBusDef &Bus(fg::AudioMixerDefinition &mixer, std::string_view path)
    {
        for(auto &bus: mixer.buses)
        {
            if(bus.path == path)
            {
                return bus;
            }
        }
        ADD_FAILURE() << "no bus " << path;
        return mixer.buses.front();
    }

    fg::AudioMixerDefinition FullMixer()
    {
        auto mixer      = fg::DefaultAudioMixer();
        mixer.maxVoices = 32;
        auto &music     = Bus(mixer, "bus:/Music");
        music.parent    = "bus:/SFX";
        music.volumeDb  = -4.5f;
        music.muted     = true;
        for(int i = 0; i <= static_cast<int>(fg::AudioEffectKind::Distortion); ++i)
        {
            const auto kind = static_cast<fg::AudioEffectKind>(i);
            music.effects.push_back({kind,
                                     std::string(fg::ToString(kind)),
                                     true,
                                     0.5f,
                                     {{std::string(fg::AudioEffectParams(kind)[0].key), 0.5f}}});
        }
        music.sends = {
            {"bus:/Reverb", -9.0f}
        };
        music.ducks = {
            {"bus:/Voice", -20.0f, -6.0f, 5.0f, 100.0f},
            {"bus:/UI"}
        };
        mixer.snapshots = {
            {"Paused", 0.1f, {{"bus:/SFX", -80.0f}}, {{"bus:/Music|lowPass|cutoffHz", 400.0f}}},
            {"Empty"}
        };
        mixer.parameters = {
            {"danger", -1.0f, 2.0f, 0.5f, 0.25f},
            {"plain"}
        };
        return mixer;
    }
} // namespace

TEST(AudioMixerDefinitionSpec, EffectParametersAreWellFormed)
{
    for(int i = 0; i <= static_cast<int>(fg::AudioEffectKind::Distortion); ++i)
    {
        const auto kind   = static_cast<fg::AudioEffectKind>(i);
        const auto params = fg::AudioEffectParams(kind);
        EXPECT_FALSE(fg::ToString(kind).empty());
        EXPECT_FALSE(params.empty());
        EXPECT_LE(params.size(), fg::kMaxAudioEffectParams);
        std::set<std::string_view> keys;
        for(const auto &param: params)
        {
            EXPECT_TRUE(keys.insert(param.key).second) << param.key;
            EXPECT_LT(param.min, param.max) << param.key;
            EXPECT_GE(param.defaultValue, param.min) << param.key;
            EXPECT_LE(param.defaultValue, param.max) << param.key;
            EXPECT_TRUE(!param.logarithmic || param.min > 0.0f) << param.key;
        }
    }
}

TEST(AudioMixerDefinitionSpec, DefaultMixerIsValid)
{
    auto mixer = fg::DefaultAudioMixer();

    EXPECT_TRUE(fg::ValidateAudioMixer(mixer).empty());
    for(const char *path: {"bus:/Master", "bus:/SFX", "bus:/Music", "bus:/UI", "bus:/Voice",
                           "bus:/Ambience", "bus:/Reverb"})
    {
        EXPECT_EQ(Bus(mixer, path).path, path);
    }
    ASSERT_EQ(Bus(mixer, "bus:/Reverb").effects.size(), 1u);
    EXPECT_EQ(Bus(mixer, "bus:/Reverb").effects[0].kind, fg::AudioEffectKind::Reverb);
}

TEST(AudioMixerDefinitionSpec, ValidationFindsGraphProblems)
{
    const auto problem = [](auto &&breakIt) {
        auto mixer = fg::DefaultAudioMixer();
        breakIt(mixer);
        return !fg::ValidateAudioMixer(mixer).empty();
    };
    using Mixer = fg::AudioMixerDefinition;

    EXPECT_TRUE(problem([](Mixer &m) { m.buses.erase(m.buses.begin()); }));
    EXPECT_TRUE(problem([](Mixer &m) { m.buses.push_back({.path = "bus:/SFX"}); }));
    EXPECT_TRUE(problem([](Mixer &m) { Bus(m, "bus:/SFX").parent = "bus:/Nope"; }));
    EXPECT_TRUE(problem([](Mixer &m) { Bus(m, "bus:/SFX").parent = ""; }));
    EXPECT_TRUE(problem([](Mixer &m) { Bus(m, "bus:/Master").parent = "bus:/SFX"; }));
    EXPECT_TRUE(problem([](Mixer &m) { Bus(m, "bus:/SFX").parent = "bus:/SFX"; }));
    EXPECT_TRUE(problem([](Mixer &m) { Bus(m, "bus:/SFX").sends = {{"bus:/Nope"}}; }));
    EXPECT_TRUE(problem([](Mixer &m) { Bus(m, "bus:/SFX").sends = {{"bus:/SFX"}}; }));
    EXPECT_TRUE(problem([](Mixer &m) { Bus(m, "bus:/Master").sends = {{"bus:/Reverb"}}; }));
    EXPECT_TRUE(problem([](Mixer &m) {
        Bus(m, "bus:/SFX").sends   = {{"bus:/Music"}};
        Bus(m, "bus:/Music").sends = {{"bus:/SFX"}};
    }));
    EXPECT_TRUE(problem([](Mixer &m) {
        Bus(m, "bus:/SFX").parent  = "bus:/Music";
        Bus(m, "bus:/Music").sends = {{"bus:/SFX"}};
    }));
    EXPECT_TRUE(problem([](Mixer &m) {
        Bus(m, "bus:/SFX").sends.assign(fg::kMaxAudioSends + 1, {"bus:/Reverb"});
    }));
    EXPECT_TRUE(problem([](Mixer &m) { Bus(m, "bus:/SFX").ducks = {{"bus:/SFX"}}; }));
    EXPECT_TRUE(problem([](Mixer &m) { Bus(m, "bus:/SFX").ducks = {{"bus:/Nope"}}; }));
    EXPECT_TRUE(problem([](Mixer &m) { Bus(m, "bus:/SFX").effects = {{.id = "a"}, {.id = "a"}}; }));

    // Ducks only read levels, and a diamond of sends is not a cycle.
    EXPECT_FALSE(problem([](Mixer &m) {
        Bus(m, "bus:/SFX").ducks   = {{"bus:/Music"}};
        Bus(m, "bus:/Music").ducks = {{"bus:/SFX"}};
    }));
    EXPECT_FALSE(problem([](Mixer &m) {
        Bus(m, "bus:/SFX").sends   = {{"bus:/Music"}, {"bus:/Reverb"}};
        Bus(m, "bus:/Music").sends = {{"bus:/Reverb"}};
    }));
}

TEST(AudioMixerDefinitionSpec, RoundTripsEveryField)
{
    const auto mixer = FullMixer();
    const auto text  = fg::SerializeAudioMixer(mixer);

    fg::AudioMixerDefinition parsed;
    std::string error;
    ASSERT_TRUE(fg::ParseAudioMixer(text, parsed, &error)) << error;

    EXPECT_EQ(parsed, mixer) << text;
    EXPECT_EQ(fg::SerializeAudioMixer(parsed), text);
}

TEST(AudioMixerDefinitionSpec, OnlyTheMasterDefaultsToNoParent)
{
    fg::AudioMixerDefinition mixer;
    ASSERT_TRUE(
        fg::ParseAudioMixer(R"({"buses":[{"path":"bus:/Master"},{"path":"bus:/SFX"}]})", mixer));

    EXPECT_TRUE(fg::ValidateAudioMixer(mixer).empty());
    EXPECT_EQ(mixer.buses[1].parent, "bus:/Master");
}

TEST(AudioMixerDefinitionSpec, RejectsNewerFilesAndUnknownEffects)
{
    fg::AudioMixerDefinition mixer;
    std::string error;
    EXPECT_FALSE(fg::ParseAudioMixer("nope", mixer, &error));
    EXPECT_FALSE(fg::ParseAudioMixer(R"({"version":2})", mixer, &error));
    EXPECT_NE(error.find("newer"), std::string::npos) << error;
    EXPECT_FALSE(fg::ParseAudioMixer(
        R"({"buses":[{"path":"bus:/SFX","effects":[{"id":"x","kind":"chorus"}]}]})", mixer,
        &error));
    EXPECT_NE(error.find("bus:/SFX"), std::string::npos) << error;
    EXPECT_TRUE(mixer.buses.empty());
}

TEST(AudioMixerDefinitionSpec, SavesAndLoads)
{
    const auto root = frigga_test::UniqueTempPath("frigga-audio-mixer-io");
    std::filesystem::remove_all(root);
    const auto path = root / fg::kAudioMixerRelativePath;

    std::string error;
    ASSERT_TRUE(fg::SaveAudioMixerFile(path, fg::DefaultAudioMixer(), &error)) << error;
    ASSERT_TRUE(fg::SaveAudioMixerFile(path, FullMixer(), &error)) << error;
    fg::AudioMixerDefinition loaded;
    ASSERT_TRUE(fg::LoadAudioMixerFile(path, loaded, &error)) << error;

    EXPECT_EQ(loaded, FullMixer());
    EXPECT_FALSE(std::filesystem::exists(path.string() + ".tmp"));
    EXPECT_FALSE(fg::LoadAudioMixerFile(root / "missing.json", loaded, &error));
    std::filesystem::remove_all(root);
}
