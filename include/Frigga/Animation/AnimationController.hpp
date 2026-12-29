#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Animation/AnimGraphEvaluator.hpp"
#include "Frigga/Animation/AnimationLayer.hpp"
#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/ECS/Components/AnimatorComponent.hpp"

#include <Freya/Config.hpp>
#include <Freya/Asset/AnimationClip.hpp>
#include <Freya/Asset/AnimGraph.hpp>
#include <Freyr/Freyr.hpp>

#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace FRIGGA_NAMESPACE
{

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

            std::optional<fra::AnimGraph> animGraph;
            /// Drives the transitions of animGraph; empty without one.
            AnimGraphEvaluator            evaluator;
            std::string                   graphFingerprint;
            /// FNV-1a content hash of the authored definition + model source.
            /// SyncAnimGraph skips the (allocating) full fingerprint while this is
            /// unchanged; the fingerprint stays authoritative on mismatch.
            std::uint64_t graphContentHash = 0;
        };

        AnimationController(const skr::Arc<fr::Registry> &registry,
                            const skr::Arc<AssetRegistry> &assets);

        /// Snap or cross-fade to a clip by name (substring match allowed).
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

        skr::Arc<fr::Registry> mRegistry;
        skr::Arc<AssetRegistry> mAssets;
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
    };

} // namespace FRIGGA_NAMESPACE
