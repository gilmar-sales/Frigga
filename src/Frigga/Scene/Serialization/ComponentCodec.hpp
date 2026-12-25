#pragma once

// Per-component codec for the scene serializer. One specialization per component owns the
// DTO <-> component conversion, so the entity fill, the component clipboard (copy/paste) and
// the scene deserializer all share it. Adding a component means adding a specialization here
// plus its call sites; the primary template is intentionally undefined.

#include "Frigga/ECS/Components/HealthBarComponent.hpp"
#include "SceneSerializationData.hpp"
#include "SceneSerializerInternal.hpp"

#include <Freyr/Freyr.hpp>

#include <optional>
#include <string_view>

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    template <typename Component>
    struct ComponentCodec;

    template <>
    struct ComponentCodec<HealthBarComponent>
    {
        using Dto = SceneHealthBarDto;

        static constexpr std::string_view kKey = "healthBar";

        static Dto Encode(const HealthBarComponent &bar)
        {
            return Dto {
                .fill       = bar.fill,
                .width      = bar.width,
                .height     = bar.height,
                .offset     = {bar.offset.x, bar.offset.y, bar.offset.z},
                .background = {bar.background.x, bar.background.y, bar.background.z,
                               bar.background.w},
                .foreground = {bar.foreground.x, bar.foreground.y, bar.foreground.z,
                               bar.foreground.w},
                .align      = BillboardAlignToString(bar.align),
            };
        }

        /// Writes @p dto into @p out (reset to defaults first; an empty vector or align name
        /// keeps the default). Returns an empty view on success, otherwise the name of the
        /// first invalid field.
        static std::string_view Decode(const Dto &dto, HealthBarComponent &out)
        {
            out        = HealthBarComponent {};
            out.fill   = dto.fill;
            out.width  = dto.width;
            out.height = dto.height;
            if(!dto.offset.empty() && !ReadVec3(dto.offset, out.offset))
            {
                return "offset";
            }
            if(!dto.background.empty() && !ReadVec4(dto.background, out.background))
            {
                return "background";
            }
            if(!dto.foreground.empty() && !ReadVec4(dto.foreground, out.foreground))
            {
                return "foreground";
            }
            if(!dto.align.empty() && !TryParseBillboardAlign(dto.align, out.align))
            {
                return "align";
            }
            return {};
        }
    };

    /// Encodes the first @p Component on @p entity into @p field. Returns false if the entity
    /// has no such component (@p field is left untouched).
    template <typename Component, typename Registry>
    bool EncodeComponentInto(
        Registry &registry, fr::Entity entity,
        std::optional<typename ComponentCodec<Component>::Dto> &field)
    {
        bool found = false;
        registry.template TryGetComponents<Component>(entity, [&](Component &component) {
            field = ComponentCodec<Component>::Encode(component);
            found = true;
        });
        return found;
    }
} // namespace FRIGGA_NAMESPACE::SceneSerializationDetail
