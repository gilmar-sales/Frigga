#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Audio/AudioController.hpp"
#include "Frigga/Audio/IAudioEngine.hpp"
#include "Frigga/Physics/PhysicsFwd.hpp"
#include "Frigga/Scene/Scene.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Freyr/Freyr.hpp>

#include <cstddef>
#include <optional>

namespace FRIGGA_NAMESPACE
{

    namespace detail
    {
        struct AudioEmitter;
    }

    /// Applies what AudioController queued and keeps the engine in step with the world: sources,
    /// attached voices, listener, audio zones and occlusion.
    class FRI_API AudioSystem: public fr::System
    {
      public:
        AudioSystem(const skr::Arc<fr::Registry> &registry,
                    const skr::Arc<IAudioEngine> &audioEngine,
                    const skr::Arc<SceneSimulationState> &simulation,
                    const skr::Arc<Scene> &scene, const skr::Arc<AudioController> &controller,
                    const skr::Arc<IPhysicsWorld> &physics);
        ~AudioSystem() override = default;

        /// After every Update of the pipeline, so what gameplay queued is heard this frame.
        void PostUpdate(float deltaTime) override;

        static constexpr std::size_t kOcclusionRaysPerFrame = 8;

      private:
        struct Listener
        {
            fr::Entity entity;
            fra::Vec3  position;
        };

        void suspend(bool suspended);
        void dispatchBeats();
        [[nodiscard]] std::optional<Listener> syncListener(float deltaTime);
        void syncSources(float deltaTime);
        void followVoices(float deltaTime);
        void syncZones(const std::optional<Listener> &listener);
        void traceOcclusion(const Listener &listener);
        void place(detail::AudioEmitter &emitter, fr::Entity entity, float deltaTime);
        [[nodiscard]] bool isBlocked(const detail::AudioEmitter &emitter,
                                     std::optional<fr::Entity> owner, const Listener &listener);

        skr::Arc<IAudioEngine> mAudioEngine;
        skr::Arc<SceneSimulationState> mSimulation;
        skr::Arc<Scene> mScene;
        skr::Arc<AudioController> mController;
        skr::Arc<IPhysicsWorld> mPhysics;
        std::optional<fra::Vec3> mListenerPrevious;
        std::size_t mOcclusionCursor = 0;
        bool mWasPlaying = false;
    };

} // namespace FRIGGA_NAMESPACE
