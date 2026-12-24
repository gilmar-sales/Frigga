#pragma once

#include <Freyr/Freyr.hpp>

#include <algorithm>
#include <cstddef>
#include <unordered_set>
#include <vector>

/// Entities selected in the Editor. One of them is active (the last one picked): panels that show
/// a single entity use Get(), while operations on the whole selection use Items() or Roots().
class SelectionContext
{
  public:
    static constexpr fr::Entity Invalid = static_cast<fr::Entity>(-1);

    [[nodiscard]] bool HasSelection() const
    {
        return !mItems.empty();
    }

    /// The active entity, or Invalid.
    [[nodiscard]] fr::Entity Get() const
    {
        return mItems.empty() ? Invalid : mItems.back();
    }

    /// Every selected entity in the order picked; the active one is last.
    [[nodiscard]] const std::vector<fr::Entity> &Items() const
    {
        return mItems;
    }

    [[nodiscard]] std::size_t Count() const
    {
        return mItems.size();
    }

    [[nodiscard]] bool Contains(fr::Entity entity) const
    {
        return mLookup.contains(entity);
    }

    /// Replaces the selection.
    void Select(fr::Entity entity)
    {
        Clear();
        Add(entity);
    }

    /// Adds to the selection and makes the entity active, also when already selected.
    void Add(fr::Entity entity)
    {
        if(entity == Invalid)
        {
            return;
        }
        if(!mLookup.insert(entity).second)
        {
            std::erase(mItems, entity);
        }
        mItems.push_back(entity);
    }

    void Toggle(fr::Entity entity)
    {
        if(mLookup.erase(entity) > 0)
        {
            std::erase(mItems, entity);
        }
        else
        {
            Add(entity);
        }
    }

    void Clear()
    {
        mItems.clear();
        mLookup.clear();
    }

    /// Drops the entities for which @p keep is false.
    template <typename Predicate>
    void Retain(Predicate keep)
    {
        std::erase_if(mItems, [&](fr::Entity entity) {
            const bool drop = !keep(entity);
            if(drop)
            {
                mLookup.erase(entity);
            }
            return drop;
        });
    }

    /// Live selected entities without a selected ancestor. Moving, copying or deleting these
    /// covers the others, which would otherwise be affected twice.
    [[nodiscard]] std::vector<fr::Entity> Roots(fr::Registry &registry) const
    {
        std::vector<fr::Entity> roots;
        for(const auto entity: mItems)
        {
            if(!registry.IsAlive(entity))
            {
                continue;
            }
            auto ancestor = registry.GetParent(entity);
            while(ancestor != fr::NullEntity && !Contains(ancestor))
            {
                ancestor = registry.GetParent(ancestor);
            }
            if(ancestor == fr::NullEntity)
            {
                roots.push_back(entity);
            }
        }
        return roots;
    }

    /// Asks the Editor viewport to frame the selection. @p frame is ImGui::GetFrameCount().
    void RequestFocus(int frame)
    {
        mFocusFrame = frame;
    }

    /// True once per request. A request made while no viewport was updating (other workflows)
    /// expires instead of moving the camera later.
    [[nodiscard]] bool ConsumeFocusRequest(int frame)
    {
        const bool pending = mFocusFrame >= 0 && frame - mFocusFrame <= 2;
        mFocusFrame        = -1;
        return pending;
    }

  private:
    std::vector<fr::Entity> mItems;
    std::unordered_set<fr::Entity> mLookup;
    int mFocusFrame = -1;
};
