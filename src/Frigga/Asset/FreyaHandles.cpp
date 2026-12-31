#include <Frigga/Asset/FreyaHandles.hpp>

#include <algorithm>
#include <mutex>
#include <unordered_map>

namespace FRIGGA_NAMESPACE
{
    std::uint32_t ChangedMaterialFields(const MaterialCreateInfo &a, const MaterialCreateInfo &b)
    {
        std::uint32_t fields = 0;
        const auto compare   = [&fields](bool same, std::uint32_t field) {
            if(!same)
            {
                fields |= field;
            }
        };
        compare(a.albedo == b.albedo,
                MaterialField::Albedo);
        compare(a.normal == b.normal,
                MaterialField::Normal);
        compare(a.roughness == b.roughness,
                MaterialField::Roughness);
        compare(a.emissive == b.emissive,
                MaterialField::Emissive);
        compare(a.metalness == b.metalness,
                MaterialField::Metalness);
        compare(a.occlusion == b.occlusion,
                MaterialField::Occlusion);
        compare(a.albedoFactor.x == b.albedoFactor.x && a.albedoFactor.y == b.albedoFactor.y && a.albedoFactor.z == b.albedoFactor.z && a.albedoFactor.w == b.albedoFactor.w,
                MaterialField::AlbedoFactor);
        compare(a.roughnessFactor == b.roughnessFactor,
                MaterialField::RoughnessFactor);
        compare(a.metalnessFactor == b.metalnessFactor,
                MaterialField::MetalnessFactor);
        const auto sameColor = [](const std::optional<fra::Vec3> &left,
                                  const std::optional<fra::Vec3> &right) {
            if(!left || !right)
            {
                return left.has_value() == right.has_value();
            }
            return left->x == right->x && left->y == right->y && left->z == right->z;
        };
        compare(sameColor(a.emissiveFactor, b.emissiveFactor),
                MaterialField::EmissiveFactor);
        compare(a.aoFactor == b.aoFactor,
                MaterialField::AoFactor);
        compare(a.alphaCutoff == b.alphaCutoff,
                MaterialField::AlphaCutoff);
        compare(a.alphaMode == b.alphaMode,
                MaterialField::AlphaMode);
        compare(a.clearcoat == b.clearcoat,
                MaterialField::Clearcoat);
        compare(a.clearcoatRoughness == b.clearcoatRoughness,
                MaterialField::ClearcoatRoughness);
        compare(a.transmission == b.transmission,
                MaterialField::Transmission);
        compare(a.ior == b.ior,
                MaterialField::Ior);
        compare(a.flags == b.flags,
                MaterialField::Flags);
        compare(a.techniqueId == b.techniqueId,
                MaterialField::TechniqueId);
        for(std::uint32_t slot = 0; slot < fra::kMaterialCustomParams; ++slot)
        {
            const auto &left  = a.custom[slot];
            const auto &right = b.custom[slot];
            compare(left.x == right.x && left.y == right.y && left.z == right.z && left.w == right.w,
                    MaterialField::Custom << slot);
        }
        return fields;
    }

    void CopyMaterialFields(const MaterialCreateInfo &from, std::uint32_t fields,
                            MaterialCreateInfo &to)
    {
        if(fields & MaterialField::Albedo)
            to.albedo = from.albedo;
        if(fields & MaterialField::Normal)
            to.normal = from.normal;
        if(fields & MaterialField::Roughness)
            to.roughness = from.roughness;
        if(fields & MaterialField::Emissive)
            to.emissive = from.emissive;
        if(fields & MaterialField::Metalness)
            to.metalness = from.metalness;
        if(fields & MaterialField::Occlusion)
            to.occlusion = from.occlusion;
        if(fields & MaterialField::AlbedoFactor)
            to.albedoFactor = from.albedoFactor;
        if(fields & MaterialField::RoughnessFactor)
            to.roughnessFactor = from.roughnessFactor;
        if(fields & MaterialField::MetalnessFactor)
            to.metalnessFactor = from.metalnessFactor;
        if(fields & MaterialField::EmissiveFactor)
            to.emissiveFactor = from.emissiveFactor;
        if(fields & MaterialField::AoFactor)
            to.aoFactor = from.aoFactor;
        if(fields & MaterialField::AlphaCutoff)
            to.alphaCutoff = from.alphaCutoff;
        if(fields & MaterialField::AlphaMode)
            to.alphaMode = from.alphaMode;
        if(fields & MaterialField::Clearcoat)
            to.clearcoat = from.clearcoat;
        if(fields & MaterialField::ClearcoatRoughness)
            to.clearcoatRoughness = from.clearcoatRoughness;
        if(fields & MaterialField::Transmission)
            to.transmission = from.transmission;
        if(fields & MaterialField::Ior)
            to.ior = from.ior;
        if(fields & MaterialField::Flags)
            to.flags = from.flags;
        if(fields & MaterialField::TechniqueId)
            to.techniqueId = from.techniqueId;
        for(std::uint32_t slot = 0; slot < fra::kMaterialCustomParams; ++slot)
        {
            if(fields & (MaterialField::Custom << slot))
                to.custom[slot] = from.custom[slot];
        }
    }

    std::uint32_t DependentMaterialFields(const MaterialCreateInfo &before,
                                          const MaterialCreateInfo &after, std::uint32_t fields)
    {
        if(!after.metalnessFactor &&
           before.EffectiveMetalnessFactor() != after.EffectiveMetalnessFactor())
        {
            fields |= MaterialField::MetalnessFactor;
        }
        // Without a factor the color is gray, so one channel tells.
        if(!after.emissiveFactor &&
           before.EffectiveEmissiveFactor().x != after.EffectiveEmissiveFactor().x)
        {
            fields |= MaterialField::EmissiveFactor;
        }
        return fields;
    }

    void ApplyMaterialFields(fra::MaterialBuilder &builder, const MaterialCreateInfo &info,
                             std::uint32_t fields)
    {
        if(fields & MaterialField::Albedo)
            builder.SetAlbedo(info.albedo);
        if(fields & MaterialField::Normal)
            builder.SetNormal(info.normal);
        if(fields & MaterialField::Roughness)
            builder.SetRoughness(info.roughness);
        if(fields & MaterialField::Emissive)
            builder.SetEmissive(info.emissive);
        if(fields & MaterialField::Metalness)
            builder.SetMetalness(info.metalness);
        if(fields & MaterialField::Occlusion)
            builder.SetOcclusion(info.occlusion);
        if(fields & MaterialField::AlbedoFactor)
            builder.SetAlbedoFactor(info.albedoFactor);
        if(fields & MaterialField::RoughnessFactor)
            builder.SetRoughnessFactor(info.roughnessFactor);
        if(fields & MaterialField::MetalnessFactor)
            builder.SetMetalnessFactor(info.EffectiveMetalnessFactor());
        if(fields & MaterialField::EmissiveFactor)
            builder.SetEmissiveFactor(info.EffectiveEmissiveFactor());
        if(fields & MaterialField::AoFactor)
            builder.SetAoFactor(info.aoFactor);
        if(fields & MaterialField::AlphaCutoff)
            builder.SetAlphaCutoff(info.alphaCutoff);
        if(fields & MaterialField::AlphaMode)
            builder.SetAlphaMode(info.alphaMode);
        if(fields & MaterialField::Clearcoat)
            builder.SetClearcoat(info.clearcoat);
        if(fields & MaterialField::ClearcoatRoughness)
            builder.SetClearcoatRoughness(info.clearcoatRoughness);
        if(fields & MaterialField::Transmission)
            builder.SetTransmission(info.transmission);
        if(fields & MaterialField::Ior)
            builder.SetIor(info.ior);
        if(fields & MaterialField::Flags)
            builder.SetFlags(info.flags);
        if(fields & MaterialField::TechniqueId)
            builder.SetTechniqueId(info.techniqueId);
        for(std::uint32_t slot = 0; slot < fra::kMaterialCustomParams; ++slot)
        {
            if(fields & (MaterialField::Custom << slot))
                builder.SetCustomParam(slot, info.custom[slot]);
        }
    }

    void ApplyMaterialCreateInfo(fra::MaterialBuilder &builder, const MaterialCreateInfo &info)
    {
        ApplyMaterialFields(builder, info, MaterialField::All);
    }

    namespace
    {
        /// Two-way map between Freya handles and monotonic catalog ids. Lives in
        /// one translation unit so every module shares the same table.
        template <typename Handle>
        class HandleIdTable
        {
          public:
            [[nodiscard]] std::uint32_t Intern(Handle handle)
            {
                if(!handle.IsValid())
                {
                    return 0;
                }
                std::lock_guard lock(mMutex);
                if(const auto it = mIdByHandle.find(handle); it != mIdByHandle.end())
                {
                    return it->second;
                }
                const auto id = ++mNext;
                mIdByHandle.emplace(handle, id);
                mHandleById.emplace(id, handle);
                return id;
            }

            [[nodiscard]] Handle Resolve(std::uint32_t id) const
            {
                if(id == 0)
                {
                    return {};
                }
                std::lock_guard lock(mMutex);
                const auto it = mHandleById.find(id);
                return it == mHandleById.end() ? Handle {} : it->second;
            }

          private:
            mutable std::mutex mMutex;
            std::uint32_t mNext = 0;
            std::unordered_map<Handle, std::uint32_t> mIdByHandle;
            std::unordered_map<std::uint32_t, Handle> mHandleById;
        };

        HandleIdTable<fra::MeshHandle> &MeshIds()
        {
            static HandleIdTable<fra::MeshHandle> table;
            return table;
        }

        HandleIdTable<fra::MaterialHandle> &MaterialIds()
        {
            static HandleIdTable<fra::MaterialHandle> table;
            return table;
        }

        HandleIdTable<fra::TextureHandle> &TextureIds()
        {
            static HandleIdTable<fra::TextureHandle> table;
            return table;
        }
    } // namespace

    fra::MeshHandle AsMeshHandle(std::uint32_t id)
    {
        return MeshIds().Resolve(id);
    }

    fra::MaterialHandle AsMaterialHandle(std::uint32_t id)
    {
        return MaterialIds().Resolve(id);
    }

    fra::TextureHandle AsTextureHandle(std::uint32_t id)
    {
        return TextureIds().Resolve(id);
    }

    std::uint32_t FromHandle(fra::MeshHandle handle)
    {
        return MeshIds().Intern(handle);
    }

    std::uint32_t FromHandle(fra::MaterialHandle handle)
    {
        return MaterialIds().Intern(handle);
    }

    std::uint32_t FromHandle(fra::TextureHandle handle)
    {
        return TextureIds().Intern(handle);
    }

    namespace
    {
        struct CatalogMaterialStore
        {
            std::mutex                                         mMutex;
            std::uint32_t                                      mNext = 1;
            std::unordered_map<std::uint32_t, fg::MaterialCreateInfo> mInfos;
        };

        CatalogMaterialStore &CatalogMaterials()
        {
            static CatalogMaterialStore store;
            return store;
        }
    } // namespace

    std::uint32_t CatalogCreateMaterial(const fg::MaterialCreateInfo &info)
    {
        auto &store = CatalogMaterials();
        std::lock_guard lock(store.mMutex);
        const auto id    = ++store.mNext;
        store.mInfos[id] = info;
        return id;
    }

    void CatalogRegisterMaterial(std::uint32_t id, const fg::MaterialCreateInfo &info)
    {
        auto &store      = CatalogMaterials();
        std::lock_guard lock(store.mMutex);
        store.mNext      = std::max(store.mNext, id);
        store.mInfos[id] = info;
    }

    void CatalogForgetMaterial(std::uint32_t id)
    {
        auto &store = CatalogMaterials();
        std::lock_guard lock(store.mMutex);
        store.mInfos.erase(id);
    }

    void CatalogUpdateMaterial(std::uint32_t id, const fg::MaterialCreateInfo &info)
    {
        auto &store = CatalogMaterials();
        std::lock_guard lock(store.mMutex);
        if(const auto it = store.mInfos.find(id); it != store.mInfos.end())
        {
            it->second = info;
        }
    }

    bool CatalogTryGetMaterial(std::uint32_t id, fg::MaterialCreateInfo &out)
    {
        auto &store = CatalogMaterials();
        std::lock_guard lock(store.mMutex);
        const auto it = store.mInfos.find(id);
        if(it == store.mInfos.end())
        {
            return false;
        }
        out = it->second;
        return true;
    }

    std::optional<fra::TextureHandle> AsTextureSlot(std::optional<std::uint32_t> id)
    {
        if(!id)
        {
            return std::nullopt;
        }
        const auto handle = AsTextureHandle(*id);
        if(!handle.IsValid())
        {
            return std::nullopt;
        }
        return handle;
    }

    std::optional<std::uint32_t> FromTextureSlot(std::optional<fra::TextureHandle> handle)
    {
        if(!handle || !handle->IsValid())
        {
            return std::nullopt;
        }
        return FromHandle(*handle);
    }
} // namespace FRIGGA_NAMESPACE
