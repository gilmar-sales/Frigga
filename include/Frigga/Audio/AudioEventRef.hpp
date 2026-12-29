#pragma once

#include <Frigga/Export.hpp>

#include <string_view>

namespace FRIGGA_NAMESPACE
{

    /// A named event, for constants such as the generated `Audio::SFX::Gunshot`. It only views
    /// the characters, so build it from literals. Everything that takes a path accepts it.
    struct AudioEventRef
    {
        std::string_view path;

        constexpr AudioEventRef() = default;
        constexpr explicit AudioEventRef(std::string_view eventPath): path(eventPath) {}

        constexpr operator std::string_view() const
        {
            return path;
        }

        constexpr bool operator==(const AudioEventRef &) const = default;
    };

} // namespace FRIGGA_NAMESPACE
