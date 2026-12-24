#include "Editor/Preferences/EditorPreferences.hpp"
#include "Editor/Preferences/PreferencesStore.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

namespace
{
    namespace fs = std::filesystem;

    fs::path TempPreferencesPath(const char *name)
    {
        return fs::temp_directory_path() / "frigga-prefs-spec" / name;
    }
} // namespace

TEST(PreferencesStoreSpec, RoundTripsRendererOptions)
{
    const auto path = TempPreferencesPath("roundtrip.json");
    fs::remove(path);

    EditorPreferences written;
    auto             &g = written.graphics;
    g.fxaa                   = true;
    g.upscaler               = 1;
    g.upscalerQuality        = 5;
    g.sharpness              = 0.25;
    g.ssaoResolutionDivisor  = 4;
    g.bloomResolutionDivisor = 1;
    g.bloomThreshold         = 1.5;
    g.bloomStrength          = 0.4;
    g.bloomExtractScale      = 2.0;
    g.motionBlur             = true;
    g.motionBlurShutter      = 0.75;
    g.motionBlurMaxPixels    = 48.0;
    g.shadowMinVisibility    = 0.2;
    g.depthPrecision         = 2;
    g.meshLodPixelRef        = 256.0;
    g.meshLodStep            = 2.5;
    g.animBakeHz             = 60.0;
    g.shaderHotReload        = true;
    g.shaderSourceRoot       = "D:/dev/Frigga/Shaders";
    g.deferredDebugView      = kDeferredDebugViewMax;

    written.appearance.hierarchySortByName = false;
    written.appearance.hierarchyGroupByLayer = true;

    PreferencesStore::Save(written, path);
    const auto loaded = PreferencesStore::Load(path);
    const auto &r     = loaded->graphics;

    EXPECT_FALSE(loaded->appearance.hierarchySortByName);
    EXPECT_TRUE(loaded->appearance.hierarchyGroupByLayer);

    EXPECT_TRUE(r.fxaa);
    EXPECT_EQ(r.upscaler, 1);
    EXPECT_EQ(r.upscalerQuality, 5);
    EXPECT_DOUBLE_EQ(r.sharpness, 0.25);
    EXPECT_EQ(r.ssaoResolutionDivisor, 4);
    EXPECT_EQ(r.bloomResolutionDivisor, 1);
    EXPECT_DOUBLE_EQ(r.bloomThreshold, 1.5);
    EXPECT_DOUBLE_EQ(r.bloomStrength, 0.4);
    EXPECT_DOUBLE_EQ(r.bloomExtractScale, 2.0);
    EXPECT_TRUE(r.motionBlur);
    EXPECT_DOUBLE_EQ(r.motionBlurShutter, 0.75);
    EXPECT_DOUBLE_EQ(r.motionBlurMaxPixels, 48.0);
    EXPECT_DOUBLE_EQ(r.shadowMinVisibility, 0.2);
    EXPECT_EQ(r.depthPrecision, 2);
    EXPECT_DOUBLE_EQ(r.meshLodPixelRef, 256.0);
    EXPECT_DOUBLE_EQ(r.meshLodStep, 2.5);
    EXPECT_DOUBLE_EQ(r.animBakeHz, 60.0);
    EXPECT_TRUE(r.shaderHotReload);
    EXPECT_EQ(r.shaderSourceRoot, "D:/dev/Frigga/Shaders");
    EXPECT_EQ(r.deferredDebugView, kDeferredDebugViewMax);

    fs::remove(path);
}

TEST(PreferencesStoreSpec, DefaultsMatchFreyaWhenKeysAreMissing)
{
    const auto path = TempPreferencesPath("defaults.json");
    fs::create_directories(path.parent_path());
    {
        std::ofstream(path) << "{ \"graphics\": { \"width\": 1920 } }";
    }

    const auto loaded = PreferencesStore::Load(path);
    const auto &r     = loaded->graphics;

    EXPECT_EQ(r.width, 1920u);
    EXPECT_FALSE(r.fxaa);
    EXPECT_EQ(r.upscaler, 0);
    EXPECT_EQ(r.upscalerQuality, 3);
    EXPECT_EQ(r.ssaoResolutionDivisor, 2);
    EXPECT_EQ(r.bloomResolutionDivisor, 2);
    EXPECT_EQ(r.depthPrecision, 1);
    EXPECT_TRUE(r.shaderSourceRoot.empty());

    fs::remove(path);
}

TEST(PreferencesStoreSpec, RoundTripsUiScale)
{
    const auto path = TempPreferencesPath("ui-scale.json");
    fs::remove(path);

    EditorPreferences written;
    written.appearance.uiScale = 0.85;
    PreferencesStore::Save(written, path);

    EXPECT_DOUBLE_EQ(PreferencesStore::Load(path)->appearance.uiScale, 0.85);
}

TEST(PreferencesStoreSpec, ControllerStyleDefaultsToXboxAndRoundTrips)
{
    const auto path = TempPreferencesPath("controller-style.json");
    fs::remove(path);

    EditorPreferences written;
    EXPECT_EQ(written.appearance.controllerStyle, 0);
    written.appearance.controllerStyle = 1;
    PreferencesStore::Save(written, path);

    EXPECT_EQ(PreferencesStore::Load(path)->appearance.controllerStyle, 1);
}
