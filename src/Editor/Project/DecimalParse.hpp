#pragma once

#include <charconv>
#include <string_view>

namespace fg::parse
{
    /// Parses a whole decimal integer (leading blanks allowed, optional '-').
    /// Returns false on malformed, trailing-garbage or out-of-range input and
    /// leaves @p out untouched. Never throws, so callers need no try/catch.
    [[nodiscard]] inline bool ParseDecimalInt(std::string_view text, int &out)
    {
        while(!text.empty() && (text.front() == ' ' || text.front() == '\t'))
        {
            text.remove_prefix(1);
        }

        int value           = 0;
        const char *const first = text.data();
        const char *const last  = first + text.size();
        const auto [ptr, ec]    = std::from_chars(first, last, value);
        if(ec != std::errc{} || ptr != last)
        {
            return false;
        }

        out = value;
        return true;
    }
} // namespace fg::parse
