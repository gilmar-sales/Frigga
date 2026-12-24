#include "EditorWindowLayout.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>

namespace
{
    struct SavedBounds
    {
        int x;
        int y;
        int width;
        int height;
        float scale;
    };

    std::optional<SavedBounds> gSavedBounds;
    std::optional<SavedBounds> gSplashBounds;
    float gAppliedScale = 1.0f;

    /// Splash size at 100% display scale.
    constexpr float kSplashWidth  = 720.0f;
    constexpr float kSplashHeight = 500.0f;

    /// Window-coordinate units per 100%-scale unit: the display scale on Windows and X11, 1.0
    /// where SDL window sizes are already logical (macOS, Wayland).
    float WindowScale(SDL_Window *window)
    {
        const float display = SDL_GetWindowDisplayScale(window);
        const float density = SDL_GetWindowPixelDensity(window);
        return display > 0.0f && density > 0.0f ? display / density : 1.0f;
    }

    /// Scales the window around its center, shrinking uniformly and moving it as needed to
    /// stay inside the display's usable area.
    void ResizeBy(SDL_Window *window, float ratio)
    {
        int x      = 0;
        int y      = 0;
        int width  = 0;
        int height = 0;
        SDL_GetWindowPosition(window, &x, &y);
        SDL_GetWindowSize(window, &width, &height);

        float newWidth  = static_cast<float>(width) * ratio;
        float newHeight = static_cast<float>(height) * ratio;

        SDL_Rect usable {};
        const bool bounded =
            SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(window), &usable);
        int top    = 0;
        int left   = 0;
        int bottom = 0;
        int right  = 0;
        SDL_GetWindowBordersSize(window, &top, &left, &bottom, &right);
        if(bounded)
        {
            const float fit = std::min(
                {1.0f, static_cast<float>(usable.w - left - right) / newWidth,
                 static_cast<float>(usable.h - top - bottom) / newHeight});
            newWidth *= fit;
            newHeight *= fit;
        }

        const int targetWidth  = static_cast<int>(std::lround(newWidth));
        const int targetHeight = static_cast<int>(std::lround(newHeight));
        int targetX            = x + (width - targetWidth) / 2;
        int targetY            = y + (height - targetHeight) / 2;
        if(bounded)
        {
            targetX = std::max(usable.x + left,
                               std::min(targetX, usable.x + usable.w - right - targetWidth));
            targetY = std::max(usable.y + top,
                               std::min(targetY, usable.y + usable.h - bottom - targetHeight));
        }

        SDL_SetWindowSize(window, targetWidth, targetHeight);
        SDL_SetWindowPosition(window, targetX, targetY);
    }

    /// Wayland compositors answer a decoration change with a size that keeps the old outer
    /// frame. Wait for it here, or it arrives later and overrides the next SDL_SetWindowSize.
    void SetBordered(SDL_Window *window, bool bordered)
    {
        SDL_SetWindowBordered(window, bordered);
        SDL_SyncWindow(window);
    }

    /// Changes the borders and bounds together. Wayland ignores window positions and resizes
    /// from the top-left corner, so there the window is mapped again at its new size and the
    /// compositor places it like a newly opened one, unless @p replace is false.
    void Reframe(SDL_Window *window, bool bordered, const SDL_Rect &bounds, bool replace)
    {
        const char *driver = SDL_GetCurrentVideoDriver();
        const bool remap   = replace && driver != nullptr && std::string_view(driver) == "wayland" &&
                           (SDL_GetWindowFlags(window) & SDL_WINDOW_HIDDEN) == 0;
        if(remap)
        {
            SDL_HideWindow(window);
        }
        SetBordered(window, bordered);
        SDL_SetWindowSize(window, bounds.w, bounds.h);
        SDL_SetWindowPosition(window, bounds.x, bounds.y);
        if(remap)
        {
            SDL_ShowWindow(window);
            SDL_RaiseWindow(window);
        }
    }
} // namespace

namespace EditorWindowLayout
{
    void SyncDisplayScale(fra::Window &window)
    {
        auto *sdlWindow = static_cast<SDL_Window *>(window.NativeWindow());
        if(sdlWindow == nullptr)
        {
            return;
        }

        const float scale = WindowScale(sdlWindow);
        if(std::abs(scale - gAppliedScale) <= 0.001f)
        {
            return;
        }

        const float ratio = scale / gAppliedScale;
        gAppliedScale     = scale;

        // Maximized and fullscreen windows are sized by the display.
        constexpr SDL_WindowFlags managed = SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN;
        if(!window.IsFullscreen() && (SDL_GetWindowFlags(sdlWindow) & managed) == 0)
        {
            ResizeBy(sdlWindow, ratio);
        }
    }

    void SetProjectTitle(fra::Window &window, std::string_view projectName)
    {
        std::string title = "Frigga";
        if(!projectName.empty())
        {
            title += " - ";
            title += projectName;
        }
        SDL_SetWindowTitle(static_cast<SDL_Window *>(window.NativeWindow()), title.c_str());
    }

    void BeginSplash(fra::Window &window)
    {
        auto *sdlWindow = static_cast<SDL_Window *>(window.NativeWindow());
        if(sdlWindow == nullptr || gSplashBounds || window.IsFullscreen() ||
           (SDL_GetWindowFlags(sdlWindow) & SDL_WINDOW_MAXIMIZED) != 0)
        {
            return;
        }

        SavedBounds bounds {};
        SDL_GetWindowPosition(sdlWindow, &bounds.x, &bounds.y);
        SDL_GetWindowSize(sdlWindow, &bounds.width, &bounds.height);
        bounds.scale  = gAppliedScale;
        gSplashBounds = bounds;

        const int width  = static_cast<int>(std::lround(kSplashWidth * gAppliedScale));
        const int height = static_cast<int>(std::lround(kSplashHeight * gAppliedScale));
        Reframe(sdlWindow, false,
                SDL_Rect {bounds.x + (bounds.width - width) / 2,
                          bounds.y + (bounds.height - height) / 2, width, height},
                true);
    }

    void EndSplash(fra::Window &window, bool maximizing)
    {
        auto *sdlWindow = static_cast<SDL_Window *>(window.NativeWindow());
        if(sdlWindow == nullptr || !gSplashBounds)
        {
            return;
        }

        const SavedBounds bounds = *gSplashBounds;
        gSplashBounds.reset();

        Reframe(sdlWindow, true, SDL_Rect {bounds.x, bounds.y, bounds.width, bounds.height},
                !maximizing);
        SDL_SyncWindow(sdlWindow);
        if(std::abs(gAppliedScale - bounds.scale) > 0.001f)
        {
            ResizeBy(sdlWindow, gAppliedScale / bounds.scale);
            SDL_SyncWindow(sdlWindow);
        }
    }

    void Maximize(fra::Window &window)
    {
        auto *sdlWindow = static_cast<SDL_Window *>(window.NativeWindow());
        if(sdlWindow != nullptr && !window.IsFullscreen())
        {
            SDL_MaximizeWindow(sdlWindow);
        }
    }

    void PrepareForEditor(fra::Window &window)
    {
        if(window.IsFullscreen())
        {
            return;
        }

        auto *sdlWindow = static_cast<SDL_Window *>(window.NativeWindow());
        if(sdlWindow == nullptr)
        {
            return;
        }

        SavedBounds bounds {};
        SDL_GetWindowPosition(sdlWindow, &bounds.x, &bounds.y);
        SDL_GetWindowSize(sdlWindow, &bounds.width, &bounds.height);
        bounds.scale = gAppliedScale;
        gSavedBounds = bounds;
        SDL_MaximizeWindow(sdlWindow);
    }

    void RestoreForHome(fra::Window &window)
    {
        if(window.IsFullscreen() || !gSavedBounds)
        {
            gSavedBounds.reset();
            return;
        }

        auto *sdlWindow = static_cast<SDL_Window *>(window.NativeWindow());
        if(sdlWindow == nullptr)
        {
            gSavedBounds.reset();
            return;
        }

        const SavedBounds bounds = *gSavedBounds;
        gSavedBounds.reset();

        SDL_RestoreWindow(sdlWindow);
        SDL_SetWindowSize(sdlWindow, bounds.width, bounds.height);
        SDL_SetWindowPosition(sdlWindow, bounds.x, bounds.y);
        // The display scale may have changed while the editor was maximized.
        if(std::abs(gAppliedScale - bounds.scale) > 0.001f)
        {
            SDL_SyncWindow(sdlWindow);
            ResizeBy(sdlWindow, gAppliedScale / bounds.scale);
        }
    }
} // namespace EditorWindowLayout
