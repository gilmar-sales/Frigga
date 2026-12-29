#include "EmptyApp.hpp"

#include <Editor/History/AnimatorCommand.hpp>
#include <Editor/History/AnimatorTracker.hpp>
#include <Editor/History/CommandHistory.hpp>

#include <Frigga/ECS/Components/AnimatorComponent.hpp>
#include <Frigga/ECS/Components/NameComponent.hpp>

#include <Freyr/Freyr.hpp>
#include <gtest/gtest.h>

#include <string>
#include <vector>

class AnimatorHistorySpec: public ::testing::Test
{
  protected:
    void SetUp() override
    {
        mApp = skr::ApplicationBuilder()
                   .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                       freyr.WithComponent<fg::NameComponent>()
                           .WithComponent<fg::AnimatorComponent>();
                   })
                   .Build<EmptyApp>();
        mRegistry = mApp->GetRootServiceProvider()->GetService<fr::Registry>();
        mHistory  = skr::MakeArc<CommandHistory>();
    }

    void TearDown() override
    {
        mHistory.reset();
        mRegistry.reset();
        mApp.reset();
    }

    fr::Entity Spawn(fg::AnimatorComponent animator)
    {
        const auto entity =
            mRegistry->CreateEntity(fg::NameComponent {.name = "Fox"}, std::move(animator));
        mRegistry->ExecuteTasks();
        return entity;
    }

    std::unique_ptr<AnimatorCommand> Track(fr::Entity entity, bool playing = false,
                                           bool interacting = false)
    {
        const std::vector<fr::EntityHandle> selection {mRegistry->HandleOf(entity)};
        return mTracker.Update(mRegistry, mHistory->Remap(), selection, mHistory->Revision(),
                               playing, interacting);
    }

    /// Records the settled edit, then runs one more update as the editor does, which rebuilds
    /// the baseline for the new revision.
    void Commit(fr::Entity entity)
    {
        auto command = Track(entity);
        ASSERT_NE(command.get(), nullptr);
        mHistory->Push(std::move(command));
        ASSERT_EQ(Track(entity), nullptr);
    }

    fg::AnimatorComponent Read(fr::Entity entity)
    {
        fg::AnimatorComponent copy {};
        mRegistry->TryGetComponents<fg::AnimatorComponent>(
            entity, [&](fg::AnimatorComponent &animator) { copy = animator; });
        return copy;
    }

    template <typename Fn> void Edit(fr::Entity entity, Fn &&edit)
    {
        mRegistry->TryGetComponents<fg::AnimatorComponent>(
            entity, [&](fg::AnimatorComponent &animator) { edit(animator); });
    }

    skr::Arc<EmptyApp> mApp;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<CommandHistory> mHistory;
    AnimatorTracker mTracker;
};

TEST_F(AnimatorHistorySpec, OneInteraction_IsOneEntry_UndoAndRedoRestoreIt)
{
    const auto fox = Spawn({.clipName = "Idle"});
    ASSERT_EQ(Track(fox), nullptr);

    Edit(fox, [](auto &a) { a.speed = 1.5f; });
    EXPECT_EQ(Track(fox, false, true), nullptr);
    Edit(fox, [](auto &a) {
        a.speed    = 2.0f;
        a.clipName = "Run";
    });
    Commit(fox);

    ASSERT_TRUE(mHistory->Undo());
    EXPECT_EQ(Read(fox).speed, 1.0f);
    EXPECT_EQ(Read(fox).clipName, "Idle");
    EXPECT_EQ(Track(fox), nullptr) << "undo must not record itself";

    ASSERT_TRUE(mHistory->Redo());
    EXPECT_EQ(Read(fox).speed, 2.0f);
    EXPECT_EQ(Read(fox).clipName, "Run");
}

TEST_F(AnimatorHistorySpec, PlaybackAndRuntimeFields_AreNotRecorded)
{
    const auto fox = Spawn({.clipName = "Idle"});
    ASSERT_EQ(Track(fox), nullptr);

    Edit(fox, [](auto &a) {
        a.timeSec      = 0.7f;
        a.playing      = false;
        a.boneCount    = 24;
        a.lodTier      = 2;
        a.clipTimePrev = 0.6f;
        a.gpuSkinned   = true;
    });
    EXPECT_EQ(Track(fox), nullptr);
}

TEST_F(AnimatorHistorySpec, Undo_KeepsPlaybackOfTheLiveComponent)
{
    const auto fox = Spawn({});
    ASSERT_EQ(Track(fox), nullptr);
    Edit(fox, [](auto &a) { a.loop = false; });
    Commit(fox);

    Edit(fox, [](auto &a) {
        a.timeSec = 0.4f;
        a.playing = false;
    });
    ASSERT_TRUE(mHistory->Undo());
    EXPECT_TRUE(Read(fox).loop);
    EXPECT_EQ(Read(fox).timeSec, 0.4f);
    EXPECT_FALSE(Read(fox).playing);
}

TEST_F(AnimatorHistorySpec, ClipName_IsIgnoredWhileTheGraphDrivesIt)
{
    const auto fox = Spawn({.clipName = "Idle", .useAnimGraph = true});
    ASSERT_EQ(Track(fox), nullptr);

    Edit(fox, [](auto &a) { a.clipName = "StateName"; });
    EXPECT_EQ(Track(fox), nullptr);

    Edit(fox, [](auto &a) { a.speed = 3.0f; });
    Commit(fox);
    Edit(fox, [](auto &a) { a.clipName = "Another"; });
    ASSERT_TRUE(mHistory->Undo());
    EXPECT_EQ(Read(fox).clipName, "Another");
}

TEST_F(AnimatorHistorySpec, TurningTheGraphOff_UndoesBackToTheGraph)
{
    const auto fox = Spawn({.clipName = "Walk", .useAnimGraph = true});
    ASSERT_EQ(Track(fox), nullptr);
    Edit(fox, [](auto &a) {
        a.useAnimGraph = false;
        a.clipName     = "Run";
    });
    Commit(fox);

    ASSERT_TRUE(mHistory->Undo());
    EXPECT_TRUE(Read(fox).useAnimGraph);
    ASSERT_TRUE(mHistory->Redo());
    EXPECT_FALSE(Read(fox).useAnimGraph);
    EXPECT_EQ(Read(fox).clipName, "Run");
}

TEST_F(AnimatorHistorySpec, GraphEdits_AreRecorded)
{
    const auto fox = Spawn({});
    ASSERT_EQ(Track(fox), nullptr);

    Edit(fox, [](auto &a) {
        a.animGraph.entry = "Idle";
        a.animGraph.states.push_back({.name = "Idle", .editorX = 10.0f});
    });
    Commit(fox);
    Edit(fox, [](auto &a) { a.animGraph.states.front().editorX = 40.0f; });
    Commit(fox);

    ASSERT_TRUE(mHistory->Undo());
    EXPECT_EQ(Read(fox).animGraph.states.front().editorX, 10.0f);
    ASSERT_TRUE(mHistory->Undo());
    EXPECT_TRUE(Read(fox).animGraph.states.empty());
}

TEST_F(AnimatorHistorySpec, AddingAndRemovingTheComponent_CanBeUndone)
{
    const auto fox = mRegistry->CreateEntity(fg::NameComponent {.name = "Fox"});
    mRegistry->ExecuteTasks();
    ASSERT_EQ(Track(fox), nullptr);

    mRegistry->AddComponents(fox, fg::AnimatorComponent {.modelSource = "Models/Fox.glb"});
    mRegistry->ExecuteTasks();
    Commit(fox);

    ASSERT_TRUE(mHistory->Undo());
    EXPECT_FALSE(mRegistry->HasComponent<fg::AnimatorComponent>(fox));
    ASSERT_TRUE(mHistory->Redo());
    EXPECT_EQ(Read(fox).modelSource, "Models/Fox.glb");

    ASSERT_EQ(Track(fox), nullptr);
    mRegistry->RemoveComponent<fg::AnimatorComponent>(fox);
    mRegistry->ExecuteTasks();
    Commit(fox);
    ASSERT_TRUE(mHistory->Undo());
    EXPECT_EQ(Read(fox).modelSource, "Models/Fox.glb");
}

TEST_F(AnimatorHistorySpec, NothingIsRecordedWhilePlaying)
{
    const auto fox = Spawn({});
    ASSERT_EQ(Track(fox), nullptr);
    Edit(fox, [](auto &a) { a.speed = 4.0f; });
    EXPECT_EQ(Track(fox, true), nullptr);
    EXPECT_EQ(Track(fox), nullptr) << "the baseline is rebuilt after Play";
}

TEST_F(AnimatorHistorySpec, ARevisionChange_RebuildsTheBaseline)
{
    const auto fox = Spawn({});
    ASSERT_EQ(Track(fox), nullptr);
    Edit(fox, [](auto &a) { a.speed = 4.0f; });
    mHistory->Clear();
    EXPECT_EQ(Track(fox), nullptr);
}

TEST_F(AnimatorHistorySpec, Undo_FailsWhenTheComponentIsGone)
{
    const auto fox = Spawn({});
    ASSERT_EQ(Track(fox), nullptr);
    Edit(fox, [](auto &a) { a.speed = 2.0f; });
    Commit(fox);

    mRegistry->RemoveComponent<fg::AnimatorComponent>(fox);
    mRegistry->ExecuteTasks();
    EXPECT_FALSE(mHistory->Undo());
}

TEST_F(AnimatorHistorySpec, ClipEvents_UndoAndRedoWriteBothSides)
{
    ClipEventsCommand::Events written;
    const ClipEventsCommand::Events before {{.name = "Step", .timeSec = 0.1f}};
    const ClipEventsCommand::Events after {{.name = "Step", .timeSec = 0.2f}};
    const auto writer = [&](const ClipEventsCommand::Events &events) {
        written = events;
        return true;
    };

    EXPECT_EQ(ClipEventsCommand::Make(writer, before, before), nullptr);
    mHistory->Push(ClipEventsCommand::Make(writer, before, after));

    ASSERT_TRUE(mHistory->Undo());
    EXPECT_TRUE(ClipEventsCommand::Same(written, before));
    ASSERT_TRUE(mHistory->Redo());
    EXPECT_TRUE(ClipEventsCommand::Same(written, after));
}
