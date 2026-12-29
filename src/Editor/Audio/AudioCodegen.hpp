#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

/// `include/AudioEvents.hpp`: the project's event, bus, parameter and snapshot names as C++
/// constants, so gameplay code does not spell strings.
namespace editoraudio
{
    inline constexpr std::string_view kAudioHeaderRelativePath = "include/AudioEvents.hpp";

    struct AudioCodeInput
    {
        std::vector<std::string> events; ///< Paths, e.g. "event:/SFX/Gunshot".
        std::vector<std::string> buses;
        std::vector<std::string> parameters;
        std::vector<std::string> snapshots;
    };

    /// @p name as a PascalCase C++ identifier: accents folded, keywords and leading digits
    /// escaped.
    [[nodiscard]] std::string MakeIdentifier(std::string_view name);

    /// The same input, in any order, gives the same text.
    [[nodiscard]] std::string GenerateAudioHeader(AudioCodeInput input);

    enum class CodegenResult
    {
        Unchanged,
        Written,
        Failed,
    };

    /// Reads every bank and the mixer under @p resourcesRoot and writes the header of the
    /// project, only when its contents change. An unreadable file leaves the header alone.
    CodegenResult WriteAudioHeader(const std::filesystem::path &projectRoot,
                                   const std::filesystem::path &resourcesRoot,
                                   std::string *error = nullptr);
} // namespace editoraudio
