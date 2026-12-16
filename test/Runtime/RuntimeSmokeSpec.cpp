#include <gtest/gtest.h>

#include <filesystem>

TEST(RuntimeSmoke, PackagedGraphicsShadersArePresent)
{
    const auto resources = std::filesystem::current_path() / "Resources";
    EXPECT_TRUE(std::filesystem::is_regular_file(
        resources / "Shaders/Shadow/vsm_raster.vert.spv"));
    EXPECT_TRUE(std::filesystem::is_regular_file(
        resources / "Shaders/DeferredCompressed/gbuffer.frag.spv"));
}

TEST(RuntimeSmoke, PackagedAudioAssetsArePresent)
{
    const auto resources =
        std::filesystem::path(FRIGGA_SOURCE_ROOT) / "src/Editor/Resources/ProjectTemplate";
    EXPECT_TRUE(std::filesystem::is_regular_file(
        resources / "Audio/Banks/example.audiobank.json"));
    EXPECT_TRUE(std::filesystem::is_regular_file(
        resources / "Audio/Clips/example.wav"));
}

TEST(RuntimeSmoke, SdkArtifactsArePresent)
{
    const auto root = std::filesystem::current_path();
    EXPECT_TRUE(std::filesystem::is_regular_file(root / "Sdk/FriggaSdkConfig.cmake"));
    EXPECT_TRUE(std::filesystem::is_regular_file(root / "Sdk/tools/docs-mcp/server.py"));
    EXPECT_TRUE(std::filesystem::is_regular_file(root / "Sdk/tools/frigga-mcp/transports.py"));
#ifdef __MINGW32__
    for(const auto *dll : {"libstdc++-6.dll", "libgcc_s_seh-1.dll"})
    {
        EXPECT_TRUE(std::filesystem::is_regular_file(root / dll)) << dll;
        EXPECT_TRUE(std::filesystem::is_regular_file(root / "Sdk/lib" / dll)) << dll;
    }
#endif
}
