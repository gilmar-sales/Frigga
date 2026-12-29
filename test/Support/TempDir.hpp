#pragma once

#include <filesystem>
#include <random>
#include <string>

namespace frigga_test
{
    /// A temp path no other test process uses. The caller creates and removes it.
    [[nodiscard]] inline std::filesystem::path UniqueTempPath(const std::string &name)
    {
        std::random_device random;
        return std::filesystem::temp_directory_path() /
               (name + "-" + std::to_string(random()) + std::to_string(random()));
    }
} // namespace frigga_test
