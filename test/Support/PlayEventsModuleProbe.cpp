#include "PlayEventCounts.hpp"

#include <Frigga/Module/FriModule.hpp>
#include <Frigga/Scene/SceneEvents.hpp>
#include <Frigga/Scene/SimulationEvents.hpp>

#include <Freyr/Freyr.hpp>

// A gameplay system that only uses the SDK headers to follow the play session.
class PlayEventsSystem final: public fr::System
{
  public:
    explicit PlayEventsSystem(const skr::Arc<fr::Registry> &registry)
        : System(registry),
          mStarted(registry->AddEventListener<fg::PlayStarted>(
              [registry = registry.get()](const fg::PlayStarted &) {
                  registry->CreateMutation()->Each(
                      [](fr::Entity, PlayEventCounts &counts) { ++counts.started; });
              })),
          mStopped(registry->AddEventListener<fg::PlayStopped>(
              [registry = registry.get()](const fg::PlayStopped &) {
                  registry->CreateMutation()->Each(
                      [](fr::Entity, PlayEventCounts &counts) { ++counts.stopped; });
              })),
          // The scene events share the unload hazard the test looks for.
          mUnloading(
              registry->AddEventListener<fg::SceneUnloading>([](const fg::SceneUnloading &) {})),
          mLoaded(registry->AddEventListener<fg::SceneLoaded>([](const fg::SceneLoaded &) {}))
    {
    }

  private:
    skr::Arc<fr::ListenerHandle> mStarted;
    skr::Arc<fr::ListenerHandle> mStopped;
    skr::Arc<fr::ListenerHandle> mUnloading;
    skr::Arc<fr::ListenerHandle> mLoaded;
};

FRI_MODULE(module)
{
    module.System<PlayEventsSystem>("Main");
}
