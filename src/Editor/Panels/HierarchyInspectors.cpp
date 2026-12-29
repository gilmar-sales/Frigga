#include <Frigga/ECS/Components/NavigationComponents.hpp>
#include <Frigga/ECS/Components/PhysicsJointComponent.hpp>
#include "HierarchyLayer.hpp"
#include "Editor/Theme/Carbon.hpp"
#include <Frigga/Scene/SceneEvents.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>

#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/App/DockLayout.hpp"
#include "Editor/Panels/ResourcesLayer.hpp"
#include "Editor/Preferences/PreferencesStore.hpp"
#include "Editor/Ui/AudioComponentInspector.hpp"
#include "Editor/Ui/ComponentClipboard.hpp"
#include "Editor/Ui/FontPicker.hpp"
#include "Editor/Ui/MaterialInspector.hpp"
#include "Editor/Theme/UiScale.hpp"
#include "Frigga/Asset/FreyaHandles.hpp"
#include "Frigga/ECS/Components/AnimatorComponent.hpp"
#include "Frigga/ECS/Components/AudioSourceComponent.hpp"
#include "Frigga/ECS/Components/BillboardComponent.hpp"
#include "Frigga/ECS/Components/TerrainComponent.hpp"
#include "Frigga/ECS/Components/BillboardTextComponent.hpp"
#include "Frigga/ECS/Components/CameraComponent.hpp"
#include "Frigga/ECS/Components/EntityRef.hpp"
#include "Frigga/ECS/Components/PostProcessComponent.hpp"
#include "Frigga/ECS/Components/HealthBarComponent.hpp"
#include "Frigga/ECS/Components/LightComponent.hpp"
#include "Frigga/ECS/Components/MaterialComponent.hpp"
#include "Frigga/ECS/Components/MeshComponent.hpp"
#include "Frigga/ECS/Components/NameComponent.hpp"
#include "Frigga/ECS/Components/ParticleEmitterComponent.hpp"
#include "Frigga/ECS/Components/PrefabComponent.hpp"
#include "Frigga/ECS/Components/RigidBodyComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/Components/UserDataComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"
#include "Frigga/Gui/DragCursorLock.hpp"
#include "Frigga/Module/FriComponentInspector.hpp"
#include "Frigga/Module/GameplayTypeIds.hpp"
#include "Frigga/Rendering/PostProcessCatalog.hpp"
#include "Frigga/Scene/Prefab.hpp"
#include "Frigga/Scene/SceneSerializer.hpp"


#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <format>
#include <imgui.h>
#include <map>
#include <sstream>
#include <system_error>
#include <utility>
#include <vector>

namespace
{
    [[nodiscard]] bool HasAncestorAnimator(fr::Registry &registry, fr::Entity entity)
    {
        return registry.FindAncestorWith<fg::AnimatorComponent>(entity) != fr::NullEntity;
    }

    void DrawNamedProperty(fg::NamedProperty &property, fr::Registry *registry)
    {
        ImGui::PushID(property.name.c_str());
        auto &value = property.value;
        switch(value.kind)
        {
        case fg::PropertyKind::Bool:
            Carbon::Checkbox(property.name.c_str(), &value.boolValue);
            break;
        case fg::PropertyKind::Int64: {
            int asInt = static_cast<int>(value.intValue);
            if(ImGui::InputInt(property.name.c_str(), &asInt))
            {
                value.intValue = asInt;
            }
            break;
        }
        case fg::PropertyKind::Float:
            ImGui::DragFloat(property.name.c_str(), &value.floatValue, 0.01f);
            break;
        case fg::PropertyKind::String: {
            char buffer[256];
            std::snprintf(buffer, sizeof(buffer), "%s", value.stringValue.c_str());
            if(ImGui::InputText(property.name.c_str(), buffer, sizeof(buffer)))
            {
                value.stringValue = buffer;
            }
            break;
        }
        case fg::PropertyKind::Vec2:
            ImGui::DragFloat2(property.name.c_str(), &value.vec2Value[0], 0.01f);
            break;
        case fg::PropertyKind::Vec3:
            ImGui::DragFloat3(property.name.c_str(), &value.vec3Value[0], 0.01f);
            break;
        case fg::PropertyKind::Vec4:
            ImGui::DragFloat4(property.name.c_str(), &value.vec4Value[0], 0.01f);
            break;
        case fg::PropertyKind::Entity: {
            fg::EntityRef ref{};
            ref.id = value.intValue < 0 ? fr::NullEntity : static_cast<fr::Entity>(value.intValue);
            fg::FriComponentInspector ui;
            ui.registry = registry;
            if(ui.EntityField(property.name.c_str(), ref))
            {
                value.intValue = ref.id == fr::NullEntity ? -1 : static_cast<std::int64_t>(ref.id);
            }
            break;
        }
        }
        ImGui::PopID();
    }
} // namespace


void HierarchyLayer::drawPrefabInspector(fr::Entity selection)
{
    mRegistry->TryGetComponents<fg::PrefabComponent>(selection, [](fg::PrefabComponent &prefab) {
        if(ImGui::CollapsingHeader("Prefab", ImGuiTreeNodeFlags_DefaultOpen))
        {
            ImGui::TextWrapped("Source: Resources/%s", prefab.source.c_str());
            ImGui::TextDisabled("Double-click the prefab in Resources to spawn another copy.");
        }
    });
}

void HierarchyLayer::drawTransformInspector(fr::Entity selection)
{
    mRegistry->TryGetComponents<fg::TransformComponent>(
        selection, [this, selection](fg::TransformComponent &transform) {
            const bool hasParent = mRegistry->GetParent(selection) != fr::NullEntity;
            const char *header   = hasParent ? "Transform (Local)" : "Transform Component";

            if(drawComponentHeader(header, "transform"))
            {
                bool changed = ImGui::DragFloat3("Position", &transform.position[0], 0.1f, 0.0f, 0.0f, "%.3f",
                                                        ImGuiSliderFlags_ColorMarkers);
                fg::DragCursorLock::HoldForLastItem();

                fra::Vec3 &degrees = mRotationEdit.Sync(selection, transform.rotation);
                const bool rotated = ImGui::DragFloat3("Rotation", &degrees[0], 0.1f, 0.0f, 0.0f, "%.3f",
                                                        ImGuiSliderFlags_ColorMarkers);
                fg::DragCursorLock::HoldForLastItem();
                if(rotated)
                {
                    transform.rotation = mRotationEdit.Commit();
                    changed            = true;
                }
                changed |= ImGui::DragFloat3("Scale", &transform.scale[0], 0.1f, 0.0f, 0.0f, "%.3f",
                                                        ImGuiSliderFlags_ColorMarkers);
                fg::DragCursorLock::HoldForLastItem();
                if(changed)
                {
                    fg::TransformUtil::MarkDirty(*mRegistry, selection);
                }
            }
        });
}

void HierarchyLayer::drawCameraInspector(fr::Entity selection)
{
    mRegistry->TryGetComponents<fg::CameraComponent>(
        selection, [this, selection](fg::CameraComponent &camera) {
            if(drawComponentHeader("Camera Component", "camera"))
            {
                ImGui::DragFloat("FOV", &camera.fovDegrees, 0.1f, 1.0f, 179.0f);
                ImGui::DragFloat("Near", &camera.nearPlane, 0.01f, 0.001f, 100.0f);
                ImGui::DragFloat("Far", &camera.farPlane, 1.0f, 1.0f, 10000.0f);

                bool primary = camera.primary;
                ImGui::BeginDisabled(camera.locked && camera.primary);
                if(Carbon::Checkbox("Primary", &primary))
                {
                    if(primary)
                    {
                        setPrimaryCamera(selection);
                    }
                    else if(!camera.locked)
                    {
                        camera.primary = false;
                    }
                }
                ImGui::EndDisabled();

                if(camera.locked)
                {
                    ImGui::TextDisabled("Locked (Main Camera)");
                }
            }
        });
}

void HierarchyLayer::drawAudioListenerInspector(fr::Entity selection)
{
    mRegistry->TryGetComponents<fg::AudioListenerComponent>(
        selection, [this, selection](fg::AudioListenerComponent &listener) {
            bool open = true;
            if(drawComponentHeader("Audio Listener", "audioListener", &open))
            {
                EditorAudioUi::DrawListenerFields(listener, mSimulation->IsPlaying());
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::AudioListenerComponent>(selection);
            }
        });
}

void HierarchyLayer::drawAudioSourceInspector(fr::Entity selection)
{
    mRegistry->TryGetComponents<fg::AudioSourceComponent>(
        selection, [this, selection](fg::AudioSourceComponent &source) {
            bool open = true;
            if(drawComponentHeader("Audio Source", "audioSource", &open))
            {
                ImGui::PushID(static_cast<int>(selection));
                EditorAudioUi::DrawSourceFields(source, mAssets, *mLibrary, mAudioController, selection,
                                                mSimulation->IsPlaying(), true);
                ImGui::PopID();
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::AudioSourceComponent>(selection);
            }
        });
}

void HierarchyLayer::drawAudioZoneInspector(fr::Entity selection)
{
    mRegistry->TryGetComponents<fg::AudioZoneComponent>(
        selection, [this, selection](fg::AudioZoneComponent &zone) {
            const auto text = [](const char *label, std::string &value) {
                char buffer[256] = {};
                value.copy(buffer, sizeof(buffer) - 1);
                if(ImGui::InputText(label, buffer, sizeof(buffer)))
                {
                    value = buffer;
                }
            };

            bool open = true;
            if(drawComponentHeader("Audio Zone", "audioZone", &open))
            {
                ImGui::PushID("audioZone");
                ImGui::BeginDisabled(mSimulation->IsPlaying());
                int shape = static_cast<int>(zone.shape);
                if(ImGui::Combo("Shape", &shape, "Box\0Sphere\0"))
                {
                    zone.shape = static_cast<fg::AudioZoneShape>(shape);
                }
                if(zone.shape == fg::AudioZoneShape::Box)
                {
                    ImGui::DragFloat3("Half Extents", &zone.halfExtents[0], 0.1f, 0.0f, 10000.0f);
                }
                else
                {
                    ImGui::DragFloat("Radius", &zone.radius, 0.1f, 0.0f, 10000.0f);
                }
                ImGui::DragFloat("Blend Distance", &zone.blendDistance, 0.1f, 0.0f, 10000.0f);
                ImGui::DragInt("Priority", &zone.priority);
                text("Snapshot", zone.snapshot);
                text("Reverb Bus", zone.reverbBus);
                ImGui::DragFloat("Send", &zone.sendDb, 0.5f, -60.0f, 12.0f, "%.1f dB");
                text("Ambience Event", zone.ambienceEvent);
                ImGui::EndDisabled();
                ImGui::PopID();
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::AudioZoneComponent>(selection);
            }
        });
}

void HierarchyLayer::drawTerrainInspector(fr::Entity selection)
{
    mRegistry->TryGetComponents<fg::TerrainComponent>(
        selection, [this, selection](fg::TerrainComponent &terrain) {
            bool open = true;
            if(ImGui::CollapsingHeader("Terrain", &open, ImGuiTreeNodeFlags_DefaultOpen) &&
               !mSimulation->IsPlaying())
            {
                ImGui::PushID("terrain");
                mTerrain->Select(selection);
                mTerrain->Draw(terrain, mWindow.get(), mAssets->CatalogGeneration(), *mLibrary);
                ImGui::PopID();
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mTerrain->Reset();
                mRegistry->RemoveComponent<fg::TerrainComponent>(selection);
            }
        });
}

void HierarchyLayer::drawBillboardInspector(fr::Entity selection)
{
    mRegistry->TryGetComponents<fg::BillboardComponent>(
        selection, [this, selection](fg::BillboardComponent &billboard) {
            bool open = true;
            if(drawComponentHeader("Billboard", "billboard", &open))
            {
                ImGui::DragFloat2("Size", &billboard.size[0], 0.01f, 0.01f, 50.0f);
                ImGui::ColorEdit4("Color", &billboard.color[0]);
                ImGui::DragFloat4("UV Rect", &billboard.uvRect[0], 0.01f, 0.0f, 1.0f);
                ImGui::DragFloat2("Local Offset", &billboard.localOffset[0], 0.01f);
                int align = static_cast<int>(billboard.align);
                if(ImGui::Combo("Align", &align, "Screen\0Cylindrical\0"))
                {
                    billboard.align = static_cast<fra::BillboardAlign>(align);
                }
                int blend = static_cast<int>(billboard.blend);
                if(ImGui::Combo("Blend", &blend, "Alpha\0Additive\0"))
                {
                    billboard.blend = static_cast<fra::BillboardBlend>(blend);
                }
                int layer = static_cast<int>(billboard.layer);
                if(ImGui::Combo("Layer", &layer, "Vfx\0Ui\0"))
                {
                    billboard.layer = static_cast<fra::BillboardLayer>(layer);
                }
                Carbon::Checkbox("Depth Test", &billboard.depthTest);
                Carbon::Checkbox("SDF", &billboard.sdf);
                ImGui::DragFloat("Clip Max", &billboard.clipMax, 0.01f, 0.0f, 1.0f);
                bool texChanged = false;
                drawTextureSlot("Texture", PendingTextureSlot::Billboard, billboard.textureId,
                                texChanged);
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::BillboardComponent>(selection);
            }
        });
}

void HierarchyLayer::drawParticleEmitterInspector(fr::Entity selection)
{
    mRegistry->TryGetComponents<fg::ParticleEmitterComponent>(
        selection, [this, selection](fg::ParticleEmitterComponent &particles) {
            bool open = true;
            if(drawComponentHeader("Particle Emitter", "particles", &open))
            {
                auto &emitter = particles.runtime;
                Carbon::Checkbox("Playing", &particles.playing);
                ImGui::DragFloat3("Velocity", &emitter.velocity[0], 0.01f);
                ImGui::DragFloat3("Jitter", &emitter.velocityJitter[0], 0.01f);
                ImGui::DragFloat("Spawn Rate", &emitter.spawnRate, 0.1f, 0.0f, 500.0f);
                ImGui::DragFloat("Lifetime", &emitter.lifetime, 0.01f, 0.05f, 10.0f);
                ImGui::DragFloat("Size Start", &emitter.size0, 0.01f, 0.0f, 5.0f);
                ImGui::DragFloat("Size End", &emitter.size1, 0.01f, 0.0f, 5.0f);
                ImGui::ColorEdit4("Color Start", &emitter.color0[0]);
                ImGui::ColorEdit4("Color End", &emitter.color1[0]);
                int blend = static_cast<int>(emitter.blend);
                if(ImGui::Combo("Blend", &blend, "Alpha\0Additive\0"))
                {
                    emitter.blend = static_cast<fra::BillboardBlend>(blend);
                }
                int maxParticles = static_cast<int>(emitter.maxParticles);
                if(ImGui::DragInt("Max Particles", &maxParticles, 1.0f, 1, 4096))
                {
                    emitter.maxParticles = static_cast<std::uint32_t>(maxParticles);
                }
                bool texChanged = false;
                drawTextureSlot("Texture", PendingTextureSlot::Particle, particles.textureId,
                                texChanged);
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::ParticleEmitterComponent>(selection);
            }
        });
}

void HierarchyLayer::drawHealthBarInspector(fr::Entity selection)
{
    mRegistry->TryGetComponents<fg::HealthBarComponent>(
        selection, [this, selection](fg::HealthBarComponent &bar) {
            bool open = true;
            if(drawComponentHeader("Health Bar", "healthBar", &open))
            {
                ImGui::SliderFloat("Fill", &bar.fill, 0.0f, 1.0f);
                ImGui::DragFloat("Width", &bar.width, 0.01f, 0.05f, 10.0f);
                ImGui::DragFloat("Height", &bar.height, 0.01f, 0.01f, 2.0f);
                ImGui::DragFloat3("Offset", &bar.offset[0], 0.01f);
                ImGui::ColorEdit4("Background", &bar.background[0]);
                ImGui::ColorEdit4("Foreground", &bar.foreground[0]);
                int align = static_cast<int>(bar.align);
                if(ImGui::Combo("Align", &align, "Screen\0Cylindrical\0"))
                {
                    bar.align = static_cast<fra::BillboardAlign>(align);
                }
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::HealthBarComponent>(selection);
            }
        });
}

void HierarchyLayer::drawBillboardTextInspector(fr::Entity selection)
{
    mRegistry->TryGetComponents<fg::BillboardTextComponent>(
        selection, [this, selection](fg::BillboardTextComponent &label) {
            bool open = true;
            if(drawComponentHeader("Billboard Text", "billboardText", &open))
            {
                char textBuf[256];
                std::snprintf(textBuf, sizeof(textBuf), "%s", label.text.c_str());
                if(ImGui::InputText("Text", textBuf, sizeof(textBuf)))
                {
                    label.text = textBuf;
                }
                EditorFontUi::DrawFontCombo("Font", label.fontId, mAssets,
                                            mSimulation->IsPlaying());
                ImGui::DragFloat("Height", &label.heightMeters, 0.01f, 0.02f, 5.0f);
                ImGui::DragFloat3("Offset", &label.offset[0], 0.01f);
                ImGui::ColorEdit4("Color", &label.color[0]);
                ImGui::DragFloat("Border Width", &label.borderWidth, 0.1f, 0.0f, 8.0f);
                ImGui::ColorEdit4("Border Color", &label.borderColor[0]);
                int align = static_cast<int>(label.align);
                if(ImGui::Combo("Align", &align, "Screen\0Cylindrical\0"))
                {
                    label.align = static_cast<fra::BillboardAlign>(align);
                }
                int layer = static_cast<int>(label.layer);
                if(ImGui::Combo("Layer", &layer, "Vfx\0Ui\0"))
                {
                    label.layer = static_cast<fra::BillboardLayer>(layer);
                }
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::BillboardTextComponent>(selection);
            }
        });
}

void HierarchyLayer::drawPostProcessInspector(fr::Entity selection)
{
    mRegistry->TryGetComponents<fg::PostProcessComponent>(
        selection, [this, selection](fg::PostProcessComponent &fx) {
            bool open = true;
            if(drawComponentHeader("Post Process", "postProcess", &open))
            {
                int scope = static_cast<int>(fx.scope);
                if(ImGui::Combo("Scope", &scope,
                                "Scene profile\0Camera override\0Material highlight\0"))
                {
                    fx.scope = static_cast<fg::PostProcessScope>(scope);
                    if(fx.scope == fg::PostProcessScope::Highlight &&
                       !fg::SupportsHighlight(fx.kind))
                    {
                        fx.kind     = fg::PostProcessKind::Outline;
                        fx.fragment = fg::PostProcessFragmentPath(fx.kind, {});
                    }
                }
                ImGui::InputInt("Order", &fx.order);
                ImGui::TextDisabled("Lower orders run first.");
                const bool highlight = fx.scope == fg::PostProcessScope::Highlight;
                if(fx.scope == fg::PostProcessScope::Camera)
                {
                    const auto parent = mRegistry->GetParent(selection);
                    if(!mRegistry->HasComponent<fg::CameraComponent>(selection) &&
                       (parent == fr::NullEntity ||
                        !mRegistry->HasComponent<fg::CameraComponent>(parent)))
                        ImGui::TextWrapped("Requires a camera on this entity or its parent.");
                    else
                        ImGui::TextWrapped(
                            "Replaces scene passes of this preset when the camera is active.");
                }
                int kindIndex = static_cast<int>(fx.kind);
                if(highlight)
                {
                    constexpr const char *labels[] = {"Outline", "Glow", "Mu Item Glow",
                                                      "Heat Haze"};
                    static_assert(std::size(labels) == fg::kHighlightKinds.size());
                    const auto &kinds = fg::kHighlightKinds;
                    const auto it     = std::ranges::find(kinds, fx.kind);
                    int index = it == kinds.end() ? -1 : static_cast<int>(it - kinds.begin());
                    if(ImGui::Combo("Preset", &index, labels, IM_ARRAYSIZE(labels)))
                    {
                        fx.kind     = kinds[index];
                        fx.fragment = fg::PostProcessFragmentPath(fx.kind, {});
                    }
                }
                else if(ImGui::Combo("Preset", &kindIndex,
                                     "Cell\0Outline\0Color Grade\0Underwater\0Heat Haze\0Glow\0Mu "
                                     "Item Glow\0Custom\0"))
                {
                    fx.kind     = static_cast<fg::PostProcessKind>(kindIndex);
                    fx.fragment = fg::PostProcessFragmentPath(fx.kind, fx.fragment);
                }

                char nameBuf[64];
                std::snprintf(nameBuf, sizeof(nameBuf), "%s", fx.name.c_str());
                if(ImGui::InputText("Name", nameBuf, sizeof(nameBuf)))
                {
                    fx.name = nameBuf;
                }

                if(fx.kind == fg::PostProcessKind::Custom)
                {
                    char fragBuf[256];
                    std::snprintf(fragBuf, sizeof(fragBuf), "%s", fx.fragment.c_str());
                    if(ImGui::InputText("Fragment", fragBuf, sizeof(fragBuf)))
                    {
                        fx.fragment = fragBuf;
                    }
                }
                else
                {
                    ImGui::TextDisabled("Fragment: %s", fx.fragment.c_str());
                }

                Carbon::Checkbox("Enabled", &fx.enabled);
                ImGui::Separator();
                if(highlight)
                {
                    if(!mRegistry->HasComponent<fg::MaterialComponent>(selection))
                        ImGui::TextWrapped("Requires a Material component on this entity.");
                    else
                        ImGui::TextWrapped("Uses the material automatically. Shared materials and "
                                           "matching 8-bit IDs also receive the highlight. Use "
                                           "Make Unique in Material to separate shared materials.");
                }
                else if(fx.kind == fg::PostProcessKind::ColorGrade)
                {
                    ImGui::TextDisabled("Full screen. Color Grade ignores material masks.");
                }
                else
                {
                    ImGui::TextDisabled("Screen pass. The owner does not limit the effect.");
                    if(fx.kind == fg::PostProcessKind::Glow ||
                       fx.kind == fg::PostProcessKind::MuItemGlow)
                    {
                        ImGui::TextDisabled("Glow requires at least one G-buffer ID.");
                    }
                    else if(fx.kind == fg::PostProcessKind::Custom)
                    {
                        ImGui::TextDisabled("Mask support depends on the shader.");
                    }
                    else
                    {
                        ImGui::TextDisabled("Empty mask includes all materials.");
                    }
                    if(ImGui::Button("Add G-buffer ID"))
                    {
                        fx.materialMaskIds.push_back(0);
                    }
                    ImGui::SameLine();
                    if(ImGui::Button("Clear Masks"))
                    {
                        fx.materialMaskIds.clear();
                    }
                    for(std::size_t maskIndex = 0; maskIndex < fx.materialMaskIds.size(); ++maskIndex)
                    {
                        ImGui::PushID(static_cast<int>(maskIndex));
                        int maskId = static_cast<int>(fx.materialMaskIds[maskIndex]);
                        if(ImGui::DragInt("##mask", &maskId, 1.0f, 0, 255))
                        {
                            fx.materialMaskIds[maskIndex] =
                                static_cast<std::uint32_t>(std::clamp(maskId, 0, 255));
                        }
                        ImGui::SameLine();
                        if(ImGui::Button("Remove"))
                        {
                            fx.materialMaskIds.erase(fx.materialMaskIds.begin() +
                                                     static_cast<std::ptrdiff_t>(maskIndex));
                            ImGui::PopID();
                            break;
                        }
                        ImGui::PopID();
                    }
                }

                ImGui::Separator();
                switch(fx.kind)
                {
                case fg::PostProcessKind::Cell:
                    ImGui::TextDisabled("Cell shader parameters");
                    ImGui::DragFloat("Bands", &fx.bands, 0.1f, 1.0f, 16.0f);
                    ImGui::DragFloat("Edge Depth", &fx.edgeDepthScale, 0.5f, 0.0f, 400.0f);
                    ImGui::DragFloat("Edge Normal", &fx.edgeNormalScale, 0.05f, 0.0f, 20.0f);
                    ImGui::DragFloat("Strength", &fx.strength, 0.01f, 0.0f, 1.0f);
                    ImGui::ColorEdit4("Edge Color", &fx.edgeColor[0]);
                    ImGui::DragFloat("Shadow Lift", &fx.shadowLift, 0.01f, 0.0f, 1.0f);
                    ImGui::DragFloat("Edge Width", &fx.edgeWidth, 0.05f, 0.0f, 8.0f);
                    break;
                case fg::PostProcessKind::Outline:
                    ImGui::TextDisabled("Outline parameters");
                    ImGui::DragFloat("Edge Depth", &fx.edgeDepthScale, 0.5f, 0.0f, 400.0f);
                    ImGui::DragFloat("Edge Normal", &fx.edgeNormalScale, 0.05f, 0.0f, 20.0f);
                    ImGui::DragFloat("Strength", &fx.strength, 0.01f, 0.0f, 1.0f);
                    ImGui::ColorEdit4("Edge Color", &fx.edgeColor[0]);
                    ImGui::DragFloat("Edge Width", &fx.edgeWidth, 0.05f, 0.0f, 8.0f);
                    break;
                case fg::PostProcessKind::ColorGrade:
                    ImGui::TextDisabled("Color grade parameters");
                    ImGui::DragFloat("Contrast", &fx.contrast, 0.01f, 0.0f, 4.0f);
                    ImGui::DragFloat("Saturation", &fx.saturation, 0.01f, 0.0f, 4.0f);
                    ImGui::DragFloat("Exposure", &fx.exposure, 0.01f, -4.0f, 4.0f);
                    ImGui::DragFloat("Vignette", &fx.vignette, 0.01f, 0.0f, 1.0f);
                    break;
                case fg::PostProcessKind::Underwater:
                    ImGui::TextDisabled("Underwater parameters");
                    ImGui::DragFloat("Strength", &fx.strength, 0.01f, 0.0f, 2.0f);
                    ImGui::DragFloat("Tint Strength", &fx.tintStrength, 0.01f, 0.0f, 1.0f);
                    ImGui::DragFloat("Fog Density", &fx.fogDensity, 0.01f, 0.0f, 8.0f);
                    ImGui::ColorEdit4("Tint Color", &fx.tintColor[0]);
                    ImGui::DragFloat("Max Depth", &fx.maxDepth, 0.01f, 0.0f, 1.0f);
                    break;
                case fg::PostProcessKind::HeatHaze:
                    ImGui::TextDisabled("Heat haze parameters");
                    ImGui::DragFloat("Strength", &fx.strength, 0.01f, 0.0f, 2.0f);
                    ImGui::DragFloat("Speed", &fx.heatSpeed, 0.01f, 0.0f, 8.0f);
                    break;
                case fg::PostProcessKind::Glow:
                    ImGui::TextDisabled("Glow parameters");
                    ImGui::DragFloat("Intensity", &fx.glowIntensity, 0.05f, 0.0f, 16.0f);
                    ImGui::DragFloat("Radius", &fx.glowRadius, 0.1f, 0.0f, 32.0f);
                    ImGui::DragFloat("Fill", &fx.glowFill, 0.01f, 0.0f, 1.0f);
                    ImGui::ColorEdit4("Color", &fx.glowColor[0]);
                    break;
                case fg::PostProcessKind::MuItemGlow:
                    ImGui::TextDisabled("Mu item glow parameters");
                    ImGui::DragFloat("Level", &fx.muGlowLevel, 0.1f, 0.0f, 32.0f);
                    ImGui::DragFloat("Intensity", &fx.glowIntensity, 0.05f, 0.0f, 16.0f);
                    ImGui::DragFloat("Radius", &fx.glowRadius, 0.1f, 0.0f, 32.0f);
                    break;
                case fg::PostProcessKind::Custom:
                    ImGui::TextDisabled("Custom SPIR-V — push constants depend on shader");
                    break;
                }
                ImGui::TextDisabled("Inserted before Freya BillboardVfx");
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::PostProcessComponent>(selection);
            }
        });
}

void HierarchyLayer::drawLightInspector(fr::Entity selection)
{
    mRegistry->TryGetComponents<fg::LightComponent>(
        selection, [this, selection](fg::LightComponent &light) {
            bool open = true;
            if(drawComponentHeader("Light Component", "light", &open))
            {
                int typeIndex = static_cast<int>(light.type);
                if(ImGui::Combo("Type", &typeIndex, "Point\0Directional\0Spot\0Area\0"))
                {
                    light.type = static_cast<fra::LightType>(typeIndex);
                }

                ImGui::ColorEdit3("Color", &light.color[0]);
                ImGui::DragFloat("Intensity", &light.intensity, 0.1f, 0.0f, 1000.0f);
                if(ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "Relative to IBL / exposure (Dir ~0.5–1, Area ~2–4, Point ~10–20)");
                }

                if(light.type == fra::LightType::Point || light.type == fra::LightType::Spot)
                {
                    ImGui::DragFloat("Radius", &light.radius, 0.1f, 0.1f, 1000.0f);
                }

                if(light.type == fra::LightType::Spot)
                {
                    ImGui::DragFloat("Inner Angle", &light.innerAngleDegrees, 0.1f, 0.0f, 89.0f);
                    ImGui::DragFloat("Outer Angle", &light.outerAngleDegrees, 0.1f, 0.0f, 89.0f);
                    if(light.outerAngleDegrees < light.innerAngleDegrees)
                    {
                        light.outerAngleDegrees = light.innerAngleDegrees;
                    }
                }

                if(light.type == fra::LightType::Area)
                {
                    ImGui::DragFloat("Half Width", &light.halfWidth, 0.01f, 0.01f, 100.0f);
                    ImGui::DragFloat("Half Height", &light.halfHeight, 0.01f, 0.01f, 100.0f);
                }

                Carbon::Checkbox("Cast Shadows", &light.castShadows);
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::LightComponent>(selection);
            }
        });
}

void HierarchyLayer::drawMeshInspector(fr::Entity selection)
{
    mRegistry->TryGetComponents<fg::MeshComponent>(selection, [this,
                                                               selection](fg::MeshComponent &mesh) {
        bool open = true;
        if(drawComponentHeader("Mesh Component", "mesh", &open))
        {
            fg::PrimitiveType currentPrimitive = fg::PrimitiveType::Cube;
            const bool isPrimitive = mPrimitives->TryFindPrimitive(mesh.meshId, currentPrimitive);

            const fg::ModelAsset *currentModel = nullptr;
            std::uint32_t         currentSubmesh = 0;
            const bool isImported = !isPrimitive && mAssets->TryFindModelByMeshId(
                                                        mesh.meshId, currentModel, currentSubmesh);

            auto current = mLibrary->MeshItem(mesh.meshId);
            if(current.Empty())
            {
                current.name = "Unknown";
            }
            AssetItem picked;
            ImGui::PushID(static_cast<int>(selection));
            ImGui::BeginDisabled(mSimulation->IsPlaying());
            if(mLibrary->Field("Mesh",
                               editorassets::MaskOf(editorassets::AssetType::Primitive) |
                                   editorassets::MaskOf(editorassets::AssetType::Model),
                               current, picked, {.allowNone = false}) &&
               !mSimulation->IsPlaying())
            {
                // Loading may move the registry's models: currentModel is dead after this.
                if(picked.type == editorassets::AssetType::Primitive)
                {
                    mesh.meshId = mPrimitives->GetMesh(picked.primitive);
                }
                else if(const auto *model = mAssets->Resolve(
                            mLibrary->Database().AcquireModel(picked.handle, *mAssets));
                        model && !model->submeshes.empty())
                {
                    mesh.meshId = model->submeshes.front().meshId;
                }
            }
            else if(isImported && currentModel->submeshes.size() > 1)
            {
                if(ImGui::BeginCombo("Submesh", std::to_string(currentSubmesh).c_str()))
                {
                    for(std::size_t i = 0; i < currentModel->submeshes.size(); ++i)
                    {
                        if(ImGui::Selectable(std::to_string(i).c_str(), i == currentSubmesh))
                        {
                            mesh.meshId = currentModel->submeshes[i].meshId;
                        }
                    }
                    ImGui::EndCombo();
                }
            }
            ImGui::EndDisabled();
            ImGui::PopID();

            Carbon::Checkbox("Cast Shadows", &mesh.castShadows);

            if(!mRegistry->HasComponent<fg::AnimatorComponent>(selection) &&
               HasAncestorAnimator(*mRegistry, selection))
            {
                ImGui::TextDisabled("Skin from parent Animator");
            }

            if(!isPrimitive)
            {
                ImGui::TextDisabled("Mesh ID: %u", mesh.meshId);
            }
        }
        if(!open && !mSimulation->IsPlaying())
        {
            mRegistry->RemoveComponent<fg::MeshComponent>(selection);
            fg::TransformUtil::Flush(*mRegistry);
        }
    });
}

void HierarchyLayer::drawMaterialInspector(fr::Entity selection)
{
    mRegistry->TryGetComponents<fg::MaterialComponent>(
        selection, [this, selection](fg::MaterialComponent &material) {
            bool open = true;
            if(drawComponentHeader("Material Component", "material", &open))
            {
                ImGui::BeginDisabled(mSimulation->IsPlaying());

                const auto defaultMaterial = mPrimitives->GetDefaultMaterial();
                bool isShared              = material.materialId == defaultMaterial ||
                                             mAssets->IsSharedMaterial(material.materialId);

                ImGui::Text("Material ID: %u%s", material.materialId, isShared ? " (shared)" : "");
                if(isShared)
                {
                    ImGui::TextDisabled("Make Unique before editing factors/maps.");
                }

                if(ImGui::Button("Assign Default"))
                {
                    material.materialId = defaultMaterial;
                }
                ImGui::SameLine();
                if(ImGui::Button("Make Unique"))
                {
                    material.materialId =
                        mAssets->DuplicateMaterial(material.materialId, "Unique Material");
                }

                AssetItem picked;
                ImGui::PushID(static_cast<int>(selection));
                if(mLibrary->Field("Material",
                                   editorassets::MaskOf(editorassets::AssetType::Material),
                                   mLibrary->MaterialItem(material.materialId), picked,
                                   {.allowNone = false}) &&
                   !mSimulation->IsPlaying())
                {
                    material.materialId = picked.materialId;
                }
                ImGui::PopID();

                const bool isDefault  = material.materialId == defaultMaterial;
                isShared              = isDefault || mAssets->IsSharedMaterial(material.materialId);
                const auto &materials = mAssets->GetMaterials();
                const bool canOpenInShading =
                    isDefault || (!isShared && std::ranges::find(materials, material.materialId,
                                                                 &fg::MaterialAsset::materialId) !=
                                                   materials.end());
                ImGui::BeginDisabled(!canOpenInShading);
                if(Carbon::Button("Open in Shading", Carbon::ButtonKind::Ghost, 0, Carbon::kSizeSm))
                {
                    mMaterialSelection->RequestOpenInShading(material.materialId);
                }
                ImGui::EndDisabled();

                ImGui::BeginDisabled(isShared);
                auto info = mPrimitives->GetMaterialCreateInfo(material.materialId);

                EditorMaterialUi::TextureSlotContext textureCtx{
                    .assets        = mAssets,
                    .materialId    = material.materialId,
                    .editingLocked = mSimulation->IsPlaying() || isShared,
                    .library       = mLibrary.get(),
                    .requestImport =
                        [this](EditorMaterialUi::TextureSlot slot) {
                            switch(slot)
                            {
                            case EditorMaterialUi::TextureSlot::Albedo:
                                requestTextureForSlot(PendingTextureSlot::Albedo);
                                break;
                            case EditorMaterialUi::TextureSlot::Normal:
                                requestTextureForSlot(PendingTextureSlot::Normal);
                                break;
                            case EditorMaterialUi::TextureSlot::Roughness:
                                requestTextureForSlot(PendingTextureSlot::Roughness);
                                break;
                            case EditorMaterialUi::TextureSlot::Emissive:
                                requestTextureForSlot(PendingTextureSlot::Emissive);
                                break;
                            case EditorMaterialUi::TextureSlot::Metalness:
                                requestTextureForSlot(PendingTextureSlot::Metalness);
                                break;
                            case EditorMaterialUi::TextureSlot::Occlusion:
                                requestTextureForSlot(PendingTextureSlot::Occlusion);
                                break;
                            }
                        },
                };

                ImGui::PushID(static_cast<int>(selection));
                ImGui::PushID(static_cast<int>(material.materialId));
                if(EditorMaterialUi::DrawMaterialCreateInfo(info, textureCtx))
                {
                    mAssets->UpdateMaterial(material.materialId, info);
                }
                ImGui::PopID();
                ImGui::PopID();
                ImGui::EndDisabled();

                ImGui::EndDisabled();
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::MaterialComponent>(selection);
            }
        });
}

void HierarchyLayer::drawRigidBodyInspector(fr::Entity selection)
{
    mRegistry->TryGetComponents<fg::RigidBodyComponent>(
        selection, [this, selection](fg::RigidBodyComponent &rigidBody) {
            bool open = true;
            if(drawComponentHeader("Rigid Body Component", "rigidBody", &open))
            {
                ImGui::BeginDisabled(mSimulation->IsPlaying());
                int motion = static_cast<int>(rigidBody.motion);
                if(ImGui::Combo("Motion", &motion, "Static\0Kinematic\0Dynamic\0"))
                {
                    rigidBody.motion = static_cast<fg::BodyMotionType>(motion);
                    if(rigidBody.motion == fg::BodyMotionType::Static)
                    {
                        rigidBody.collisionLayer = 0;
                    }
                    else if(rigidBody.collisionLayer == 0)
                    {
                        rigidBody.collisionLayer = 1;
                    }
                }

                int shape = static_cast<int>(rigidBody.shape);
                if(ImGui::Combo("Collider", &shape, "Box\0Sphere\0Capsule\0Mesh\0"))
                {
                    rigidBody.shape = static_cast<fg::ColliderShape>(shape);
                }

                switch(rigidBody.shape)
                {
                case fg::ColliderShape::Box:
                    ImGui::DragFloat3("Half Extents", &rigidBody.halfExtents[0], 0.01f, 0.001f,
                                      1000.0f, "%.3f", ImGuiSliderFlags_ColorMarkers);
                    break;
                case fg::ColliderShape::Sphere:
                    ImGui::DragFloat("Radius", &rigidBody.radius, 0.01f, 0.001f, 1000.0f);
                    break;
                case fg::ColliderShape::Capsule:
                    ImGui::DragFloat("Radius", &rigidBody.radius, 0.01f, 0.001f, 1000.0f);
                    ImGui::DragFloat("Height", &rigidBody.height, 0.01f, 0.001f, 1000.0f);
                    break;
                case fg::ColliderShape::Mesh:
                    ImGui::TextDisabled("Convex hull of the entity's mesh and its children");
                    break;
                }

                ImGui::DragFloat3("Center Offset", &rigidBody.centerOffset[0], 0.01f, 0.0f, 0.0f,
                                  "%.3f", ImGuiSliderFlags_ColorMarkers);
                if(ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "Local-space offset of the collider relative to the entity transform.");
                }

                ImGui::BeginDisabled(rigidBody.motion == fg::BodyMotionType::Static);
                ImGui::DragFloat("Mass", &rigidBody.mass, 0.01f, 0.001f, 100000.0f);
                ImGui::EndDisabled();
                ImGui::DragFloat("Friction", &rigidBody.friction, 0.01f, 0.0f, 10.0f);
                ImGui::DragFloat("Restitution", &rigidBody.restitution, 0.01f, 0.0f, 1.0f);
                Carbon::Checkbox("Is Sensor", &rigidBody.isSensor);
                if(ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "Trigger volume: no collision response; emits enter/stay/exit events.");
                }

                int layer = rigidBody.collisionLayer;
                if(ImGui::SliderInt("Collision Layer", &layer, 0, 15))
                {
                    rigidBody.collisionLayer = static_cast<std::uint8_t>(layer);
                }
                if(ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "Object layer 0..15. Static bodies are remapped to layer 0 on Play.");
                }

                ImGui::Text("Collide With Layers");
                if(ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "Collision is mutual: both layers must include each other in their masks.");
                }
                for(int bit = 0; bit < 16; ++bit)
                {
                    if(bit % 8 != 0)
                    {
                        ImGui::SameLine();
                    }
                    bool value = (rigidBody.collideWithLayers & (1u << bit)) != 0;
                    ImGui::PushID(bit);
                    const auto label = std::format("{}", bit);
                    if(Carbon::Checkbox(label.c_str(), &value))
                    {
                        if(value)
                        {
                            rigidBody.collideWithLayers |= static_cast<std::uint16_t>(1u << bit);
                        }
                        else
                        {
                            rigidBody.collideWithLayers &= static_cast<std::uint16_t>(~(1u << bit));
                        }
                    }
                    ImGui::PopID();
                }
                ImGui::TextDisabled("Mask: 0x%04X", rigidBody.collideWithLayers);
                ImGui::EndDisabled();

                if(rigidBody.body.IsValid())
                {
                    ImGui::TextDisabled("Body ID: %u", rigidBody.body.id);
                }
                else if(mSimulation->IsPlaying())
                {
                    ImGui::TextDisabled("Collider edits apply after Stop");
                }
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::RigidBodyComponent>(selection);
            }
        });
}

void HierarchyLayer::drawAnimatorInspector(fr::Entity selection)
{
    mRegistry->TryGetComponents<fg::AnimatorComponent>(
        selection, [this, selection](fg::AnimatorComponent &animator) {
            bool open = true;
            if(drawComponentHeader("Animator Component", "animator", &open))
            {
                ImGui::BeginDisabled(mSimulation->IsPlaying());

                const auto source =
                    animator.modelSource.empty()
                        ? AssetItem {}
                        : AssetItem::File(editorassets::AssetType::Model, animator.modelSource);
                AssetItem picked;
                ImGui::PushID(static_cast<int>(selection));
                if(mLibrary->Field("Model Source",
                                   editorassets::MaskOf(editorassets::AssetType::Model), source,
                                   picked, {.onlyAnimated = true}) &&
                   !mSimulation->IsPlaying())
                {
                    if(picked.Empty() || mLibrary->Database().AcquireModel(picked.handle, *mAssets))
                    {
                        animator.modelSource = picked.path;
                        animator.clipName.clear();
                        animator.timeSec = 0.0f;
                    }
                }
                ImGui::PopID();

                if(ImGui::BeginCombo("Clip", animator.clipName.empty() ? "(first clip)"
                                                                       : animator.clipName.c_str()))
                {
                    if(ImGui::Selectable("(first clip)", animator.clipName.empty()))
                    {
                        animator.clipName.clear();
                        animator.timeSec = 0.0f;
                    }

                    // Clips are known once the model is loaded.
                    if(!mAssets->FindModel(animator.modelSource) &&
                       mLibrary->Database().Find(animator.modelSource))
                    {
                        (void)mAssets->AcquireModel(animator.modelSource);
                    }
                    if(const auto *model = mAssets->FindModel(animator.modelSource);
                       model != nullptr)
                    {
                        for(const auto &clip: model->clips)
                        {
                            const bool selected = animator.clipName == clip.name;
                            if(ImGui::Selectable(clip.name.c_str(), selected))
                            {
                                animator.clipName = clip.name;
                                animator.timeSec  = 0.0f;
                            }
                        }
                    }
                    ImGui::EndCombo();
                }

                ImGui::DragFloat("Speed", &animator.speed, 0.01f, 0.0f, 8.0f, "%.2f");
                Carbon::Checkbox("Playing", &animator.playing);
                ImGui::SameLine();
                Carbon::Checkbox("Loop", &animator.loop);
                Carbon::Checkbox("Use GPU", &animator.useGpu);
                ImGui::SameLine();
                Carbon::Checkbox("Preview in Edit", &animator.previewInEdit);
                Carbon::Checkbox("Use Anim Graph", &animator.useAnimGraph);
                ImGui::Separator();
                ImGui::TextDisabled("Clip events (play mode)");
                Carbon::Checkbox("Route Clip Events", &animator.routeClipEvents);
                char footstepBuf[256];
                std::snprintf(footstepBuf, sizeof(footstepBuf), "%s",
                              animator.footstepEventPath.c_str());
                if(ImGui::InputText("Footstep Event Path", footstepBuf, sizeof(footstepBuf)))
                {
                    animator.footstepEventPath = footstepBuf;
                }
                ImGui::TextDisabled("Footstep.* markers use this audio path when set.");
                ImGui::TextDisabled("Bones: offset %u count %u", animator.boneOffset,
                                    animator.boneCount);
                ImGui::EndDisabled();
            }
            if(!open && !mSimulation->IsPlaying())
            {
                mRegistry->RemoveComponent<fg::AnimatorComponent>(selection);
            }
        });
}

void HierarchyLayer::drawUserComponentInspectors(fr::Entity selection)
{
    if(mUserComponents)
    {
        const auto types = mUserComponents->GetTypes();
        for(std::size_t typeIndex = 0; typeIndex < types.size(); ++typeIndex)
        {
            const auto &ops = types[typeIndex];
            if(!ops.has || !ops.has(*mRegistry, selection))
            {
                continue;
            }

            ImGui::PushID(static_cast<int>(typeIndex));

            bool open                  = true;
            const std::string userKind = std::format("user:{}", ops.typeId);
            if(drawComponentHeader(ops.displayName.c_str(), userKind, &open))
            {
                if(ops.drawInspector)
                {
                    fg::FriComponentInspector ui;
                    ui.entity   = selection;
                    ui.registry = mRegistry.get();
                    ui.playing  = mSimulation->IsPlaying();
                    if(mRegistry->HasComponent<fg::RigidBodyComponent>(selection))
                    {
                        mRegistry->TryGetComponents<fg::RigidBodyComponent>(
                            selection, [&](fg::RigidBodyComponent &rb) {
                                ui.hasCharacter = rb.body.IsValid();
                                ui.characterId  = rb.body.id;
                            });
                    }
                    ops.drawInspector(*mRegistry, selection, ui);
                }
                else
                {
                    fg::UserComponentInstance instance{};
                    if(ops.toInstance && ops.toInstance(*mRegistry, selection, instance))
                    {
                        ImGui::BeginDisabled(mSimulation->IsPlaying());
                        for(auto &property: instance.properties)
                        {
                            DrawNamedProperty(property, mRegistry.get());
                        }
                        ImGui::EndDisabled();
                        if(!mSimulation->IsPlaying() && ops.fromInstance)
                        {
                            ops.fromInstance(*mRegistry, selection, instance);
                        }
                    }
                }
            }

            if(!open && !mSimulation->IsPlaying() && ops.remove)
            {
                ops.remove(*mRegistry, selection);
                fg::TransformUtil::Flush(*mRegistry);
            }
            ImGui::PopID();
        }
    }
}
