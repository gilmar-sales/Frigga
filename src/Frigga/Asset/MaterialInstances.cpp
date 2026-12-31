#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/FreyaHandles.hpp>
#include <Frigga/Graphics/ShaderGraphSlots.hpp>

#include <simdjson.h>

#include <stdexcept>

namespace FRIGGA_NAMESPACE
{
    std::uint32_t AssetRegistry::MaterialParent(std::uint32_t id) const
    {
        const auto it = mMaterialLinks.find(id);
        return it == mMaterialLinks.end() ? 0 : it->second.parent;
    }

    std::uint32_t AssetRegistry::MaterialOverrides(std::uint32_t id) const
    {
        const auto it = mMaterialLinks.find(id);
        if(it != mMaterialLinks.end())
        {
            return it->second.fields;
        }
        const auto copy = mModelMaterialCopies.find(id);
        return copy == mModelMaterialCopies.end() ? 0 : copy->second.fields;
    }

    std::uint32_t AssetRegistry::CreateMaterialInstance(std::uint32_t parent, std::string name)
    {
        const auto guid = GetMaterialGuid(parent);
        if(!mMaterialIds.contains(parent) || mModelMaterialCopies.contains(parent) ||
           guid.empty() || guid.starts_with("model:"))
        {
            return 0;
        }
        const auto id = CreateMaterial(GetMaterialCreateInfo(parent), std::move(name));
        if(id != 0)
        {
            mMaterialLinks.emplace(id, MaterialLink{parent, 0});
        }
        return id;
    }

    bool AssetRegistry::SetMaterialParent(std::uint32_t id, std::uint32_t parent,
                                          std::uint32_t fields)
    {
        const auto valid = [this](std::uint32_t material) {
            const auto guid = GetMaterialGuid(material);
            return mMaterialIds.contains(material) && !mModelMaterialCopies.contains(material) &&
                   !guid.empty() && !guid.starts_with("model:");
        };
        if(!valid(id) || (fields & ~MaterialField::All) != 0)
        {
            return false;
        }
        if(parent == 0)
        {
            mMaterialLinks.erase(id);
            return true;
        }
        if(!valid(parent))
        {
            return false;
        }
        for(auto ancestor = parent; ancestor != 0; ancestor = MaterialParent(ancestor))
        {
            if(ancestor == id)
            {
                return false;
            }
        }
        auto resolved = GetMaterialCreateInfo(parent);
        CopyMaterialFields(GetMaterialCreateInfo(id), fields, resolved);
        mMaterialLinks.insert_or_assign(id, MaterialLink{parent, fields});
        UpdateMaterial(id, resolved);
        return true;
    }

    void AssetRegistry::refreshMaterialChildren(std::uint32_t parent)
    {
        if(mMaterialLinks.empty())
        {
            return;
        }
        // Resolve on edits only. Rendering continues to use ordinary material handles.
        std::unordered_multimap<std::uint32_t, std::uint32_t> children;
        for(const auto &[id, link]: mMaterialLinks)
        {
            children.emplace(link.parent, id);
        }
        std::vector<std::uint32_t> pending{parent};
        while(!pending.empty())
        {
            const auto current = pending.back();
            pending.pop_back();
            const auto [first, last] = children.equal_range(current);
            for(auto it = first; it != last; ++it)
            {
                const auto id       = it->second;
                const auto previous = GetMaterialCreateInfo(id);
                auto resolved       = GetMaterialCreateInfo(current);
                CopyMaterialFields(previous, MaterialOverrides(id), resolved);
                const auto changed = ChangedMaterialFields(previous, resolved);
                if(!changed)
                {
                    continue;
                }
                CatalogRegisterMaterial(id, resolved);
                if(mMaterialPool)
                {
                    auto builder = fra::MaterialBuilder::Edit(mMaterialPool, AsMaterialHandle(id));
                    ApplyMaterialFields(builder, resolved,
                                        DependentMaterialFields(previous, resolved, changed));
                    (void)builder.Apply();
                }
                pending.push_back(id);
            }
        }
    }

    std::uint32_t AssetRegistry::CreateDynamicMaterial(std::uint32_t source)
    {
        std::uint32_t id = 0;
        if(mMaterialPool)
        {
            if(!mMaterialPool->Contains(AsMaterialHandle(source)))
            {
                return 0;
            }
            // Cloned inside the pool: the embedded maps of model materials are not readable.
            try
            {
                id = FromHandle(
                    fra::MaterialBuilder::Edit(mMaterialPool, AsMaterialHandle(source)).Build());
            }
            catch(const std::runtime_error &)
            {
                return 0;
            }
            CatalogRegisterMaterial(id, GetMaterialCreateInfo(source));
        }
        else if(mMaterialIds.contains(source) || mDynamicMaterials.contains(source))
        {
            id = CatalogCreateMaterial(GetMaterialCreateInfo(source));
        }
        if(id != 0)
        {
            mDynamicMaterials.insert(id);
        }
        return id;
    }

    bool AssetRegistry::SetDynamicMaterialParameter(std::uint32_t materialId, std::string_view name,
                                                    fra::Vec3 value)
    {
        if(!mDynamicMaterials.contains(materialId))
        {
            return false;
        }
        auto info              = GetMaterialCreateInfo(materialId);
        const auto &parameters = graphParameters(info.techniqueId);
        const auto parameter   = std::ranges::find(parameters, name, &GraphParameter::name);
        if(parameter == parameters.end())
        {
            return false;
        }
        info.custom[parameter->slot] = {value.x, parameter->color ? value.y : value.x,
                                        parameter->color ? value.z : value.x, 1.f};
        UpdateMaterial(materialId, info);
        return true;
    }

    bool AssetRegistry::DestroyDynamicMaterial(std::uint32_t materialId)
    {
        if(mDynamicMaterials.erase(materialId) == 0)
        {
            return false;
        }
        CatalogForgetMaterial(materialId);
        if(mMaterialPool)
        {
            mMaterialPool->Destroy(AsMaterialHandle(materialId));
        }
        return true;
    }

    void AssetRegistry::DestroyDynamicMaterials()
    {
        while(!mDynamicMaterials.empty())
        {
            (void)DestroyDynamicMaterial(*mDynamicMaterials.begin());
        }
        // Graphs may be recompiled between play sessions.
        mGraphParameters.clear();
    }

    const std::vector<AssetRegistry::GraphParameter> &AssetRegistry::graphParameters(
        std::uint32_t technique)
    {
        const auto [entry, added] = mGraphParameters.try_emplace(technique);
        if(!added || technique == 0 || technique > ShaderGraphSlots::Count)
        {
            return entry->second;
        }
        const auto path = ShaderGraphSlots::File(mResourcesRoot, technique).string() + ".json";
        simdjson::dom::parser parser;
        simdjson::dom::element root;
        simdjson::dom::array parameters;
        if(parser.load(path).get(root) || root["parameters"].get_array().get(parameters))
        {
            return entry->second;
        }
        for(auto item: parameters)
        {
            std::string_view name;
            std::uint64_t slot = 0;
            bool color         = false;
            if(!item["name"].get_string().get(name) && !item["slot"].get_uint64().get(slot) &&
               !item["color"].get_bool().get(color) && slot < fra::kMaterialCustomParams)
            {
                entry->second.push_back(
                    {std::string(name), static_cast<std::uint32_t>(slot), color});
            }
        }
        return entry->second;
    }
} // namespace FRIGGA_NAMESPACE
