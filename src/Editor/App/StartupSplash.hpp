#pragma once

#include <Freya/Core/Window.hpp>

struct SDL_Window;

/**
 * The first thing on screen: a small borderless window with the Frigga logo, painted with SDL
 * alone while the engine brings Vulkan up. The main window is created hidden meanwhile, so it
 * never shows as a black rectangle, and replaces the splash once it has something to show.
 */
class StartupSplash
{
  public:
    /// Shows the splash. Must be constructed before the application is built.
    StartupSplash();
    ~StartupSplash();

    StartupSplash(const StartupSplash &)            = delete;
    StartupSplash &operator=(const StartupSplash &) = delete;

    /// Call once the application is built: windows created from now on are visible again.
    void EndHiddenWindows();

    /// Shows @p window and closes the splash. No-op after the first call.
    void Reveal(fra::Window &window);

  private:
    void paint();
    void close();

    SDL_Window *mWindow   = nullptr;
    bool        mHiding   = false;
    bool        mRevealed = false;
};
