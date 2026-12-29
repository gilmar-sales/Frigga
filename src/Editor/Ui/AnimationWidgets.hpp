#pragma once

#include "AnimationClipDrag.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/ECS/Components/AnimatorComponent.hpp"

#include <Freya/Asset/AnimationClip.hpp>
#include <Freya/Config.hpp>
#include <Freyr/Freyr.hpp>

#include <optional>
#include <string>
#include <string_view>

/// Pieces shared by the panels of the Animation workflow.
namespace AnimationUi
{
    // --- Models, clips and animators ------------------------------------------------------------

    /// The clip AnimationSystem plays for @p name: exact name, then substring, then the first one.
    /// Null only when the model has no clips.
    [[nodiscard]] const fra::AnimationClip *ResolveClip(const fg::ModelAsset &model,
                                                        std::string_view name);

    /// The loaded model, loading it first when needed. Null for an empty or unknown path.
    [[nodiscard]] const fg::ModelAsset *FindOrLoadModel(fg::AssetRegistry &assets,
                                                        std::string_view source);

    /// Path of the skinned model of the entity's mesh, or of a child's mesh. Empty when none.
    [[nodiscard]] std::string ResolveModelSource(fg::AssetRegistry &assets, fr::Registry &registry,
                                                 fr::Entity entity);

    /// The closest ancestor or descendant of @p entity with an Animator, else fr::NullEntity.
    [[nodiscard]] fr::Entity FindRelatedAnimator(fr::Registry &registry, fr::Entity entity);

    [[nodiscard]] std::string EntityName(fr::Registry &registry, fr::Entity entity);

    /// Makes @p animator play @p clip of @p model from the start.
    void AssignClip(fg::AnimatorComponent &animator, const fg::ModelAsset &model,
                    std::string_view clip);

    /// Frames per second to step and snap with: the clip's rate when it looks like one, else 30.
    [[nodiscard]] float ClipFps(const fra::AnimationClip &clip);

    // --- Widgets --------------------------------------------------------------------------------

    struct ClipPickerOptions
    {
        /// Offers "(first clip)", which picks the empty name.
        bool allowFirst = true;
        /// Width of the field; negative fills the available space.
        float width = -1.0f;
    };

    /// A field that opens a searchable clip list with durations. Returns true when the user
    /// chose one, stored in @p picked. Enter picks the first match.
    bool ClipPicker(const char *id, const fg::ModelAsset &model, std::string_view current,
                    std::string &picked, const ClipPickerOptions &options = {});

    /// Case-insensitive "contains"; an empty @p needle matches.
    [[nodiscard]] bool MatchesSearch(std::string_view text, std::string_view needle);

    /// A search field with the magnifier hint, filling the available width.
    bool SearchField(const char *id, char *buffer, std::size_t size);

    /// Icon-only ghost button. @p tooltip names the action and its shortcut; it also shows while
    /// disabled. @p selected marks a toggle that is on.
    bool IconButton(const char *icon, const char *id, const char *tooltip, bool enabled = true,
                    bool selected = false);

    void SectionHeading(const char *text);
    /// Wrapped secondary text.
    void Hint(const char *text);
    /// Wrapped text behind a colored bar: something the user should know about this panel.
    void Notice(const char *text, const ImVec4 &accent);

    /// What is missing and, optionally, the button that fixes it. Returns true when pressed.
    bool EmptyState(const char *title, const char *description, const char *action = nullptr,
                    Carbon::ButtonKind kind = Carbon::ButtonKind::Secondary,
                    bool actionEnabled      = true);

    /// Call after the item that is the drag handle.
    void ClipDragSource(std::string_view modelPath, const fra::AnimationClip &clip);
    /// Call after the item that accepts clips. The payload, on the frame it is dropped.
    [[nodiscard]] std::optional<AnimationClipDragPayload> AcceptClipDrop();
} // namespace AnimationUi
