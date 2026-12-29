#include <Frigga/Animation/AnimationEvents.hpp>

#include <algorithm>
#include <numeric>
#include <unordered_map>
#include <utility>
#include <variant>

namespace FRIGGA_NAMESPACE
{
    namespace detail
    {
        enum class SlotKind : std::uint8_t
        {
            Event,
            StateEnter,
            StateExit,
            OneShotEnd,
            ClipEnd
        };

        struct AnimationEventSlot
        {
            using Callback =
                std::variant<std::monostate, AnimationEvents::EventHandler,
                             AnimationEvents::StateHandler, AnimationEvents::OneShotHandler,
                             AnimationEvents::ClipEndHandler>;

            SlotKind kind = SlotKind::Event;
            fr::EntityHandle entity;
            bool anyEntity = false;
            /// Marker or state filter.
            std::string name;
            Callback callback;
            bool active = true;
            int running = 0;
        };

        struct AnimationEventHub
        {
            using SlotPtr  = std::shared_ptr<AnimationEventSlot>;
            using SlotList = std::vector<SlotPtr>;

            std::unordered_map<fr::Entity, SlotList> byEntity;
            SlotList anyEntity;
            std::size_t count     = 0;
            std::size_t nextSweep = 64;

            void Remove(const SlotPtr &slot)
            {
                if(!slot->active)
                {
                    return;
                }
                slot->active = false;
                --count;
                if(slot->anyEntity)
                {
                    std::erase(anyEntity, slot);
                }
                else if(const auto it = byEntity.find(slot->entity.entity); it != byEntity.end())
                {
                    std::erase(it->second, slot);
                    if(it->second.empty())
                    {
                        byEntity.erase(it);
                    }
                }
                if(slot->running == 0)
                {
                    // Destroyed last: its captures may hold tokens that come back here.
                    const auto doomed = std::exchange(slot->callback, {});
                }
            }

            void Sweep(const fr::Registry &registry)
            {
                SlotList dead;
                for(const auto &[entity, slots]: byEntity)
                {
                    for(const auto &slot: slots)
                    {
                        if(!registry.IsAlive(slot->entity))
                        {
                            dead.push_back(slot);
                        }
                    }
                }
                for(const auto &slot: dead)
                {
                    Remove(slot);
                }
                nextSweep = std::max<std::size_t>(64, count * 2);
            }

            [[nodiscard]] static AnimationSubscription Add(
                const std::shared_ptr<AnimationEventHub> &hub, SlotPtr slot)
            {
                if(slot->anyEntity)
                {
                    hub->anyEntity.push_back(slot);
                }
                else
                {
                    hub->byEntity[slot->entity.entity].push_back(slot);
                }
                ++hub->count;
                AnimationSubscription subscription;
                subscription.mHub  = hub;
                subscription.mSlot = slot;
                return subscription;
            }
        };

        namespace
        {
            template<typename Handler, typename Info>
            void Invoke(AnimationEventSlot &slot, const Info &info)
            {
                if(!slot.active)
                {
                    return;
                }
                struct Running
                {
                    AnimationEventSlot &slot;
                    explicit Running(AnimationEventSlot &s): slot(s)
                    {
                        ++slot.running;
                    }
                    ~Running()
                    {
                        if(--slot.running == 0 && !slot.active)
                        {
                            const auto doomed = std::exchange(slot.callback, {});
                        }
                    }
                } running(slot);
                if(auto *handler = std::get_if<Handler>(&slot.callback))
                {
                    (*handler)(info);
                }
            }
        } // namespace
    } // namespace detail

    AnimationSubscription &AnimationSubscription::operator=(AnimationSubscription &&other) noexcept
    {
        if(this != &other)
        {
            Reset();
            mHub  = std::move(other.mHub);
            mSlot = std::move(other.mSlot);
        }
        return *this;
    }

    AnimationSubscription::~AnimationSubscription()
    {
        Reset();
    }

    void AnimationSubscription::Reset()
    {
        const auto hub  = mHub.lock();
        const auto slot = mSlot.lock();
        mHub.reset();
        mSlot.reset();
        if(hub && slot)
        {
            hub->Remove(slot);
        }
    }

    AnimationSubscription::operator bool() const
    {
        const auto slot = mSlot.lock();
        return !mHub.expired() && slot && slot->active;
    }

    AnimationEvents::AnimationEvents(const skr::Arc<fr::Registry> &registry)
        : mRegistry(registry), mHub(std::make_shared<detail::AnimationEventHub>())
    {
    }

    AnimationEvents::~AnimationEvents() = default;

    namespace
    {
        [[nodiscard]] AnimationSubscription Subscribe(
            const std::shared_ptr<detail::AnimationEventHub> &hub, const fr::Registry &registry,
            detail::SlotKind kind, fr::Entity entity, std::string_view name,
            detail::AnimationEventSlot::Callback callback)
        {
            if(!registry.IsAlive(entity))
            {
                return {};
            }
            if(hub->count >= hub->nextSweep)
            {
                hub->Sweep(registry);
            }
            auto slot      = std::make_shared<detail::AnimationEventSlot>();
            slot->kind     = kind;
            slot->entity   = registry.HandleOf(entity);
            slot->name     = name;
            slot->callback = std::move(callback);
            return detail::AnimationEventHub::Add(hub, std::move(slot));
        }
    } // namespace

    AnimationSubscription AnimationEvents::OnEvent(fr::Entity entity, std::string_view name,
                                                   EventHandler handler)
    {
        return handler ? Subscribe(mHub, *mRegistry, detail::SlotKind::Event, entity, name,
                                   std::move(handler))
                       : AnimationSubscription{};
    }

    AnimationSubscription AnimationEvents::OnStateEnter(fr::Entity entity, std::string_view state,
                                                        StateHandler handler)
    {
        return handler ? Subscribe(mHub, *mRegistry, detail::SlotKind::StateEnter, entity, state,
                                   std::move(handler))
                       : AnimationSubscription{};
    }

    AnimationSubscription AnimationEvents::OnStateExit(fr::Entity entity, std::string_view state,
                                                       StateHandler handler)
    {
        return handler ? Subscribe(mHub, *mRegistry, detail::SlotKind::StateExit, entity, state,
                                   std::move(handler))
                       : AnimationSubscription{};
    }

    AnimationSubscription AnimationEvents::OnOneShotEnd(fr::Entity entity, OneShotHandler handler)
    {
        return handler ? Subscribe(mHub, *mRegistry, detail::SlotKind::OneShotEnd, entity, {},
                                   std::move(handler))
                       : AnimationSubscription{};
    }

    AnimationSubscription AnimationEvents::OnClipEnd(fr::Entity entity, ClipEndHandler handler)
    {
        return handler ? Subscribe(mHub, *mRegistry, detail::SlotKind::ClipEnd, entity, {},
                                   std::move(handler))
                       : AnimationSubscription{};
    }

    AnimationSubscription AnimationEvents::OnEvent(std::string_view name, EventHandler handler)
    {
        if(!handler)
        {
            return {};
        }
        auto slot       = std::make_shared<detail::AnimationEventSlot>();
        slot->anyEntity = true;
        slot->name      = name;
        slot->callback  = std::move(handler);
        return detail::AnimationEventHub::Add(mHub, std::move(slot));
    }

    std::size_t AnimationEvents::SubscriptionCount() const
    {
        return mHub->count;
    }

    void AnimationEvents::QueueEvent(fr::EntityHandle entity, std::string_view name, float timeSec,
                                     std::string_view clip)
    {
        mQueued.push_back({.kind    = Kind::Event,
                           .entity  = entity,
                           .name    = std::string(name),
                           .other   = std::string(clip),
                           .timeSec = timeSec});
    }

    void AnimationEvents::QueueStateChange(fr::EntityHandle entity, std::string_view from,
                                           std::string_view to)
    {
        mQueued.push_back({.kind   = Kind::StateChange,
                           .entity = entity,
                           .name   = std::string(to),
                           .other  = std::string(from)});
    }

    void AnimationEvents::QueueOneShotEnd(fr::EntityHandle entity, std::string_view clip,
                                          bool interrupted)
    {
        mQueued.push_back({.kind        = Kind::OneShotEnd,
                           .entity      = entity,
                           .name        = std::string(clip),
                           .other       = {},
                           .interrupted = interrupted});
    }

    void AnimationEvents::QueueClipEnd(fr::EntityHandle entity, std::string_view clip)
    {
        mQueued.push_back(
            {.kind = Kind::ClipEnd, .entity = entity, .name = std::string(clip), .other = {}});
    }

    void AnimationEvents::Publish(bool deliverHandlers)
    {
        mFrame.clear();
        mByEntity.clear();
        if(!deliverHandlers)
        {
            mQueued.clear();
            return;
        }
        if(mQueued.empty())
        {
            return;
        }

        // Handlers may queue more; that goes to the next Publish.
        mFrame.swap(mQueued);
        mByEntity.resize(mFrame.size());
        std::iota(mByEntity.begin(), mByEntity.end(), 0u);
        std::ranges::stable_sort(mByEntity, {},
                                 [this](std::uint32_t i) { return mFrame[i].entity.entity; });

        for(const auto &record: mFrame)
        {
            if(mHub->count == 0)
            {
                break;
            }
            deliver(record);
        }
    }

    void AnimationEvents::deliver(const Record &record)
    {
        using detail::SlotKind;

        const auto run = [&](SlotKind kind, std::string_view filter, auto &&invoke) {
            detail::AnimationEventHub::SlotList matches;
            detail::AnimationEventHub::SlotList dead;
            const auto collect = [&](const detail::AnimationEventHub::SlotList &slots) {
                for(const auto &slot: slots)
                {
                    if(!slot->anyEntity && slot->entity.generation != record.entity.generation)
                    {
                        if(!mRegistry->IsAlive(slot->entity))
                        {
                            dead.push_back(slot);
                        }
                    }
                    else if(slot->kind == kind && slot->name == filter)
                    {
                        matches.push_back(slot);
                    }
                }
            };
            if(const auto it = mHub->byEntity.find(record.entity.entity);
               it != mHub->byEntity.end())
            {
                collect(it->second);
            }
            collect(mHub->anyEntity);
            for(const auto &slot: dead)
            {
                mHub->Remove(slot);
            }
            for(const auto &slot: matches)
            {
                // An earlier handler may have destroyed the entity.
                if(!mRegistry->IsAlive(record.entity))
                {
                    return;
                }
                invoke(*slot);
            }
        };

        const fr::Entity entity = record.entity.entity;
        switch(record.kind)
        {
        case Kind::Event:
            run(SlotKind::Event, record.name, [&](detail::AnimationEventSlot &slot) {
                detail::Invoke<EventHandler>(slot, AnimationEventInfo{.entity  = entity,
                                                                      .name    = record.name,
                                                                      .timeSec = record.timeSec,
                                                                      .clip    = record.other});
            });
            break;
        case Kind::StateChange:
            run(SlotKind::StateExit, record.other, [&](detail::AnimationEventSlot &slot) {
                detail::Invoke<StateHandler>(slot, AnimationStateEvent{.entity = entity,
                                                                       .state  = record.other,
                                                                       .other  = record.name});
            });
            run(SlotKind::StateEnter, record.name, [&](detail::AnimationEventSlot &slot) {
                detail::Invoke<StateHandler>(slot, AnimationStateEvent{.entity = entity,
                                                                       .state  = record.name,
                                                                       .other  = record.other});
            });
            break;
        case Kind::OneShotEnd:
            run(SlotKind::OneShotEnd, {}, [&](detail::AnimationEventSlot &slot) {
                detail::Invoke<OneShotHandler>(slot, OneShotEnd{.entity      = entity,
                                                                .clip        = record.name,
                                                                .interrupted = record.interrupted});
            });
            break;
        case Kind::ClipEnd:
            run(SlotKind::ClipEnd, {}, [&](detail::AnimationEventSlot &slot) {
                detail::Invoke<ClipEndHandler>(slot,
                                               ClipEnd{.entity = entity, .clip = record.name});
            });
            break;
        }
    }

    bool AnimationEvents::polled(fr::Entity entity, std::string_view name, Kind kind) const
    {
        const auto byEntity = [this](std::uint32_t i) { return mFrame[i].entity.entity; };
        const auto range    = std::ranges::equal_range(mByEntity, entity, {}, byEntity);
        return std::ranges::any_of(range, [&](std::uint32_t i) {
            const auto &record = mFrame[i];
            return record.kind == kind && record.name == name &&
                   record.entity.generation == mRegistry->GetGeneration(entity);
        });
    }

    bool AnimationEvents::WasEventFired(fr::Entity entity, std::string_view name) const
    {
        return polled(entity, name, Kind::Event);
    }

    bool AnimationEvents::WasStateEntered(fr::Entity entity, std::string_view state) const
    {
        return polled(entity, state, Kind::StateChange);
    }

} // namespace FRIGGA_NAMESPACE
