#pragma once
#include <Frigga/Asset/AssetRegistry.hpp>

namespace fg
{
    void AppendStaticHierarchy(ModelAsset &asset, fra::MeshPool &pool, const std::string &path);
}
