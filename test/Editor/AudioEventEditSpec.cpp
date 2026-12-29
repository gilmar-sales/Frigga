#include "Editor/Audio/AudioDocument.hpp"

#include <gtest/gtest.h>

using namespace editoraudio;

namespace
{
    using Kind = fg::AudioNodeKind;

    std::vector<std::string> Clips(const fg::AudioNodeDef &root)
    {
        return EventClips(root);
    }

    fg::AudioBankDefinition Bank(std::initializer_list<const char *> paths)
    {
        fg::AudioBankDefinition bank;
        for(const auto *path: paths)
        {
            const std::vector<std::string> clips{"a.wav"};
            bank.events.push_back(MakeEventFromClips(path, clips, Kind::Random));
        }
        return bank;
    }

    fg::AudioMixerDefinition Mixer()
    {
        auto mixer = fg::AudioMixerDefinition{};
        mixer.buses.push_back({.path = "bus:/SFX"});
        mixer.parameters.push_back({.name = "rpm"});
        return mixer;
    }

    bool Mentions(const std::vector<EventWarning> &warnings, std::string_view text)
    {
        return std::ranges::any_of(warnings, [text](const EventWarning &warning) {
            return warning.message.find(text) != std::string::npos;
        });
    }
} // namespace

TEST(AudioEventTreeSpec, AddingToAClipKeepsBothInAContainer)
{
    fg::AudioNodeDef root = ClipNode("a.wav");
    const auto added      = AddChild(root, {}, ClipNode("b.wav"));
    EXPECT_EQ(root.kind, Kind::Random);
    EXPECT_EQ(Clips(root), (std::vector<std::string>{"a.wav", "b.wav"}));
    EXPECT_EQ(added, NodePath{1});
}

TEST(AudioEventTreeSpec, AnEmptyClipIsReplacedByTheFirstOneAdded)
{
    fg::AudioNodeDef root;
    (void)AddChild(root, {}, ClipNode("a.wav"));
    EXPECT_EQ(root.kind, Kind::Clip);
    EXPECT_EQ(root.clip, "a.wav");
}

TEST(AudioEventTreeSpec, MoveReordersSiblingsAndReparents)
{
    fg::AudioNodeDef root;
    root.kind = Kind::Layers;
    (void)AddChild(root, {}, ClipNode("a"));
    (void)AddChild(root, {}, ClipNode("b"));
    fg::AudioNodeDef group;
    group.kind = Kind::Random;
    (void)AddChild(root, {}, group);

    ASSERT_TRUE(MoveNode(root, {0}, {}, 2));
    EXPECT_EQ(Clips(root), (std::vector<std::string>{"b", "a"}));
    // Into the group, which shifts down when its earlier sibling leaves.
    ASSERT_TRUE(MoveNode(root, {0}, {2}, 0));
    ASSERT_EQ(root.children.size(), 2u);
    EXPECT_EQ(Clips(root.children[1]), std::vector<std::string>{"b"});
    // And out again, to the front.
    ASSERT_TRUE(MoveNode(root, {1, 0}, {}, 0));
    EXPECT_EQ(Clips(root), (std::vector<std::string>{"b", "a"}));
}

TEST(AudioEventTreeSpec, MoveRefusesCyclesAndClipParents)
{
    fg::AudioNodeDef root;
    root.kind = Kind::Layers;
    (void)AddChild(root, {}, ClipNode("a"));
    fg::AudioNodeDef group;
    group.kind = Kind::Random;
    (void)AddChild(root, {}, group);
    (void)AddChild(root, {1}, group);

    const auto before = root;
    EXPECT_FALSE(MoveNode(root, {1}, {1, 0}, 0));
    EXPECT_FALSE(MoveNode(root, {1}, {0}, 0));
    EXPECT_FALSE(MoveNode(root, {}, {1}, 0));
    EXPECT_EQ(root, before);
}

TEST(AudioEventTreeSpec, WrapAndUnwrapKeepWhatTheNodeSoundsLike)
{
    fg::AudioNodeDef root;
    root.kind   = Kind::Random;
    auto loud   = ClipNode("a");
    loud.weight = 3.0f;
    (void)AddChild(root, {}, loud);

    WrapNode(root, {0}, Kind::Layers);
    EXPECT_EQ(root.children[0].kind, Kind::Layers);
    EXPECT_EQ(root.children[0].weight, 3.0f);
    root.children[0].volumeDb = {-6.0f, -6.0f};

    ASSERT_TRUE(UnwrapNode(root, {0}));
    EXPECT_EQ(root.children[0].clip, "a");
    EXPECT_EQ(root.children[0].weight, 3.0f);
    EXPECT_EQ(root.children[0].volumeDb.min, -6.0f);
}

TEST(AudioEventTreeSpec, NewSwitchChildrenGetUnusedValuesAndBlendChildrenCoverTheAxis)
{
    fg::AudioNodeDef switchNode;
    switchNode.kind = Kind::Switch;
    (void)AddChild(switchNode, {}, ClipNode("a"));
    (void)AddChild(switchNode, {}, ClipNode("b"));
    EXPECT_NE(switchNode.children[0].switchValue, switchNode.children[1].switchValue);

    fg::AudioNodeDef blend;
    blend.kind = Kind::Blend;
    (void)AddChild(blend, {}, ClipNode("a"));
    (void)AddChild(blend, {}, ClipNode("b"));
    EXPECT_EQ(blend.children.front().blendMin, 0.0f);
    EXPECT_EQ(blend.children.back().blendMax, 1.0f);
    EXPECT_GT(blend.children.front().blendMax, blend.children.back().blendMin);
}

TEST(AudioEventTreeSpec, BlendEdgesAndCurvePointsDoNotCross)
{
    fg::AudioNodeDef node;
    node.blendMin = 0.0f, node.blendFadeIn = 0.2f, node.blendFadeOut = 0.8f, node.blendMax = 1.0f;
    MoveBlendEdge(node, BlendEdge::FadeIn, 0.9f);
    EXPECT_EQ(node.blendFadeIn, 0.8f);
    MoveBlendEdge(node, BlendEdge::Max, 0.0f);
    EXPECT_EQ(node.blendMax, 0.8f);

    std::vector<fg::AudioCurvePoint> curve{
        {0, 0},
        {1, 1}
    };
    const int added = InsertCurvePoint(curve, {0.5f, 0.3f});
    EXPECT_EQ(added, 1);
    MoveCurvePoint(curve, added, {2.0f, 0.4f});
    EXPECT_EQ(curve[1].x, 1.0f);
}

TEST(AudioEventTreeSpec, AttenuationFollowsTheRolloff)
{
    fg::AudioAttenuationDef def;
    def.minDistance = 2.0f;
    def.maxDistance = 10.0f;
    def.rolloff     = fg::AudioRolloff::Linear;
    EXPECT_FLOAT_EQ(AttenuationGain(def, 1.0f), 1.0f);
    EXPECT_FLOAT_EQ(AttenuationGain(def, 6.0f), 0.5f);
    EXPECT_FLOAT_EQ(AttenuationGain(def, 50.0f), 0.0f);
    def.rolloff = fg::AudioRolloff::Inverse;
    EXPECT_FLOAT_EQ(AttenuationGain(def, 4.0f), 0.5f);
    def.rolloff     = fg::AudioRolloff::Custom;
    def.customCurve = {
        {0.0f, 1.0f},
        {1.0f, 0.0f}
    };
    EXPECT_FLOAT_EQ(AttenuationGain(def, 5.0f), 0.5f);
}

TEST(AudioEventWarningSpec, ReportsWhatWouldNotPlayAsAuthored)
{
    auto bank = Bank({"event:/A", "event:/A", "event:/B"});
    auto &odd = bank.events[2];
    odd.bus   = "bus:/Nope";
    odd.modulations.push_back({.parameter = "speed"});
    odd.sends.push_back({.bus = "bus:/Gone"});
    const BankView view{"one", &bank};
    const auto warnings =
        CheckEvents(std::span(&view, 1), Mixer(), [](const std::string &) { return false; });

    EXPECT_TRUE(Mentions(warnings, "same path"));
    EXPECT_TRUE(Mentions(warnings, "Missing clip: a.wav"));
    EXPECT_TRUE(Mentions(warnings, "bus:/Nope"));
    EXPECT_TRUE(Mentions(warnings, "bus:/Gone"));
    EXPECT_TRUE(Mentions(warnings, "speed"));
}

TEST(AudioEventWarningSpec, AGoodEventHasNone)
{
    auto bank = Bank({"event:/A"});
    bank.events[0].modulations.push_back({.parameter = "rpm"});
    const BankView view{"one", &bank};
    EXPECT_TRUE(CheckEvents(std::span(&view, 1), Mixer(), [](const std::string &) {
                    return true;
                }).empty());
}

TEST(AudioEventWarningSpec, FixesDeclareTheRangeInUseAndReplaceTheBus)
{
    auto bank            = Bank({"event:/A"});
    auto &event          = bank.events[0];
    event.root.kind      = Kind::Blend;
    event.root.parameter = "danger";
    (void)AddChild(event.root, {}, ClipNode("a.wav"));
    event.root.children[0].blendMax = 3.0f;
    event.modulations.push_back({
        .parameter = "danger", .curve = {{-1.0f, 0.0f}, {2.0f, 0.0f}}
    });
    event.bus = "bus:/Nope";
    event.sends.push_back({.bus = "bus:/Nope"});
    const BankView view{"one", &bank};

    const auto parameter = SuggestParameter(std::span(&view, 1), "danger");
    EXPECT_EQ(parameter.min, -1.0f);
    EXPECT_EQ(parameter.max, 3.0f);
    EXPECT_EQ(parameter.defaultValue, -1.0f);

    auto mixer = Mixer();
    mixer.parameters.push_back(parameter);
    ReplaceBus(event, "bus:/Nope", "bus:/SFX");
    EXPECT_TRUE(
        CheckEvents(std::span(&view, 1), mixer, [](const std::string &) { return true; }).empty());
}

TEST(AudioDocumentSpec, EverythingChangedSinceTheLastCommitIsOneStep)
{
    AudioDocument document;
    const auto disk = Bank({"event:/A"});
    document.Load("one", disk);
    document.Select("one", 0);
    EXPECT_FALSE(document.Commit());

    // Many writes, as a slider drag makes.
    for(const float volume: {0.8f, 0.6f, 0.4f})
    {
        document.SelectedEvent()->volume = volume;
    }
    EXPECT_TRUE(document.Commit());
    EXPECT_TRUE(document.Dirty("one"));

    ASSERT_TRUE(document.Undo());
    EXPECT_EQ(*document.Working("one"), disk);
    EXPECT_FALSE(document.AnyDirty());
    EXPECT_FALSE(document.Undo());

    ASSERT_TRUE(document.Redo());
    EXPECT_EQ(document.SelectedEvent()->volume, 0.4f);
}

TEST(AudioDocumentSpec, ReparentingKeepsTheNameUnlessItIsTaken)
{
    AudioDocument document;
    document.Load("one", Bank({"event:/SFX/Step", "event:/Music/Step", "event:/Hit"}));

    document.ReparentEvent("event:/Hit", "SFX/Player");
    EXPECT_EQ(document.SelectedEvent()->path, "event:/SFX/Player/Hit");
    document.ReparentEvent("event:/SFX/Player/Hit", "");
    EXPECT_EQ(document.SelectedEvent()->path, "event:/Hit");
    // Onto its own folder nothing changes.
    document.ReparentEvent("event:/SFX/Step", "SFX");
    EXPECT_EQ(document.SelectedEvent()->path, "event:/SFX/Step");

    document.ReparentEvent("event:/SFX/Step", "Music");
    EXPECT_NE(document.SelectedEvent()->path, "event:/Music/Step");
    EXPECT_TRUE(document.SelectedEvent()->path.starts_with("event:/Music/Step"));
}

TEST(AudioDocumentSpec, UndoingAMoveRestoresBothBanksAndTheSelection)
{
    AudioDocument document;
    document.Load("one", Bank({"event:/A"}));
    document.Load("two", Bank({"event:/B"}));
    document.Select("one", 0);
    document.Commit();

    document.MoveEvent("one", 0, "two");
    document.Commit();
    EXPECT_TRUE(document.Working("one")->events.empty());
    EXPECT_EQ(document.SelectedEvent()->path, "event:/A");

    ASSERT_TRUE(document.Undo());
    EXPECT_EQ(document.Working("two")->events.size(), 1u);
    EXPECT_EQ(document.selection.bank, "one");
    EXPECT_EQ(document.SelectedEvent()->path, "event:/A");
}

TEST(AudioDocumentSpec, DuplicateGetsItsOwnPathAndDeleteCanBeUndone)
{
    AudioDocument document;
    document.Load("one", Bank({"event:/A"}));
    document.DuplicateEvent("one", 0);
    document.Commit();
    EXPECT_EQ(document.SelectedEvent()->path, "event:/A 2");

    document.RemoveEvent("one", 1);
    document.Commit();
    EXPECT_EQ(document.SelectedEvent(), nullptr);
    ASSERT_TRUE(document.Undo());
    EXPECT_EQ(document.Working("one")->events.size(), 2u);
}

TEST(AudioDocumentSpec, ReloadKeepsUnsavedChangesAndRevertIsUndoable)
{
    AudioDocument document;
    const auto disk = Bank({"event:/A"});
    document.Load("one", disk);
    document.Select("one", 0);
    document.SelectedEvent()->loop = true;
    document.Commit();

    document.Load("one", disk);
    EXPECT_TRUE(document.SelectedEvent()->loop);
    EXPECT_TRUE(document.CanUndo());

    document.Revert("one");
    EXPECT_FALSE(document.AnyDirty());
    ASSERT_TRUE(document.Undo());
    EXPECT_TRUE(document.AnyDirty());
}

TEST(AudioDocumentSpec, AnExternalChangeToACleanBankReplacesItAndItsHistory)
{
    AudioDocument document;
    document.Load("one", Bank({"event:/A"}));
    document.Select("one", 0);
    document.SelectedEvent()->loop = true;
    document.Commit();
    document.MarkSaved("one", *document.Working("one"));

    document.Load("one", Bank({"event:/Z"}));
    EXPECT_EQ(document.Working("one")->events[0].path, "event:/Z");
    EXPECT_FALSE(document.CanUndo());
}
