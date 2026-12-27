#pragma once

#include <Frigga/Export.hpp>

#include <Frigga/Macro.hpp>

#include <string>
#include <string_view>

namespace FRIGGA_NAMESPACE
{
    /// Format minified JSON (e.g. simdjson::to_json output) with newlines and
    /// indentation so project files stay human-readable. Values, key order and
    /// string contents are preserved byte-for-byte; only whitespace outside of
    /// strings is added. Invalid JSON is returned unchanged.
    ///
    /// Layout: objects and arrays that contain objects or arrays are one member
    /// per line. An array holding only scalars is written on one line with ", "
    /// separators, e.g. `"position": [1.0, 2.0, 3.0]`. Empty containers are
    /// written as `{}` / `[]`. Brackets, braces and commas inside strings do not
    /// affect the layout.
    [[nodiscard]] FRI_API std::string PrettifyJson(std::string_view minified, int indentStep = 2);

} // namespace FRIGGA_NAMESPACE
