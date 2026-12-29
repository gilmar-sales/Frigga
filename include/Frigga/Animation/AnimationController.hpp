#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Animation/AnimGraphEvaluator.hpp"
#include "Frigga/Animation/AnimationLayer.hpp"
#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/ECS/Components/AnimatorComponent.hpp"

#include <Freya/Config.hpp>

#include <Freya/Asset/AnimGraph.hpp>
#include <Freya/Asset/AnimationClip.hpp>
#include <Freyr/Freyr.hpp>
#include <Skirnir/Logging/Logger.hpp>

#include <concepts>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    class AnimatorRef;

    /// Snapshot of what drives the base pose. Owns its strings, so it can be kept.
    struct FRI_API AnimatorStateInfo
    {
        /// Graph state (the target as soon as a transition starts) or clip name.
        std::string state;
        /// State or clip before the last change; empty before the first one.
        std::string previousState;
        /// Plays of the current state. Counts past 1 on graph loops, wraps on plain clips.
        float normalizedTime = 0.0f;
        /// Seconds into the state or clip, and the length of one play (0 when unknown).
        float elapsed     = 0.0f;
        float duration    = 0.0f;
        bool inTransition = false;
        bool playing      = false;
    };

    struct FRI_API OneShotOptions
    {
        /// Animation mask of the model; empty drives the whole body.
        std::string_view mask;
        float fadeIn  = 0.15f;
        float fadeOut = 0.15f;
        /// Must be positive.
        float speed = 1.0f;
    };

    /**
     * @brief Gameplay-facing animator API (Play / CrossFade / params).
     *
     * Mutates AnimatorComponent on entities and keeps per-entity playback
     * runtime (cross-fade + float/bool/trigger params) for AnimationSystem.
     *
     * Typical use during Play:
     * @code
     * controller->Play(fox, "Run");
     * controller->CrossFade(fox, "Idle", 0.2f);
     * controller->SetFloat(fox, "Speed", 1.4f);
     * controller->SetTrigger(fox, "Attack");
     * @endcode
     *
     * Call it from the main thread. A worker may call the parameter setters and the queries
     * while AnimationSystem is not running, as long as one thread handles a given entity.
     * Play, CrossFade, PlayLayer and PlayOneShot load assets and are main thread only.
     */
    class FRI_API AnimationController
    {
      public:
        struct FRI_API EntityRuntime
        {
            ParamMap<float> floats;
            ParamMap<bool>  bools;
            ParamMap<bool>  triggers;

            std::string fromClip;
            float       fromTimeSec        = 0.0f;
            bool        crossFading        = false;
            float       crossFadeDuration  = 0.0f;
            float       crossFadeElapsed   = 0.0f;

            /// Masked clip on top of the base animation.
            std::optional<AnimationLayer> layer;

            /// GoToState asked for before the graph was compiled.
            std::string pendingState;
            /// Names Play could not forward to the graph, so each is reported once.
            std::vector<std::string> rejectedPlays;

            std::optional<fra::AnimGraph> animGraph;
            /// Drives the transitions of animGraph; empty without one.
            AnimGraphEvaluator            evaluator;
            std::string                   graphFingerprint;
            /// FNV-1a content hash of the authored definition + model source.
            /// SyncAnimGraph skips the (allocating) full fingerprint while this is
            /// unchanged; the fingerprint stays authoritative on mismatch.
            std::uint64_t graphContentHash = 0;
        };

        /// A one-shot that ended by a gameplay call, waiting to be published.
        struct FRI_API EndedOneShot
        {
            fr::EntityHandle entity;
            std::string clip;
            bool interrupted = true;
        };

        AnimationController(const skr::Arc<fr::Registry> &registry,
                            const skr::Arc<AssetRegistry> &assets,
                            const skr::Arc<skr::Logger<AnimationController>> &logger = {});

        /// Cheap handle for one entity; its calls do nothing once the entity is gone.
        [[nodiscard]] AnimatorRef For(fr::Entity entity);

        /// Blend the anim graph to @p state, ignoring the authored transitions. False without a
        /// graph driving the entity or for an unknown state. Kept until the graph is compiled.
        bool GoToState(fr::Entity entity, std::string_view state);
        [[nodiscard]] AnimatorStateInfo GetStateInfo(fr::Entity entity) const;
        [[nodiscard]] bool IsInState(fr::Entity entity, std::string_view state) const;

        /**
         * @brief Play a clip once over the base animation, then fade out by itself.
         *
         * Uses the animation layer, so it replaces what PlayLayer put there. The end is
         * reported by AnimationEvents::OnOneShotEnd; StopLayer interrupts it.
         *
         * Returns false when the entity, clip (exact name) or mask does not exist, or the speed
         * is not positive.
         */
        bool PlayOneShot(fr::Entity entity, std::string_view clipName,
                         const OneShotOptions &options = {});

        /// Engine side: one-shots interrupted since the last call.
        [[nodiscard]] std::vector<EndedOneShot> TakeEndedOneShots();

        /// Snap or cross-fade to a clip by name (substring match allowed).
        /// While an anim graph drives the entity, @p clipName must name a state and is
        /// forwarded to GoToState (with its own blend time); otherwise returns false.
        bool Play(fr::Entity entity, std::string_view clipName, float crossFadeSeconds = 0.0f);

        /// Cross-fade to clip (convenience for Play with duration > 0).
        bool CrossFade(fr::Entity entity, std::string_view clipName,
                       float durationSeconds = 0.2f);

        /**
         * @brief Play a clip only on the joints of an animation mask, over the base animation.
         *
         * Play / CrossFade / anim graphs keep driving the other joints, so a character can throw
         * while walking. Masks are authored per model in the Editor (Animation → Masks). An active
         * layer is replaced; its clip cross-fades into the new one over @p fadeSeconds.
         * One-shots hold their last frame until StopLayer.
         *
         * Returns false when the entity, clip (exact name) or mask does not exist.
         */
        bool PlayLayer(fr::Entity entity, std::string_view clipName, std::string_view maskName,
                       float fadeSeconds = 0.15f, bool loop = false);
        /// Fade the layer out and remove it.
        void StopLayer(fr::Entity entity, float fadeSeconds = 0.15f);
        void SetLayerSpeed(fr::Entity entity, float speed);
        void SetLayerTime(fr::Entity entity, float timeSec);
        /// Active layer, or nullptr. Invalidated by the next PlayLayer / StopLayer / update.
        [[nodiscard]] const AnimationLayer *GetLayer(fr::Entity entity) const;

        void Stop(fr::Entity entity);
        void Pause(fr::Entity entity);
        void Resume(fr::Entity entity);

        void SetSpeed(fr::Entity entity, float speed);
        void SetLoop(fr::Entity entity, bool loop);
        void SetTime(fr::Entity entity, float timeSec);

        void SetFloat(fr::Entity entity, std::string_view name, float value);
        void SetBool(fr::Entity entity, std::string_view name, bool value);
        void SetTrigger(fr::Entity entity, std::string_view name);
        void ResetTrigger(fr::Entity entity, std::string_view name);

        [[nodiscard]] float GetFloat(fr::Entity entity, std::string_view name,
                                     float fallback = 0.0f) const;
        [[nodiscard]] bool GetBool(fr::Entity entity, std::string_view name,
                                   bool fallback = false) const;
        [[nodiscard]] bool ConsumeTrigger(fr::Entity entity, std::string_view name);

        [[nodiscard]] std::string_view GetState(fr::Entity entity) const;
        [[nodiscard]] bool IsPlaying(fr::Entity entity) const;
        [[nodiscard]] bool IsCrossFading(fr::Entity entity) const;

        [[nodiscard]] EntityRuntime *TryGetRuntime(fr::Entity entity);
        [[nodiscard]] const EntityRuntime *TryGetRuntime(fr::Entity entity) const;
        EntityRuntime &EnsureRuntime(fr::Entity entity);

        /// Drop runtime when the entity is destroyed / animator removed.
        void ClearRuntime(fr::Entity entity);

        /// Drop runtimes for entities that no longer have AnimatorComponent.
        void PruneMissingAnimators();

        /// Rebuild the compiled Freya graph when the authored definition changes.
        void SyncAnimGraph(fr::Entity entity, const AnimatorComponent &animator,
                           const ModelAsset &model);

        [[nodiscard]] fra::AnimGraph *TryGetAnimGraph(fr::Entity entity);

      private:
        [[nodiscard]] bool resolveClipName(fr::Entity entity, std::string_view requested,
                                           std::string &outClipName) const;
        bool playLayer(fr::Entity entity, std::string_view clipName, std::string_view maskName,
                       float fadeSeconds, bool loop, const OneShotOptions *oneShot);
        void releaseOneShot(fr::EntityHandle entity, AnimationLayer &layer);

        skr::Arc<fr::Registry> mRegistry;
        skr::Arc<AssetRegistry> mAssets;
        skr::Arc<skr::Logger<AnimationController>> mLogger;
        std::vector<EndedOneShot> mEndedOneShots;
        mutable std::mutex mRuntimesMutex;
        struct RuntimeSlot
        {
            /// Generation of the entity the runtime was created for. Entity ids are recycled
            /// (e.g. Stop re-creates the edit scene), so a runtime only belongs to the entity
            /// while the generation matches.
            fr::Generation generation = 0;
            std::unique_ptr<EntityRuntime> runtime;
        };

        /// Heap-stable runtimes so EachAsync can hold EntityRuntime* across map inserts.
        std::unordered_map<fr::Entity, RuntimeSlot> mRuntimes;

        friend class AnimatorRef;
    };

    /**
     * @brief One entity's animator, from AnimationController::For. Cheap to copy and keep.
     *
     * Every call is a no-op (false, empty) once the entity is destroyed, also after its id was
     * recycled. Same threading rules as the controller.
     */
    class FRI_API AnimatorRef
    {
      public:
        AnimatorRef() = default;
        AnimatorRef(AnimationController &controller, fr::EntityHandle entity)
            : mController(&controller), mEntity(entity)
        {
        }

        /// The entity is alive and has an Animator.
        [[nodiscard]] explicit operator bool() const
        {
            return alive() &&
                   mController->mRegistry->HasComponent<AnimatorComponent>(mEntity.entity);
        }

        [[nodiscard]] fr::EntityHandle Entity() const
        {
            return mEntity;
        }

        /// Float parameter; integers convert to float.
        template<typename T>
            requires(std::is_arithmetic_v<T> && !std::same_as<T, bool>)
        AnimatorRef Set(std::string_view name, T value) const
        {
            if(alive())
            {
                mController->SetFloat(mEntity.entity, name, static_cast<float>(value));
            }
            return *this;
        }

        /// Bool parameter; only an actual bool selects it.
        template<std::same_as<bool> T>
        AnimatorRef Set(std::string_view name, T value) const
        {
            if(alive())
            {
                mController->SetBool(mEntity.entity, name, value);
            }
            return *this;
        }

        AnimatorRef Trigger(std::string_view name) const
        {
            if(alive())
            {
                mController->SetTrigger(mEntity.entity, name);
            }
            return *this;
        }

        AnimatorRef ResetTrigger(std::string_view name) const
        {
            if(alive())
            {
                mController->ResetTrigger(mEntity.entity, name);
            }
            return *this;
        }

        bool Play(std::string_view clip, float crossFadeSeconds = 0.0f) const
        {
            return alive() && mController->Play(mEntity.entity, clip, crossFadeSeconds);
        }

        bool CrossFade(std::string_view clip, float durationSeconds = 0.2f) const
        {
            return alive() && mController->CrossFade(mEntity.entity, clip, durationSeconds);
        }

        bool GoToState(std::string_view state) const
        {
            return alive() && mController->GoToState(mEntity.entity, state);
        }

        bool PlayOneShot(std::string_view clip, const OneShotOptions &options = {}) const
        {
            return alive() && mController->PlayOneShot(mEntity.entity, clip, options);
        }

        bool PlayLayer(std::string_view clip, std::string_view mask, float fadeSeconds = 0.15f,
                       bool loop = false) const
        {
            return alive() && mController->PlayLayer(mEntity.entity, clip, mask, fadeSeconds, loop);
        }

        AnimatorRef StopLayer(float fadeSeconds = 0.15f) const
        {
            if(alive())
            {
                mController->StopLayer(mEntity.entity, fadeSeconds);
            }
            return *this;
        }

        [[nodiscard]] AnimatorStateInfo State() const
        {
            return alive() ? mController->GetStateInfo(mEntity.entity) : AnimatorStateInfo{};
        }

        [[nodiscard]] bool IsInState(std::string_view state) const
        {
            return alive() && mController->IsInState(mEntity.entity, state);
        }

      private:
        [[nodiscard]] bool alive() const
        {
            return mController != nullptr && mController->mRegistry->IsAlive(mEntity);
        }

        AnimationController *mController = nullptr;
        fr::EntityHandle mEntity{};
    };

} // namespace FRIGGA_NAMESPACE
