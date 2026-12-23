#include "JsonText.hpp"

#include <algorithm>
#include <format>

namespace diagnostics
{
    std::string JsonEscape(std::string_view value)
    {
        std::string result;
        result.reserve(value.size() + 2);
        for(const char ch : value)
        {
            switch(ch)
            {
            case '"':
                result += "\\\"";
                break;
            case '\\':
                result += "\\\\";
                break;
            case '\n':
                result += "\\n";
                break;
            case '\r':
                result += "\\r";
                break;
            case '\t':
                result += "\\t";
                break;
            default:
                if(static_cast<unsigned char>(ch) < 0x20)
                {
                    result += std::format("\\u{:04x}", static_cast<unsigned>(ch));
                }
                else
                {
                    result += ch;
                }
                break;
            }
        }
        return result;
    }

    std::string ToSingleLine(std::string json)
    {
        std::ranges::replace_if(json, [](char ch) { return ch == '\n' || ch == '\r'; }, ' ');
        return json;
    }
} // namespace diagnostics
