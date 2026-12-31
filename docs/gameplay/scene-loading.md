# Switching scenes with a loading screen

Gameplay code switches scenes during Play with `fg::SceneLoader`. The scene file, its models and
its textures load in the background while the current scene keeps running, and the entities are
swapped between two frames. The engine reports the phase and the progress; the loading screen
itself belongs to the game.

Both services below are singletons: take them as constructor parameters of a system.

```cpp
#include <Frigga/Scene/SceneLoader.hpp>

// Path relative to the project root. False when a request is already in progress.
if(mLoader->Request("Scenes/main.json", {.minimumSeconds = 0.5f}))
{
    mScreen = Screen::Loading;
}

// Every frame, while loading:
const auto &status = mLoader->Status();
drawBar(status.progress); // 0..1, never goes back
if(status.phase == fg::SceneLoadPhase::Failed)
{
    mScreen = Screen::Title; // status.error says why; the current scene is untouched
}
```

| Phase | Meaning |
| --- | --- |
| `Idle` | No request. After a successful switch `progress` is 1. |
| `Preparing` | Reading and parsing the scene file. |
| `Loading` | Loading models and textures that are not in memory yet, uploading them to the GPU and computing the hulls of Mesh colliders. |
| `Activating` | Everything is ready; swaps on the next frame. |
| `Failed` | The current scene was kept. A new request is accepted. |
| `Building` | Terrain chunks are being built, a few per frame. In a switch this is before the swap, so the new scene appears with its terrain. Also reported without a request, e.g. for the first scene, which is already in place then. |

`done` and `total` count models and textures while `Loading`, and terrain chunks while `Building`.
Keep the loading screen up until the phase is `Idle`: the scene path changes only at the swap.

- `minimumSeconds` keeps a loading screen from flashing by.
- `waitForActivation` holds the switch in `Activating` until `SceneLoader::Activate()`, for a
  "press any key to continue".
- An unreadable or invalid scene file fails the request. A missing or broken model or texture does
  not: it is logged and the scene loads without it.
- In the Editor, Stop cancels a request and returns to the scene that was open on Play. A loading
  screen should therefore also leave when the phase is `Idle`.

## What still runs on the main thread

Creating the entities and their physics bodies happens in the frame of the swap, so that frame is
longer in scenes with many entities. Work that the game does in its first frames, such as
`AssetRegistry::LoadModel` or creating render viewports, also blocks: the loader only knows the
assets that the scene file, its terrains and their prefabs refer to.

## Dropping entity ids

Systems outlive the scene, and entity ids are reused. Anything a system remembers between frames
(entities, spawned effects) must be dropped when the scene goes away:

```cpp
#include <Frigga/Scene/SceneEvents.hpp>

// Keep the returned handle: the listener lives as long as it does.
mUnloading = registry->AddEventListener<fg::SceneUnloading>(
    [this](const fg::SceneUnloading &) { mSpawned.clear(); });
```

`SceneUnloading` is sent while the old entities still exist, `SceneLoaded` once the new ones and
their physics bodies do. Both are also sent when Stop restores the edited scene. To follow the
play session itself, use the [Play start and stop events](play-mode-events.md).

## Running work between frames

`fg::FrameDispatcher::Post` runs a function on the main thread before the next frame, when no
system is running and no frame is being recorded. Use it for renderer settings that rebuild the
swapchain or render targets (VSync, SSAO, bloom). Tasks still queued when gameplay modules are
unloaded are dropped.
