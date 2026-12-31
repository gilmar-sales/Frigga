# Animation from gameplay code

Two engine singletons, both injected by constructor:

- `AnimationController` drives animators: parameters, states, clips and one-shots.
- `AnimationEvents` reports what happened: clip markers, state changes and ends.

## Driving a graph

`For` returns an `AnimatorRef`, a cheap value for one entity. Its calls do nothing once the entity
is destroyed.

```cpp
auto animator = controller->For(player);
animator.Set("Speed", 3.0f).Set("Grounded", true).Trigger("Jump");
animator.GoToState("Hit");                          // ignores the authored transitions
const fg::AnimatorStateInfo info = animator.State(); // state, previousState, normalizedTime, ...
if(animator.IsInState("Attack")) { /* ... */ }
```

- `state` is the target as soon as a transition starts, so `IsInState` is true during the blend.
- `GoToState` blends for 0.2 s. Before the graph is compiled (the first frame) the request is kept.
- While a graph drives the entity, `Play` / `CrossFade` take a state name and forward to
  `GoToState`. Any other name returns false and logs a warning once.
- Without a graph, `State()` describes the clip: `previousState` and `inTransition` follow the
  cross-fade.

## One-shots

```cpp
animator.PlayOneShot("Reload", {.mask = "UpperBody", .fadeIn = 0.1f, .fadeOut = 0.2f});
animator.PlayOneShot("Death");   // empty mask: the whole body
```

The clip plays on top of the base clip or graph, fades out so that the fade ends with the clip, and
removes itself. A clip shorter than the fade plays in full and fades while holding its last frame.
It uses the animation layer (one per entity): it replaces a `PlayLayer`, and `StopLayer` stops it.
The end is reported once, with `interrupted` set when it was replaced or stopped before the clip
ended. See [animation masks](animation-masks.md).

## Events and callbacks

| Subscription | Called when |
| --- | --- |
| `OnEvent(entity, name)`, `OnEvent(name)` | a clip marker is passed, on one entity or any |
| `OnStateEnter` / `OnStateExit(entity, state)` | a graph transition starts |
| `OnOneShotEnd(entity)` | a one-shot finished or was interrupted |
| `OnClipEnd(entity)` | a non-looping clip without a graph reached its end |

Each call returns an `AnimationSubscription`. Keep it as a member: destroying it unsubscribes. A
gameplay system in a module:

```cpp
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

FRI_MODULE(module)
{
    module.System<PlayerCombatSystem>();
}
```

A system outlives a Play session, while the entities do not: subscriptions bound to the old player
are dropped, so bind again when you find the new one.

## Polling or callbacks

Use callbacks for reactions (spawn a hitbox, play an effect). Use polling when a system already
walks the entities:

```cpp
if(events->WasEventFired(entity, "Hit")) { /* ... */ }
if(events->WasStateEntered(entity, "Attack")) { /* ... */ }
```

Both answer for the last published frame: a system sees an event in the frame after it happened.

## Threading and lifetime

- Events are collected by the animation workers and delivered on the main thread, after them, once
  per frame. For one entity the order is: one-shots interrupted by gameplay, layer markers, natural
  one-shot end, state exit, state enter, clip markers, clip end. The order between entities is not
  defined.
- Nothing is delivered or recorded outside Play, so Edit mode previews run no gameplay code. A game
  pause stops animation; ends caused by gameplay calls are still delivered.
- Subscribe and drop tokens on the main thread. `WasEventFired` / `WasStateEntered` are safe from
  workers.
- `Play`, `CrossFade`, `PlayLayer` and `PlayOneShot` are main thread only. A worker may set
  parameters if a single thread handles that entity.
- A handler may unsubscribe itself or others, subscribe, or destroy entities. A handler added
  during a dispatch starts with the following event.
- A handler bound to an entity is dropped with it (ids are recycled; the generation is compared).
- Once a token is gone the engine keeps no copy of the handler, so module hot reload is safe as long
  as tokens are owned by the module's systems or services. Do not put them in globals or leak them.
- `AnimatorComponent::routeClipEvents` only mutes audio routing; `AnimationEvents` still reports.

## Unity and Unreal equivalents

| Unity | Unreal | Frigga |
| --- | --- | --- |
| `Animator.SetFloat/SetBool/SetTrigger` | AnimBP variables | `AnimatorRef::Set` / `Trigger` |
| `Animator.CrossFade(state)` | `JumpToNode` | `GoToState` |
| Layer with avatar mask | `PlayMontage` on a slot | `PlayOneShot` |
| End event (Animancer) | Montage completed / interrupted | `OnOneShotEnd` |
| Animation events | Notifies | `OnEvent` |
| Polling in `Update` | Was Notify Triggered | `WasEventFired` |
| `StateMachineBehaviour` enter / exit | State entry / exit events | `OnStateEnter` / `OnStateExit` |
| `AnimatorStateInfo` | Current state, time remaining | `GetStateInfo` |
