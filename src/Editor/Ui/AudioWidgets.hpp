#pragma once

#include <imgui.h>

#include <span>
#include <string>

/// Small controls shared by the audio panels.
namespace EditorAudioUi
{
    inline constexpr const char *kClipsDragId = "FRIGGA_AUDIO_CLIPS"; ///< Paths, one per line.
    inline constexpr const char *kEventDragId = "FRIGGA_AUDIO_EVENT";

    bool InputText(const char *label, std::string &value, const char *hint = "",
                   ImGuiInputTextFlags flags = 0);

    /// A combo with a search box. True when another option was chosen.
    bool SearchCombo(const char *label, std::string &value, std::span<const std::string> options,
                     const char *empty = "(none)");

    /// Plain-words explanation of the previous item.
    void Help(const char *text);

    /// True when @p name matches @p filter, ignoring case.
    [[nodiscard]] bool Matches(const std::string &name, const std::string &filter);
} // namespace EditorAudioUi
