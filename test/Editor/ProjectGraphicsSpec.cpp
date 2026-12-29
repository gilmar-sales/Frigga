#include "Editor/Project/ProjectGraphics.hpp"

#include <Frigga/Graphics/GraphicsConfigIO.hpp>

#include <gtest/gtest.h>

TEST(ProjectGraphics, CaptureAndApplyRoundTripRenderingSettings)
{
    GraphicsPreferences source;
    source.exposure                       = 1.25;
    source.fxaa                           = true;
    source.upscaler                       = 1;
    source.motionBlur                     = true;
    source.bloomResolutionDivisor         = 4;
    source.animationQuality               = 3;
    source.gameplayViewport.shadowQuality = 0;
    source.gameplayViewport.bloomQuality  = 4;

    fg::GraphicsConfig config;
    ProjectGraphics::Capture(source, config);

    fg::GraphicsConfig parsed;
    ASSERT_TRUE(fg::ParseGraphicsConfig(fg::SerializeGraphicsConfig(config), parsed));
    GraphicsPreferences target;
    ProjectGraphics::Apply(parsed, target);

    EXPECT_DOUBLE_EQ(target.exposure, 1.25);
    EXPECT_TRUE(target.fxaa);
    EXPECT_EQ(target.upscaler, 1);
    EXPECT_TRUE(target.motionBlur);
    EXPECT_EQ(target.bloomResolutionDivisor, 4);
    EXPECT_EQ(target.animationQuality, 3);
    EXPECT_EQ(target.gameplayViewport.shadowQuality, 0);
    EXPECT_EQ(target.gameplayViewport.bloomQuality, 4);
}

TEST(ProjectGraphics, GameWindowAndEditorWindowStaySeparate)
{
    GraphicsPreferences editor;
    editor.width = 1920;
    editor.height = 1080;
    editor.vSync = true;
    editor.fullscreen = false;
    editor.frameCount = 3;
    editor.windowBorderless = false;
    editor.windowMaximized = false;
    editor.windowResizable = true;
    editor.windowHighPixelDensity = true;
    fg::GraphicsConfig game;
    game.width = 800;
    game.height = 600;
    game.vSync = false;
    game.fullscreen = true;
    game.frameCount = 2;
    game.windowBorderless = true;
    game.windowMaximized = true;
    game.windowResizable = false;
    game.windowHighPixelDensity = false;

    ProjectGraphics::Capture(editor, game);
    EXPECT_EQ(game.width, 800u);
    EXPECT_EQ(game.height, 600u);
    EXPECT_FALSE(game.vSync);
    EXPECT_TRUE(game.fullscreen);
    EXPECT_EQ(game.frameCount, 2u);
    EXPECT_TRUE(game.windowBorderless);
    EXPECT_TRUE(game.windowMaximized);
    EXPECT_FALSE(game.windowResizable);
    EXPECT_FALSE(game.windowHighPixelDensity);
    ProjectGraphics::Apply(game, editor);
    EXPECT_EQ(editor.width, 1920u);
    EXPECT_EQ(editor.height, 1080u);
    EXPECT_TRUE(editor.vSync);
    EXPECT_FALSE(editor.fullscreen);
    EXPECT_EQ(editor.frameCount, 3u);
    EXPECT_FALSE(editor.windowBorderless);
    EXPECT_FALSE(editor.windowMaximized);
    EXPECT_TRUE(editor.windowResizable);
    EXPECT_TRUE(editor.windowHighPixelDensity);
}

TEST(ProjectGraphics, UpgradeKeepsVersion1ValuesAndFillsTheNewOnes)
{
    fg::GraphicsConfig config;
    ASSERT_TRUE(fg::ParseGraphicsConfig(R"json({"version": 1, "exposure": 1.5})json", config));
    ASSERT_EQ(config.version, 1);

    GraphicsPreferences editor;
    editor.exposure = 0.2;
    editor.fxaa     = true;

    EXPECT_TRUE(ProjectGraphics::Upgrade(editor, config));
    EXPECT_EQ(config.version, fg::MakeDefaultGraphicsConfig().version);
    EXPECT_DOUBLE_EQ(config.exposure, 1.5);
    EXPECT_TRUE(config.fxaa);
    EXPECT_FALSE(ProjectGraphics::Upgrade(editor, config));
}

TEST(ProjectGraphics, UpgradeFromVersion4OnlyAddsTheSkyFade)
{
    fg::GraphicsConfig config;
    ASSERT_TRUE(
        fg::ParseGraphicsConfig(R"json({"version": 4, "fogDensity": 0.5})json", config));

    GraphicsPreferences editor;
    editor.fogDensity    = 0.1;
    editor.fogSkyFadeEnd = 600.0;

    EXPECT_TRUE(ProjectGraphics::Upgrade(editor, config));
    EXPECT_DOUBLE_EQ(config.fogDensity, 0.5);
    EXPECT_DOUBLE_EQ(config.fogSkyFadeEnd, 600.0);
}
