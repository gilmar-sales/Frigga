#include "AudioAuditionLayer.hpp"

#include "Editor/App/DockLayout.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/Ui/AudioWidgets.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

using EditorAudioUi::Help;

AudioAuditionLayer::AudioAuditionLayer(skr::Arc<AudioEditorSession> session)
    : Layer("Audition"), mSession(std::move(session))
{
}

void AudioAuditionLayer::onGui()
{
    if(!ImGui::Begin(EditorDock::WindowId(getName().c_str()).c_str()))
    {
        ImGui::End();
        return;
    }
    mSession->HandleShortcuts();

    const auto *event = mSession->document.SelectedEvent();
    auto &settings    = mSession->audition;
    if(event && event->path != mEventPath)
    {
        mEventPath       = event->path;
        settings.spatial = event->attenuation.overrideSource;
    }

    ImGui::BeginDisabled(!event && mSession->browsedClip.empty());
    if(Carbon::Button("Play", Carbon::ButtonKind::Primary, 0.0f, Carbon::kSizeSm, ICON_FG_PLAY))
    {
        mSession->Play();
    }
    Help("Space plays again while an audio panel is focused.");
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!mSession->Playing());
    if(Carbon::Button("Stop", Carbon::ButtonKind::Secondary, 0.0f, Carbon::kSizeSm, ICON_FG_STOP))
    {
        mSession->Stop();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    bool changed = Carbon::Checkbox("Loop", &settings.loop);
    ImGui::SameLine();
    changed |= Carbon::Checkbox("3D", &settings.spatial);
    Help("Hear it as coming from a point around the listener.");

    if(changed)
    {
        mSession->ApplyAudition();
    }

    if(!event)
    {
        ImGui::TextDisabled("No event selected.");
        ImGui::End();
        return;
    }
    ImGui::TextDisabled("%s", event->path.c_str());

    changed = false;
    for(const auto &name: editoraudio::EventParameters(*event))
    {
        float min   = 0.0f;
        float max   = 1.0f;
        float value = 0.0f;
        for(const auto &parameter: mSession->Mixer().parameters)
        {
            if(parameter.name == name)
            {
                min   = parameter.min;
                max   = parameter.max;
                value = parameter.defaultValue;
            }
        }
        auto &stored = settings.parameters.try_emplace(name, value).first->second;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.6f);
        changed |= ImGui::SliderFloat(name.c_str(), &stored, min, max);
    }
    if(settings.spatial)
    {
        changed |= drawPad(*event);
    }
    if(changed)
    {
        mSession->ApplyAudition();
    }
    ImGui::End();
}

bool AudioAuditionLayer::drawPad(const fg::AudioBankEventDef &event)
{
    auto &settings  = mSession->audition;
    const auto &def = event.attenuation;
    // The pad reaches the distance where the event is as quiet as it gets.
    const float reach = def.overrideSource ? std::max(def.maxDistance, 1.0f) : 50.0f;
    const float side  = std::clamp(
        std::min(ImGui::GetContentRegionAvail().x,
                 ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeightWithSpacing()),
        Carbon::Px(120.0f), Carbon::Px(240.0f));
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const ImVec2 center{min.x + side * 0.5f, min.y + side * 0.5f};
    const float dot = Carbon::Px(6.0f);
    // The margin keeps a source on the outer ring inside the pad.
    const float radius = side * 0.5f - dot - Carbon::Px(2.0f);
    const float scale  = radius / reach;

    ImGui::InvisibleButton("##pad", {side, side});
    const bool dragging = ImGui::IsItemActive();
    if(dragging)
    {
        const auto mouse = ImGui::GetIO().MousePos;
        settings.x       = (mouse.x - center.x) / scale;
        settings.z       = (mouse.y - center.y) / scale;
    }
    if(!dragging) // it would cover the meters being watched
        ImGui::SetItemTooltip("Drag the sound around the listener, who faces up.");
    // Also pulls in a source placed for an event that reached further.
    const float distance = std::hypot(settings.x, settings.z);
    const bool outside   = distance > reach * 1.001f;
    if(outside)
    {
        settings.x *= reach / distance;
        settings.z *= reach / distance;
    }

    const auto &colors   = Carbon::Color();
    ImDrawList *drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled(min, {min.x + side, min.y + side}, Carbon::U32(colors.field));
    drawList->AddCircle(center, radius * 0.5f, Carbon::U32(colors.borderStrong));
    drawList->AddCircle(center, radius, Carbon::U32(colors.borderStrong));
    char label[24];
    std::snprintf(label, sizeof(label), "%g m", reach);
    drawList->AddText({center.x - ImGui::CalcTextSize(label).x * 0.5f, center.y - radius + dot},
                      Carbon::U32(colors.textSecondary), label);
    const float s = Carbon::Px(8.0f);
    drawList->AddTriangleFilled(
        {center.x, center.y - s}, {center.x - s * 0.7f, center.y + s * 0.7f},
        {center.x + s * 0.7f, center.y + s * 0.7f}, Carbon::U32(colors.textPrimary));
    drawList->AddCircleFilled({center.x + settings.x * scale, center.y + settings.z * scale}, dot,
                              Carbon::U32(colors.interactive));
    ImGui::TextDisabled("%.1f m away", std::hypot(settings.x, settings.z));
    return dragging || outside;
}
