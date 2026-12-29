#pragma once

#include <Freya/Asset/MaterialTechniqueRegistry.hpp>
#include <Frigga/Macro.hpp>

#include <array>
#include <filesystem>
#include <fstream>
#include <string>

namespace FRIGGA_NAMESPACE
{
    /// Project graphs occupy the custom techniques between stock PBR and terrain.
    struct ShaderGraphSlots
    {
        static constexpr unsigned Count = fra::MaterialTechniqueRegistry::kMaxTechniques - 2;
        std::array<std::filesystem::path, Count> fragments{};
        std::array<std::filesystem::file_time_type, Count> stamps{};

        bool operator==(const ShaderGraphSlots &) const = default;

        static std::filesystem::path File(const std::filesystem::path &resources, unsigned slot)
        {
            return resources / "Materials" / "Graphs" / ("Graph" + std::to_string(slot));
        }

        static ShaderGraphSlots Read(const std::filesystem::path &resources,
                                     const std::filesystem::path &shaderRoot)
        {
            ShaderGraphSlots result;
            if(resources.empty())
            {
                return result;
            }
            for(unsigned i = 0; i < Count; ++i)
            {
                const auto path = File(resources, i + 1).concat(".frag.spv");
                std::error_code ec;
                const auto size = std::filesystem::file_size(path, ec);
                if(ec || size < 20 || size % 4 != 0)
                {
                    continue;
                }
                std::uint32_t magic = 0;
                std::ifstream input(path, std::ios::binary);
                if(!input.read(reinterpret_cast<char *>(&magic), sizeof(magic)) ||
                   magic != 0x07230203u)
                {
                    continue;
                }
                const auto relative = std::filesystem::relative(path, shaderRoot, ec);
                if(ec || relative.empty())
                {
                    continue;
                }
                result.stamps[i] = std::filesystem::last_write_time(path, ec);
                if(!ec)
                {
                    result.fragments[i] = relative;
                }
            }
            return result;
        }

        bool Install(fra::MaterialTechniqueRegistry &registry) const
        {
            for(const auto &entry: registry.Entries())
            {
                if(!entry.name.starts_with("Frigga.Graph."))
                {
                    return false;
                }
            }
            fra::MaterialTechniqueRegistry next;
            auto end = Count;
            while(end && fragments[end - 1].empty())
            {
                --end;
            }
            for(unsigned i = 0; i < end; ++i)
            {
                // Freya assigns contiguous IDs. Fill unused lower slots with stock PBR.
                const auto path = fragments[i].empty() ? "DeferredCompressed/gbuffer.frag.spv"
                                                       : fragments[i].generic_string();
                if(next.Register("Frigga.Graph." + std::to_string(i + 1), path) != i + 1)
                {
                    return false;
                }
            }
            registry = std::move(next);
            return true;
        }
    };
} // namespace FRIGGA_NAMESPACE
