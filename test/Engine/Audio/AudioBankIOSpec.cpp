#include <Frigga/Audio/AudioBankIO.hpp>

#include "TempDir.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>

namespace
{
    fg::AudioBankDefinition FullBank()
    {
        fg::AudioNodeDef clip;
        clip.name           = "loud \"one\"\n\x01";
        clip.clip           = "Audio/Clips/a.wav";
        clip.startSec       = 0.1f;
        clip.endSec         = 1.5f;
        clip.volumeDb       = {-3.0f, 1.0f / 3.0f};
        clip.pitchSemitones = {-2.0f, 2.0f};
        clip.delaySec       = {0.0f, 0.25f};
        clip.weight         = 0.0f;
        clip.blendMin       = -1.0f;
        clip.blendFadeIn    = 0.5f;
        clip.blendFadeOut   = 2.0f;
        clip.blendMax       = 3.0f;
        clip.switchValue    = -4;

        fg::AudioBankEventDef event;
        event.path             = "event:/SFX/Everything";
        event.volume           = 0.7f;
        event.pitch            = 1.25f;
        event.loop             = true;
        event.stream           = true;
        event.bus              = "bus:/Music";
        event.root.kind        = fg::AudioNodeKind::Random;
        event.root.avoidRepeat = 3;
        event.root.parameter   = "surface";
        for(const auto kind:
            {fg::AudioNodeKind::Clip, fg::AudioNodeKind::Shuffle, fg::AudioNodeKind::Sequence,
             fg::AudioNodeKind::Layers, fg::AudioNodeKind::Blend, fg::AudioNodeKind::Switch})
        {
            auto child = clip;
            child.kind = kind;
            event.root.children.push_back(child);
        }
        event.root.children[1].children.push_back(clip);
        event.fadeInSec  = 0.5f;
        event.fadeOutSec = 0.0f;
        event.sends      = {
            {"bus:/Reverb", -6.0f},
            {"bus:/UI",     0.0f }
        };
        for(const auto target: {fg::AudioModTarget::VolumeDb, fg::AudioModTarget::PitchSemitones,
                                fg::AudioModTarget::LowPassHz, fg::AudioModTarget::HighPassHz,
                                fg::AudioModTarget::SendDb})
        {
            event.modulations.push_back({
                "rpm", target, {{0.0f, -12.0f}, {1.0f, 0.0f}}
            });
        }
        event.attenuation = {
            .overrideSource   = true,
            .rolloff          = fg::AudioRolloff::Custom,
            .minDistance      = 2.0f,
            .maxDistance      = 80.0f,
            .rolloffFactor    = 2.0f,
            .dopplerFactor    = 0.0f,
            .airAbsorption    = 0.5f,
            .occlusion        = 0.75f,
            .coneInnerDegrees = 60.0f,
            .coneOuterDegrees = 120.0f,
            .coneOuterGain    = 0.2f,
            .customCurve      = {{0.0f, 1.0f}, {1.0f, 0.0f}}
        };
        event.concurrency = {4, fg::AudioStealRule::StopFarthest, 0.05f, 90};
        event.retrigger   = {
            fg::AudioRetriggerMode::Offset, {0.5f, 2.0f},
             3, 5.0f
        };
        event.bpm         = 128.0f;
        event.beatsPerBar = 3;

        fg::AudioBankEventDef plain;
        plain.path = "event:/SFX/Plain";
        return {
            {event, plain}
        };
    }

    fg::AudioBankDefinition Parse(std::string_view json)
    {
        fg::AudioBankDefinition bank;
        std::string error;
        EXPECT_TRUE(fg::ParseAudioBankDefinition(json, bank, &error)) << error;
        return bank;
    }

    std::string NestedEvent(int levels)
    {
        std::string node = R"({"clip":"a.wav"})";
        for(int i = 1; i < levels; ++i)
        {
            node = R"({"kind":"layers","children":[)" + node + "]}";
        }
        return R"({"version":2,"events":[{"path":"event:/Deep","root":)" + node + "}]}";
    }
} // namespace

TEST(AudioBankIOSpec, RoundTripsEveryField)
{
    const auto bank = FullBank();
    const auto text = fg::SerializeAudioBankDefinition(bank);

    const auto parsed = Parse(text);

    EXPECT_EQ(parsed, bank) << text;
    EXPECT_EQ(fg::SerializeAudioBankDefinition(parsed), text);
}

TEST(AudioBankIOSpec, OmitsDefaults)
{
    fg::AudioBankEventDef event;
    event.path      = "event:/SFX/Plain";
    event.root.clip = "a.wav";

    const auto text = fg::SerializeAudioBankDefinition({{event}});

    EXPECT_EQ(text, "{\n"
                    "  \"version\": 2,\n"
                    "  \"events\": [\n"
                    "    {\n"
                    "      \"path\": \"event:/SFX/Plain\",\n"
                    "      \"root\": {\n"
                    "        \"clip\": \"a.wav\"\n"
                    "      }\n"
                    "    }\n"
                    "  ]\n"
                    "}\n");
}

TEST(AudioBankIOSpec, ReadsVersionOneClipAsTheRoot)
{
    const auto bank = Parse(R"({"events":[{"path":"event:/A","clip":"a.wav","volume":0.5,
        "pitch":2,"loop":true,"bus":"bus:/UI"}]})");

    ASSERT_EQ(bank.events.size(), 1u);
    const auto &event = bank.events[0];
    EXPECT_EQ(event.root.kind, fg::AudioNodeKind::Clip);
    EXPECT_EQ(event.root.clip, "a.wav");
    EXPECT_FLOAT_EQ(event.volume, 0.5f);
    EXPECT_FLOAT_EQ(event.pitch, 2.0f);
    EXPECT_TRUE(event.loop);
    EXPECT_EQ(event.bus, "bus:/UI");
}

TEST(AudioBankIOSpec, StaysAsLenientAsVersionOne)
{
    EXPECT_TRUE(Parse("{}").events.empty());
    const auto bank = Parse(R"({"events":[1,{"clip":"a.wav","volume":"loud"},{"path":"x"},
        {"path":"x"}]})");

    ASSERT_EQ(bank.events.size(), 3u);
    EXPECT_FLOAT_EQ(bank.events[0].volume, 1.0f);
}

TEST(AudioBankIOSpec, RejectsBrokenAndNewerFiles)
{
    for(const char *json: {"{", "[]", R"({"events":{}})", R"({"version":3,"events":[]})"})
    {
        fg::AudioBankDefinition bank{{fg::AudioBankEventDef{}}};
        std::string error;
        EXPECT_FALSE(fg::ParseAudioBankDefinition(json, bank, &error)) << json;
        EXPECT_FALSE(error.empty()) << json;
        EXPECT_TRUE(bank.events.empty()) << json;
    }
    std::string error;
    fg::AudioBankDefinition bank;
    EXPECT_FALSE(fg::ParseAudioBankDefinition(R"({"version":3})", bank, &error));
    EXPECT_NE(error.find("newer"), std::string::npos) << error;
}

TEST(AudioBankIOSpec, UnknownEnumNamesTheEvent)
{
    for(const char *body: {R"("root":{"kind":"Random"})", R"("root":{"children":[{"kind":7}]})",
                           R"("modulations":[{"target":"x"}])", R"("attenuation":{"rolloff":"x"})",
                           R"("concurrency":{"rule":"x"})", R"("retrigger":{"mode":"x"})"})
    {
        const auto json =
            std::format(R"({{"version":2,"events":[{{{},"path":"event:/Bad"}}]}})", body);
        fg::AudioBankDefinition bank;
        std::string error;
        EXPECT_FALSE(fg::ParseAudioBankDefinition(json, bank, &error)) << body;
        EXPECT_NE(error.find("event:/Bad"), std::string::npos) << error;
    }
}

TEST(AudioBankIOSpec, LimitsTreeDepth)
{
    fg::AudioBankDefinition bank;
    std::string error;
    EXPECT_TRUE(fg::ParseAudioBankDefinition(NestedEvent(16), bank, &error)) << error;
    EXPECT_FALSE(fg::ParseAudioBankDefinition(NestedEvent(17), bank, &error));
    EXPECT_NE(error.find("event:/Deep"), std::string::npos) << error;
}

TEST(AudioBankIOSpec, SavesOverAnExistingFileWithoutLeftovers)
{
    const auto root = frigga_test::UniqueTempPath("frigga-audio-bank-io");
    std::filesystem::remove_all(root);
    const auto path = root / "Audio/Banks/a.audiobank.json";

    std::string error;
    ASSERT_TRUE(fg::SaveAudioBankFile(path, {}, &error)) << error;
    ASSERT_TRUE(fg::SaveAudioBankFile(path, FullBank(), &error)) << error;
    fg::AudioBankDefinition loaded;
    ASSERT_TRUE(fg::LoadAudioBankFile(path, loaded, &error)) << error;

    EXPECT_EQ(loaded, FullBank());
    EXPECT_EQ(std::distance(std::filesystem::directory_iterator(path.parent_path()),
                            std::filesystem::directory_iterator{}),
              1);
    std::filesystem::remove_all(root);
}

TEST(AudioBankIOSpec, ProjectTemplateBankIsCanonical)
{
    const auto path = std::filesystem::path(FRIGGA_SOURCE_ROOT) /
                      "src/Editor/Resources/ProjectTemplate/Audio/Banks/example.audiobank.json";
    std::ifstream file(path, std::ios::binary);
    std::ostringstream text;
    text << file.rdbuf();

    const auto bank = Parse(text.str());

    ASSERT_EQ(bank.events.size(), 1u);
    EXPECT_EQ(bank.events[0].root.clip, "Audio/Clips/example.wav");
    EXPECT_EQ(fg::SerializeAudioBankDefinition(bank), text.str());
}
