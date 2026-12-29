# Animation tooling refactor: plan

Goal: make the Animation workflow pleasant to use, and give gameplay code a small, strong API over the
same data. Freya (the renderer that owns `fra::AnimGraph`) is **not** changed.

## What Unity and Unreal do

| Topic | Unity | Unreal | Frigga today | Decision |
| --- | --- | --- | --- | --- |
| Driving the graph | `SetFloat/SetBool/SetTrigger` | AnimBP pulls variables | `AnimationController::Set*` | Keep; add a per-entity `AnimatorRef` |
| Transitions | Condition list (AND), exit time, Any State, interruption | Rules, priority, automatic rule | One condition | AND list, exit time, Any State, list order = priority |
| Forcing a state | `CrossFade(state)` | Montage | `Play` is overwritten when a graph is active | `GoToState` |
| One-shot action | Layer + trigger + exit | `PlayMontage` on a slot, completed / interrupted | `PlayLayer`, polled for `finished` | `PlayOneShot`: fades out by itself, reports the end |
| Clip events | Methods found by name | Notifies; "Was Notify Triggered" | One global handler | Scoped subscriptions + `WasEventFired` |
| State callbacks | `StateMachineBehaviour` | State events | None | `OnStateEnter` / `OnStateExit` |
| State query | `AnimatorStateInfo` | Current state, time remaining | State name | `GetStateInfo` |
| Tooling | Live state highlight, transition preview | Compile results, debugger | Highlight only, silent compile failure | Validation list, live progress, undo |

Sources: Unity [Animator](https://docs.unity3d.com/ScriptReference/Animator.html),
[transitions](https://docs.unity3d.com/Manual/class-Transition.html),
[StateMachineBehaviour](https://docs.unity3d.com/ScriptReference/StateMachineBehaviour.html),
[animation events](https://docs.unity3d.com/Manual/script-AnimationWindowEvent.html);
Animancer [end events](https://kybernetik.com.au/animancer/docs/manual/events/end); Unreal
[transition rules](https://dev.epicgames.com/documentation/en-us/unreal-engine/transition-rules-in-unreal-engine),
[notifies](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-notifies-in-unreal-engine),
[montages](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-montage-in-unreal-engine),
[Rewind Debugger](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-rewind-debugger-in-unreal-engine).

## Problems in the current editor

- Preview and Anim Graph share a tab, so a graph edit cannot be seen while it is made.
- A graph that does not compile falls back to a clip without a word.
- Animator and graph edits have no undo.
- Duplicate parameter names are created by default; renaming a parameter breaks its transitions.
- Transitions show no direction or condition, and A→B hides B→A.
- The model is typed as a path; the clip list has no search; clips cannot be dragged.
- The timeline has no ruler, frame step, snapping or transport.
- `AnimGraphEditorLayer.cpp` mixes canvas, input, inspector and graph edits in 800 lines.

## Contracts

### Graph model (`AnimGraphDefinition.hpp`), package A

```cpp
inline constexpr std::string_view kAnimGraphAnyState = "*";

struct AnimGraphConditionDef   // replaces conditionKind/param/threshold on the transition
{ std::string kind {"Trigger"}; std::string param; float threshold = 0.0f; };

struct AnimGraphTransitionDef
{
    std::string from;          // kAnimGraphAnyState: from every state except `to`
    std::string to;
    std::vector<AnimGraphConditionDef> conditions;   // all must hold
    bool  hasExitTime   = false;
    float exitTime      = 1.0f; // normalized: 1 = one full play of the source state
    float blendDuration = 0.2f;
};

enum class AnimGraphIssueSeverity : std::uint8_t { Warning, Error };
struct AnimGraphIssue { AnimGraphIssueSeverity severity; std::string message;
                        int state = -1; int transition = -1; int param = -1; };
std::vector<AnimGraphIssue> ValidateAnimGraph(const AnimGraphDefinition &, const ModelAsset *);
std::string UniqueAnimGraphParamName(const AnimGraphDefinition &, std::string_view base);
void RenameAnimGraphParam(AnimGraphDefinition &, std::string_view from, std::string to);
```

Every `AnimGraph*Def` gets a defaulted `operator==`. Transition list order is the priority. A
transition with no condition and no exit time never fires and is reported by validation.

### Evaluator (`AnimGraphEvaluator.hpp`), package A

Freya accepts one condition per transition, so Frigga decides and Freya blends. Each authored
transition (Any State expanded) is compiled with a private trigger; the evaluator raises at most one per
tick. `GoToState` uses extra private transitions with a fixed 0.2 s blend.

```cpp
struct CompiledAnimGraph { fra::AnimGraph graph; AnimGraphEvaluator evaluator; };
std::optional<CompiledAnimGraph> CompileAnimGraphProgram(const AnimGraphDefinition &, const ModelAsset &);

struct AnimGraphInputs { const ParamMap<float> &floats; const ParamMap<bool> &bools; ParamMap<bool> &triggers; };
struct AnimGraphStep   { bool changed = false; std::string_view from, to; };

AnimGraphStep AnimGraphEvaluator::Tick(fra::AnimGraph &, const AnimGraphInputs &, float dt,
                                       std::vector<fra::FiredAnimationEvent> *);
bool  AnimGraphEvaluator::RequestState(std::string_view);
std::string_view State() const;     // logical state: the target once a transition starts
std::string_view PreviousState() const;
float NormalizedTime() const;       // keeps counting past 1 on loops
bool  InTransition() const;
```

`ParamMap<T>` is an `unordered_map<std::string, T>` with transparent hashing (no allocation on lookup).
A trigger raised during a blend waits for its end; it is dropped after the first evaluation outside a
blend. `Tick` must not allocate per frame.

### Gameplay API, package B

```cpp
auto animator = controller->For(player);              // AnimatorRef: controller + entity handle
animator.Set("Speed", 3.0f).Set("Grounded", true).Trigger("Jump");
animator.GoToState("Hit");
animator.PlayOneShot("Reload", {.mask = "UpperBody", .fadeIn = 0.1f, .fadeOut = 0.2f});
const AnimatorStateInfo info = animator.State();      // state, previous, normalizedTime, inTransition

// `events` is the new AnimationEvents service
mHit   = events->OnEvent(player, "Hit", [](const AnimationEventInfo &e) { ... });
mEnter = events->OnStateEnter(player, "Attack", ...);  // also OnStateExit
mDone  = events->OnOneShotEnd(player, [](const OneShotEnd &e) { e.interrupted; });
if(events->WasEventFired(player, "Hit")) { ... }      // polling, for systems
```

Subscriptions are move-only RAII tokens (`AnimationSubscription`) that are safe to destroy during a
dispatch and after the router. Callbacks run on the main thread, after the frame's workers. A handler
bound to a destroyed entity is dropped (compare generation, ids are recycled). Existing calls keep working.
`AnimationEvents` is a new service: `AnimationEventRouter` keeps only the audio routing and is owned by the
audio branch, which also takes scene format 19 and SDK ABI 25. This work takes 20 and 26.

### Undo, package C

`AnimatorTracker` (headless, `src/Editor/History`) diffs the authored fields of the selected animators
when the interaction ends, like `ComponentTracker`, and pushes `AnimatorCommand`. It ignores playback
(`timeSec`, `playing`) and, while a graph drives the entity, `clipName`. All panels get undo from it.

## UX rules

Follow `src/Editor/AGENTS.md` (Carbon tokens, `EditorUiScale`, `ICON_FG_*`, one Primary per view).

- **Layout**: graph and preview side by side; Animator / Masks at the right; Timeline / Clips below.
- **Graph**: toolbar (add, frame all, auto layout, search, issue count), parameters at the left, canvas,
  inspector at the right. Entry badge and an Any State node. Arrows with direction and a short condition
  label; opposite transitions are drawn apart. Hover feedback, multi-select, box select, snap to grid.
  Drag a clip from Clips to create a state. The active state shows its progress; the active transition is
  highlighted. Clicking an issue selects its item.
- **Timeline**: ruler, transport, frame step, snapping, zoom; Space, arrows, Home / End, Delete.
- **Animator**: asset picker for the model, searchable clips, sections, technical data collapsed. Fields a
  graph overrides are not shown as editable.
- **Clips**: search, the selected animator's model first, double-click to preview, drag source.
- **Empty states** say what is missing and offer the action that fixes it.
- Every icon-only button has a tooltip; every shortcut appears in one.

## Packages

| Package | Files | Needs |
| --- | --- | --- |
| A. Graph model, evaluator, scene v20, ABI | `AnimGraph*`, animation serialization, version constants, their specs | – |
| C. Animator, Timeline, Clips, layout, undo | those panels, `AnimationWorkflow`, `History/Animator*` | – |
| B. Gameplay API | `AnimationController`, new `AnimationEvents`, `AnimationLayer`, `AnimationSystem`, docs | A |
| D. Graph editor | `AnimGraphEditorLayer`, new `src/Editor/AnimGraph/` (headless) and `Panels/AnimGraph/` | A, C |
| E. Integration review, visual check | – | all |

## Left out

Transition interruption, transition offset, additive layers in the editor, sub-state machines, a state
blend chosen at run time, and a recorded debugger. The first five need changes in Freya's `AnimGraph`.
