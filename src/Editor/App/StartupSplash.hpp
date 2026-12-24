#pragma once

#include <Freya/Core/Window.hpp>
#include <Freya/Platform/SplashWindow.hpp>

/**
 * The first thing on screen: a small borderless window with the Frigga logo, painted on the CPU
 * while the engine brings Vulkan up. The main window is created hidden meanwhile, so it never
 * shows as a black rectangle, and replaces the splash once it has something to show.
 */
class StartupSplash
{
  public:
    /// Shows the splash. Must be constructed before the application is built.
    StartupSplash();

    /// True when the splash is on screen (not in headless runs): create the main window hidden.
    [[nodiscard]] bool Visible() const
    {
        return mSplash.IsOpen();
    }

    /// Shows @p window and closes the splash. No-op after the first call.
    void Reveal(fra::Window &window);

  private:
    void paint();

    fra::SplashWindow mSplash;
    bool              mRevealed = false;
};
