#include "StartupSplash.hpp"

namespace
{
    constexpr float kWidth  = 480.0f;
    constexpr float kHeight = 300.0f;
} // namespace

StartupSplash::StartupSplash()
    : mSplash({.title  = "Frigga",
               .width  = static_cast<std::uint32_t>(kWidth),
               .height = static_cast<std::uint32_t>(kHeight)})
{
    paint();
}

void StartupSplash::paint()
{
    // Carbon Gray 100 background with the Frigga purple, as on the project splash.
    mSplash.Fill(0.0f, 0.0f, kWidth, kHeight, {22, 22, 22});
    mSplash.Image("Resources/Branding/Frigga.png", (kWidth - 112.0f) * 0.5f, 48.0f, 112.0f,
                  112.0f);
    mSplash.CenteredText("Resources/Fonts/IBMPlexSans-SemiBold.ttf", "Frigga", 40.0f, 210.0f,
                         {244, 244, 244});
    mSplash.CenteredText("Resources/Fonts/IBMPlexSans-Regular.ttf", "Starting...", 16.0f, 268.0f,
                         {168, 168, 168});
    mSplash.Fill(0.0f, kHeight - 4.0f, kWidth, 4.0f, {138, 63, 252});
    mSplash.Present();
}

void StartupSplash::Reveal(fra::Window &window)
{
    if(mRevealed)
    {
        return;
    }
    mRevealed = true;
    if(mSplash.IsOpen())
    {
        window.Show();
        window.Raise();
    }
    mSplash.Close();
}
