#include <Frigga/ECS/Systems/AudioSystem.hpp>

#include "../../Audio/AudioRuntime.hpp"
#include "Frigga/Audio/AudioMath.hpp"
#include "Frigga/ECS/Components/AudioSourceComponent.hpp"
#include "Frigga/ECS/Components/RigidBodyComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"
#include "Frigga/Physics/IPhysicsWorld.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        /// Faster than this between two frames is a teleport, not a motion to hear as doppler.
        constexpr float kMaxSpeed = 150.0f;

        [[nodiscard]] fra::Vec3 TrackVelocity(std::optional<fra::Vec3> &previous,
                                              const fra::Vec3 &position, float deltaTime)
        {
            fra::Vec3 velocity(0.0f);
            if(previous && deltaTime > 0.0f)
            {
                velocity = (position - *previous) / deltaTime;
                if(fra::Dot(velocity, velocity) > kMaxSpeed * kMaxSpeed)
                {
                    velocity = fra::Vec3(0.0f);
                }
            }
            previous = position;
            return velocity;
        }

        /// How much of a zone's effect applies at @p position: 1 inside, 0 past blendDistance.
        [[nodiscard]] float ZoneWeight(const AudioZoneComponent &zone,
                                       const TransformUtil::Pose &pose, const fra::Vec3 &position)
        {
            const fra::Vec3 local = fra::Conjugate(pose.rotation) * (position - pose.position);
            float distance        = 0.0f;
            if(zone.shape == AudioZoneShape::Sphere)
            {
                const float scale = std::max({std::abs(pose.scale.x), std::abs(pose.scale.y),
                                              std::abs(pose.scale.z)});
                distance = std::sqrt(fra::Dot(local, local)) - zone.radius * scale;
            }
            else
            {
                const fra::Vec3 outside(
                    std::max(std::abs(local.x) - std::abs(zone.halfExtents.x * pose.scale.x), 0.0f),
                    std::max(std::abs(local.y) - std::abs(zone.halfExtents.y * pose.scale.y), 0.0f),
                    std::max(std::abs(local.z) - std::abs(zone.halfExtents.z * pose.scale.z), 0.0f));
                distance = std::sqrt(fra::Dot(outside, outside));
            }
            if(distance <= 0.0f)
            {
                return 1.0f;
            }
            return zone.blendDistance > 0.0f
                       ? std::max(0.0f, 1.0f - distance / zone.blendDistance)
                       : 0.0f;
        }

        void ApplySends(IAudioEngine &engine, detail::AudioEmitter &emitter,
                        const std::map<std::string, float, std::less<>> &sends)
        {
            for(const auto &[bus, db]: sends)
            {
                const auto it = emitter.zoneSends.find(bus);
                if(it == emitter.zoneSends.end() || std::abs(it->second - db) > 0.1f)
                {
                    engine.SetEventSend(emitter.instance, bus, db);
                    emitter.zoneSends.insert_or_assign(bus, db);
                }
            }
            std::erase_if(emitter.zoneSends, [&](const auto &applied) {
                if(sends.contains(applied.first))
                {
                    return false;
                }
                engine.SetEventSend(emitter.instance, applied.first, kSilenceDb);
                return true;
            });
        }
    } // namespace

    AudioSystem::AudioSystem(const skr::Arc<fr::Registry> &registry,
                             const skr::Arc<IAudioEngine> &audioEngine,
                             const skr::Arc<SceneSimulationState> &simulation,
                             const skr::Arc<Scene> &scene,
                             const skr::Arc<AudioController> &controller,
                             const skr::Arc<IPhysicsWorld> &physics)
        : System(registry), mAudioEngine(audioEngine), mSimulation(simulation), mScene(scene),
          mController(controller), mPhysics(physics)
    {
    }

    void AudioSystem::suspend(bool suspended)
    {
        auto &state = *mController->mRuntime;
        if(state.suspended == suspended)
        {
            return;
        }
        state.suspended = suspended;

        for(auto &[id, voice]: state.voices)
        {
            if(suspended)
            {
                voice.suspended = true;
                mAudioEngine->PauseEvent(voice.emitter.instance, true);
            }
            else if(voice.suspended)
            {
                voice.suspended = false;
                if(!voice.paused)
                {
                    mAudioEngine->PauseEvent(voice.emitter.instance, false);
                }
            }
        }
        for(const auto &[entity, ambience]: state.ambiences)
        {
            mAudioEngine->PauseEvent(ambience.instance, suspended);
        }
    }

    void AudioSystem::dispatchBeats()
    {
        auto &state = *mController->mRuntime;
        for(const auto &beat: mAudioEngine->DrainBeats())
        {
            if(state.pendingClock &&
               (state.pendingClock->second == AudioSync::Beat || beat.beat == 0))
            {
                state.clock = state.pendingClock->first;
                state.pendingClock.reset();
                mAudioEngine->StartMusicClock(state.clock.bpm, state.clock.beatsPerBar);
            }

            std::vector<std::function<void(const AudioBeat &)>> callbacks;
            {
                const std::scoped_lock lock(state.mutex);
                for(const auto &[id, callback]: state.beatCallbacks)
                {
                    callbacks.push_back(callback);
                }
            }
            for(const auto &callback: callbacks)
            {
                callback(beat);
            }
        }
    }

    std::optional<AudioSystem::Listener> AudioSystem::syncListener(float deltaTime)
    {
        fr::Entity listenerEntity = fr::NullEntity;
        mRegistry->CreateMutation()->Each(
            [&](fr::Entity entity, AudioListenerComponent &listener, TransformComponent &) {
                if(listener.active && listenerEntity == fr::NullEntity)
                {
                    listenerEntity = entity;
                }
            });

        if(listenerEntity == fr::NullEntity && mScene)
        {
            listenerEntity = mScene->GetMainCameraEntity();
            if(listenerEntity != fr::NullEntity &&
               !mRegistry->HasComponent<TransformComponent>(listenerEntity))
            {
                listenerEntity = fr::NullEntity;
            }
        }

        if(listenerEntity == fr::NullEntity)
        {
            mListenerPrevious.reset();
            return std::nullopt;
        }

        const auto pose = TransformUtil::GetWorldPose(*mRegistry, listenerEntity);
        mAudioEngine->SetListenerTransform(pose.position, pose.rotation);
        mAudioEngine->SetListenerVelocity(
            TrackVelocity(mListenerPrevious, pose.position, deltaTime));
        return Listener {listenerEntity, pose.position};
    }

    void AudioSystem::place(detail::AudioEmitter &emitter, fr::Entity entity, float deltaTime)
    {
        const auto pose     = TransformUtil::GetWorldPose(*mRegistry, entity);
        const auto velocity = TrackVelocity(emitter.previousPosition, pose.position, deltaTime);
        emitter.position    = pose.position;
        mAudioEngine->SetEvent3DAttributes(emitter.instance, pose.position, velocity);

        const fra::Vec3 forward = pose.rotation * fra::Vec3(0.0f, 0.0f, -1.0f);
        if(!emitter.forward || fra::Dot(*emitter.forward, forward) < 0.9999f)
        {
            emitter.forward = forward;
            mAudioEngine->SetEventDirection(emitter.instance, forward);
        }
    }

    void AudioSystem::syncSources(float deltaTime)
    {
        auto &state = *mController->mRuntime;
        for(auto &[entity, source]: state.sources)
        {
            source.visited = false;
        }

        mRegistry->CreateMutation()->Each(
            [&](fr::Entity entity, AudioSourceComponent &source, TransformComponent &) {
                const auto handle = mRegistry->HandleOf(entity);
                auto it           = state.sources.find(entity);
                const auto drop   = [&] {
                    if(it != state.sources.end())
                    {
                        state.Release(it->second.emitter.instance);
                        state.sources.erase(it);
                        it = state.sources.end();
                    }
                    source.instance      = {};
                    source.engineStarted = false;
                };
                const auto stop = [&] {
                    drop();
                    source.desired = AudioPlaybackState::Stopped;
                    source.oneShot = false;
                };

                // The id was reused, or the component was replaced or copied: the instance it
                // names is not this entity's.
                if(it != state.sources.end() &&
                   (it->second.entity != handle ||
                    it->second.emitter.instance.id != source.instance.id))
                {
                    drop();
                }
                if(it == state.sources.end())
                {
                    source.instance = {};
                }

                if(source.eventPath.empty())
                {
                    drop();
                    source.restart = false;
                    return;
                }
                if(source.playOnAwake && !source.awakeApplied &&
                   source.desired == AudioPlaybackState::Stopped)
                {
                    source.desired      = AudioPlaybackState::Playing;
                    source.awakeApplied = true;
                }
                if(source.restart ||
                   (it != state.sources.end() && it->second.eventPath != source.eventPath))
                {
                    drop();
                    source.restart = false;
                }
                if(source.desired == AudioPlaybackState::Stopped)
                {
                    drop();
                    return;
                }

                const bool created = it == state.sources.end();
                if(created)
                {
                    const auto instance = mAudioEngine->CreateEventInstance(source.eventPath);
                    if(!instance.IsValid())
                    {
                        stop();
                        return;
                    }
                    source.instance = instance;
                    it = state.sources.emplace(entity, detail::AudioSourceState {}).first;
                    it->second.emitter.instance = instance;
                    it->second.entity           = handle;
                    it->second.eventPath        = source.eventPath;
                }

                auto &applied  = it->second;
                auto &emitter  = applied.emitter;
                const auto id  = emitter.instance;
                if(created || applied.volume != source.volume)
                {
                    mAudioEngine->SetEventVolume(id, applied.volume = source.volume);
                }
                if(created || applied.pitch != source.pitch)
                {
                    mAudioEngine->SetEventPitch(id, applied.pitch = source.pitch);
                }
                if(created || applied.loop != source.loop)
                {
                    mAudioEngine->SetEventLoop(id, applied.loop = source.loop);
                }
                if(created || emitter.spatial != source.is3D)
                {
                    mAudioEngine->SetEventSpatialization(id, emitter.spatial = source.is3D);
                    const auto attenuation = mAudioEngine->GetEventAttenuation(source.eventPath);
                    emitter.occludes =
                        source.is3D && attenuation && attenuation->occlusion > 0.0f;
                }
                if(source.is3D && (created || applied.minDistance != source.minDistance ||
                                   applied.maxDistance != source.maxDistance))
                {
                    applied.minDistance = source.minDistance;
                    applied.maxDistance = source.maxDistance;
                    mAudioEngine->SetEventMinMaxDistance(id, source.minDistance,
                                                         source.maxDistance);
                }
                for(const auto &[name, value]: source.parameters)
                {
                    const auto previous = applied.parameters.find(name);
                    if(created || previous == applied.parameters.end() ||
                       previous->second != value)
                    {
                        (void)mAudioEngine->SetEventParameter(id, name, value);
                        applied.parameters[name] = value;
                    }
                }
                if(source.is3D)
                {
                    place(emitter, entity, deltaTime);
                }

                if(created)
                {
                    if(!mAudioEngine->StartEvent(id))
                    {
                        stop();
                        return;
                    }
                    source.engineStarted = true;
                }
                applied.visited = true;

                const bool pause =
                    state.suspended || source.desired == AudioPlaybackState::Paused;
                if(applied.paused != pause)
                {
                    applied.paused = pause;
                    mAudioEngine->PauseEvent(id, pause);
                }
                else if(!pause && !created && !mAudioEngine->IsEventPlaying(id) &&
                        mAudioEngine->IsEventAtEnd(id))
                {
                    if(!source.loop)
                    {
                        stop();
                    }
                    else
                    {
                        // A loop only ends when its voice was taken: claim it again.
                        (void)mAudioEngine->StartEvent(id);
                    }
                }
            });

        // Entities that were destroyed, or lost the component or the transform.
        std::erase_if(state.sources, [&](auto &entry) {
            if(entry.second.visited)
            {
                return false;
            }
            state.Release(entry.second.emitter.instance);
            mRegistry->TryGetComponents<AudioSourceComponent>(
                entry.first, [](AudioSourceComponent &source) {
                    source.instance      = {};
                    source.engineStarted = false;
                });
            return true;
        });
    }

    void AudioSystem::followVoices(float deltaTime)
    {
        auto &state = *mController->mRuntime;
        std::vector<std::uint64_t> orphaned;
        for(auto &[id, voice]: state.voices)
        {
            if(!voice.attached)
            {
                continue;
            }
            const auto entity = mRegistry->Resolve(*voice.attached);
            if(!entity)
            {
                orphaned.push_back(id);
            }
            else if(mRegistry->HasComponent<TransformComponent>(*entity))
            {
                place(voice.emitter, *entity, deltaTime);
            }
        }
        for(const auto id: orphaned)
        {
            state.EndVoice(id);
        }
    }

    void AudioSystem::syncZones(const std::optional<Listener> &listener)
    {
        struct Active
        {
            fr::Entity         entity;
            AudioZoneComponent zone;
            float              weight;
        };

        auto &state = *mController->mRuntime;
        std::vector<Active> active;
        if(listener)
        {
            mRegistry->CreateMutation()->Each(
                [&](fr::Entity entity, AudioZoneComponent &zone, TransformComponent &) {
                    const float weight =
                        ZoneWeight(zone, TransformUtil::GetWorldPose(*mRegistry, entity),
                                   listener->position);
                    if(weight > 0.0f)
                    {
                        active.push_back({entity, zone, weight});
                    }
                });
        }
        std::ranges::stable_sort(active, [](const Active &a, const Active &b) {
            return a.zone.priority != b.zone.priority ? a.zone.priority > b.zone.priority
                                                      : a.weight > b.weight;
        });

        std::string snapshot;
        std::map<std::string, float, std::less<>> gains;
        float remaining = 1.0f;
        for(const auto &[entity, zone, weight]: active)
        {
            if(snapshot.empty())
            {
                snapshot = zone.snapshot;
            }
            if(!zone.reverbBus.empty())
            {
                // Higher priorities take their share first, so blends stay continuous.
                const float share = weight * remaining;
                remaining -= share;
                gains[zone.reverbBus] += share * DbToGain(zone.sendDb);
            }
        }

        if(snapshot != state.zoneSnapshot)
        {
            state.zoneSnapshot = snapshot;
            (void)mAudioEngine->ApplySnapshot(snapshot.empty() ? state.gameplaySnapshot
                                                               : snapshot);
        }

        std::map<std::string, float, std::less<>> sends;
        for(const auto &[bus, gain]: gains)
        {
            if(const float db = GainToDb(gain); db > kSilenceDb)
            {
                sends.emplace(bus, db);
            }
        }
        for(auto &[id, voice]: state.voices)
        {
            if(voice.emitter.spatial)
            {
                ApplySends(*mAudioEngine, voice.emitter, sends);
            }
        }
        for(auto &[entity, source]: state.sources)
        {
            ApplySends(*mAudioEngine, source.emitter,
                       source.emitter.spatial ? sends
                                              : std::map<std::string, float, std::less<>> {});
        }

        std::erase_if(state.ambiences, [&](const auto &entry) {
            const bool kept = std::ranges::any_of(active, [&](const Active &zone) {
                return zone.entity == entry.first &&
                       zone.zone.ambienceEvent == entry.second.eventPath &&
                       mRegistry->HandleOf(zone.entity) == entry.second.zone;
            });
            if(!kept)
            {
                state.Release(entry.second.instance);
            }
            return !kept;
        });
        for(const auto &[entity, zone, weight]: active)
        {
            if(zone.ambienceEvent.empty())
            {
                continue;
            }
            auto it = state.ambiences.find(entity);
            if(it == state.ambiences.end())
            {
                // Kept even when it cannot start, so an unknown event is reported only once.
                const auto instance = mAudioEngine->CreateEventInstance(zone.ambienceEvent);
                it = state.ambiences
                         .emplace(entity, detail::AudioAmbienceState {
                                              instance, mRegistry->HandleOf(entity),
                                              zone.ambienceEvent, weight})
                         .first;
                if(instance.IsValid())
                {
                    mAudioEngine->SetEventSpatialization(instance, false);
                    mAudioEngine->SetEventVolume(instance, weight);
                    (void)mAudioEngine->StartEvent(instance);
                    if(state.suspended)
                    {
                        mAudioEngine->PauseEvent(instance, true);
                    }
                }
            }
            else if(std::abs(it->second.volume - weight) > 0.01f ||
                    (weight == 1.0f && it->second.volume != 1.0f))
            {
                mAudioEngine->SetEventVolume(it->second.instance, it->second.volume = weight);
            }
        }
    }

    bool AudioSystem::isBlocked(const detail::AudioEmitter &emitter,
                                std::optional<fr::Entity> owner, const Listener &listener)
    {
        const fra::Vec3 toListener = listener.position - emitter.position;
        const float distance       = std::sqrt(fra::Dot(toListener, toListener));
        if(distance < 0.01f)
        {
            return false;
        }

        // Neither end is blocked by the body it belongs to.
        QueryFilter filter {.ignoreSensors = true};
        for(auto entity = owner.value_or(fr::NullEntity); entity != fr::NullEntity;
            entity      = mRegistry->GetParent(entity))
        {
            if(mRegistry->HasComponent<RigidBodyComponent>(entity))
            {
                filter.ignoreEntity = entity;
                break;
            }
        }

        const auto hit = mPhysics->Raycast(emitter.position, toListener / distance, distance, filter);
        if(!hit.hit)
        {
            return false;
        }
        for(auto entity = listener.entity; entity != fr::NullEntity;
            entity      = mRegistry->GetParent(entity))
        {
            if(hit.entityId == entity)
            {
                return false;
            }
        }
        return true;
    }

    void AudioSystem::traceOcclusion(const Listener &listener)
    {
        struct Traced
        {
            detail::AudioEmitter *emitter;
            std::optional<fr::Entity> owner;
        };

        auto &state = *mController->mRuntime;
        std::vector<Traced> emitters;
        for(auto &[id, voice]: state.voices)
        {
            if(voice.emitter.occludes)
            {
                emitters.push_back(
                    {&voice.emitter, voice.attached ? mRegistry->Resolve(*voice.attached)
                                                    : std::nullopt});
            }
        }
        for(auto &[entity, source]: state.sources)
        {
            if(source.emitter.occludes)
            {
                emitters.push_back({&source.emitter, entity});
            }
        }
        if(emitters.empty() || !mPhysics)
        {
            return;
        }

        std::size_t budget = kOcclusionRaysPerFrame;
        const auto trace   = [&](const Traced &traced) {
            traced.emitter->traced = true;
            mAudioEngine->SetEventOcclusion(
                traced.emitter->instance,
                isBlocked(*traced.emitter, traced.owner, listener) ? 1.0f : 0.0f);
            --budget;
        };
        // New sounds first: they must not start unmuffled behind a wall.
        for(const auto &traced: emitters)
        {
            if(budget > 0 && !traced.emitter->traced)
            {
                trace(traced);
            }
        }
        const std::size_t rounds = std::min(budget, emitters.size());
        for(std::size_t i = 0; i < rounds; ++i)
        {
            trace(emitters[mOcclusionCursor++ % emitters.size()]);
        }
    }

    void AudioSystem::PostUpdate(float deltaTime)
    {
        const bool playing = mSimulation->IsPlaying();

        if(!mWasPlaying && playing)
        {
            mController->StopPreview();
        }
        if(mWasPlaying && !playing)
        {
            mController->StopAllPlayback();
        }
        mWasPlaying = playing;

        if(!playing)
        {
            return;
        }

        suspend(!mSimulation->IsRunning());
        mAudioEngine->Update(deltaTime);
        // Before the queue: these beats are older than anything it starts.
        dispatchBeats();
        mController->mRuntime->Drain();

        const auto listener = syncListener(deltaTime);
        syncSources(deltaTime);
        followVoices(deltaTime);
        syncZones(listener);
        if(listener)
        {
            traceOcclusion(*listener);
        }
        mController->UpdateOneShots();
    }

} // namespace FRIGGA_NAMESPACE
