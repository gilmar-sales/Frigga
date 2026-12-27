#pragma once

#include <Frigga/Export.hpp>
#include <Frigga/Macro.hpp>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    /// Scene sidecars hold the bulky terrain payload beside a scene JSON. Save writes
    /// "<sceneStem>.<16 lowercase hex>.fgterrain" into the scene's folder and the terrain names
    /// it in its "file" key. The hex is the 64-bit FNV-1a hash of the encoded bytes, so saving an
    /// unchanged terrain keeps its name.

    /// The sidecar file name for a scene called @p sceneStem whose encoded payload is @p bytes.
    FRI_API std::string SceneSidecarFileName(std::string_view sceneStem,
                                             std::span<const std::byte> bytes);

    /// True when @p fileName is exactly "<sceneStem>.<16 lowercase hex>.fgterrain".
    FRI_API bool IsSceneSidecarFileName(std::string_view fileName, std::string_view sceneStem);

    /// True for a plain file name: non-empty, no path separators, no drive letter, no "..", and
    /// it ends in ".fgterrain". A scene may only name a sidecar this way, so the file always
    /// lives in the scene's own folder.
    FRI_API bool IsPlainSceneSidecarName(std::string_view fileName);

    /// The plain sidecar names quoted in a scene's JSON text. A text search, so it may report a
    /// name that is not a real reference, which only keeps a file longer than needed.
    FRI_API std::vector<std::string> SceneSidecarReferences(std::string_view sceneJson);
} // namespace FRIGGA_NAMESPACE
