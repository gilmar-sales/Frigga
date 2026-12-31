#include "SceneSerializerInternal.hpp"


#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace FRIGGA_NAMESPACE::SceneSerializationDetail
{
    namespace
    {
        /// First format with the shared tables (SceneDocument::shared). Its files are written by
        /// the current writer, so the textual rewrites below must leave them alone.
        constexpr std::int64_t kSharedTablesVersion = 18;

        /// True when the top-level "version" of @p json is kSharedTablesVersion or newer. False
        /// when it is missing, unreadable or older, so the rewrites still run on those.
        [[nodiscard]] bool WritesSharedTables(const std::string &json)
        {
            const simdjson::padded_string padded(json);
            simdjson::ondemand::parser parser;
            simdjson::ondemand::document document;
            if(parser.iterate(padded).get(document))
            {
                return false;
            }
            simdjson::ondemand::object root;
            if(document.get_object().get(root))
            {
                return false;
            }
            std::int64_t version = 0;
            if(root.find_field_unordered("version").get_int64().get(version))
            {
                return false;
            }
            return version >= kSharedTablesVersion;
        }

        /// First index at or after @p pos that is not JSON whitespace (space, tab, CR or LF).
        [[nodiscard]] std::size_t SkipJsonSpace(std::string_view json, std::size_t pos)
        {
            while(pos < json.size() &&
                  (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n'))
            {
                ++pos;
            }
            return pos;
        }
    } // namespace

    /// simdjson static reflection rejects missing required vector fields and
    /// optional<vector> next to sibling ints is unreliable here — patch JSON.
    [[nodiscard]] std::string MigrateRigidBodyCenterOffset(std::string json)
    {
        constexpr std::string_view kRigidBody = "\"rigidBody\"";
        constexpr std::string_view kCenterOffset = "\"centerOffset\"";
        constexpr std::string_view kInject = ",\"centerOffset\":[0.0,0.0,0.0]";

        std::size_t searchFrom = 0;
        while(searchFrom < json.size())
        {
            const auto rb = json.find(kRigidBody, searchFrom);
            if(rb == std::string::npos)
            {
                break;
            }
            // Only an object value counts: `"rigidBody":null` or the word inside a string must not
            // make the brace search jump to a sibling object.
            const auto colon = SkipJsonSpace(json, rb + kRigidBody.size());
            if(colon >= json.size() || json[colon] != ':')
            {
                searchFrom = rb + 1;
                continue;
            }
            const auto brace = SkipJsonSpace(json, colon + 1);
            if(brace >= json.size() || json[brace] != '{')
            {
                searchFrom = rb + 1;
                continue;
            }

            int         depth = 0;
            std::size_t end   = brace;
            for(; end < json.size(); ++end)
            {
                if(json[end] == '{')
                {
                    ++depth;
                }
                else if(json[end] == '}')
                {
                    --depth;
                    if(depth == 0)
                    {
                        break;
                    }
                }
            }
            if(end >= json.size())
            {
                break;
            }

            const auto object = std::string_view(json).substr(brace, end - brace + 1);
            if(object.find(kCenterOffset) == std::string_view::npos)
            {
                json.insert(end, kInject);
                searchFrom = end + kInject.size() + 1;
            }
            else
            {
                searchFrom = end + 1;
            }
        }
        return json;
    }

    /// Pre-v7 billboardText used `fontSource` (Resources path). Rename the key to
    /// `fontId` so the DTO only carries the stable id field; ResolveBillboardFontId
    /// still accepts a path value and maps it to FontAsset.assetId.
    [[nodiscard]] std::string MigrateBillboardTextFontSource(std::string json)
    {
        constexpr std::string_view kFrom = "\"fontSource\":";
        constexpr std::string_view kTo   = "\"fontId\":";
        std::size_t pos = 0;
        while((pos = json.find(kFrom, pos)) != std::string::npos)
        {
            json.replace(pos, kFrom.size(), kTo);
            pos += kTo.size();
        }
        return json;
    }

    /// Pre-v8 entities stored the Frigga HierarchyComponent link as `parent`; v8 mirrors
    /// Freyr's fr::ChildOf. Only SceneEntityDto ever had a `parent` key.
    [[nodiscard]] std::string MigrateParentToChildOf(std::string json)
    {
        constexpr std::string_view kFrom = "\"parent\":";
        constexpr std::string_view kTo   = "\"childOf\":";
        std::size_t pos = 0;
        while((pos = json.find(kFrom, pos)) != std::string::npos)
        {
            json.replace(pos, kFrom.size(), kTo);
            pos += kTo.size();
        }
        return json;
    }

    void DropUnmappedFactors(SceneMaterialDto &material)
    {
        const auto mapped = [](const std::optional<std::string> &path) {
            return path && !path->empty();
        };
        if(!mapped(material.emissive))
        {
            material.emissiveFactor.reset();
        }
        const bool packed = material.packedMetallicRoughness.value_or(false);
        if(!mapped(packed ? material.roughness : material.metalness))
        {
            material.metalnessFactor.reset();
        }
    }

    [[nodiscard]] std::string MigrateSceneJson(std::string json)
    {
        if(WritesSharedTables(json))
        {
            return json;
        }
        return MigrateParentToChildOf(
            MigrateBillboardTextFontSource(MigrateRigidBodyCenterOffset(std::move(json))));
    }
} // namespace FRIGGA_NAMESPACE::SceneSerializationDetail
