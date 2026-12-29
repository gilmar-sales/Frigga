#pragma once

#include "Frigga/Audio/AudioBankDefinition.hpp"
#include "Frigga/Audio/AudioMixerDefinition.hpp"

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

/// Authoring logic of audio events, without UI.
namespace editoraudio
{
    /// Child indices from the root of an event's tree; empty is the root.
    using NodePath = std::vector<int>;

    [[nodiscard]] bool IsContainer(fg::AudioNodeKind kind);
    [[nodiscard]] const char *KindName(fg::AudioNodeKind kind);
    /// The node's name, else its clip's file name, else its kind.
    [[nodiscard]] std::string NodeLabel(const fg::AudioNodeDef &node);

    [[nodiscard]] fg::AudioNodeDef *FindNode(fg::AudioNodeDef &root, const NodePath &path);
    [[nodiscard]] const fg::AudioNodeDef *FindNode(const fg::AudioNodeDef &root,
                                                   const NodePath &path);

    [[nodiscard]] fg::AudioNodeDef ClipNode(std::string clip);

    /// Appends @p child under the node at @p parent. A clip there is first wrapped in a
    /// @p wrap container, so both play from it. Returns the path of the added node.
    NodePath AddChild(fg::AudioNodeDef &root, const NodePath &parent, fg::AudioNodeDef child,
                      fg::AudioNodeKind wrap = fg::AudioNodeKind::Random);
    /// False for the root and for paths that do not exist.
    bool RemoveNode(fg::AudioNodeDef &root, const NodePath &path);
    /// Moves a node so it becomes child @p index of @p parent (indices as before the move).
    /// False, changing nothing, when @p parent is a clip or lies inside the moved node.
    bool MoveNode(fg::AudioNodeDef &root, const NodePath &from, const NodePath &parent, int index);
    /// Puts the node inside a new container that takes its place in the parent.
    void WrapNode(fg::AudioNodeDef &root, const NodePath &path, fg::AudioNodeKind kind);
    /// Replaces a container that has exactly one child with that child.
    bool UnwrapNode(fg::AudioNodeDef &root, const NodePath &path);

    /// Splits [min, max] evenly between the children of a Blend, crossfading neighbours.
    void SpreadBlendRanges(fg::AudioNodeDef &blend, float min, float max);

    enum class BlendEdge
    {
        Min,
        FadeIn,
        FadeOut,
        Max,
    };
    /// Moves one edge of a blend range, keeping min <= fadeIn <= fadeOut <= max.
    void MoveBlendEdge(fg::AudioNodeDef &node, BlendEdge edge, float value);

    /// Inserts keeping the curve sorted by x. Returns the index of the new point.
    int InsertCurvePoint(std::vector<fg::AudioCurvePoint> &curve, fg::AudioCurvePoint point);
    /// Moves a point without letting it pass its neighbours.
    void MoveCurvePoint(std::vector<fg::AudioCurvePoint> &curve, int index,
                        fg::AudioCurvePoint point);

    /// Linear gain at @p distance from the listener, as the engine attenuates.
    [[nodiscard]] float AttenuationGain(const fg::AudioAttenuationDef &attenuation, float distance);

    struct AttenuationPreset
    {
        const char *name;
        const char *description;
        fg::AudioAttenuationDef value;
    };
    [[nodiscard]] std::span<const AttenuationPreset> AttenuationPresets();

    /// Parameters the event reacts to (blends, switches and curves), sorted, without repeats.
    [[nodiscard]] std::vector<std::string> EventParameters(const fg::AudioBankEventDef &event);
    /// Clip paths of the whole tree, in order.
    [[nodiscard]] std::vector<std::string> EventClips(const fg::AudioNodeDef &root);

    /// An event playing @p clips: one clip node, or a @p kind container of them.
    [[nodiscard]] fg::AudioBankEventDef MakeEventFromClips(std::string path,
                                                           std::span<const std::string> clips,
                                                           fg::AudioNodeKind kind);

    struct BankView
    {
        std::string_view path;
        const fg::AudioBankDefinition *bank = nullptr;
    };

    /// @p wanted, or it followed by the first number that makes it unused in every bank.
    [[nodiscard]] std::string UniqueEventPath(std::span<const BankView> banks,
                                              std::string_view wanted);

    struct EventWarning
    {
        std::string bank;
        int event = 0; ///< Index in the bank.
        std::string message;
        /// What a one-click fix needs, for the problems that have one.
        std::optional<std::string> unknownBus;
        std::optional<std::string> unknownParameter;
    };

    using ClipExists = std::function<bool(const std::string &)>;

    /// Problems that would make an event silent, ambiguous or not what was authored.
    [[nodiscard]] std::vector<EventWarning> CheckEvents(std::span<const BankView> banks,
                                                        const fg::AudioMixerDefinition &mixer,
                                                        const ClipExists &clipExists);

    /// Declaration for @p name with the range the blends, switches and curves of @p banks use.
    [[nodiscard]] fg::AudioParameterDef SuggestParameter(std::span<const BankView> banks,
                                                         std::string_view name);
    /// Sends everything the event routes to @p from, its bus and sends, to @p to.
    void ReplaceBus(fg::AudioBankEventDef &event, std::string_view from, std::string_view to);
} // namespace editoraudio
