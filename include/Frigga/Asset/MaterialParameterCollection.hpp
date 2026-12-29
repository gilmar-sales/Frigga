#pragma once

#include <Frigga/Export.hpp>
#include <Frigga/Macro.hpp>

#include <Freya/Asset/GpuScene.hpp>

#include <array>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    /// Project values every shader graph can read, such as wetness or time of day.
    /// Saved as Resources/Materials/parameters.json.
    struct FRI_API MaterialParameterCollection
    {
        struct Parameter
        {
            std::string name;
            bool color = false;
            /// Scalars use the first channel.
            std::array<float, 3> value{1.f, 1.f, 1.f};
            /// Index the compiled shaders read. Stays put when other parameters go.
            int slot = 0;
        };

        static constexpr int MaxParameters = static_cast<int>(fra::kMaterialGlobalParams);

        std::vector<Parameter> parameters;

        [[nodiscard]] static std::filesystem::path File(const std::filesystem::path &resources)
        {
            return resources / "Materials" / "parameters.json";
        }

        /// Adds a parameter under an unused name. Returns its index, or -1 when full.
        int Add(bool color);
        void Remove(int index);
        [[nodiscard]] const Parameter *Find(std::string_view name) const;
        [[nodiscard]] const Parameter *FindSlot(int slot) const;
        bool Validate(std::string &error) const;
        bool Save(const std::filesystem::path &path, std::string &error) const;
        /// Leaves the collection unchanged on failure.
        bool Load(const std::filesystem::path &path, std::string &error);
    };
} // namespace FRIGGA_NAMESPACE
