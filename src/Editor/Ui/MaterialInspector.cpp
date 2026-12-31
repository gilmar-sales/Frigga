#include "MaterialInspector.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Ui/AssetLibrary.hpp"
#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Graphics/ShaderGraphSlots.hpp>
#include "Editor/Shading/ShaderGraph.hpp"

#include <format>

namespace EditorMaterialUi
{
    void DrawTextureSlot(const char *label, TextureSlot slot,
                         std::optional<fra::TextureHandle> &textureSlot, bool &changed,
                         const TextureSlotContext &ctx)
    {
        const auto textureId = fg::FromTextureSlot(textureSlot);
        AssetItem current;
        if(textureId)
        {
            current = ctx.library->TextureItem(*textureId);
            if(current.Empty())
            {
                current.name = std::format("id {}", *textureId);
            }
        }

        ImGui::PushID(label);
        ImGui::BeginDisabled(ctx.editingLocked);
        AssetItem picked;
        if(ctx.library->Field(label, editorassets::MaskOf(editorassets::AssetType::Texture),
                              current, picked) &&
           !ctx.editingLocked)
        {
            if(picked.Empty())
            {
                textureSlot.reset();
                changed = true;
            }
            else if(const auto *texture = ctx.assets->Resolve(
                        ctx.library->Database().AcquireTexture(picked.handle, *ctx.assets)))
            {
                textureSlot = fg::AsTextureHandle(texture->textureId);
                changed     = true;
            }
        }
        if(Carbon::Button("Import...", Carbon::ButtonKind::Ghost, 0, Carbon::kSizeSm) &&
           ctx.requestImport)
        {
            ctx.requestImport(slot);
        }
        ImGui::EndDisabled();
        ImGui::PopID();
    }

    /// The graph behind a material's technique, reread when the file changes.
    const ShaderGraph &CachedGraph(const std::filesystem::path &path)
    {
        static std::filesystem::path cachedPath;
        static std::filesystem::file_time_type cachedStamp;
        static ShaderGraph graph;
        std::error_code ec;
        const auto stamp = std::filesystem::last_write_time(path, ec);
        if(path != cachedPath || stamp != cachedStamp)
        {
            cachedPath  = path;
            cachedStamp = stamp;
            std::string error;
            if(ec || !graph.Load(path, error))
                graph = {};
        }
        return graph;
    }

    bool DrawMaterialCreateInfo(fg::MaterialCreateInfo &info, const TextureSlotContext &ctx)
    {
        namespace Field   = fg::MaterialField;
        const auto parent = ctx.assets->MaterialParent(ctx.materialId);
        const auto defaults =
            parent ? ctx.assets->GetMaterialCreateInfo(parent) : fg::MaterialCreateInfo{};
        const auto overrides = parent ? ctx.assets->MaterialOverrides(ctx.materialId)
                                      : fg::ChangedMaterialFields(info, defaults);
        bool changed         = false;
        const auto reset     = [&](std::uint32_t field) {
            if(!(overrides & field))
            {
                return;
            }
            ImGui::PushID(static_cast<int>(field));
            if(ImGui::GetItemRectMax().x + Carbon::Px(88) <
               ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x)
            {
                ImGui::SameLine();
            }
            if(Carbon::Button(parent ? "Revert" : "Reset", Carbon::ButtonKind::Ghost, 0,
                              Carbon::kSizeSm))
            {
                // Equal values produce no change for UpdateMaterial to detect.
                if(parent && !(fg::ChangedMaterialFields(info, defaults) & field))
                {
                    ctx.assets->SetMaterialParent(ctx.materialId, parent, overrides & ~field);
                }
                fg::CopyMaterialFields(defaults, field, info);
                changed = true;
            }
            ImGui::PopID();
        };
        const auto factor = [&](const char *label, float &value, std::uint32_t field,
                                float min = 0.f, float max = 1.f) {
            ImGui::PushID(label);
            Carbon::Label(label);
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.6f);
            changed |= ImGui::DragFloat("##value", &value, 0.01f, min, max);
            reset(field);
            ImGui::PopID();
        };

        ImGui::BeginDisabled(ctx.editingLocked);
        if(ImGui::CollapsingHeader("Surface", ImGuiTreeNodeFlags_DefaultOpen))
        {
            const auto guid = ctx.assets->GetMaterialGuid(ctx.materialId);
            if(!guid.empty() && !guid.starts_with("model:") &&
               ctx.assets->MaterialModelSource(ctx.materialId).empty())
            {
                const auto label = info.techniqueId ? std::format("Graph {}", info.techniqueId)
                                                    : std::string("Stock PBR");
                if(ImGui::BeginCombo("Shader", label.c_str()))
                {
                    for(unsigned slot = 0; slot <= fg::ShaderGraphSlots::Count; ++slot)
                    {
                        std::error_code ec;
                        const auto path = fg::ShaderGraphSlots::File(ctx.assets->ResourcesRoot(), slot);
                        if(slot && !std::filesystem::is_regular_file(path.string() + ".frag.spv", ec))
                            continue;
                        const auto name = slot ? std::format("Graph {}", slot) : std::string("Stock PBR");
                        ImGui::BeginDisabled(slot && info.alphaMode == fra::AlphaMode::Blend);
                        if(ImGui::Selectable(name.c_str(), info.techniqueId == slot))
                        {
                            info.techniqueId = slot;
                            changed = true;
                        }
                        ImGui::EndDisabled();
                    }
                    ImGui::EndCombo();
                }
                reset(Field::TechniqueId);
                if(info.techniqueId && info.alphaMode == fra::AlphaMode::Blend)
                    ImGui::TextWrapped("Blend uses the transparent pass and skips the graph.");
            }
            int mode = static_cast<int>(info.alphaMode);
            if(ImGui::Combo("Alpha Mode", &mode, "Opaque\0Mask\0Blend\0"))
            {
                info.alphaMode = static_cast<fra::AlphaMode>(mode);
                changed        = true;
            }
            reset(Field::AlphaMode);
            if(info.alphaMode == fra::AlphaMode::Mask)
            {
                factor("Alpha Cutoff", info.alphaCutoff, Field::AlphaCutoff);
            }
            const auto flag = [&](const char *label, fra::MaterialFlags bit) {
                bool enabled = fra::HasFlag(info.flags, bit);
                if(Carbon::Checkbox(label, &enabled))
                {
                    fra::SetFlag(info.flags, bit, enabled);
                    changed = true;
                }
            };
            flag("Unlit", fra::MaterialFlags::Unlit);
            flag("Double Sided", fra::MaterialFlags::DoubleSided);
            flag("Receive Shadows", fra::MaterialFlags::ReceiveShadow);
            flag("Packed MR", fra::MaterialFlags::PackedMR);
            reset(Field::Flags);
        }
        if(info.techniqueId && info.techniqueId <= fg::ShaderGraphSlots::Count)
        {
            const auto file = fg::ShaderGraphSlots::File(ctx.assets->ResourcesRoot(), info.techniqueId);
            const auto &graph = CachedGraph(file.string() + ".json");
            if(!graph.parameters.empty() &&
               ImGui::CollapsingHeader("Graph Parameters", ImGuiTreeNodeFlags_DefaultOpen))
            {
                for(const auto &parameter: graph.parameters)
                {
                    auto &value      = info.custom[parameter.slot];
                    auto shown       = parameter.value;
                    if(value.w != 0.f)
                        shown = {value.x, value.y, value.z};
                    ImGui::PushID(parameter.slot);
                    Carbon::Label(parameter.name.c_str());
                    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.6f);
                    const bool edited = parameter.color
                                            ? ImGui::ColorEdit3("##value", shown.data())
                                            : ImGui::DragFloat("##value", shown.data(), 0.01f);
                    if(edited)
                    {
                        value   = {shown[0], shown[1], shown[2], 1.f};
                        changed = true;
                    }
                    reset(Field::Custom << parameter.slot);
                    ImGui::PopID();
                }
            }
        }
        if(ImGui::CollapsingHeader("Base Color", ImGuiTreeNodeFlags_DefaultOpen))
        {
            changed |= ImGui::ColorEdit4("##Tint", &info.albedoFactor.x);
            reset(Field::AlbedoFactor);
            DrawTextureSlot("Albedo Map", TextureSlot::Albedo, info.albedo, changed, ctx);
            reset(Field::Albedo);
        }
        if(ImGui::CollapsingHeader("Reflectance", ImGuiTreeNodeFlags_DefaultOpen))
        {
            factor("Roughness", info.roughnessFactor, Field::RoughnessFactor);
            DrawTextureSlot("Roughness Map", TextureSlot::Roughness, info.roughness, changed, ctx);
            reset(Field::Roughness);
            // An untouched factor stays unset, so it keeps following the map.
            float metalness      = info.EffectiveMetalnessFactor();
            const auto before    = metalness;
            factor("Metalness", metalness, Field::MetalnessFactor);
            if(metalness != before)
            {
                info.metalnessFactor = metalness;
            }
            DrawTextureSlot("Metalness Map", TextureSlot::Metalness, info.metalness, changed, ctx);
            reset(Field::Metalness);
        }
        if(ImGui::CollapsingHeader("Normal and Occlusion", ImGuiTreeNodeFlags_DefaultOpen))
        {
            DrawTextureSlot("Normal Map", TextureSlot::Normal, info.normal, changed, ctx);
            reset(Field::Normal);
            factor("AO Factor", info.aoFactor, Field::AoFactor);
            DrawTextureSlot("Occlusion Map", TextureSlot::Occlusion, info.occlusion, changed, ctx);
            reset(Field::Occlusion);
        }
        if(ImGui::CollapsingHeader("Emission"))
        {
            auto emissive = info.EffectiveEmissiveFactor();
            if(ImGui::ColorEdit3("##Emissive", &emissive.x))
            {
                info.emissiveFactor = emissive;
                changed             = true;
            }
            reset(Field::EmissiveFactor);
            DrawTextureSlot("Emissive Map", TextureSlot::Emissive, info.emissive, changed, ctx);
            reset(Field::Emissive);
        }
        if(ImGui::CollapsingHeader("Advanced"))
        {
            factor("Clearcoat", info.clearcoat, Field::Clearcoat);
            if(info.clearcoat > 0.f)
            {
                factor("Clearcoat Roughness", info.clearcoatRoughness, Field::ClearcoatRoughness);
            }
            factor("Transmission", info.transmission, Field::Transmission);
            if(info.transmission > 0.f)
            {
                factor("IOR", info.ior, Field::Ior, 1.f, 2.5f);
            }
        }
        ImGui::EndDisabled();
        return changed;
    }
} // namespace EditorMaterialUi
