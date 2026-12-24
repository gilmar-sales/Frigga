#include "StartupSplash.hpp"

#include <SDL3/SDL.h>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include <Freya/Vendor/stb_image.h>

// stb_truetype packs glyphs with stb_rect_pack; imgui_internal only forward-declares its types.
#define STBRP_STATIC
#define STB_RECT_PACK_IMPLEMENTATION
#include <imstb_rectpack.h>

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include <imstb_truetype.h>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string_view>
#include <vector>

namespace
{
    /// Freya creates windows hidden while this is set.
    constexpr const char *kHiddenWindows = "FREYA_HEADLESS";

    constexpr float kWidth  = 480.0f;
    constexpr float kHeight = 300.0f;

    void SetHiddenWindows(bool hidden)
    {
#ifdef _WIN32
        _putenv_s(kHiddenWindows, hidden ? "1" : "");
#else
        if(hidden)
        {
            setenv(kHiddenWindows, "1", 1);
        }
        else
        {
            unsetenv(kHiddenWindows);
        }
#endif
    }

    void DrawImage(SDL_Surface *target, const char *path, const SDL_Rect &area)
    {
        int width       = 0;
        int height      = 0;
        stbi_uc *pixels = stbi_load(path, &width, &height, nullptr, 4);
        if(pixels == nullptr)
        {
            return;
        }
        if(SDL_Surface *image = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGBA32,
                                                      pixels, width * 4))
        {
            SDL_BlitSurfaceScaled(image, nullptr, target, &area, SDL_SCALEMODE_LINEAR);
            SDL_DestroySurface(image);
        }
        stbi_image_free(pixels);
    }

    /// Draws ASCII @p text horizontally centered, with its baseline at @p baseline.
    void DrawCenteredText(SDL_Surface *target, const char *fontPath, std::string_view text,
                          float pixelHeight, float baseline, SDL_Color color)
    {
        std::ifstream file(fontPath, std::ios::binary);
        const std::vector<unsigned char> data {std::istreambuf_iterator<char>(file),
                                               std::istreambuf_iterator<char>()};
        stbtt_fontinfo font {};
        if(data.empty() || !stbtt_InitFont(&font, data.data(), 0))
        {
            return;
        }
        const float scale = stbtt_ScaleForPixelHeight(&font, pixelHeight);

        float width = 0.0f;
        for(const char character: text)
        {
            int advance = 0;
            stbtt_GetCodepointHMetrics(&font, character, &advance, nullptr);
            width += static_cast<float>(advance) * scale;
        }

        float x = (static_cast<float>(target->w) - width) * 0.5f;
        for(const char character: text)
        {
            int glyphWidth = 0, glyphHeight = 0, offsetX = 0, offsetY = 0;
            unsigned char *coverage = stbtt_GetCodepointBitmap(
                &font, 0.0f, scale, character, &glyphWidth, &glyphHeight, &offsetX, &offsetY);
            if(coverage != nullptr)
            {
                std::vector<SDL_Color> glyph(static_cast<std::size_t>(glyphWidth * glyphHeight),
                                             color);
                for(std::size_t i = 0; i < glyph.size(); ++i)
                {
                    glyph[i].a = coverage[i];
                }
                if(SDL_Surface *image = SDL_CreateSurfaceFrom(
                       glyphWidth, glyphHeight, SDL_PIXELFORMAT_RGBA32, glyph.data(),
                       glyphWidth * 4))
                {
                    const SDL_Rect area {static_cast<int>(std::lround(x)) + offsetX,
                                         static_cast<int>(std::lround(baseline)) + offsetY,
                                         glyphWidth, glyphHeight};
                    SDL_BlitSurface(image, nullptr, target, &area);
                    SDL_DestroySurface(image);
                }
                stbtt_FreeBitmap(coverage, nullptr);
            }
            int advance = 0;
            stbtt_GetCodepointHMetrics(&font, character, &advance, nullptr);
            x += static_cast<float>(advance) * scale;
        }
    }
} // namespace

StartupSplash::StartupSplash()
{
    // Respect a headless run: no splash, and the variable stays as the caller set it.
    const char *headless = std::getenv(kHiddenWindows);
    if(headless != nullptr && *headless != '\0' && std::string_view(headless) != "0")
    {
        return;
    }
    // Freya initializes SDL again and owns SDL_Quit.
    if(!SDL_InitSubSystem(SDL_INIT_VIDEO))
    {
        return;
    }

    float scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    if(scale <= 0.0f)
    {
        scale = 1.0f;
    }
    mWindow = SDL_CreateWindow("Frigga", static_cast<int>(kWidth * scale),
                               static_cast<int>(kHeight * scale),
                               SDL_WINDOW_BORDERLESS | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if(mWindow == nullptr)
    {
        return;
    }
    paint();
    SetHiddenWindows(true);
    mHiding = true;
}

StartupSplash::~StartupSplash()
{
    EndHiddenWindows();
    close();
}

void StartupSplash::paint()
{
    SDL_Surface *surface = SDL_GetWindowSurface(mWindow);
    if(surface == nullptr)
    {
        return;
    }
    const float unit = static_cast<float>(surface->w) / kWidth;
    const auto  px   = [unit](float value) { return static_cast<int>(std::lround(value * unit)); };

    // Carbon Gray 100 background with the Frigga purple, as on the project splash.
    SDL_FillSurfaceRect(surface, nullptr, SDL_MapSurfaceRGB(surface, 22, 22, 22));
    DrawImage(surface, "Resources/Branding/Frigga.png",
              SDL_Rect {(surface->w - px(112.0f)) / 2, px(48.0f), px(112.0f), px(112.0f)});
    DrawCenteredText(surface, "Resources/Fonts/IBMPlexSans-SemiBold.ttf", "Frigga", 40.0f * unit,
                     210.0f * unit, SDL_Color {244, 244, 244, 255});
    DrawCenteredText(surface, "Resources/Fonts/IBMPlexSans-Regular.ttf", "Starting...",
                     16.0f * unit, 268.0f * unit, SDL_Color {168, 168, 168, 255});
    const SDL_Rect bar {0, surface->h - px(4.0f), surface->w, px(4.0f)};
    SDL_FillSurfaceRect(surface, &bar, SDL_MapSurfaceRGB(surface, 138, 63, 252));

    SDL_UpdateWindowSurface(mWindow);
    SDL_PumpEvents();
}

void StartupSplash::EndHiddenWindows()
{
    if(mHiding)
    {
        SetHiddenWindows(false);
    }
}

void StartupSplash::Reveal(fra::Window &window)
{
    if(mRevealed)
    {
        return;
    }
    mRevealed = true;
    if(mHiding)
    {
        auto *main = static_cast<SDL_Window *>(window.NativeWindow());
        SDL_ShowWindow(main);
        SDL_RaiseWindow(main);
    }
    close();
}

void StartupSplash::close()
{
    if(mWindow != nullptr)
    {
        SDL_DestroyWindow(mWindow);
        mWindow = nullptr;
    }
}
