#pragma once

#include <Frigga/Export.hpp>

#include <Freyr/Freyr.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    namespace detail
    {
        struct AnimationEventHub;
        struct AnimationEventSlot;
    } // namespace detail

    /// Views are valid only during the handler call.
    struct FRI_API AnimationEventInfo
    {
        fr::Entity entity = fr::NullEntity;
        std::string_view name;
        /// Marker time inside the clip.
        float timeSec = 0.0f;
        std::string_view clip;
    };

    /// A state of the graph was entered or left. Views are valid only during the handler call.
    struct FRI_API AnimationStateEvent
    {
        fr::Entity entity = fr::NullEntity;
        /// The state entered (OnStateEnter) or left (OnStateExit).
        std::string_view state;
        /// The state on the other side of the transition.
        std::string_view other;
    };

    struct FRI_API OneShotEnd
    {
        fr::Entity entity = fr::NullEntity;
        std::string_view clip;
        /// Replaced or stopped before the clip reached its end.
        bool interrupted = false;
    };

    struct FRI_API ClipEnd
    {
        fr::Entity entity = fr::NullEntity;
        std::string_view clip;
    };

    /**
     * @brief Move-only token of a subscription; destroying it unsubscribes.
     *
     * Once it is gone the service holds no copy of the handler (a handler that is running is
     * destroyed as soon as it returns), so a module can be unloaded. Safe to destroy during a
     * dispatch and after the service. Main thread only.
     */
    class FRI_API AnimationSubscription
    {
      public:
        AnimationSubscription()                                       = default;
        AnimationSubscription(AnimationSubscription &&other) noexcept = default;
        AnimationSubscription &operator=(AnimationSubscription &&other) noexcept;
        ~AnimationSubscription();

        void Reset();

        /// False when empty, reset, or the service or the bound entity is gone and was pruned.
        [[nodiscard]] explicit operator bool() const;

      private:
        friend class AnimationEvents;
        friend struct detail::AnimationEventHub;

        std::weak_ptr<detail::AnimationEventHub> mHub;
        std::weak_ptr<detail::AnimationEventSlot> mSlot;
    };

    /**
     * @brief Clip markers, graph state changes and clip ends for gameplay code.
     *
     * AnimationSystem queues them while frame workers run and publishes once per frame on the
     * main thread. Nothing is delivered or recorded outside Play, so the Edit mode preview never
     * runs gameplay handlers. AnimatorComponent::routeClipEvents only mutes the
     * AnimationEventRouter (audio), not this service.
     *
     * Subscribe on the main thread. A handler bound to an entity dies with it: ids are recycled,
     * so the generation is compared too. A handler added during a dispatch receives the events
     * that follow the one being delivered.
     */
    class FRI_API AnimationEvents
    {
      public:
        using EventHandler   = std::function<void(const AnimationEventInfo &)>;
        using StateHandler   = std::function<void(const AnimationStateEvent &)>;
        using OneShotHandler = std::function<void(const OneShotEnd &)>;
        using ClipEndHandler = std::function<void(const ClipEnd &)>;

        explicit AnimationEvents(const skr::Arc<fr::Registry> &registry);
        ~AnimationEvents();

        AnimationEvents(const AnimationEvents &)            = delete;
        AnimationEvents &operator=(const AnimationEvents &) = delete;

        /// Marker @p name on @p entity. Empty token when the entity is dead.
        [[nodiscard]] AnimationSubscription OnEvent(fr::Entity entity, std::string_view name,
                                                    EventHandler handler);
        /// Marker @p name on any entity.
        [[nodiscard]] AnimationSubscription OnEvent(std::string_view name, EventHandler handler);
        [[nodiscard]] AnimationSubscription OnStateEnter(fr::Entity entity, std::string_view state,
                                                         StateHandler handler);
        [[nodiscard]] AnimationSubscription OnStateExit(fr::Entity entity, std::string_view state,
                                                        StateHandler handler);
        [[nodiscard]] AnimationSubscription OnOneShotEnd(fr::Entity entity, OneShotHandler handler);
        /// A non-looping base clip reached its end. Graph states do not report this.
        [[nodiscard]] AnimationSubscription OnClipEnd(fr::Entity entity, ClipEndHandler handler);

        /// Whether the last Publish carried this marker. Safe from worker threads.
        [[nodiscard]] bool WasEventFired(fr::Entity entity, std::string_view name) const;
        /// Whether the last Publish carried a transition into @p state. Safe from worker threads.
        [[nodiscard]] bool WasStateEntered(fr::Entity entity, std::string_view state) const;

        /// Engine side, main thread.
        void QueueEvent(fr::EntityHandle entity, std::string_view name, float timeSec,
                        std::string_view clip);
        void QueueStateChange(fr::EntityHandle entity, std::string_view from, std::string_view to);
        void QueueOneShotEnd(fr::EntityHandle entity, std::string_view clip, bool interrupted);
        void QueueClipEnd(fr::EntityHandle entity, std::string_view clip);
        /// Replaces the polled frame with the queued one and, with @p deliver, calls the
        /// handlers in queue order. Without it the queued items are discarded.
        void Publish(bool deliver);

        /// Live subscriptions, including dead-entity ones not pruned yet.
        [[nodiscard]] std::size_t SubscriptionCount() const;

      private:
        enum class Kind : std::uint8_t
        {
            Event,
            StateChange,
            OneShotEnd,
            ClipEnd
        };

        struct FRI_API Record
        {
            Kind kind = Kind::Event;
            fr::EntityHandle entity;
            /// Marker, entered state or clip.
            std::string name;
            /// Clip of a marker, or the state left.
            std::string other;
            float timeSec    = 0.0f;
            bool interrupted = false;
        };

        [[nodiscard]] bool polled(fr::Entity entity, std::string_view name, Kind kind) const;
        void deliver(const Record &record);

        skr::Arc<fr::Registry> mRegistry;
        std::shared_ptr<detail::AnimationEventHub> mHub;
        std::vector<Record> mQueued;
        std::vector<Record> mFrame;
        /// Indices into mFrame sorted by entity, for polling.
        std::vector<std::uint32_t> mByEntity;
    };

} // namespace FRIGGA_NAMESPACE
