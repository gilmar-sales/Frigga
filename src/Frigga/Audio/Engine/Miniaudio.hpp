#pragma once

// Declarations only; MiniaudioImpl.cpp holds the implementation.
#include "miniaudio.h"

#include <cstdint>

namespace FRIGGA_NAMESPACE::mix
{

    /// Engine time in PCM frames that never comes.
    inline constexpr std::uint64_t kNever = ~std::uint64_t {0};

    /// What miniaudio hands back to a node or data source callback: the base it knows about
    /// followed by the object that owns it.
    template <typename Base, typename Owner>
    struct Hook
    {
        Base   base {};
        Owner *self = nullptr;

        [[nodiscard]] static Owner &From(void *pointer)
        {
            return *static_cast<Hook *>(pointer)->self;
        }
    };

} // namespace FRIGGA_NAMESPACE::mix
