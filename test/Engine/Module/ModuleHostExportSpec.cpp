#include <Frigga/Scene/Prefab.hpp>
#include <Frigga/Scene/SceneSerializer.hpp>

#include <gtest/gtest.h>

#include <filesystem>

#if !defined(_WIN32) && !defined(__APPLE__)
#    include <dlfcn.h>
#    include <memory>
#endif

TEST(ModuleHostExport, PrefabKeepAlivePullsPublicApi)
{
    fg::FriKeepPrefabSymbols();
    EXPECT_NE(&fg::Prefab::Load, nullptr);
    EXPECT_NE(&fg::Prefab::Instantiate, nullptr);
    EXPECT_NE(&fg::SceneSerializer::InstantiatePrefab, nullptr);
}

#if !defined(_WIN32) && !defined(__APPLE__)
TEST(ModuleHostExport, SharedEngineExportsPrefabForGameplayModules)
{
    for(const auto *symbol : {reinterpret_cast<const void *>(&fg::Prefab::Load),
                              reinterpret_cast<const void *>(&fg::Prefab::Instantiate)})
    {
        Dl_info info {};
        ASSERT_NE(dladdr(symbol, &info), 0);
        ASSERT_NE(info.dli_fname, nullptr);
        EXPECT_TRUE(std::filesystem::equivalent(info.dli_fname, FRIGGA_ENGINE_LIBRARY))
            << "Unexpected provider of prefab API: " << info.dli_fname;
    }
}

TEST(ModuleHostExport, DlopenProbeResolvesPrefabAgainstSharedEngine)
{
    const char *probePath = FRIGGA_PREFAB_MODULE_PROBE;
    ASSERT_TRUE(std::filesystem::is_regular_file(probePath)) << probePath;

    const auto close = [](void *handle) { dlclose(handle); };
    std::unique_ptr<void, decltype(close)> handle(dlopen(probePath, RTLD_NOW | RTLD_LOCAL));
    ASSERT_NE(handle, nullptr) << dlerror();

    using ProbeFn = int (*)();
    auto *probe = reinterpret_cast<ProbeFn>(dlsym(handle.get(), "fri_probe_prefab_api"));
    ASSERT_NE(probe, nullptr) << dlerror();
    EXPECT_EQ(probe(), 1);
}
#endif
