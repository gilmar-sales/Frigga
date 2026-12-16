#pragma once

#include <Frigga/Macro.hpp>

#include <cstddef>
#include <format>

namespace FRIGGA_NAMESPACE
{
    // Freya retains stages and exposes replace/insert but no removal. Keep a stable name
    // per position, even across project changes and user-facing effect renames.
    template<typename Slots, typename Component, typename Install>
    auto &ResolvePostProcessSlot(Slots &slots, std::size_t index, const Component &component,
                                 Install install)
    {
        if(index == slots.size())
        {
            slots.emplace_back();
        }
        auto &slot = slots[index];
        if(!slot.effect || slot.kind != component.kind || slot.fragment != component.fragment)
        {
            if(slot.effect)
            {
                slot.effect->SetEnabled(false);
            }
            slot.effect   = install(std::format("Frigga.PostProcess.{}", index));
            slot.kind     = component.kind;
            slot.fragment = component.fragment;
            slot.masks.clear();
        }
        if(slot.effect)
        {
            slot.effect->SetEnabled(component.enabled);
        }
        return slot;
    }

    template<typename Slots>
    void DisableUnusedPasses(Slots &slots, std::size_t used)
    {
        for(auto i = used; i < slots.size(); ++i)
        {
            if(slots[i].effect)
            {
                slots[i].effect->SetEnabled(false);
            }
        }
    }
} // namespace FRIGGA_NAMESPACE
