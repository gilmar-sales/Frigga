#include <Frigga/Asset/FreyaHandles.hpp>

#include <algorithm>
#include <mutex>
#include <unordered_map>

namespace FRIGGA_NAMESPACE
{
    void ApplyMaterialCreateInfo(fra::MaterialBuilder &builder, const MaterialCreateInfo &info)
    {
        builder.SetAlbedo(info.albedo)
            .SetNormal(info.normal)
            .SetRoughness(info.roughness)
            .SetEmissive(info.emissive)
            .SetMetalness(info.metalness)
            .SetOcclusion(info.occlusion)
            .SetAlbedoFactor(info.albedoFactor)
            .SetRoughnessFactor(info.roughnessFactor)
            .SetMetalnessFactor(info.metalnessFactor)
            .SetEmissiveFactor(info.emissiveFactor)
            .SetAoFactor(info.aoFactor)
            .SetAlphaCutoff(info.alphaCutoff)
            .SetAlphaMode(info.alphaMode)
            .SetClearcoat(info.clearcoat)
            .SetClearcoatRoughness(info.clearcoatRoughness)
            .SetTransmission(info.transmission)
            .SetIor(info.ior)
            .SetFlags(info.flags)
            .SetTechniqueId(info.techniqueId);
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
