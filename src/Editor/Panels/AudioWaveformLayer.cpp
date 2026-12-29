#include "AudioWaveformLayer.hpp"

#include "Editor/App/DockLayout.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/Ui/AudioWidgets.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace
{
    /// The node itself when it is a clip, else the first clip under it.
    fg::AudioNodeDef *FirstClip(fg::AudioNodeDef &node)
    {
        if(node.kind == fg::AudioNodeKind::Clip)
        {
            return &node;
        }
        for(auto &child: node.children)
        {
            if(auto *clip = FirstClip(child))
            {
                return clip;
            }
        }
        return nullptr;
    }

    /// A 1-2-5 step that leaves at least @p minimum seconds between ticks.
    float TickStep(float minimum)
    {
        const float decade = std::pow(10.0f, std::floor(std::log10(std::max(minimum, 0.001f))));
        for(const float factor: {1.0f, 2.0f, 5.0f})
        {
            if(decade * factor >= minimum)
            {
                return decade * factor;
            }
        }
        return decade * 10.0f;
    }
} // namespace

AudioWaveformLayer::AudioWaveformLayer(skr::Arc<AudioEditorSession> session)
    : Layer("Waveform"), mSession(std::move(session))
{
}

void AudioWaveformLayer::onGui()
{
    if(!ImGui::Begin(EditorDock::WindowId(getName().c_str()).c_str()))
    {
        ImGui::End();
        return;
    }
    mSession->HandleShortcuts();

    fg::AudioNodeDef *node = nullptr;
    std::string clip       = mSession->browsedClip;
    if(clip.empty())
    {
        if(auto *event = mSession->document.SelectedEvent())
        {
            auto *selected = editoraudio::FindNode(event->root, mSession->document.selection.node);
            node           = FirstClip(selected ? *selected : event->root);
            clip           = node ? node->clip : std::string{};
        }
    }
    if(clip.empty())
    {
        ImGui::TextDisabled("Select a clip.");
        ImGui::End();
        return;
    }
    if(clip != mClip)
    {
        mClip       = clip;
        mViewStart  = 0.0f;
        mViewLength = 0.0f;
    }

    const auto data = mSession->Peaks(clip);
    if(!data)
    {
        ImGui::TextDisabled("%s", mSession->ClipExists(clip) ? "Reading the clip..."
                                                             : ("Missing clip: " + clip).c_str());
        ImGui::End();
        return;
    }

    ImGui::TextDisabled("%s  |  %.2f s, %d Hz, %d ch", clip.c_str(), data->durationSec,
                        data->sampleRate, data->channels);
    if(ImGui::Button(ICON_FG_PLAY " Play clip"))
    {
        node ? mSession->PlayNode(*node) : mSession->PlayClip(clip);
    }
    ImGui::SameLine();
    if(ImGui::Button(ICON_FG_FIT " Fit"))
    {
        mViewStart  = 0.0f;
        mViewLength = 0.0f;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("Wheel zooms, right-drag scrolls");

    draw(*data, clip, mSession->Editable() ? node : nullptr);
    ImGui::End();
}

void AudioWaveformLayer::draw(const fg::WaveformData &data, const std::string &clip,
                              fg::AudioNodeDef *node)
{
    const float duration = std::max(data.durationSec, 0.001f);
    const float length = mViewLength > 0.0f ? std::clamp(mViewLength, 0.005f, duration) : duration;
    mViewStart         = std::clamp(mViewStart, 0.0f, duration - length);

    const auto &colors   = Carbon::Color();
    const float ruler    = ImGui::GetTextLineHeight() + Carbon::Px(4.0f);
    const float width    = std::max(ImGui::GetContentRegionAvail().x, Carbon::Px(160.0f));
    const float height   = std::max(ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeight() -
                                        ImGui::GetStyle().ItemSpacing.y,
                                    Carbon::Px(64.0f) + ruler);
    const ImVec2 min     = ImGui::GetCursorScreenPos();
    const ImVec2 max     = {min.x + width, min.y + height};
    const float waveTop  = min.y + ruler;
    const float midY     = (waveTop + max.y) * 0.5f;
    const auto toX       = [&](float t) { return min.x + (t - mViewStart) / length * width; };
    const auto toTime    = [&](float x) { return mViewStart + (x - min.x) / width * length; };
    ImDrawList *drawList = ImGui::GetWindowDrawList();

    ImGui::SetNextItemAllowOverlap();
    ImGui::InvisibleButton("##wave", {width, height},
                           ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    const auto &io = ImGui::GetIO();
    if(ImGui::IsItemActive())
    {
        mViewStart -= io.MouseDelta.x / width * length;
    }
    if(ImGui::IsItemHovered() && io.MouseWheel != 0.0f)
    {
        const float anchor = toTime(io.MousePos.x);
        const float zoomed = std::clamp(length * std::pow(0.8f, io.MouseWheel), 0.005f, duration);
        mViewStart         = anchor - (anchor - mViewStart) * zoomed / length;
        mViewLength        = zoomed;
    }

    drawList->PushClipRect(min, max, true);
    drawList->AddRectFilled(min, max, Carbon::U32(colors.layer01));

    const float step = TickStep(length / width * Carbon::Px(72.0f));
    for(float t = std::floor(mViewStart / step) * step; t <= mViewStart + length; t += step)
    {
        const float x = toX(t);
        drawList->AddLine({x, min.y}, {x, max.y}, Carbon::U32(colors.borderSubtle));
        char label[24];
        std::snprintf(label, sizeof(label), step < 0.1f ? "%.3f s" : "%.1f s", std::max(t, 0.0f));
        drawList->AddText({x + Carbon::Px(4.0f), min.y}, Carbon::U32(colors.textSecondary), label);
    }

    // One column per pixel, holding the loudest of the peaks under it.
    const auto count    = static_cast<std::size_t>(data.peaks.size());
    const float perPeak = duration / static_cast<float>(count);
    const float half    = (max.y - waveTop) * 0.48f;
    for(float x = min.x; x < max.x; x += 1.0f)
    {
        const auto first = static_cast<std::size_t>(std::max(0.0f, toTime(x) / perPeak));
        const auto last  = std::min(
            count, static_cast<std::size_t>(std::max(0.0f, toTime(x + 1.0f) / perPeak)) + 1);
        float peak = 0.0f;
        for(std::size_t i = first; i < last; ++i)
        {
            peak = std::max(peak, data.peaks[i]);
        }
        peak = std::min(peak, 1.0f);
        drawList->AddLine({x, midY - peak * half}, {x, midY + peak * half + 1.0f},
                          Carbon::U32(colors.interactive));
    }

    const float start = node ? node->startSec : 0.0f;
    const float end   = node && node->endSec > 0.0f ? node->endSec : duration;
    if(node)
    {
        auto shade = colors.background;
        shade.w    = 0.7f;
        drawList->AddRectFilled({min.x, waveTop}, {toX(start), max.y}, Carbon::U32(shade));
        drawList->AddRectFilled({toX(end), waveTop}, {max.x, max.y}, Carbon::U32(shade));
    }
    if(const auto time = mSession->Playhead(clip))
    {
        const float x = toX(start + *time);
        drawList->AddLine({x, min.y}, {x, max.y}, Carbon::U32(colors.textPrimary),
                          Carbon::Px(2.0f));
    }

    if(node)
    {
        const float grab  = Carbon::Px(12.0f);
        const auto handle = [&](const char *id, float time, const char *name) {
            const float x = toX(time);
            drawList->AddLine({x, waveTop}, {x, max.y}, Carbon::U32(colors.supportWarning),
                              Carbon::Px(2.0f));
            drawList->AddRectFilled({x - grab * 0.5f, waveTop}, {x + grab * 0.5f, waveTop + grab},
                                    Carbon::U32(colors.supportWarning));
            ImGui::SetCursorScreenPos({x - grab * 0.5f, waveTop});
            ImGui::InvisibleButton(id, {grab, max.y - waveTop});
            if(ImGui::IsItemHovered() || ImGui::IsItemActive())
            {
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
                ImGui::SetTooltip("%s %.3f s", name, time);
            }
            return ImGui::IsItemActive() && io.MouseDelta.x != 0.0f;
        };
        constexpr float kShortest = 0.005f;
        // A handle scrolled out of view must not be draggable.
        const bool startShown = start >= mViewStart && start <= mViewStart + length;
        const bool endShown   = end >= mViewStart && end <= mViewStart + length;
        if(startShown && handle("##start", start, "Trim start"))
        {
            node->startSec =
                std::clamp(toTime(io.MousePos.x), 0.0f, std::max(0.0f, end - kShortest));
        }
        if(endShown && handle("##end", end, "Trim end"))
        {
            const float value = std::clamp(toTime(io.MousePos.x), start + kShortest, duration);
            // 0 means "to the end", which survives the file growing.
            node->endSec = value >= duration - kShortest ? 0.0f : value;
        }
    }
    drawList->PopClipRect();

    ImGui::SetCursorScreenPos({min.x, max.y});
    ImGui::Dummy({width, 0.0f});
    ImGui::BeginDisabled(length >= duration);
    ImGui::SetNextItemWidth(width);
    ImGui::SliderFloat("##scroll", &mViewStart, 0.0f, std::max(duration - length, 0.0f),
                       "from %.2f s");
    ImGui::EndDisabled();
}
