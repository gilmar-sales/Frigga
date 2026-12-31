# Play start and stop events

A gameplay system can be told when the play session starts and ends:

```cpp
#include <Frigga/Scene/SimulationEvents.hpp>

class MusicSystem final: public fr::System
{
  public:
    MusicSystem(const skr::Arc<fr::Registry> &registry,
                const skr::Arc<fg::SceneSimulationState> &simulation)
        : System(registry)
    {
        mStarted = registry->AddEventListener<fg::PlayStarted>(
            [this](const fg::PlayStarted &) { start(); });
        mStopped = registry->AddEventListener<fg::PlayStopped>(
            [this](const fg::PlayStopped &) { release(); });

        // Events only report changes: the session is usually running already.
        if(simulation->IsPlaying())
        {
            start();
        }
    }

  private:
    void start();
    void release();

    // The listener lives as long as its handle does.
    skr::Arc<fr::ListenerHandle> mStarted;
    skr::Arc<fr::ListenerHandle> mStopped;
};
```

Both events carry `session`, equal to `SceneSimulationState::PlaySession()`.

## When they are sent

| Situation | Events |
|---|---|
| Edit → Play | `PlayStarted`, with the physics bodies built and `IsPlaying()` true |
| Play → Stop | `SceneUnloading`, `SceneLoaded`, then `PlayStopped`, with the edit scene restored and `IsPlaying()` false |
| Pause, Resume, Step, the game's own pause | none |
| `Play()` during a session (it resumes) | none |
| `SceneLoader` or `ReplaceScene` during Play | only the [scene events](scene-loading.md#dropping-entity-ids) |
| Navigation bake | none |

They are sent on the main thread with no system running. In the Editor, Play and Stop requested
from the UI apply at the start of the next frame, and the events are sent then.

## Read the initial state

A listener added now only receives events sent after the next registry update, and Freyr creates
a system on the first update of its pipeline. So a system must take its initial state from
`IsPlaying()` and use the events for the changes. It misses `PlayStarted` when:

- it is in the `Simulation` or `Main` pipeline and this is the first Play since its module
  loaded (those pipelines only run during Play in the Editor);
- the game is published, or runs in the Play window: both call Play before the first update;
- its module is reloaded during Play.

Systems are kept between sessions, so in the Editor the later Play sessions do reach them.

## Closing without Stop

| Host | `PlayStopped` |
|---|---|
| Editor: Stop button or shortcut, closing the project, closing the in-editor play window | sent |
| Editor: quitting while in Play | not sent |
| Separate Play window process: closing it | sent, as the application shuts down |
| Published game: closing it | not sent |

Reloading or unloading a module does not end the session. Do not rely on `PlayStopped` to save
data or to release what the destructor of the system must release anyway.
