#pragma once

#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/Asset/FreyaHandles.hpp"

#include <Freya/Freya.hpp>

#include <functional>
#include <imgui.h>
#include <optional>

class AssetLibrary;

namespace EditorMaterialUi
{
    enum class TextureSlot
    {
        Albedo,
        Normal,
        Roughness,
        Emissive,
        Metalness,
        Occlusion,
    };

    struct TextureSlotContext
    {
        skr::Arc<fg::AssetRegistry> assets;
        bool                          editingLocked = false;
        AssetLibrary                 *library       = nullptr;
        std::function<void(TextureSlot)> requestImport;
    };

    void DrawTextureSlot(const char *label, TextureSlot slot,
                         std::optional<fra::TextureHandle> &textureSlot, bool &changed,
                         const TextureSlotContext &ctx);

    bool DrawMaterialCreateInfo(fg::MaterialCreateInfo &info, bool editingLocked,
                                const TextureSlotContext &ctx);

    bool DrawMaterialAdvancedFields(fg::MaterialCreateInfo &info, bool editingLocked);

} // namespace EditorMaterialUi
