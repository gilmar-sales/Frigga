#include "Editor/Assets/AudioMixerEdit.hpp"

#include "Frigga/Audio/AudioMath.hpp"

#include <gtest/gtest.h>

using namespace editorassets;

namespace
{
    /// Master > SFX > Weapons, Music ducked by SFX and sending to Reverb.
    fg::AudioMixerDefinition makeMixer()
    {
        fg::AudioMixerDefinition mixer;
        mixer.buses = {
            {.path = "bus:/Master", .parent = ""},
            {.path = "bus:/Weapons", .parent = "bus:/SFX"},
            {.path = "bus:/SFX"},
            {.path  = "bus:/Music",
             .sends = {{.bus = "bus:/Reverb", .gainDb = -6.0f}},
             .ducks = {{.trigger = "bus:/SFX"}}},
            {.path = "bus:/Reverb"},
        };
        mixer.buses[2].effects = {{.kind = fg::AudioEffectKind::LowPass, .id = "lp"}};
        mixer.snapshots        = {{.name         = "Paused",
                                   .busVolumeDb  = {{"bus:/SFX", -20.0f}},
                                   .effectParams = {{"bus:/SFX|lp|cutoffHz", 500.0f}}}};
        return mixer;
    }

    std::vector<std::string> stripNames(const fg::AudioMixerDefinition &mixer)
    {
        std::vector<std::string> names;
        for(const auto &strip: MixerStripOrder(mixer))
        {
            names.push_back(mixer.buses[strip.bus].path + ":" + std::to_string(strip.depth));
        }
        return names;
    }
} // namespace

TEST(AudioMixerEdit, StripsFollowTheHierarchyWithoutTheMaster)
{
    EXPECT_EQ(stripNames(makeMixer()),
              (std::vector<std::string> {"bus:/SFX:1", "bus:/Weapons:2", "bus:/Music:1",
                                         "bus:/Reverb:1"}));
}

TEST(AudioMixerEdit, RenameFollowsEveryReferenceInTheMixer)
{
    auto mixer = makeMixer();
    ASSERT_TRUE(RenameBus(mixer, mixer.buses[2].path, "bus:/Effects"));

    EXPECT_TRUE(fg::ValidateAudioMixer(mixer).empty());
    EXPECT_EQ(FindBus(mixer, "bus:/Weapons")->parent, "bus:/Effects");
    EXPECT_EQ(FindBus(mixer, "bus:/Music")->ducks[0].trigger, "bus:/Effects");
    EXPECT_EQ(mixer.snapshots[0].busVolumeDb.at("bus:/Effects"), -20.0f);
    EXPECT_EQ(mixer.snapshots[0].effectParams.at("bus:/Effects|lp|cutoffHz"), 500.0f);
    EXPECT_EQ(mixer.snapshots[0].busVolumeDb.size(), 1u);
}

TEST(AudioMixerEdit, RenameRefusesTheMasterAndTakenOrMalformedNames)
{
    auto mixer        = makeMixer();
    const auto before = mixer;
    EXPECT_FALSE(RenameBus(mixer, "bus:/Master", "bus:/Main"));
    EXPECT_FALSE(RenameBus(mixer, "bus:/SFX", "bus:/Music"));
    EXPECT_FALSE(RenameBus(mixer, "bus:/SFX", "bus:/"));
    EXPECT_FALSE(RenameBus(mixer, "bus:/SFX", "Effects"));
    EXPECT_FALSE(RenameBus(mixer, "bus:/SFX", "bus:/a|b"));
    EXPECT_EQ(mixer, before);
}

TEST(AudioMixerEdit, DeletingABusReparentsItsChildrenAndDropsReferences)
{
    auto mixer         = makeMixer();
    const auto changes = DescribeBusDeletion(mixer, "bus:/SFX");
    EXPECT_EQ(changes.size(), 3u); // Child moves, duck goes, snapshot loses values.

    ASSERT_TRUE(DeleteBus(mixer, "bus:/SFX"));
    EXPECT_TRUE(fg::ValidateAudioMixer(mixer).empty());
    EXPECT_EQ(FindBus(mixer, "bus:/Weapons")->parent, "bus:/Master");
    EXPECT_TRUE(FindBus(mixer, "bus:/Music")->ducks.empty());
    EXPECT_TRUE(mixer.snapshots[0].busVolumeDb.empty());
    EXPECT_TRUE(mixer.snapshots[0].effectParams.empty());
    EXPECT_FALSE(DeleteBus(mixer, "bus:/Master"));
}

TEST(AudioMixerEdit, RoutingThatWouldCloseACycleIsRefused)
{
    const auto mixer = makeMixer();
    EXPECT_FALSE(CanRouteBus(mixer, "bus:/SFX", "bus:/SFX"));
    EXPECT_FALSE(CanRouteBus(mixer, "bus:/SFX", "bus:/Weapons")); // Own child.
    EXPECT_FALSE(CanRouteBus(mixer, "bus:/Reverb", "bus:/Music")); // Music sends to Reverb.
    EXPECT_TRUE(CanRouteBus(mixer, "bus:/Weapons", "bus:/Reverb"));
}

TEST(AudioMixerEdit, EffectsGetFreeIdsReorderAndLeaveSnapshotsClean)
{
    auto mixer       = makeMixer();
    auto &sfx        = *FindBus(mixer, "bus:/SFX");
    const auto first = AddEffect(sfx, fg::AudioEffectKind::Delay);
    const auto next  = AddEffect(sfx, fg::AudioEffectKind::Delay);
    EXPECT_NE(first, next);

    ASSERT_TRUE(MoveEffect(sfx, 2, 0));
    EXPECT_EQ(sfx.effects[0].id, next);
    EXPECT_EQ(sfx.effects[1].id, "lp");
    ASSERT_TRUE(MoveEffect(sfx, 0, 2));
    EXPECT_EQ(sfx.effects[2].id, next);
    EXPECT_FALSE(MoveEffect(sfx, 0, 3));

    ASSERT_TRUE(RemoveEffect(mixer, "bus:/SFX", "lp"));
    EXPECT_TRUE(mixer.snapshots[0].effectParams.empty());
    EXPECT_FALSE(RemoveEffect(mixer, "bus:/SFX", "lp"));
}

TEST(AudioMixerEdit, BankEventsUsingABusAreFoundThroughOutputAndSends)
{
    fg::AudioBankDefinition bank;
    bank.events = {{.path = "event:/A", .bus = "bus:/SFX"},
                   {.path = "event:/B", .bus = "bus:/UI", .sends = {{.bus = "bus:/SFX"}}},
                   {.path = "event:/C", .bus = "bus:/UI"}};
    EXPECT_EQ(EventsUsingBus(bank, "bus:/SFX"),
              (std::vector<std::string> {"event:/A", "event:/B"}));
}

TEST(AudioMixerEdit, ANewSnapshotHoldsTheCurrentState)
{
    auto mixer       = makeMixer();
    const auto index = CreateSnapshot(mixer);
    const auto &made = mixer.snapshots[index];
    EXPECT_EQ(made.busVolumeDb.size(), mixer.buses.size());
    EXPECT_EQ(made.effectParams.at("bus:/SFX|lp|cutoffHz"), 5000.0f);
    EXPECT_EQ(made.effectParams.at("bus:/SFX|lp|wet"), 1.0f);
    EXPECT_NE(mixer.snapshots[CreateSnapshot(mixer)].name, made.name);
}

TEST(AudioMixerEdit, CaptureMovesChangesIntoTheSnapshotAndRestoresTheDesk)
{
    const auto saved                          = makeMixer();
    auto mixer                                = saved;
    FindBus(mixer, "bus:/Music")->volumeDb    = -12.0f;
    FindBus(mixer, "bus:/SFX")->effects[0].wet = 0.5f;

    EXPECT_EQ(CaptureSnapshotChanges(mixer, saved, 0), 2u);
    EXPECT_EQ(mixer.buses, saved.buses);
    EXPECT_EQ(mixer.snapshots[0].busVolumeDb.at("bus:/Music"), -12.0f);
    EXPECT_EQ(mixer.snapshots[0].effectParams.at("bus:/SFX|lp|wet"), 0.5f);
    EXPECT_EQ(mixer.snapshots[0].busVolumeDb.at("bus:/SFX"), -20.0f); // Kept.
}

TEST(AudioMixerEdit, FaderChangesAreLiveAndTopologyChangesAreNot)
{
    const auto before = makeMixer();
    auto after        = before;
    FindBus(after, "bus:/SFX")->volumeDb                      = -3.0f;
    FindBus(after, "bus:/SFX")->effects[0].params["cutoffHz"] = 900.0f;
    FindBus(after, "bus:/Music")->muted                       = true;

    std::vector<MixerLiveChange> changes;
    ASSERT_TRUE(DiffLiveChanges(before, after, changes));
    ASSERT_EQ(changes.size(), 3u);
    EXPECT_EQ(changes[1].param, "cutoffHz");
    EXPECT_EQ(changes[1].value, 900.0f);

    AddBus(after, "bus:/SFX");
    EXPECT_FALSE(DiffLiveChanges(before, after, changes));
}

TEST(AudioMixerEdit, HistoryStepsOncePerCommit)
{
    auto mixer = makeMixer();
    AudioMixerHistory history;
    history.Reset(mixer);
    EXPECT_FALSE(history.Commit(mixer));

    // A drag: many values, one commit.
    for(float db = -1.0f; db >= -6.0f; db -= 1.0f)
    {
        FindBus(mixer, "bus:/SFX")->volumeDb = db;
    }
    EXPECT_TRUE(history.Commit(mixer));

    ASSERT_TRUE(history.Undo(mixer));
    EXPECT_EQ(mixer, makeMixer());
    EXPECT_FALSE(history.Undo(mixer));
    ASSERT_TRUE(history.Redo(mixer));
    EXPECT_EQ(FindBus(mixer, "bus:/SFX")->volumeDb, -6.0f);

    // A new edit drops the redo stack.
    ASSERT_TRUE(history.Undo(mixer));
    mixer.maxVoices = 8;
    history.Commit(mixer);
    EXPECT_FALSE(history.CanRedo());
}

TEST(AudioMixerEdit, FaderScaleKeepsUnityAndRoundTrips)
{
    EXPECT_EQ(FaderPosition(fg::kSilenceDb), 0.0f);
    EXPECT_EQ(FaderPosition(kFaderMaxDb), 1.0f);
    EXPECT_GT(FaderPosition(0.0f), 0.7f);
    for(const float db: {-60.0f, -30.0f, -6.0f, 0.0f, 6.0f})
    {
        EXPECT_NEAR(FaderDb(FaderPosition(db)), db, 0.01f);
    }
}

TEST(AudioMixerEdit, MeterHoldsThePeakThenFallsAndLatchesClipping)
{
    MeterHold hold;
    hold.Update(1.2f, 0.016f);
    const float peak = hold.holdDb;
    hold.Update(0.1f, 1.0f);
    EXPECT_EQ(hold.holdDb, peak);
    hold.Update(0.1f, 1.0f);
    EXPECT_LT(hold.holdDb, peak);
    EXPECT_TRUE(hold.clipped);
}

TEST(AudioMixerEdit, FilterResponseMatchesTheFilters)
{
    const std::vector<float> frequencies {100.0f, 1000.0f, 10000.0f};
    const std::vector<fg::AudioEffectDef> lowPass {
        {.kind = fg::AudioEffectKind::LowPass, .id = "lp", .params = {{"cutoffHz", 1000.0f}}},
        {.kind = fg::AudioEffectKind::Reverb, .id = "ignored"}};

    const auto response = FilterResponseDb(lowPass, frequencies);
    EXPECT_NEAR(response[0], 0.0f, 0.5f);
    EXPECT_NEAR(response[1], -3.0f, 0.5f); // Butterworth Q at the cutoff.
    EXPECT_LT(response[2], -30.0f);

    const auto flat = FilterResponseDb({}, frequencies);
    EXPECT_NEAR(flat[2], 0.0f, 0.01f);
}

TEST(AudioMixerEdit, VoicesFilterAndSort)
{
    std::vector<fg::AudioVoiceInfo> voices {
        {.instance = 1, .eventPath = "event:/Music", .gain = 0.5f},
        {.instance = 2, .eventPath = "event:/Shot", .gain = 0.9f, .isVirtual = true},
    };
    EXPECT_TRUE(VoiceMatches(voices[1], "virtual"));
    EXPECT_TRUE(VoiceMatches(voices[1], "SHOT"));
    EXPECT_FALSE(VoiceMatches(voices[0], "shot"));

    SortVoices(voices, VoiceColumn::Gain, false);
    EXPECT_EQ(voices[0].instance, 2u);
    SortVoices(voices, VoiceColumn::Event, true);
    EXPECT_EQ(voices[0].instance, 1u);
}
