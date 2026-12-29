#pragma once

#include <cstring>
#include <optional>
#include <string_view>
#include <type_traits>

/// Drag and drop of one animation clip, from the Animation Clips panel. The payload owns its
/// strings (ImGui copies the bytes), so a catalog reload during the drag is harmless: resolve
/// the model by path when it is dropped and check that the clip still exists.
struct AnimationClipDragPayload
{
    /// Model path relative to Resources/, null terminated.
    char modelPath[256]{};
    /// Clip name in that model, null terminated.
    char clipName[128]{};

    /// Empty when either string does not fit: the drag is refused rather than truncated.
    [[nodiscard]] static std::optional<AnimationClipDragPayload> Make(std::string_view model,
                                                                      std::string_view clip)
    {
        AnimationClipDragPayload payload;
        if(model.size() >= sizeof(payload.modelPath) || clip.size() >= sizeof(payload.clipName))
        {
            return std::nullopt;
        }
        std::memcpy(payload.modelPath, model.data(), model.size());
        std::memcpy(payload.clipName, clip.data(), clip.size());
        return payload;
    }
};

static_assert(std::is_trivially_copyable_v<AnimationClipDragPayload>);

inline constexpr const char *kAnimationClipDragPayloadId = "FRIGGA_ANIM_CLIP";
