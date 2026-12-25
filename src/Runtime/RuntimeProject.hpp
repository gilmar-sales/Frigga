#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

struct RuntimeModule
{
    std::string id;
    std::string name;
    std::filesystem::path library;
    bool enabled = true;
};

struct RuntimeProject
{
    std::string name;
    std::string displayName;
    std::string executableName;
    std::string publisher;
    std::string copyright;
    std::string version = "1.0.0";
    std::string identifier;
    /// Freyr options (`ecs` in frigga.project). Defaults match Freyr's.
    std::uint64_t archetypeChunkCapacity = 512;
    std::uint64_t threadCount            = 4;
    std::filesystem::path root;
    std::filesystem::path scene = "Scenes/main.json";
    std::vector<RuntimeModule> modules;
    /// `--bake-navmesh`: update the saved bakes of every scene and exit (publishing).
    bool bakeNavigation = false;

    [[nodiscard]] std::filesystem::path ScenePath() const
    {
        return root / scene;
    }

    [[nodiscard]] static bool Load(const std::filesystem::path &projectFile,
                                   RuntimeProject &project, std::string &error);
};
