#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

struct ModuleComponentInfo
{
    std::string type;
    /// Empty when the registration does not pass one.
    std::string displayName;

    bool operator==(const ModuleComponentInfo &) const = default;
};

struct ModuleSystemInfo
{
    std::string type;
    /// Pipeline named by the registration (the default one when omitted).
    std::string pipeline;

    bool operator==(const ModuleSystemInfo &) const = default;
};

struct ModuleServiceInfo
{
    std::string type;
    /// "Singleton", "Scoped" or "Transient".
    std::string lifetime;

    bool operator==(const ModuleServiceInfo &) const = default;
};

struct ModuleContents
{
    std::vector<ModuleComponentInfo> components;
    std::vector<ModuleSystemInfo> systems;
    std::vector<ModuleServiceInfo> services;
    /// C++ sources and headers, relative to the module root, sorted.
    std::vector<std::string> sources;
};

/**
 * Lists what a module registers by reading its sources, so it also works for modules that are not
 * built or installed. Only registrations written inside FRI_MODULE(...) { } are seen.
 */
[[nodiscard]] ModuleContents ScanModuleContents(const std::filesystem::path &moduleRoot);

/// Adds the FRI_MODULE registrations found in @p source to @p contents.
void ParseModuleRegistrations(std::string_view source, ModuleContents &contents);
