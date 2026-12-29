#include "AnimGraphBlendEditor.hpp"

#include "AnimGraphWidgets.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/Theme/UiScale.hpp"
#include "Editor/Ui/AnimationWidgets.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>

#include <algorithm>
#include <cmath>
#include <format>

namespace animgraph::ui
{
    namespace
    {
        struct Range
        {
            float min = 0.0f;
            float max = 1.0f;

            [[nodiscard]] float At(float value) const
            {
                return (value - min) / (max - min);
            }
            [[nodiscard]] float Value(float t) const
            {
                return min + t * (max - min);
            }
        };

        /// Covers the samples and the range of the parameter, with a margin.
        Range AxisRange(const Context &ctx, const fg::AnimGraphStateDef &state,
                        std::string_view paramName, bool y)
        {
            float low = 0.0f, high = 1.0f;
            const bool plane = state.kind == "Blend2D";
            for(std::size_t i = 0; i < state.blendSamples.size(); ++i)
            {
                const auto &sample = state.blendSamples[i];
                const float v      = !plane ? sample.value : y ? sample.y : sample.x;
                low                = std::min(low, v);
                high               = std::max(high, v);
            }
            if(const auto *param = FindParam(ctx.graph, paramName); param && param->hasRange)
            {
                low  = std::min(low, param->minValue);
                high = std::max(high, param->maxValue);
            }
            const float margin = std::max((high - low) * 0.1f, 0.1f);
            return {low - margin, high + margin};
        }

        std::optional<float> ParamValue(const Context &ctx, std::string_view name)
        {
            const auto *param = FindParam(ctx.graph, name);
            if(param == nullptr)
            {
                return std::nullopt;
            }
            return ctx.controller.GetFloat(ctx.entity, param->name, param->defaultFloat);
        }

        void DrawPlot(Context &ctx, fg::AnimGraphStateDef &state)
        {
            const auto &tokens = Carbon::Color();
            const bool plane   = state.kind == "Blend2D";
            const float unit   = EditorUiScale::DisplayScale();
            const float width  = ImGui::GetContentRegionAvail().x;
            const ImVec2 size{width, plane ? std::min(width, 200.0f * unit) : 56.0f * unit};
            const ImVec2 min = ImGui::GetCursorScreenPos();
            const ImVec2 max{min.x + size.x, min.y + size.y};

            // The range is frozen while a point is dragged, or the point would run away.
            static Range frozenX, frozenY;
            static ImGuiID dragging = 0;
            const ImGuiID id        = ImGui::GetID("##plot");
            Range rx                = AxisRange(ctx, state, state.blendParam, false);
            Range ry                = AxisRange(ctx, state, state.blendParamY, true);
            if(dragging == id && ImGui::IsMouseDown(ImGuiMouseButton_Left))
            {
                rx = frozenX;
                ry = frozenY;
            }

            const float pad = 8.0f * unit;
            const auto px   = [&](float v) { return min.x + pad + rx.At(v) * (size.x - pad * 2); };
            const auto py   = [&](float v) {
                return plane ? max.y - pad - ry.At(v) * (size.y - pad * 2) : min.y + size.y * 0.45f;
            };
            const auto pointOf = [&](const fg::AnimGraphBlendSampleDef &sample) {
                return ImVec2{px(plane ? sample.x : sample.value), py(sample.y)};
            };

            ImGui::InvisibleButton("##plot", size);
            const bool hovered = ImGui::IsItemHovered();
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            int nearest        = -1;
            float best         = 10.0f * unit;
            for(int i = 0; i < static_cast<int>(state.blendSamples.size()); ++i)
            {
                const ImVec2 p = pointOf(state.blendSamples[static_cast<std::size_t>(i)]);
                const float d  = std::hypot(p.x - mouse.x, plane ? p.y - mouse.y : 0.0f);
                if(d <= best)
                {
                    best    = d;
                    nearest = i;
                }
            }
            if(ImGui::IsItemActivated() && nearest >= 0)
            {
                ctx.session.selectedSample = nearest;
                if(!ctx.readOnly)
                {
                    dragging = id;
                    frozenX  = rx;
                    frozenY  = ry;
                }
            }
            if(!ImGui::IsItemActive() && dragging == id)
            {
                dragging = 0;
            }
            const int selected = ctx.session.selectedSample;
            if(dragging == id && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f) &&
               selected >= 0 && selected < static_cast<int>(state.blendSamples.size()))
            {
                auto &sample    = state.blendSamples[static_cast<std::size_t>(selected)];
                const auto snap = [](float v) { return std::round(v * 20.0f) / 20.0f; };
                const float x   = snap(
                    rx.Value(std::clamp((mouse.x - min.x - pad) / (size.x - pad * 2), 0.0f, 1.0f)));
                if(plane)
                {
                    sample.x = x;
                    sample.y = snap(ry.Value(
                        std::clamp((max.y - pad - mouse.y) / (size.y - pad * 2), 0.0f, 1.0f)));
                }
                else
                {
                    sample.value = x;
                }
            }

            auto *draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(min, max, Carbon::U32(tokens.layer01));
            draw->PushClipRect(min, max, true);
            const ImU32 axis = Carbon::U32(tokens.borderStrong);
            if(plane)
            {
                draw->AddLine({px(0), min.y}, {px(0), max.y}, axis);
                draw->AddLine({min.x, py(0)}, {max.x, py(0)}, axis);
            }
            else
            {
                draw->AddLine({min.x + pad, py(0)}, {max.x - pad, py(0)}, axis);
            }

            const float small = ImGui::GetFontSize() * 0.8f;
            const auto text   = [&](ImVec2 at, const std::string &value) {
                draw->AddText(ImGui::GetFont(), small, at, Carbon::U32(tokens.textSecondary),
                              value.c_str());
            };
            const auto live    = ParamValue(ctx, state.blendParam);
            const auto liveY   = plane ? ParamValue(ctx, state.blendParamY) : std::nullopt;
            const ImU32 marker = Carbon::U32(tokens.supportSuccess);
            if(live)
            {
                draw->AddLine({px(*live), min.y}, {px(*live), max.y}, marker, unit);
            }
            if(liveY)
            {
                draw->AddLine({min.x, py(*liveY)}, {max.x, py(*liveY)}, marker, unit);
                if(live)
                {
                    draw->AddCircle({px(*live), py(*liveY)}, 5.0f * unit, marker, 0, 2.0f * unit);
                }
            }
            for(int i = 0; i < static_cast<int>(state.blendSamples.size()); ++i)
            {
                const ImVec2 p = pointOf(state.blendSamples[static_cast<std::size_t>(i)]);
                const bool on  = i == ctx.session.selectedSample;
                const float r  = (on || (hovered && i == nearest) ? 6.0f : 5.0f) * unit;
                draw->AddQuadFilled({p.x, p.y - r}, {p.x + r, p.y}, {p.x, p.y + r}, {p.x - r, p.y},
                                    Carbon::U32(on ? tokens.interactive : tokens.textPrimary));
            }
            if(!plane)
            {
                text({min.x + pad, max.y - small - 2 * unit}, std::format("{:.2f}", rx.min));
                const auto right = std::format("{:.2f}", rx.max);
                text({max.x - pad -
                          ImGui::GetFont()->CalcTextSizeA(small, FLT_MAX, 0.0f, right.c_str()).x,
                      max.y - small - 2 * unit},
                     right);
            }
            draw->PopClipRect();
            draw->AddRect(min, max, Carbon::U32(tokens.borderSubtle));

            if(hovered && nearest >= 0)
            {
                const auto &sample = state.blendSamples[static_cast<std::size_t>(nearest)];
                const auto clip    = sample.clip.empty() ? "(first clip)" : sample.clip.c_str();
                if(plane)
                {
                    ImGui::SetTooltip("%s  (%.2f, %.2f)", clip, sample.x, sample.y);
                }
                else
                {
                    ImGui::SetTooltip("%s  %.2f", clip, sample.value);
                }
            }
        }

        void DrawSample(Context &ctx, fg::AnimGraphStateDef &state, int stateIndex, int index)
        {
            auto &sample = state.blendSamples[static_cast<std::size_t>(index)];
            ImGui::PushID(index);
            const bool selected = ctx.session.selectedSample == index;
            const ImVec2 start  = ImGui::GetCursorScreenPos();
            const float spacing = ImGui::GetStyle().ItemSpacing.x;
            const float trash   = ImGui::GetFrameHeight();
            const float left    = 8.0f * EditorUiScale::DisplayScale();
            ImGui::Indent(left);

            ImGui::BeginDisabled(ctx.readOnly);
            const float value = (ImGui::GetContentRegionAvail().x - trash - spacing * 2.0f) * 0.5f;
            const bool plane  = state.kind == "Blend2D";
            ImGui::SetNextItemWidth(plane ? value : value * 2.0f + spacing);
            if(plane)
            {
                ImGui::DragFloat("##x", &sample.x, 0.02f, 0.0f, 0.0f, "x %.2f");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(value);
                ImGui::DragFloat("##y", &sample.y, 0.02f, 0.0f, 0.0f, "y %.2f");
            }
            else
            {
                ImGui::DragFloat("##v", &sample.value, 0.02f, 0.0f, 0.0f, "at %.2f");
            }
            if(ImGui::IsItemActivated())
            {
                ctx.session.selectedSample = index;
            }
            ImGui::SameLine();
            if(AnimationUi::IconButton(ICON_FG_TRASH, "remove", "Remove sample"))
            {
                ctx.Edit([&ctx, stateIndex, index] {
                    auto &samples =
                        ctx.graph.states[static_cast<std::size_t>(stateIndex)].blendSamples;
                    samples.erase(samples.begin() + index);
                });
            }
            if(ctx.model != nullptr && !ctx.model->clips.empty())
            {
                std::string picked;
                if(AnimationUi::ClipPicker("clip", *ctx.model, sample.clip, picked))
                {
                    sample.clip                = picked;
                    ctx.session.selectedSample = index;
                }
            }
            else
            {
                ImGui::TextDisabled("%s", sample.clip.c_str());
            }
            ImGui::SetNextItemWidth((ImGui::GetContentRegionAvail().x - spacing) * 0.5f);
            ImGui::DragFloat("##speed", &sample.playbackSpeed, 0.01f, 0.0f, 8.0f, "speed %.2fx",
                             ImGuiSliderFlags_AlwaysClamp);
            ImGui::SameLine();
            Carbon::Checkbox("Loop", &sample.loop);
            ImGui::EndDisabled();
            ImGui::Unindent(left);
            if(selected)
            {
                const float bottom = ImGui::GetItemRectMax().y;
                ImGui::GetWindowDrawList()->AddRectFilled(
                    start, {start.x + 3.0f * EditorUiScale::DisplayScale(), bottom},
                    Carbon::U32(Carbon::Color().interactive));
            }
            ImGui::Dummy({0.0f, Carbon::Px(4.0f)});
            ImGui::PopID();
        }
    } // namespace

    void DrawBlendEditor(Context &ctx, int stateIndex)
    {
        auto &state      = ctx.graph.states[static_cast<std::size_t>(stateIndex)];
        const bool plane = state.kind == "Blend2D";

        ImGui::BeginDisabled(ctx.readOnly);
        std::string picked;
        Carbon::Label(plane ? "Horizontal parameter" : "Parameter");
        if(ParamCombo("##paramX", ctx.graph, "Float", state.blendParam, picked, -FLT_MIN))
        {
            state.blendParam = picked;
        }
        if(plane)
        {
            Carbon::Label("Vertical parameter");
            if(ParamCombo("##paramY", ctx.graph, "Float", state.blendParamY, picked, -FLT_MIN))
            {
                state.blendParamY = picked;
            }
        }
        Carbon::Checkbox("Sync phase", &state.syncPhase);
        ImGui::SetItemTooltip("Keep the clips of the blend in step, as walk and run cycles need");
        ImGui::EndDisabled();

        if(std::exchange(ctx.session.expandSamples, false))
        {
            ImGui::SetNextItemOpen(true);
            ImGui::SetScrollHereY(0.0f);
        }
        const auto header = std::format("Samples ({})###samples", state.blendSamples.size());
        if(!ImGui::CollapsingHeader(header.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
        {
            return;
        }
        DrawPlot(ctx, state);
        AnimationUi::Hint(plane ? "Drag a point to place it. The green cross is the current value."
                                : "Drag a point along the axis. The green line is the current "
                                  "value.");
        for(int i = 0; i < static_cast<int>(state.blendSamples.size()); ++i)
        {
            DrawSample(ctx, state, stateIndex, i);
        }
        ImGui::BeginDisabled(ctx.readOnly);
        if(Carbon::Button("Add sample", Carbon::ButtonKind::Tertiary, -1.0f, Carbon::kSizeSm))
        {
            const std::string clip = ctx.model != nullptr && !ctx.model->clips.empty()
                                         ? ctx.model->clips.front().name
                                         : std::string{};
            ctx.Edit([&ctx, stateIndex, clip] {
                auto &target = ctx.graph.states[static_cast<std::size_t>(stateIndex)];
                AddBlendSample(target, clip);
                ctx.session.selectedSample = static_cast<int>(target.blendSamples.size()) - 1;
            });
        }
        ImGui::EndDisabled();
    }
} // namespace animgraph::ui
