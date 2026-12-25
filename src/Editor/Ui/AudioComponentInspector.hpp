#pragma once

#include "Editor/Ui/AssetLibrary.hpp"
#include "Frigga/Asset/AssetRegistry.hpp"
#include "Frigga/Audio/AudioController.hpp"
#include "Frigga/ECS/Components/AudioSourceComponent.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Freyr/Freyr.hpp>
#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace EditorAudioUi
{
    inline void DrawListenerFields(fg::AudioListenerComponent &listener, bool editingLocked)
    {
        ImGui::BeginDisabled(editingLocked);
        ImGui::Checkbox("Active", &listener.active);
        ImGui::EndDisabled();
    }

    inline std::string NormalizeAudioRef(std::string_view path)
    {
        std::string out {path};
        std::ranges::replace(out, '\\', '/');
        return out;
    }

    inline void DrawSourceFields(fg::AudioSourceComponent &source,
                                 const skr::Arc<fg::AssetRegistry> &assets,
                                 AssetLibrary &library,
                                 const skr::Arc<fg::AudioController> &controller, fr::Entity entity,
                                 bool editingLocked, bool showTransport)
    {
        ImGui::BeginDisabled(editingLocked);

        const auto *record = library.Database().Find(source.eventPath);
        const bool isClip  = record && record->type == editorassets::AssetType::AudioClip;
        AssetItem current;
        if(isClip)
        {
            current = AssetItem::File(record->type, record->path);
        }
        else if(!source.eventPath.empty())
        {
            current.name = source.eventPath; // A bank event.
        }

        AssetItem picked;
        if(library.Field("Audio Clip", editorassets::MaskOf(editorassets::AssetType::AudioClip),
                         current, picked) &&
           !editingLocked)
        {
            if(picked.Empty() || library.Database().AcquireAudioClip(picked.handle, *assets))
            {
                source.eventPath = picked.path;
            }
        }

        const bool isEvent = !isClip && !source.eventPath.empty();
        if(ImGui::BeginCombo("Bank Event", isEvent ? source.eventPath.c_str() : "(none)"))
        {
            // Banks list their events only once loaded.
            for(const auto &bank: assets->DiscoverBankFiles())
            {
                if(!assets->FindBank(bank.generic_string()))
                {
                    (void)assets->AcquireBank(bank);
                }
            }
            const auto events = assets->GetAllEventPaths();
            for(const auto &eventPath: events)
            {
                if(ImGui::Selectable(eventPath.c_str(), source.eventPath == eventPath))
                {
                    source.eventPath = eventPath;
                }
            }
            if(events.empty())
            {
                ImGui::TextDisabled("Import a bank in Resources.");
            }
            ImGui::EndCombo();
        }

        if(ImGui::BeginDragDropTarget())
        {
            if(const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("FRIGGA_AUDIO_EVENT"))
            {
                source.eventPath =
                    NormalizeAudioRef(static_cast<const char *>(payload->Data));
            }
            ImGui::EndDragDropTarget();
        }

        ImGui::DragFloat("Volume", &source.volume, 0.01f, 0.0f, 2.0f, "%.2f");
        ImGui::DragFloat("Pitch", &source.pitch, 0.01f, 0.1f, 4.0f, "%.2f");
        ImGui::Checkbox("Play On Awake", &source.playOnAwake);
        ImGui::Checkbox("Loop", &source.loop);
        ImGui::Checkbox("3D", &source.is3D);
        if(source.is3D)
        {
            ImGui::DragFloat("Min Distance", &source.minDistance, 0.1f, 0.1f, 100.0f, "%.1f");
            ImGui::DragFloat("Max Distance", &source.maxDistance, 0.5f, 1.0f, 500.0f, "%.1f");
        }

        ImGui::EndDisabled();

        if(!showTransport || source.eventPath.empty() || !controller)
        {
            return;
        }

        if(ImGui::Button("Preview"))
        {
            (void)controller->PreviewEvent(source.eventPath, source.volume, source.loop);
        }
        ImGui::SameLine();
        if(ImGui::Button("Play"))
        {
            // Edit mode: PreviewEvent is the only live engine path.
            // Play mode: set intent for AudioSystem.
            if(editingLocked)
            {
                (void)controller->Play(entity, source.eventPath);
            }
            else
            {
                (void)controller->PreviewEvent(source.eventPath, source.volume, source.loop);
            }
        }
        ImGui::SameLine();
        if(ImGui::Button("Stop"))
        {
            controller->Stop(entity);
            controller->StopPreview();
        }
    }
} // namespace EditorAudioUi
