#include "EditorWindowLayout.hpp"

#include <Freya/Platform/Platform.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>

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
    /// where window sizes are already logical (macOS, Wayland).
    float WindowScale(const fra::Window &window)
    {
        return window.GetDisplayScale() / window.GetPixelDensity();
    }

    /// Scales the window around its center, shrinking uniformly and moving it as needed to
    /// stay inside the display's usable area.
    void ResizeBy(fra::Window &window, float ratio)
    {
        const auto position = window.GetPosition();
        const auto size     = window.GetSize();

        float newWidth  = static_cast<float>(size.width) * ratio;
        float newHeight = static_cast<float>(size.height) * ratio;

        const auto display = window.GetDisplay();
        const bool bounded = display.id != 0;
        const auto usable  = display.usableBounds;
        const auto border  = window.GetBordersSize();
        if(bounded)
        {
            const float fit = std::min(
                {1.0f, static_cast<float>(usable.width - border.left - border.right) / newWidth,
                 static_cast<float>(usable.height - border.top - border.bottom) / newHeight});
            newWidth *= fit;
            newHeight *= fit;
        }

        const int targetWidth  = static_cast<int>(std::lround(newWidth));
        const int targetHeight = static_cast<int>(std::lround(newHeight));
        int targetX            = position.x + (size.width - targetWidth) / 2;
        int targetY            = position.y + (size.height - targetHeight) / 2;
        if(bounded)
        {
            targetX = std::max(
                usable.x + border.left,
                std::min(targetX, usable.x + usable.width - border.right - targetWidth));
            targetY = std::max(
                usable.y + border.top,
                std::min(targetY, usable.y + usable.height - border.bottom - targetHeight));
        }

        window.SetSize({targetWidth, targetHeight});
        window.SetPosition({targetX, targetY});
    }

    SavedBounds CurrentBounds(const fra::Window &window, float scale)
    {
        const auto position = window.GetPosition();
        const auto size     = window.GetSize();
        return {position.x, position.y, size.width, size.height, scale};
    }

    /// Changes the borders and bounds together. Wayland ignores window positions and resizes
    /// from the top-left corner, so there the window is mapped again at its new size and the
    /// compositor places it like a newly opened one, unless @p replace is false.
    void Reframe(fra::Window &window, bool bordered, const fra::ScreenRect &bounds, bool replace)
    {
        const bool remap =
            replace && fra::Platform::VideoDriver() == "wayland" && !window.IsHidden();
        if(remap)
        {
            window.Hide();
        }
        // Waits for the compositor: Wayland answers a decoration change with a size that keeps
        // the old outer frame, which would otherwise override the next SetSize.
        window.SetBorderless(!bordered);
        window.SetSize({bounds.width, bounds.height});
        window.SetPosition({bounds.x, bounds.y});
        if(remap)
        {
            window.Show();
            window.Raise();
        }
    }
} // namespace

namespace EditorWindowLayout
{
    void SyncDisplayScale(fra::Window &window)
    {
        if(window.NativeWindow() == nullptr)
        {
            return;
        }

        const float scale = WindowScale(window);
        if(std::abs(scale - gAppliedScale) <= 0.001f)
        {
            return;
        }

        const float ratio = scale / gAppliedScale;
        gAppliedScale     = scale;

        // Maximized and fullscreen windows are sized by the display.
        if(!window.IsFullscreen() && !window.IsMaximized())
        {
            ResizeBy(window, ratio);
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
        window.SetTitle(title);
    }

    void BeginSplash(fra::Window &window)
    {
        if(window.NativeWindow() == nullptr || gSplashBounds || window.IsFullscreen() ||
           window.IsMaximized())
        {
            return;
        }

        const SavedBounds bounds = CurrentBounds(window, gAppliedScale);
        gSplashBounds            = bounds;

        const int width  = static_cast<int>(std::lround(kSplashWidth * gAppliedScale));
        const int height = static_cast<int>(std::lround(kSplashHeight * gAppliedScale));
        Reframe(window, false,
                fra::ScreenRect {bounds.x + (bounds.width - width) / 2,
                                 bounds.y + (bounds.height - height) / 2, width, height},
                true);
    }

    void EndSplash(fra::Window &window, bool maximizing)
    {
        if(window.NativeWindow() == nullptr || !gSplashBounds)
        {
            return;
        }

        const SavedBounds bounds = *gSplashBounds;
        gSplashBounds.reset();

        Reframe(window, true,
                fra::ScreenRect {bounds.x, bounds.y, bounds.width, bounds.height}, !maximizing);
        window.Sync();
        if(std::abs(gAppliedScale - bounds.scale) > 0.001f)
        {
            ResizeBy(window, gAppliedScale / bounds.scale);
            window.Sync();
        }
    }

    void Maximize(fra::Window &window)
    {
        if(!window.IsFullscreen())
        {
            window.Maximize();
        }
    }

    void PrepareForEditor(fra::Window &window)
    {
        if(window.IsFullscreen() || window.NativeWindow() == nullptr)
        {
            return;
        }

        gSavedBounds = CurrentBounds(window, gAppliedScale);
        window.Maximize();
    }

    void RestoreForHome(fra::Window &window)
    {
        if(window.IsFullscreen() || !gSavedBounds || window.NativeWindow() == nullptr)
        {
            gSavedBounds.reset();
            return;
        }

        const SavedBounds bounds = *gSavedBounds;
        gSavedBounds.reset();

        window.Restore();
        window.SetSize({bounds.width, bounds.height});
        window.SetPosition({bounds.x, bounds.y});
        // The display scale may have changed while the editor was maximized.
        if(std::abs(gAppliedScale - bounds.scale) > 0.001f)
        {
            window.Sync();
            ResizeBy(window, gAppliedScale / bounds.scale);
        }
    }
} // namespace EditorWindowLayout
