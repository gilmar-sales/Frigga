#pragma once

#include "Editor/Ui/AssetLibrary.hpp"
#include "Editor/Ui/AudioEditRequest.hpp"
#include "Editor/Ui/AudioWidgets.hpp"
#include "Frigga/Asset/AssetRegistry.hpp"
#include "Frigga/Audio/AudioController.hpp"
#include "Frigga/ECS/Components/AudioSourceComponent.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Freyr/Freyr.hpp>
#include <imgui.h>

#include <algorithm>
#include <string>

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
        std::string out{path};
        std::ranges::replace(out, '\\', '/');
        return out;
    }

    /// The bank event of @p path, null for clips and unknown names.
    inline const fg::AudioBankEventDef *FindBankEvent(const fg::AssetRegistry &assets,
                                                      std::string_view path)
    {
        for(const auto &bank: assets.GetBanks())
        {
            for(const auto &event: bank.definition.events)
            {
                if(event.path == path)
                {
                    return &event;
                }
            }
        }
        return nullptr;
    }

    /// One searchable list of bank events and audio clips. True when @p value changed.
    inline bool SoundPicker(const char *label, std::string &value,
                            const skr::Arc<fg::AssetRegistry> &assets, AssetLibrary &library)
    {
        bool changed       = false;
        const auto useClip = [&](const editorassets::AssetRecord &record,
                                 editorassets::AssetHandle handle) {
            if(library.Database().AcquireAudioClip(handle, *assets))
            {
                value   = record.path;
                changed = true;
            }
        };

        if(ImGui::BeginCombo(label, value.empty() ? "(none)" : value.c_str(),
                             ImGuiComboFlags_HeightLargest))
        {
            static std::string filter;
            if(ImGui::IsWindowAppearing())
            {
                filter.clear();
                ImGui::SetKeyboardFocusHere();
                // Banks list their events only once loaded.
                for(const auto &bank: assets->DiscoverBankFiles())
                {
                    (void)assets->AcquireBank(bank);
                }
            }
            ImGui::SetNextItemWidth(-1.0f);
            InputText("##search", filter, "Search events and clips...");
            if(ImGui::Selectable("(none)", value.empty()))
            {
                value.clear();
                changed = true;
            }
            ImGui::SeparatorText("Events");
            for(const auto &path: assets->GetAllEventPaths())
            {
                if(Matches(path, filter) && ImGui::Selectable(path.c_str(), path == value))
                {
                    value   = path;
                    changed = true;
                }
            }
            ImGui::SeparatorText("Clips");
            const auto &database = library.Database();
            for(const auto handle: database.ByType(editorassets::AssetType::AudioClip))
            {
                const auto &record = *database.Resolve(handle);
                if(Matches(record.path, filter) &&
                   ImGui::Selectable(record.path.c_str(), record.path == value))
                {
                    useClip(record, handle);
                }
            }
            ImGui::EndCombo();
        }

        if(ImGui::BeginDragDropTarget())
        {
            if(const auto *payload = ImGui::AcceptDragDropPayload(kEventDragId))
            {
                value   = NormalizeAudioRef(static_cast<const char *>(payload->Data));
                changed = true;
            }
            if(const auto *payload = ImGui::AcceptDragDropPayload(kAssetDragPayloadId))
            {
                const auto handle  = *static_cast<const AssetDragPayload *>(payload->Data);
                const auto *record = library.Database().Resolve(handle);
                if(record && record->type == editorassets::AssetType::AudioClip)
                {
                    useClip(*record, handle);
                }
            }
            ImGui::EndDragDropTarget();
        }
        return changed;
    }

    inline void DrawSourceFields(fg::AudioSourceComponent &source,
                                 const skr::Arc<fg::AssetRegistry> &assets, AssetLibrary &library,
                                 const skr::Arc<fg::AudioController> &controller, fr::Entity entity,
                                 bool editingLocked, bool showTransport)
    {
        ImGui::BeginDisabled(editingLocked);

        std::string sound = source.eventPath;
        if(SoundPicker("Sound", sound, assets, library) && !editingLocked)
        {
            source.eventPath = sound;
        }

        const auto *event = FindBankEvent(*assets, source.eventPath);
        if(event && ImGui::Button("Edit event"))
        {
            g_editEventRequest = source.eventPath;
        }

        ImGui::DragFloat("Volume", &source.volume, 0.01f, 0.0f, 2.0f, "%.2f");
        ImGui::DragFloat("Pitch", &source.pitch, 0.01f, 0.1f, 4.0f, "%.2f");
        ImGui::Checkbox("Play On Awake", &source.playOnAwake);
        ImGui::Checkbox("Loop", &source.loop);
        ImGui::Checkbox("3D", &source.is3D);
        if(source.is3D)
        {
            const bool overridden = event && event->attenuation.overrideSource;
            ImGui::BeginDisabled(overridden);
            ImGui::DragFloat("Min Distance", &source.minDistance, 0.1f, 0.1f, 100.0f, "%.1f");
            ImGui::DragFloat("Max Distance", &source.maxDistance, 0.5f, 1.0f, 500.0f, "%.1f");
            ImGui::EndDisabled();
            if(overridden)
            {
                ImGui::PushTextWrapPos();
                ImGui::TextDisabled("The event sets its own distances (%.1f to %.1f m). Change "
                                    "them in its 3D attenuation.",
                                    event->attenuation.minDistance, event->attenuation.maxDistance);
                ImGui::PopTextWrapPos();
            }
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
