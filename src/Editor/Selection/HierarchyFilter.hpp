#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

/// Search and ordering of the Hierarchy panel (no ImGui, no ECS).
namespace EditorHierarchy
{
    /// Lower case for ASCII and the accented Latin-1 letters ("Árvore" finds "árvore").
    [[nodiscard]] inline std::string FoldCase(std::string_view text)
    {
        std::string result(text);
        for(std::size_t i = 0; i < result.size(); ++i)
        {
            const auto byte = static_cast<unsigned char>(result[i]);
            if(byte >= 'A' && byte <= 'Z')
            {
                result[i] = static_cast<char>(byte + 0x20);
            }
            else if(byte == 0xC3 && i + 1 < result.size())
            {
                // U+00C0..U+00DE, except the multiplication sign (U+00D7).
                const auto next = static_cast<unsigned char>(result[++i]);
                if(next >= 0x80 && next <= 0x9E && next != 0x97)
                {
                    result[i] = static_cast<char>(next + 0x20);
                }
            }
        }
        return result;
    }

    /// Type names are compared without case or separators: "Rigid Body" is "rigidbody".
    [[nodiscard]] inline std::string TypeKey(std::string_view name)
    {
        std::string key = FoldCase(name);
        std::erase_if(key, [](char c) { return c == ' ' || c == '_' || c == '-'; });
        return key;
    }

    /// "rock t:light t:camera": the name contains every word and the entity has one of the types.
    struct Filter
    {
        std::vector<std::string> words;
        std::vector<std::string> types;

        [[nodiscard]] static Filter Parse(std::string_view query)
        {
            Filter filter;
            for(const auto token: Tokens(query))
            {
                if(token.starts_with("t:") || token.starts_with("T:"))
                {
                    if(auto type = TypeKey(token.substr(2)); !type.empty())
                    {
                        filter.types.push_back(std::move(type));
                    }
                }
                else
                {
                    filter.words.push_back(FoldCase(token));
                }
            }
            return filter;
        }

        [[nodiscard]] bool Empty() const
        {
            return words.empty() && types.empty();
        }

        [[nodiscard]] bool MatchesName(std::string_view name) const
        {
            const std::string folded = FoldCase(name);
            return std::ranges::all_of(
                words, [&](const std::string &word) { return folded.contains(word); });
        }

        /// A complete name from @p knownTypes matches only itself ("health" is not "healthbar").
        /// Anything else matches by prefix, so results already show up while typing. Both lists
        /// hold TypeKey values.
        [[nodiscard]] bool MatchesTypes(const std::vector<std::string> &entityTypes,
                                        const std::vector<std::string> &knownTypes = {}) const
        {
            return types.empty() || std::ranges::any_of(types, [&](const std::string &type) {
                       if(std::ranges::contains(knownTypes, type))
                       {
                           return std::ranges::contains(entityTypes, type);
                       }
                       return std::ranges::any_of(entityTypes, [&](const std::string &candidate) {
                           return candidate.starts_with(type);
                       });
                   });
        }

        /// Whether the query contains exactly this type.
        [[nodiscard]] bool HasType(std::string_view type) const
        {
            return std::ranges::contains(types, TypeKey(type));
        }

        /// Adds or removes "t:type", keeping the rest of the query.
        [[nodiscard]] static std::string ToggleType(std::string_view query, std::string_view type)
        {
            const std::string key = TypeKey(type);
            std::string result;
            bool removed      = false;
            const auto append = [&](std::string_view token) {
                if(!result.empty())
                {
                    result += ' ';
                }
                result += token;
            };
            for(const auto token: Tokens(query))
            {
                if((token.starts_with("t:") || token.starts_with("T:")) &&
                   TypeKey(token.substr(2)) == key)
                {
                    removed = true;
                    continue;
                }
                append(token);
            }
            if(!removed)
            {
                append("t:" + key);
            }
            return result;
        }

      private:
        [[nodiscard]] static std::vector<std::string_view> Tokens(std::string_view query)
        {
            std::vector<std::string_view> tokens;
            while(true)
            {
                const auto begin = query.find_first_not_of(" \t");
                if(begin == std::string_view::npos)
                {
                    return tokens;
                }
                query.remove_prefix(begin);
                const auto end = std::min(query.find_first_of(" \t"), query.size());
                tokens.push_back(query.substr(0, end));
                query.remove_prefix(end);
            }
        }
    };

    /// Orders names as people do: "Rock 2" before "Rock 10". Expects FoldCase'd names.
    [[nodiscard]] inline bool NaturalLess(std::string_view a, std::string_view b)
    {
        const auto isDigit = [](char c) { return c >= '0' && c <= '9'; };
        const auto number  = [&](std::string_view &text) {
            const auto length = static_cast<std::size_t>(
                std::ranges::find_if_not(text, isDigit) - text.begin());
            auto digits = text.substr(0, length);
            text.remove_prefix(length);
            digits.remove_prefix(std::min(digits.find_first_not_of('0'), digits.size()));
            return digits;
        };
        while(!a.empty() && !b.empty())
        {
            if(isDigit(a.front()) && isDigit(b.front()))
            {
                const auto left  = number(a);
                const auto right = number(b);
                if(left.size() != right.size())
                {
                    return left.size() < right.size();
                }
                if(left != right)
                {
                    return left < right;
                }
                continue;
            }
            if(a.front() != b.front())
            {
                return static_cast<unsigned char>(a.front()) <
                       static_cast<unsigned char>(b.front());
            }
            a.remove_prefix(1);
            b.remove_prefix(1);
        }
        return a.empty() && !b.empty();
    }
} // namespace EditorHierarchy
