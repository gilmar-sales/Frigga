#include "SceneSerializationJson.hpp"
#include "SceneSerializerInternal.hpp"

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    simdjson::error_code ReadDto(od::value &value, ScenePostProcessDto &out)
    {
        return ForEachMember(value, [&](std::string_view key, od::value &member) {
            if(key == "kind") return ReadValue(member, out.kind);
            if(key == "name") return ReadValue(member, out.name);
            if(key == "fragment") return ReadValue(member, out.fragment);
            if(key == "enabled") return ReadValue(member, out.enabled);
            if(key == "materialMaskIds") return ReadValue(member, out.materialMaskIds);
            if(key == "bands") return ReadValue(member, out.bands);
            if(key == "edgeDepthScale") return ReadValue(member, out.edgeDepthScale);
            if(key == "edgeNormalScale") return ReadValue(member, out.edgeNormalScale);
            if(key == "strength") return ReadValue(member, out.strength);
            if(key == "edgeColor") return ReadValue(member, out.edgeColor);
            if(key == "shadowLift") return ReadValue(member, out.shadowLift);
            if(key == "edgeWidth") return ReadValue(member, out.edgeWidth);
            if(key == "contrast") return ReadValue(member, out.contrast);
            if(key == "saturation") return ReadValue(member, out.saturation);
            if(key == "exposure") return ReadValue(member, out.exposure);
            if(key == "vignette") return ReadValue(member, out.vignette);
            if(key == "glowIntensity") return ReadValue(member, out.glowIntensity);
            if(key == "glowRadius") return ReadValue(member, out.glowRadius);
            if(key == "muGlowLevel") return ReadValue(member, out.muGlowLevel);
            if(key == "scope") return ReadValue(member, out.scope);
            if(key == "order") return ReadValue(member, out.order);
            if(key == "lift") return ReadValue(member, out.lift);
            if(key == "gain") return ReadValue(member, out.gain);
            if(key == "tintColor") return ReadValue(member, out.tintColor);
            if(key == "glowColor") return ReadValue(member, out.glowColor);
            if(key == "tintStrength") return ReadValue(member, out.tintStrength);
            if(key == "fogDensity") return ReadValue(member, out.fogDensity);
            if(key == "maxDepth") return ReadValue(member, out.maxDepth);
            if(key == "heatSpeed") return ReadValue(member, out.heatSpeed);
            if(key == "glowFill") return ReadValue(member, out.glowFill);
            return simdjson::error_code(simdjson::SUCCESS);
        });
    }

    simdjson::error_code WriteDto(const ScenePostProcessDto &dto, std::string &json)
    {
        return simdjson::to_json(dto, json);
    }
    ScenePostProcessDto ToPostProcessDto(const PostProcessComponent &fx)
    {
        return ScenePostProcessDto{
            .kind            = static_cast<std::uint32_t>(fx.kind),
            .name            = fx.name,
            .fragment        = fx.fragment,
            .enabled         = fx.enabled,
            .materialMaskIds = fx.materialMaskIds,
            .bands           = fx.bands,
            .edgeDepthScale  = fx.edgeDepthScale,
            .edgeNormalScale = fx.edgeNormalScale,
            .strength        = fx.strength,
            .edgeColor       = {fx.edgeColor.x, fx.edgeColor.y, fx.edgeColor.z, fx.edgeColor.w},
            .shadowLift      = fx.shadowLift,
            .edgeWidth       = fx.edgeWidth,
            .contrast        = fx.contrast,
            .saturation      = fx.saturation,
            .exposure        = fx.exposure,
            .vignette        = fx.vignette,
            .glowIntensity   = fx.glowIntensity,
            .glowRadius      = fx.glowRadius,
            .muGlowLevel     = fx.muGlowLevel,
            .scope           = static_cast<std::uint32_t>(fx.scope),
            .order           = fx.order,
            .lift            = {fx.lift.x,      fx.lift.y,      fx.lift.z,      fx.lift.w     },
            .gain            = {fx.gain.x,      fx.gain.y,      fx.gain.z,      fx.gain.w     },
            .tintColor       = {fx.tintColor.x, fx.tintColor.y, fx.tintColor.z, fx.tintColor.w},
            .glowColor       = {fx.glowColor.x, fx.glowColor.y, fx.glowColor.z, fx.glowColor.w},
            .tintStrength    = fx.tintStrength,
            .fogDensity      = fx.fogDensity,
            .maxDepth        = fx.maxDepth,
            .heatSpeed       = fx.heatSpeed,
            .glowFill        = fx.glowFill,
        };
    }
    bool ReadPostProcess(const ScenePostProcessDto &fxDto, PostProcessComponent &fx)
    {
        if(fxDto.scope.value_or(0) > static_cast<std::uint32_t>(PostProcessScope::Highlight) ||
           fxDto.kind.value_or(0) > static_cast<std::uint32_t>(PostProcessKind::Custom))
            return false;
        fx.scope = static_cast<PostProcessScope>(fxDto.scope.value_or(0));
        fx.order = fxDto.order.value_or(0);
        if(!fxDto.lift.empty() && !ReadVec4(fxDto.lift, fx.lift)) return false;
        if(!fxDto.gain.empty() && !ReadVec4(fxDto.gain, fx.gain)) return false;
        if(!fxDto.tintColor.empty() && !ReadVec4(fxDto.tintColor, fx.tintColor)) return false;
        if(!fxDto.glowColor.empty() && !ReadVec4(fxDto.glowColor, fx.glowColor)) return false;
        fx.tintStrength = fxDto.tintStrength.value_or(fx.tintStrength);
        fx.fogDensity   = fxDto.fogDensity.value_or(fx.fogDensity);
        fx.maxDepth     = fxDto.maxDepth.value_or(fx.maxDepth);
        fx.heatSpeed    = fxDto.heatSpeed.value_or(fx.heatSpeed);
        fx.glowFill     = fxDto.glowFill.value_or(fx.glowFill);
        if(fxDto.kind.has_value())
        {
            fx.kind = static_cast<PostProcessKind>(*fxDto.kind);
        }
        if(!fxDto.name.empty())
        {
            fx.name = fxDto.name;
        }
        if(!fxDto.fragment.empty())
        {
            fx.fragment = fxDto.fragment;
        }
        fx.enabled         = fxDto.enabled;
        fx.materialMaskIds = fxDto.materialMaskIds;
        fx.bands           = fxDto.bands;
        fx.edgeDepthScale  = fxDto.edgeDepthScale;
        fx.edgeNormalScale = fxDto.edgeNormalScale;
        fx.strength        = fxDto.strength;
        if(!fxDto.edgeColor.empty() && !ReadVec4(fxDto.edgeColor, fx.edgeColor))
        {
            return false;
        }
        fx.shadowLift = fxDto.shadowLift;
        fx.edgeWidth  = fxDto.edgeWidth;
        if(fxDto.contrast.has_value())
        {
            fx.contrast = *fxDto.contrast;
        }
        if(fxDto.saturation.has_value())
        {
            fx.saturation = *fxDto.saturation;
        }
        if(fxDto.exposure.has_value())
        {
            fx.exposure = *fxDto.exposure;
        }
        if(fxDto.vignette.has_value())
        {
            fx.vignette = *fxDto.vignette;
        }
        if(fxDto.glowIntensity.has_value())
        {
            fx.glowIntensity = *fxDto.glowIntensity;
        }
        if(fxDto.glowRadius.has_value())
        {
            fx.glowRadius = *fxDto.glowRadius;
        }
        if(fxDto.muGlowLevel.has_value())
        {
            fx.muGlowLevel = *fxDto.muGlowLevel;
        }
        return true;
    }
} // namespace FRIGGA_NAMESPACE::SceneSerializationDetail
