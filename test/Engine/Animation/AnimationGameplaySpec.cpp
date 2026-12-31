#include <Frigga/Animation/AnimationController.hpp>
#include <Frigga/Animation/AnimationEvents.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>

#include "EmptyApp.hpp"

#include <Freyr/Freyr.hpp>
#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>

// The example of docs/gameplay/animation-gameplay.md; keep the two in step.
class PlayerCombatSystem: public fr::System
{
  public:
    PlayerCombatSystem(const skr::Arc<fr::Registry> &registry,
                       const skr::Arc<fg::AnimationController> &animation,
                       const skr::Arc<fg::AnimationEvents> &events)
        : System(registry), mAnimation(animation), mEvents(events)
    {
    }

    /// Call when the player spawns, and again after every new Play.
    void Bind(fr::Entity player)
    {
        mPlayer = mAnimation->For(player);

        // Assigning a token drops the subscription it held.
        mHit = mEvents->OnEvent(player, "Hit", [this](const fg::AnimationEventInfo &) { ++hits; });
        mEnterAttack = mEvents->OnStateEnter(
            player, "Attack", [this](const fg::AnimationStateEvent &) { attacking = true; });
        mLeaveAttack = mEvents->OnStateExit(
            player, "Attack", [this](const fg::AnimationStateEvent &) { attacking = false; });
        mReloaded = mEvents->OnOneShotEnd(player, [this](const fg::OneShotEnd &end) {
            if(end.clip == "Reload" && !end.interrupted)
            {
                ++reloads;
            }
        });
    }

    void Update(float) override
    {
        if(!mPlayer)
        {
            return;
        }
        mPlayer.Set("Speed", speed).Set("Grounded", true);
        if(attackPressed)
        {
            mPlayer.Trigger("Attack");
        }
        if(reloadPressed)
        {
            mPlayer.PlayOneShot("Reload", {.mask = "UpperBody", .fadeIn = 0.1f});
        }
    }

    float speed        = 0.0f;
    bool attackPressed = false;
    bool reloadPressed = false;
    bool attacking     = false;
    int hits           = 0;
    int reloads        = 0;

  private:
    skr::Arc<fg::AnimationController> mAnimation;
    skr::Arc<fg::AnimationEvents> mEvents;
    fg::AnimatorRef mPlayer;

    fg::AnimationSubscription mHit;
    fg::AnimationSubscription mEnterAttack;
    fg::AnimationSubscription mLeaveAttack;
    fg::AnimationSubscription mReloaded;
};

namespace
{
    fra::AnimationClip MakeClip(const std::string &name, float duration, float x)
    {
        fra::AnimationClip clip;
        clip.name     = name;
        clip.duration = duration;
        fra::AnimationChannel track;
        track.jointIndex   = 0;
        track.translations = {
            {0.0f, fra::Vec3(x, 0.0f, 0.0f)}
        };
        clip.channels.push_back(track);
        return clip;
    }

    class AnimationGameplaySpec: public ::testing::Test
    {
      protected:
        void SetUp() override
        {
            mApp      = skr::ApplicationBuilder()
                            .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                           freyr.WithComponent<fg::AnimatorComponent>();
                            })
                            .Build<EmptyApp>();
            mRegistry = mApp->GetRootServiceProvider()->GetService<fr::Registry>();

            mRoot = std::filesystem::temp_directory_path() /
                    ("frigga-anim-gameplay-" +
                     std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
            std::filesystem::create_directories(mRoot / "Models");
            std::ofstream(mRoot / "Models" / "Hero.glb") << "stub";
            mAssets = skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);
            mAssets->SetResourcesRoot(mRoot);
            ASSERT_TRUE(mAssets->LoadModel("Models/Hero.glb"));

            // The catalog cannot parse models; fill in what the animation code reads.
            auto &model   = const_cast<fg::ModelAsset &>(*mAssets->FindModel("Models/Hero.glb"));
            model.skinned = true;
            model.skeleton.names   = {"Root"};
            model.skeleton.parents = {-1};
            model.skeleton.inverseBind.assign(1, fra::Mat4(1.0f));
            model.skeleton.restLocal.assign(1, fra::Mat4(1.0f));
            model.skeleton.nonBoneParent.assign(1, fra::Mat4(1.0f));
            model.clips = {MakeClip("Idle", 1.0f, 0.0f), MakeClip("Reload", 1.0f, 8.0f),
                           MakeClip("Flinch", 0.1f, 4.0f)};
            model.boneMasks["UpperBody"] = fra::BoneMask::Filled(1, 1.0f);

            mController = skr::MakeArc<fg::AnimationController>(mRegistry, mAssets);
            mEvents     = skr::MakeArc<fg::AnimationEvents>(mRegistry);
        }

        void TearDown() override
        {
            mEvents.reset();
            mController.reset();
            mAssets.reset();
            mRegistry.reset();
            mApp.reset();
            std::error_code ec;
            std::filesystem::remove_all(mRoot, ec);
        }

        fr::Entity Spawn(bool withAnimator = true)
        {
            const auto entity = mRegistry->CreateEntity();
            if(withAnimator)
            {
                mRegistry->AddComponent<fg::AnimatorComponent>(
                    entity, {.modelSource = "Models/Hero.glb", .clipName = "Idle"});
            }
            mRegistry->ExecuteTasks();
            return entity;
        }

        void Destroy(fr::Entity entity)
        {
            mRegistry->DestroyEntity(entity);
            mRegistry->ExecuteTasks();
        }

        fg::AnimatorComponent Animator(fr::Entity entity)
        {
            fg::AnimatorComponent copy;
            mRegistry->TryGetComponents<fg::AnimatorComponent>(
                entity, [&](fg::AnimatorComponent &animator) { copy = animator; });
            return copy;
        }

        void UseGraph(fr::Entity entity)
        {
            mRegistry->TryGetComponents<fg::AnimatorComponent>(
                entity, [](fg::AnimatorComponent &animator) {
                    animator.useAnimGraph     = true;
                    animator.animGraph.entry  = "Idle";
                    animator.animGraph.states = {
                        {.name = "Idle",   .clip = "Idle"  },
                        {.name = "Attack", .clip = "Reload"}
                    };
                });
        }

        void Compile(fr::Entity entity)
        {
            mController->SyncAnimGraph(entity, Animator(entity),
                                       *mAssets->FindModel("Models/Hero.glb"));
        }

        void Tick(fr::Entity entity, float dt = 0.1f)
        {
            auto *runtime = mController->TryGetRuntime(entity);
            runtime->evaluator.Tick(*runtime->animGraph,
                                    {runtime->floats, runtime->bools, runtime->triggers}, dt,
                                    nullptr);
        }

        /// Advances the layer as AnimationSystem does; true while it stays.
        bool Advance(fr::Entity entity, float dt)
        {
            auto &layer = mController->TryGetRuntime(entity)->layer;
            if(layer && !fg::AdvanceAnimationLayer(*layer, *mAssets->FindModel("Models/Hero.glb"),
                                                   dt, nullptr))
            {
                layer.reset();
            }
            return layer.has_value();
        }

        void Fire(fr::Entity entity, std::string_view name)
        {
            mEvents->QueueEvent(mRegistry->HandleOf(entity), name, 0.0f, "Idle");
        }

        skr::Arc<EmptyApp> mApp;
        skr::Arc<fr::Registry> mRegistry;
        skr::Arc<fg::AssetRegistry> mAssets;
        skr::Arc<fg::AnimationController> mController;
        skr::Arc<fg::AnimationEvents> mEvents;
        std::filesystem::path mRoot;
    };
} // namespace

TEST_F(AnimationGameplaySpec, SubscriptionLastsAsLongAsItsToken)
{
    const auto entity = Spawn(false);
    auto owner        = std::make_shared<int>(0);
    int calls         = 0;
    {
        const auto token = mEvents->OnEvent(
            entity, "Hit", [owner, &calls](const fg::AnimationEventInfo &) { ++calls; });
        EXPECT_TRUE(token);
        EXPECT_EQ(owner.use_count(), 2);
        Fire(entity, "Hit");
        Fire(entity, "Other");
        mEvents->Publish(true);
    }
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(owner.use_count(), 1) << "the handler must not outlive the token";
    EXPECT_EQ(mEvents->SubscriptionCount(), 0u);
    Fire(entity, "Hit");
    mEvents->Publish(true);
    EXPECT_EQ(calls, 1);
}

TEST_F(AnimationGameplaySpec, UnsubscribingDuringADispatch)
{
    const auto entity = Spawn(false);
    auto owner        = std::make_shared<int>(0);
    int first = 0, second = 0;
    long heldWhileRunning = 0;

    fg::AnimationSubscription one;
    fg::AnimationSubscription two;
    one = mEvents->OnEvent(entity, "Hit", [&, owner](const fg::AnimationEventInfo &) {
        ++first;
        one.Reset();
        two.Reset();
        heldWhileRunning = owner.use_count();
    });
    two = mEvents->OnEvent("Hit", [&](const fg::AnimationEventInfo &) { ++second; });

    Fire(entity, "Hit");
    Fire(entity, "Hit");
    mEvents->Publish(true);

    EXPECT_EQ(first, 1);
    EXPECT_EQ(second, 0);
    EXPECT_EQ(heldWhileRunning, 2) << "a running handler keeps its captures";
    EXPECT_EQ(owner.use_count(), 1);
}

TEST_F(AnimationGameplaySpec, SubscribingDuringADispatch)
{
    const auto entity = Spawn(false);
    int late          = 0;

    std::vector<fg::AnimationSubscription> added;
    const auto token = mEvents->OnEvent("Hit", [&](const fg::AnimationEventInfo &) {
        added.push_back(mEvents->OnEvent("Hit", [&](const fg::AnimationEventInfo &) { ++late; }));
    });

    Fire(entity, "Hit");
    mEvents->Publish(true);
    EXPECT_EQ(late, 0);
    Fire(entity, "Hit");
    mEvents->Publish(true);
    EXPECT_EQ(late, 1);
}

TEST_F(AnimationGameplaySpec, TokenOutlivesTheService)
{
    const auto entity = Spawn(false);
    auto owner        = std::make_shared<int>(0);
    auto token        = mEvents->OnEvent(entity, "Hit", [owner](const fg::AnimationEventInfo &) {});
    mEvents.reset();
    EXPECT_EQ(owner.use_count(), 1);
    EXPECT_FALSE(token);
    token.Reset();
}

TEST_F(AnimationGameplaySpec, RecycledEntityIdsDoNotInheritHandlers)
{
    const auto entity = Spawn(false);
    const auto handle = mRegistry->HandleOf(entity);
    int calls         = 0;
    const auto token =
        mEvents->OnEvent(entity, "Hit", [&](const fg::AnimationEventInfo &) { ++calls; });

    mEvents->QueueEvent(handle, "Hit", 0.0f, "Idle");
    Destroy(entity);
    mEvents->Publish(true);
    EXPECT_EQ(calls, 0);

    auto reused = Spawn(false);
    for(int i = 0; i < 16 && reused != entity; ++i)
    {
        reused = Spawn(false);
    }
    ASSERT_EQ(reused, entity) << "Freyr no longer recycles ids";

    Fire(reused, "Hit");
    mEvents->Publish(true);
    EXPECT_EQ(calls, 0);
    EXPECT_FALSE(token) << "the dead subscription is pruned";
    EXPECT_EQ(mEvents->SubscriptionCount(), 0u);
}

TEST_F(AnimationGameplaySpec, PolledEventsLastOneFrame)
{
    const auto entity = Spawn(false);
    const auto other  = Spawn(false);

    Fire(entity, "Hit");
    mEvents->QueueStateChange(mRegistry->HandleOf(other), "Idle", "Attack");
    EXPECT_FALSE(mEvents->WasEventFired(entity, "Hit")) << "not published yet";
    mEvents->Publish(true);
    EXPECT_TRUE(mEvents->WasEventFired(entity, "Hit"));
    EXPECT_FALSE(mEvents->WasEventFired(other, "Hit"));
    EXPECT_TRUE(mEvents->WasStateEntered(other, "Attack"));
    EXPECT_FALSE(mEvents->WasStateEntered(other, "Idle"));
    mEvents->Publish(true);
    EXPECT_FALSE(mEvents->WasEventFired(entity, "Hit"));

    int calls        = 0;
    const auto token = mEvents->OnEvent("Hit", [&](const fg::AnimationEventInfo &) { ++calls; });
    Fire(entity, "Hit");
    mEvents->Publish(false); // Edit mode
    EXPECT_FALSE(mEvents->WasEventFired(entity, "Hit"));
    mEvents->Publish(true);
    EXPECT_EQ(calls, 0);
}

TEST_F(AnimationGameplaySpec, StateExitIsDeliveredBeforeEnter)
{
    const auto entity = Spawn(false);
    std::vector<std::string> log;
    const auto enter =
        mEvents->OnStateEnter(entity, "Attack", [&](const fg::AnimationStateEvent &e) {
            log.push_back("enter " + std::string(e.state) + " from " + std::string(e.other));
        });
    const auto exit = mEvents->OnStateExit(entity, "Idle", [&](const fg::AnimationStateEvent &e) {
        log.push_back("exit " + std::string(e.state) + " to " + std::string(e.other));
    });
    mEvents->QueueStateChange(mRegistry->HandleOf(entity), "Idle", "Attack");
    mEvents->Publish(true);
    EXPECT_EQ(log, (std::vector<std::string>{"exit Idle to Attack", "enter Attack from Idle"}));
}

TEST_F(AnimationGameplaySpec, GoToStateBeforeAndAfterTheGraphCompiles)
{
    const auto entity = Spawn();
    EXPECT_FALSE(mController->GoToState(entity, "Attack")) << "no graph";
    UseGraph(entity);
    EXPECT_FALSE(mController->GoToState(entity, "Nope"));
    EXPECT_TRUE(mController->GoToState(entity, "Attack"));
    EXPECT_EQ(mController->GetStateInfo(entity).state, "Idle");

    Compile(entity);
    Tick(entity);
    auto info = mController->GetStateInfo(entity);
    EXPECT_EQ(info.state, "Attack");
    EXPECT_EQ(info.previousState, "Idle");
    EXPECT_TRUE(info.inTransition);
    EXPECT_TRUE(mController->IsInState(entity, "Attack"));
    EXPECT_FLOAT_EQ(info.elapsed, 0.1f);
    EXPECT_FLOAT_EQ(info.duration, 1.0f);
    EXPECT_FLOAT_EQ(info.normalizedTime, 0.1f);

    for(int i = 0; i < 4; ++i)
    {
        Tick(entity);
    }
    EXPECT_TRUE(mController->GoToState(entity, "Idle"));
    Tick(entity);
    EXPECT_EQ(mController->GetStateInfo(entity).state, "Idle");
}

TEST_F(AnimationGameplaySpec, PlayWithAGraphGoesToTheState)
{
    const auto entity = Spawn();
    UseGraph(entity);
    Compile(entity);

    EXPECT_FALSE(mController->Play(entity, "Reload")) << "a clip, not a state";
    EXPECT_FALSE(mController->CrossFade(entity, "Reload"));
    EXPECT_EQ(Animator(entity).clipName, "Idle");

    mController->Pause(entity);
    EXPECT_TRUE(mController->CrossFade(entity, "Attack"));
    EXPECT_TRUE(Animator(entity).playing);
    Tick(entity);
    EXPECT_EQ(mController->GetStateInfo(entity).state, "Attack");
}

TEST_F(AnimationGameplaySpec, StateInfoOfAPlainClip)
{
    const auto entity = Spawn();
    ASSERT_TRUE(mController->CrossFade(entity, "Reload", 0.2f));
    mController->SetTime(entity, 0.25f);

    const auto info = mController->GetStateInfo(entity);
    EXPECT_EQ(info.state, "Reload");
    EXPECT_EQ(info.previousState, "Idle");
    EXPECT_TRUE(info.inTransition);
    EXPECT_TRUE(info.playing);
    EXPECT_FLOAT_EQ(info.normalizedTime, 0.25f);
    EXPECT_FLOAT_EQ(info.duration, 1.0f);
}

TEST_F(AnimationGameplaySpec, OneShotFadesOutWithItsClip)
{
    const auto entity = Spawn();
    ASSERT_TRUE(mController->PlayOneShot(entity, "Reload", {.fadeIn = 0.0f, .fadeOut = 0.25f}));
    const auto &model = *mAssets->FindModel("Models/Hero.glb");

    ASSERT_TRUE(Advance(entity, 0.5f));
    const auto *layer = mController->GetLayer(entity);
    EXPECT_FLOAT_EQ(layer->weight, 1.0f);
    const auto base = fra::SampleClip(model.skeleton, model.clips[0], 0.0f);
    EXPECT_FLOAT_EQ(fg::ApplyAnimationLayer(*layer, model, base).joints[0].translation.x, 8.0f)
        << "an empty mask drives the whole body";

    ASSERT_TRUE(Advance(entity, 0.25f)); // fade starts
    ASSERT_TRUE(Advance(entity, 0.125f));
    EXPECT_FLOAT_EQ(mController->GetLayer(entity)->weight, 0.5f);
    EXPECT_FALSE(Advance(entity, 0.125f)) << "gone exactly when the clip ends";
    EXPECT_TRUE(mController->TakeEndedOneShots().empty()) << "AnimationSystem reports this one";
}

TEST_F(AnimationGameplaySpec, OneShotShorterThanItsFadePlaysInFull)
{
    const auto entity = Spawn();
    ASSERT_TRUE(mController->PlayOneShot(entity, "Flinch", {.fadeIn = 0.0f, .fadeOut = 0.2f}));

    ASSERT_TRUE(Advance(entity, 0.05f));
    EXPECT_FLOAT_EQ(mController->GetLayer(entity)->weight, 1.0f);
    ASSERT_TRUE(Advance(entity, 0.05f));
    EXPECT_TRUE(mController->GetLayer(entity)->finished);
    ASSERT_TRUE(Advance(entity, 0.1f));
    EXPECT_FLOAT_EQ(mController->GetLayer(entity)->weight, 0.5f);
    EXPECT_FALSE(Advance(entity, 0.11f));
}

TEST_F(AnimationGameplaySpec, ReplacedAndStoppedOneShotsAreInterruptedOnce)
{
    const auto entity = Spawn();
    EXPECT_FALSE(mController->PlayOneShot(entity, "Missing"));
    EXPECT_FALSE(mController->PlayOneShot(entity, "Reload", {.mask = "Nope"}));
    EXPECT_FALSE(mController->PlayOneShot(entity, "Reload", {.speed = 0.0f}));

    ASSERT_TRUE(mController->PlayOneShot(entity, "Reload", {.mask = "UpperBody"}));
    ASSERT_TRUE(mController->PlayOneShot(entity, "Flinch"));
    auto ended = mController->TakeEndedOneShots();
    ASSERT_EQ(ended.size(), 1u);
    EXPECT_EQ(ended[0].clip, "Reload");
    EXPECT_TRUE(ended[0].interrupted);

    mController->StopLayer(entity, 0.1f);
    mController->StopLayer(entity, 0.0f);
    ended = mController->TakeEndedOneShots();
    ASSERT_EQ(ended.size(), 1u);
    EXPECT_EQ(ended[0].clip, "Flinch");
}

TEST_F(AnimationGameplaySpec, LosingTheAnimatorInterruptsTheOneShot)
{
    const auto cleared = Spawn();
    const auto removed = Spawn();
    ASSERT_TRUE(mController->PlayOneShot(cleared, "Reload"));
    ASSERT_TRUE(mController->PlayOneShot(removed, "Flinch"));

    mController->ClearRuntime(cleared);
    mRegistry->RemoveComponent<fg::AnimatorComponent>(removed);
    mRegistry->ExecuteTasks();
    mController->PruneMissingAnimators();

    const auto ended = mController->TakeEndedOneShots();
    ASSERT_EQ(ended.size(), 2u);
    EXPECT_EQ(ended[0].clip, "Reload");
    EXPECT_EQ(ended[1].clip, "Flinch");
    EXPECT_TRUE(ended[0].interrupted && ended[1].interrupted);
}

TEST_F(AnimationGameplaySpec, AGraphThatDoesNotCompileLeavesPlayInCharge)
{
    const auto entity = Spawn();
    UseGraph(entity);
    mRegistry->TryGetComponents<fg::AnimatorComponent>(entity, [](fg::AnimatorComponent &animator) {
        animator.animGraph.states[1].clip = "Missing";
    });
    EXPECT_TRUE(mController->GoToState(entity, "Attack"));
    Compile(entity);

    EXPECT_TRUE(mController->TryGetRuntime(entity)->pendingState.empty());
    EXPECT_FALSE(mController->GoToState(entity, "Attack"));
    EXPECT_TRUE(mController->Play(entity, "Reload"));
    EXPECT_EQ(mController->GetStateInfo(entity).state, "Reload");
}

TEST_F(AnimationGameplaySpec, AnimatorRefOfADeadEntityDoesNothing)
{
    const auto entity   = Spawn();
    const auto animator = mController->For(entity);
    EXPECT_TRUE(animator);
    animator.Set("Speed", 1).Set("Grounded", true).Trigger("Jump");
    EXPECT_FLOAT_EQ(mController->GetFloat(entity, "Speed"), 1.0f);
    EXPECT_TRUE(mController->GetBool(entity, "Grounded"));
    animator.ResetTrigger("Jump");
    EXPECT_FALSE(mController->ConsumeTrigger(entity, "Jump"));

    Destroy(entity);
    const auto reused = Spawn();
    EXPECT_FALSE(animator);
    animator.Set("Speed", 5.0f);
    EXPECT_FALSE(animator.Play("Reload"));
    EXPECT_FALSE(animator.PlayOneShot("Reload"));
    EXPECT_TRUE(animator.State().state.empty());
    EXPECT_FLOAT_EQ(mController->GetFloat(reused, "Speed", -1.0f), -1.0f);
    EXPECT_FALSE(fg::AnimatorRef{});
}

TEST_F(AnimationGameplaySpec, DocumentedSystem)
{
    const auto player = Spawn();
    PlayerCombatSystem system(mRegistry, mController, mEvents);
    system.Bind(player);
    system.speed         = 2.0f;
    system.reloadPressed = true;
    system.Update(0.016f);
    EXPECT_FLOAT_EQ(mController->GetFloat(player, "Speed"), 2.0f);
    ASSERT_NE(mController->GetLayer(player), nullptr);

    const auto handle = mRegistry->HandleOf(player);
    Fire(player, "Hit");
    mEvents->QueueStateChange(handle, "Idle", "Attack");
    mEvents->QueueOneShotEnd(handle, "Reload", false);
    mEvents->Publish(true);
    EXPECT_EQ(system.hits, 1);
    EXPECT_TRUE(system.attacking);
    EXPECT_EQ(system.reloads, 1);
}
