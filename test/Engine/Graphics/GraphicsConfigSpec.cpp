#include <Frigga/Graphics/GraphicsConfig.hpp>
#include <Frigga/Graphics/GraphicsConfigIO.hpp>

#include <gtest/gtest.h>

#include <filesystem>

TEST(GraphicsConfig, SerializeRoundTripPreservesDefaults)
{
    const auto original = fg::MakeDefaultGraphicsConfig();
    const auto json     = fg::SerializeGraphicsConfig(original);
    fg::GraphicsConfig parsed;
    std::string error;
    ASSERT_TRUE(fg::ParseGraphicsConfig(json, parsed, &error)) << error;

    EXPECT_EQ(parsed.version, original.version);
    EXPECT_EQ(parsed.width, original.width);
    EXPECT_EQ(parsed.height, original.height);
    EXPECT_EQ(parsed.vSync, original.vSync);
    EXPECT_EQ(parsed.fullscreen, original.fullscreen);
    EXPECT_EQ(parsed.frameCount, original.frameCount);
    EXPECT_NEAR(parsed.clearColorR, original.clearColorR, 1e-9);
    EXPECT_EQ(parsed.skyMode, original.skyMode);
    EXPECT_NEAR(parsed.skyZenithB, original.skyZenithB, 1e-9);
    EXPECT_NEAR(parsed.sunDirY, original.sunDirY, 1e-9);
    EXPECT_NEAR(parsed.sunIntensity, original.sunIntensity, 1e-9);
    EXPECT_NEAR(parsed.drawDistance, original.drawDistance, 1e-9);
    EXPECT_EQ(parsed.maxLights, original.maxLights);
    EXPECT_NEAR(parsed.iblIntensity, original.iblIntensity, 1e-9);
    EXPECT_NEAR(parsed.exposure, original.exposure, 1e-9);
    EXPECT_NEAR(parsed.ambientIntensity, original.ambientIntensity, 1e-9);
    EXPECT_EQ(parsed.environmentMapPath, original.environmentMapPath);
    EXPECT_EQ(parsed.shaderRoot, original.shaderRoot);
    EXPECT_EQ(parsed.shadowQuality, "High");
    EXPECT_EQ(parsed.ssaoQuality, "High");
    EXPECT_EQ(parsed.taaQuality, "High");
    EXPECT_EQ(parsed.bloomQuality, "High");
    EXPECT_NEAR(parsed.ssaoRadius, original.ssaoRadius, 1e-9);
    EXPECT_EQ(parsed.deferredDebugView, original.deferredDebugView);
    EXPECT_EQ(parsed.reverseZ, original.reverseZ);
    EXPECT_EQ(parsed.animationQuality, "High");
    EXPECT_NE(json.find("\"shadowQuality\": \"High\""), std::string::npos);
    EXPECT_NE(json.find('\n'), std::string::npos);
}

TEST(GraphicsConfig, ParseOverridesSelectedFields)
{
    constexpr std::string_view json = R"({
      "width": 1920,
      "height": 1080,
      "vSync": false,
      "fullscreen": true,
      "shadowQuality": "Ultra",
      "reverseZ": true,
      "animationQuality": "medium"
    })";

    fg::GraphicsConfig parsed = fg::MakeDefaultGraphicsConfig();
    std::string error;
    ASSERT_TRUE(fg::ParseGraphicsConfig(json, parsed, &error)) << error;

    EXPECT_EQ(parsed.width, 1920u);
    EXPECT_EQ(parsed.height, 1080u);
    EXPECT_FALSE(parsed.vSync);
    EXPECT_TRUE(parsed.fullscreen);
    EXPECT_EQ(parsed.shadowQuality, "Ultra");
    EXPECT_TRUE(parsed.reverseZ);
    EXPECT_EQ(parsed.animationQuality, "Medium");
    EXPECT_EQ(parsed.maxLights, 64u);
    EXPECT_EQ(parsed.ssaoQuality, "High");
}

TEST(GraphicsConfig, RejectsUnknownQuality)
{
    constexpr std::string_view json = R"({ "shadowQuality": "Potato" })";
    fg::GraphicsConfig parsed;
    std::string error;
    EXPECT_FALSE(fg::ParseGraphicsConfig(json, parsed, &error));
    EXPECT_FALSE(error.empty());
}

TEST(GraphicsConfig, EnsureWritesOnlyWhenMissing)
{
    const auto dir =
        std::filesystem::temp_directory_path() / "frigga-graphics-config-ensure";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    const auto path = dir / "graphics.json";

    auto first = fg::MakeDefaultGraphicsConfig();
    first.width = 1600;
    std::string error;
    ASSERT_TRUE(fg::EnsureGraphicsConfigFile(path, first, &error)) << error;
    ASSERT_TRUE(std::filesystem::exists(path));

    auto second = fg::MakeDefaultGraphicsConfig();
    second.width = 800;
    ASSERT_TRUE(fg::EnsureGraphicsConfigFile(path, second, &error)) << error;

    fg::GraphicsConfig loaded;
    ASSERT_TRUE(fg::LoadGraphicsConfigFile(path, loaded, &error)) << error;
    EXPECT_EQ(loaded.width, 1600u);

    std::filesystem::remove_all(dir, ec);
}

TEST(GraphicsConfig, RoundTripsVersion2Fields)
{
    auto original            = fg::MakeDefaultGraphicsConfig();
    original.fxaa            = true;
    original.upscalerQuality = 5;
    original.motionBlur      = true;
    original.depthPrecision  = 2;
    original.meshLodStep     = 2.5;
    original.skyMode         = 1;
    original.skyZenithB      = 0.33;
    original.sunDirY         = -0.5;
    original.sunIntensity    = 4.5;

    fg::GraphicsConfig parsed;
    ASSERT_TRUE(fg::ParseGraphicsConfig(fg::SerializeGraphicsConfig(original), parsed));
    EXPECT_EQ(parsed.version, 6);
    EXPECT_TRUE(parsed.fxaa);
    EXPECT_EQ(parsed.upscalerQuality, 5);
    EXPECT_TRUE(parsed.motionBlur);
    EXPECT_EQ(parsed.depthPrecision, 2);
    EXPECT_DOUBLE_EQ(parsed.meshLodStep, 2.5);
    EXPECT_EQ(parsed.skyMode, 1);
    EXPECT_DOUBLE_EQ(parsed.skyZenithB, 0.33);
    EXPECT_DOUBLE_EQ(parsed.sunDirY, -0.5);
    EXPECT_DOUBLE_EQ(parsed.sunIntensity, 4.5);
}

TEST(GraphicsConfig, RoundTripsVersion4Fields)
{
    auto original                  = fg::MakeDefaultGraphicsConfig();
    original.enableShadows         = false;
    original.enableFog             = true;
    original.enableVolumetricFog   = true;
    original.enableSsr             = true;
    original.autoExposure          = true;
    original.autoExposureMinEv     = -6.5;
    original.autoExposureCompensationEv = 1.25;
    original.bloomScatter          = 0.35;
    original.fogDensity            = 0.125;
    original.volFogAmbientB        = 0.9;
    original.ssrMaxSteps           = 96;
    original.vsmFilter             = 1;
    original.windowBorderless      = true;
    original.windowResizable       = false;
    original.animQuantizeJoints    = false;
    original.gpuAnimSkeletonCapacity = 4096;
    original.fogSkyFadeStart         = 250.0;
    original.fogSkyFadeEnd           = 600.0;

    fg::GraphicsConfig parsed;
    ASSERT_TRUE(fg::ParseGraphicsConfig(fg::SerializeGraphicsConfig(original), parsed));
    EXPECT_EQ(parsed.version, 6);
    EXPECT_FALSE(parsed.enableShadows);
    EXPECT_TRUE(parsed.enableFog);
    EXPECT_TRUE(parsed.enableVolumetricFog);
    EXPECT_TRUE(parsed.enableSsr);
    EXPECT_TRUE(parsed.autoExposure);
    EXPECT_DOUBLE_EQ(parsed.autoExposureMinEv, -6.5);
    EXPECT_DOUBLE_EQ(parsed.autoExposureCompensationEv, 1.25);
    EXPECT_DOUBLE_EQ(parsed.bloomScatter, 0.35);
    EXPECT_DOUBLE_EQ(parsed.fogDensity, 0.125);
    EXPECT_DOUBLE_EQ(parsed.volFogAmbientB, 0.9);
    EXPECT_EQ(parsed.ssrMaxSteps, 96);
    EXPECT_EQ(parsed.vsmFilter, 1);
    EXPECT_TRUE(parsed.windowBorderless);
    EXPECT_FALSE(parsed.windowResizable);
    EXPECT_FALSE(parsed.animQuantizeJoints);
    EXPECT_EQ(parsed.gpuAnimSkeletonCapacity, 4096);
    EXPECT_DOUBLE_EQ(parsed.fogSkyFadeStart, 250.0);
    EXPECT_DOUBLE_EQ(parsed.fogSkyFadeEnd, 600.0);
}

TEST(GraphicsConfig, FoliageAndWindRoundTrip)
{
    auto config           = fg::MakeDefaultGraphicsConfig();
    config.foliageQuality = "Off";
    config.windStrength   = 0.2;
    config.windDirection  = 90.0;

    fg::GraphicsConfig parsed;
    ASSERT_TRUE(fg::ParseGraphicsConfig(fg::SerializeGraphicsConfig(config), parsed));
    const auto foliage = fg::MakeFoliageSettings(parsed);
    EXPECT_EQ(foliage.quality, fg::FoliageQuality::Off);
    EXPECT_FLOAT_EQ(foliage.wind.strength, 0.2f);
    EXPECT_NEAR(foliage.wind.direction.y, 1.0f, 1e-5f);

    ASSERT_TRUE(fg::ParseGraphicsConfig(R"json({"version": 5})json", parsed));
    EXPECT_EQ(fg::MakeFoliageSettings(parsed).quality, fg::FoliageQuality::High);
}
