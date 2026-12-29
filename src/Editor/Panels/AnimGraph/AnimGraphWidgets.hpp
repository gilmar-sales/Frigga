#pragma once

#include "AnimGraphContext.hpp"

#include <span>
#include <string>

/// Small widgets and drawing helpers of the Anim Graph window.
namespace animgraph::ui
{
    /// Category colors of the node kinds (Carbon data palette); "Any" is the Any State node.
    [[nodiscard]] ImU32 KindColor(std::string_view kind);
    [[nodiscard]] const char *KindLabel(std::string_view kind);

    [[nodiscard]] const char *IssueIcon(fg::AnimGraphIssueSeverity severity);
    [[nodiscard]] ImVec4 IssueColor(fg::AnimGraphIssueSeverity severity);

    /// Cut at a character boundary, with an ellipsis, to fit @p width.
    [[nodiscard]] std::string Elide(ImFont *font, float fontSize, std::string_view text,
                                    float width);

    /// A row of exclusive choices. Returns true when @p current changed.
    bool Segmented(const char *id, std::span<const char *const> labels, int &current, float width);

    /// A name field committed on Enter or when it loses focus. The commit happens in
    /// CommitName, even when the field is gone by then because the selection moved.
    void NameField(Context &ctx, const char *id, const std::string &name, bool param);
    void CommitName(Context &ctx);

    /// A combo of the parameters of @p kind (all of them when empty).
    bool ParamCombo(const char *id, const fg::AnimGraphDefinition &graph, std::string_view kind,
                    std::string_view current, std::string &picked, float width);
} // namespace animgraph::ui
