#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/FreyaHandles.hpp>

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
                    ApplyMaterialFields(builder, resolved, changed);
                    (void)builder.Apply();
                }
                pending.push_back(id);
            }
        }
    }
} // namespace FRIGGA_NAMESPACE
