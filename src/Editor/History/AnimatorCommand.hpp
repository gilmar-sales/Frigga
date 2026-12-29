#pragma once

#include "CommandHistory.hpp"

#include <Frigga/ECS/Components/AnimatorComponent.hpp>

#include <Freya/Asset/AnimationClip.hpp>
#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

/// The fields of AnimatorComponent a user authors. Playback (timeSec, playing) and runtime
/// fields are left out; while a graph drives the entity, so is clipName (the system writes the
/// state name there every frame).
struct AnimatorState
{
    std::string             modelSource;
    std::string             clipName;
    float                   speed         = 1.0f;
    bool                    loop          = true;
    bool                    useGpu        = false;
    bool                    previewInEdit = true;
    bool                    useAnimGraph  = false;
    fg::AnimGraphDefinition animGraph{};
    std::string             footstepEventPath;
    std::vector<std::pair<std::string, std::string>> clipEventRoutes;
    bool                    routeClipEvents = true;

    [[nodiscard]] static AnimatorState Capture(const fg::AnimatorComponent &animator);
    /// True when @p animator holds no authored change; copies nothing.
    [[nodiscard]] bool Matches(const fg::AnimatorComponent &animator) const;
    /// Writes the authored fields; the rest of @p animator is left alone.
    void Apply(fg::AnimatorComponent &animator) const;
};

/// One entity's animator before and after an edit; an empty side means the component was absent.
struct AnimatorChange
{
    fr::EntityHandle             handle {};
    std::optional<AnimatorState> before;
    std::optional<AnimatorState> after;
};

/// Animator edits of one user action. Nothing is written unless every entity resolves and still
/// has (or lacks) the component the step expects.
class AnimatorCommand final: public ICommand
{
  public:
    /// Returns nullptr when @p changes is empty.
    static std::unique_ptr<AnimatorCommand> Make(const skr::Arc<fr::Registry> &registry,
                                                 const skr::Arc<EntityRemap> &remap,
                                                 std::vector<AnimatorChange> changes);

    bool Undo() override;
    bool Redo() override;

  private:
    AnimatorCommand(skr::Arc<fr::Registry> registry, skr::Arc<EntityRemap> remap,
                    std::vector<AnimatorChange> changes);

    bool apply(bool undo);

    skr::Arc<fr::Registry>      mRegistry;
    skr::Arc<EntityRemap>       mRemap;
    std::vector<AnimatorChange> mChanges;
};

/// A change of one clip's event markers. They live in the model's sidecar file, so the caller
/// provides the function that writes them (AssetRegistry::SetClipEvents in the editor).
class ClipEventsCommand final: public ICommand
{
  public:
    using Events = std::vector<fra::AnimationEvent>;
    using Writer = std::function<bool(const Events &)>;

    /// Returns nullptr when nothing changed.
    static std::unique_ptr<ClipEventsCommand> Make(Writer writer, Events before, Events after);

    [[nodiscard]] static bool Same(const Events &left, const Events &right);

    bool Undo() override;
    bool Redo() override;

  private:
    ClipEventsCommand(Writer writer, Events before, Events after);

    Writer mWriter;
    Events mBefore;
    Events mAfter;
};
