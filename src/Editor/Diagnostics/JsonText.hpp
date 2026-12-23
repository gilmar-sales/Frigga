#pragma once

#include <string>
#include <string_view>

/// Small helpers for the hand-written JSON of the Editor MCP protocol.
namespace diagnostics
{
    /// Escapes a string for use between JSON quotes, control characters included.
    [[nodiscard]] std::string JsonEscape(std::string_view value);

    /// The protocol sends one message per line, but embedded documents (scene snapshots, input
    /// maps) are pretty-printed. Raw line breaks are only whitespace in valid JSON, so they
    /// become spaces.
    [[nodiscard]] std::string ToSingleLine(std::string json);
} // namespace diagnostics
