#include "AudioVoicesLayer.hpp"

#include "Editor/App/DockLayout.hpp"
#include "Editor/Assets/AudioMixerEdit.hpp"
#include "Editor/Theme/Carbon.hpp"

#include "Frigga/Audio/AudioMath.hpp"

#include <cfloat>

AudioVoicesLayer::AudioVoicesLayer(skr::Arc<fg::IAudioEngine> audioEngine)
    : Layer("Audio Voices"), mAudioEngine(std::move(audioEngine))
{
}

void AudioVoicesLayer::onGui()
{
    using editorassets::VoiceColumn;

    const auto title = EditorDock::WindowId(getName().c_str());
    if(!ImGui::Begin(title.c_str()))
    {
        ImGui::End();
        return;
    }

    const Carbon::Tokens &t = Carbon::Color();
    auto voices             = mAudioEngine->GetVoices();
    const auto stats        = mAudioEngine->GetStats();

    // Wrapped text, so the figures stay readable in a narrow dock.
    ImGui::TextWrapped("Real %u / %u   Virtual %u   Instances %u   Stolen %u   Rejected %u",
                       stats.realVoices, mAudioEngine->GetMixer().maxVoices, stats.virtualVoices,
                       stats.instances, stats.stolen, stats.rejected);
    ImGui::PushStyleColor(ImGuiCol_Text, stats.dspLoad > 0.9f   ? t.supportError
                                         : stats.dspLoad > 0.6f ? t.supportWarning
                                                                : t.textSecondary);
    ImGui::TextWrapped("DSP load %.0f %% at %u Hz", stats.dspLoad * 100.0f, stats.sampleRate);
    ImGui::PopStyleColor();

    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##filter", "Filter by event, clip, bus or state", mFilter.data(),
                             mFilter.size());
    std::erase_if(voices, [&](const fg::AudioVoiceInfo &voice) {
        return !editorassets::VoiceMatches(voice, mFilter.data());
    });

    // Above the table, which takes the rest of the window.
    if(voices.empty())
    {
        ImGui::TextDisabled(mFilter[0] != '\0' ? "No voice matches the filter."
                                               : "Nothing is playing.");
    }

    constexpr ImGuiTableFlags kFlags =
        ImGuiTableFlags_Sortable | ImGuiTableFlags_Resizable | ImGuiTableFlags_Reorderable |
        ImGuiTableFlags_Hideable | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollX |
        ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit;
    if(ImGui::BeginTable("##voices", 7, kFlags))
    {
        const auto column = [](const char *name, VoiceColumn id, float width,
                               ImGuiTableColumnFlags flags = ImGuiTableColumnFlags_None) {
            ImGui::TableSetupColumn(name, flags, Carbon::Px(width), static_cast<ImGuiID>(id));
        };
        ImGui::TableSetupScrollFreeze(1, 1);
        column("Event", VoiceColumn::Event, 192.0f, ImGuiTableColumnFlags_DefaultSort);
        column("Clip", VoiceColumn::Clip, 192.0f);
        column("Bus", VoiceColumn::Bus, 112.0f);
        column("Time", VoiceColumn::Time, 64.0f);
        column("Gain", VoiceColumn::Gain, 72.0f);
        column("Distance", VoiceColumn::Distance, 80.0f);
        column("State", VoiceColumn::State, 72.0f);
        ImGui::TableHeadersRow();

        // The list is rebuilt every frame, so it is sorted every frame.
        if(const ImGuiTableSortSpecs *specs = ImGui::TableGetSortSpecs();
           specs != nullptr && specs->SpecsCount > 0)
        {
            editorassets::SortVoices(
                voices, static_cast<VoiceColumn>(specs->Specs[0].ColumnUserID),
                specs->Specs[0].SortDirection == ImGuiSortDirection_Ascending);
        }

        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(voices.size()));
        while(clipper.Step())
        {
            for(int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
            {
                const fg::AudioVoiceInfo &voice = voices[static_cast<std::size_t>(i)];
                ImGui::TableNextRow();
                ImGui::PushStyleColor(ImGuiCol_Text, voice.isVirtual || voice.paused
                                                         ? t.textHelper
                                                         : t.textPrimary);
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(voice.eventPath.c_str());
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(voice.clip.c_str());
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(voice.bus.c_str());
                ImGui::TableNextColumn();
                ImGui::Text("%.1f s", voice.timeSec);
                ImGui::TableNextColumn();
                ImGui::Text("%.1f dB", fg::GainToDb(voice.gain));
                ImGui::TableNextColumn();
                if(voice.is3D)
                {
                    ImGui::Text("%.1f m", voice.distance);
                }
                else
                {
                    ImGui::TextUnformatted("2D");
                }
                ImGui::TableNextColumn();
                const auto state = editorassets::VoiceState(voice);
                ImGui::TextUnformatted(state.data(), state.data() + state.size());
                ImGui::PopStyleColor();
            }
        }
        ImGui::EndTable();
    }
    ImGui::End();
}
