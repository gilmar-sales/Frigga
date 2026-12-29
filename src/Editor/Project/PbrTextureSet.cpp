#include "PbrTextureSet.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>

#include <algorithm>
#include <cctype>
#include <string_view>
#include <utility>

namespace
{
    using MapSlot = std::filesystem::path PbrTextureSet::*;

    struct MapRule
    {
        std::string_view suffix;
        MapSlot slot;
    };

    constexpr MapRule kRules[] = {
        {"_albedo",            &PbrTextureSet::albedo   },
        {"_basecolor",         &PbrTextureSet::albedo   },
        {"_base_color",        &PbrTextureSet::albedo   },
        {"_diffuse",           &PbrTextureSet::albedo   },
        {"_normal",            &PbrTextureSet::normal   },
        {"_normalgl",          &PbrTextureSet::normal   },
        {"_normal_gl",         &PbrTextureSet::normal   },
        {"_roughness",         &PbrTextureSet::roughness},
        {"_rough",             &PbrTextureSet::roughness},
        {"_metallic",          &PbrTextureSet::metalness},
        {"_metalness",         &PbrTextureSet::metalness},
        {"_metal",             &PbrTextureSet::metalness},
        {"_ao",                &PbrTextureSet::occlusion},
        {"_ambient_occlusion", &PbrTextureSet::occlusion},
        {"_occlusion",         &PbrTextureSet::occlusion},
        {"_emissive",          &PbrTextureSet::emissive },
        {"_emission",          &PbrTextureSet::emissive },
    };

    struct TextureName
    {
        std::string stem;
        MapSlot slot;
    };

    std::optional<TextureName> ParseTextureName(const std::filesystem::path &path)
    {
        if(!fg::AssetRegistry::IsTextureExtension(path.extension().string()))
        {
            return std::nullopt;
        }

        auto name = path.stem().string();
        std::ranges::transform(name, name.begin(), [](unsigned char c) {
            if(c == '-' || c == ' ' || c == '.')
            {
                return '_';
            }
            return static_cast<char>(std::tolower(c));
        });

        for(const auto &rule: kRules)
        {
            if(name.size() > rule.suffix.size() && name.ends_with(rule.suffix))
            {
                name.resize(name.size() - rule.suffix.size());
                return TextureName{std::move(name), rule.slot};
            }
        }
        return std::nullopt;
    }
} // namespace

std::optional<PbrTextureSet> MatchPbrTextureSet(const std::filesystem::path &chosen,
                                                const std::vector<std::filesystem::path> &siblings)
{
    const auto selected = ParseTextureName(chosen);
    if(!selected)
    {
        return std::nullopt;
    }

    PbrTextureSet result;
    result.name              = chosen.stem().string().substr(0, selected->stem.size());
    result.*(selected->slot) = chosen;
    for(const auto &path: siblings)
    {
        const auto candidate = ParseTextureName(path);
        if(!candidate || candidate->stem != selected->stem || candidate->slot == selected->slot)
        {
            continue;
        }

        auto &target = result.*(candidate->slot);
        if(target.empty() || path < target)
        {
            target = path;
        }
    }
    return result;
}
