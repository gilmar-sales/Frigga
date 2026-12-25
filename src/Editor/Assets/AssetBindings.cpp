#include "AssetDatabase.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>

namespace editorassets
{
    template<typename T>
    fg::RegistryHandle<T> AssetDatabase::acquire(
        AssetHandle handle, AssetType expected, fg::AssetRegistry &registry,
        fg::RegistryHandle<T> (fg::AssetRegistry::*load)(const std::filesystem::path &))
    {
        const auto *record = Resolve(handle);
        if(!record || record->type != expected || mRoot != registry.ResourcesRoot())
        {
            return {};
        }

        auto &binding = mSlots[handle.index].loaded;
        if(const auto *cached = std::get_if<fg::RegistryHandle<T>>(&binding);
           cached && registry.Resolve(*cached))
        {
            return *cached;
        }

        const auto loaded = (registry.*load)(record->path);
        if(loaded)
        {
            binding = loaded;
        }
        return loaded;
    }

    fg::RegistryHandle<fg::ModelAsset> AssetDatabase::AcquireModel(AssetHandle handle,
                                                                   fg::AssetRegistry &registry)
    {
        return acquire(handle, AssetType::Model, registry, &fg::AssetRegistry::AcquireModel);
    }

    fg::RegistryHandle<fg::TextureAsset> AssetDatabase::AcquireTexture(AssetHandle handle,
                                                                       fg::AssetRegistry &registry)
    {
        return acquire(handle, AssetType::Texture, registry, &fg::AssetRegistry::AcquireTexture);
    }

    fg::RegistryHandle<fg::AudioClipAsset> AssetDatabase::AcquireAudioClip(
        AssetHandle handle, fg::AssetRegistry &registry)
    {
        return acquire(handle, AssetType::AudioClip, registry,
                       &fg::AssetRegistry::AcquireAudioClip);
    }

    fg::RegistryHandle<fg::BankAsset> AssetDatabase::AcquireBank(AssetHandle handle,
                                                                 fg::AssetRegistry &registry)
    {
        return acquire(handle, AssetType::Bank, registry, &fg::AssetRegistry::AcquireBank);
    }

    fg::RegistryHandle<fg::FontAsset> AssetDatabase::AcquireFont(AssetHandle handle,
                                                                 fg::AssetRegistry &registry)
    {
        return acquire(handle, AssetType::Font, registry, &fg::AssetRegistry::AcquireFont);
    }

} // namespace editorassets
