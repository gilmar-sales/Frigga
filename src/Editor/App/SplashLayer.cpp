#include "SplashLayer.hpp"
#include "Editor/Theme/Carbon.hpp"

#include "Editor/Theme/UiScale.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include <Freya/Vendor/stb_image.h>

#include <algorithm>
#include <cstring>

namespace
{
    /// A stage blocks the UI thread, so its label must be on screen before it runs. The first
    /// frames also cover the window resize into the splash.
    constexpr int kFramesPerStage = 3;

    ImTextureData *LoadLogo(const char *path)
    {
        int width       = 0;
        int height      = 0;
        stbi_uc *pixels = stbi_load(path, &width, &height, nullptr, 4);
        if(pixels == nullptr)
        {
            return nullptr;
        }

        ImTextureData *texture = IM_NEW(ImTextureData)();
        texture->Create(ImTextureFormat_RGBA32, width, height);
        std::memcpy(texture->GetPixels(), pixels, static_cast<size_t>(texture->GetSizeInBytes()));
        stbi_image_free(pixels);
        texture->UseColors = true;
        ImGui::RegisterUserTexture(texture);
        return texture;
    }

    /// Isometric block: top, left and right faces around the top-center point.
    void DrawBlock(ImDrawList *draw, ImVec2 top, float half, float height, float shade)
    {
        const auto color = [shade](float level) {
            const float value = level * shade;
            return ImGui::ColorConvertFloat4ToU32(
                ImVec4(value, value, value, 1.0f));
        };
        const ImVec2 left {top.x - half, top.y + half * 0.5f};
        const ImVec2 right {top.x + half, top.y + half * 0.5f};
        const ImVec2 middle {top.x, top.y + half};

        draw->AddQuadFilled(top, right, middle, left, color(0.27f));
        draw->AddQuadFilled(left, middle, ImVec2(middle.x, middle.y + height),
                            ImVec2(left.x, left.y + height), color(0.17f));
        draw->AddQuadFilled(middle, right, ImVec2(right.x, right.y + height),
                            ImVec2(middle.x, middle.y + height), color(0.11f));
    }

    /// Blocks framing the logo, in fractions of the artwork area.
    void DrawArtwork(ImDrawList *draw, ImVec2 min, ImVec2 size, float unit)
    {
        const ImVec2 max {min.x + size.x, min.y + size.y};
        draw->AddRectFilled(min, max, IM_COL32(22, 22, 22, 255));
        draw->PushClipRect(min, max, true);

        // Floor grid along the two isometric axes.
        const float step = 36.0f * unit;
        for(float x = -size.y * 2.0f; x < size.x + size.y * 2.0f; x += step)
        {
            const ImU32 line = IM_COL32(255, 255, 255, 14);
            draw->AddLine(ImVec2(min.x + x, min.y), ImVec2(min.x + x + size.y * 2.0f, max.y), line);
            draw->AddLine(ImVec2(min.x + x, min.y), ImVec2(min.x + x - size.y * 2.0f, max.y), line);
        }

        struct Block
        {
            float x, y, half, height, shade;
        };
        // Sorted back to front.
        constexpr Block blocks[] = {
            {0.05f, -0.05f, 58, 50, 0.9f}, {0.24f, -0.10f, 44, 34, 0.7f},
            {0.80f, -0.08f, 46, 40, 0.7f}, {0.96f, 0.00f, 56, 66, 0.9f},
            {0.02f, 0.40f, 50, 30, 0.8f},  {0.98f, 0.46f, 48, 44, 0.8f},
            {0.13f, 0.55f, 62, 36, 1.0f},  {0.87f, 0.60f, 60, 52, 1.0f},
            {0.29f, 0.74f, 50, 40, 0.85f}, {0.72f, 0.77f, 52, 34, 0.9f},
            {0.04f, 0.78f, 56, 60, 1.15f}, {0.96f, 0.80f, 54, 60, 1.15f},
            {0.45f, 0.90f, 40, 30, 0.75f},
        };
        for(const Block &block : blocks)
        {
            DrawBlock(draw, ImVec2(min.x + size.x * block.x, min.y + size.y * block.y),
                      block.half * unit, block.height * unit, block.shade);
        }
        draw->PopClipRect();
    }

    void DrawText(ImDrawList *draw, ImVec2 anchor, float alignX, float size, ImU32 color,
                  const char *text)
    {
        ImFont *font        = ImGui::GetFont();
        const ImVec2 extent = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
        draw->AddText(font, size, ImVec2(anchor.x - extent.x * alignX, anchor.y), color, text);
    }
} // namespace

SplashLayer::SplashLayer(skr::Arc<ProjectSession> session)
    : fg::Layer("Splash Layer"), mSession(std::move(session))
{
}

void SplashLayer::onUpdate()
{
    if(!mSession->IsLoadingProject())
    {
        mFramesDrawn = 0;
        return;
    }
    if(mFramesDrawn >= kFramesPerStage)
    {
        mFramesDrawn = 0;
        mSession->AdvanceProjectLoad();
    }
}

void SplashLayer::onGui()
{
    if(!mSession->IsLoadingProject())
    {
        return;
    }
    if(mLogo == nullptr)
    {
        mLogo = LoadLogo("Resources/Branding/Frigga.png");
    }
    ++mFramesDrawn;

    const ImGuiViewport *viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::SetNextWindowFocus();

    constexpr ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, Carbon::Color().background);
    const bool open = ImGui::Begin("##FriggaSplash", nullptr, flags);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    if(!open)
    {
        ImGui::End();
        return;
    }

    const ProjectLoadStatus status = mSession->GetProjectLoadStatus();
    ImDrawList *draw               = ImGui::GetWindowDrawList();

    // A 720x500 card, centered when the window could not take the splash size.
    const float unit = std::min(EditorUiScale::DisplayScale() / EditorUiScale::gUserScale,
                                std::min(viewport->WorkSize.x / 720.0f,
                                         viewport->WorkSize.y / 500.0f));
    const ImVec2 card {720.0f * unit, 500.0f * unit};
    const ImVec2 min {viewport->WorkPos.x + (viewport->WorkSize.x - card.x) * 0.5f,
                      viewport->WorkPos.y + (viewport->WorkSize.y - card.y) * 0.5f};
    const float artHeight = 340.0f * unit;
    const float centerX   = min.x + card.x * 0.5f;

    DrawArtwork(draw, min, ImVec2(card.x, artHeight), unit);
    if(mLogo != nullptr)
    {
        const float logo = 150.0f * unit;
        draw->AddImage(mLogo->GetTexRef(), ImVec2(centerX - logo * 0.5f, min.y + 54.0f * unit),
                       ImVec2(centerX + logo * 0.5f, min.y + 54.0f * unit + logo));
    }
    ImGui::PushFont(Carbon::HeadingFont(), 0.0f);
    DrawText(draw, ImVec2(centerX, min.y + 218.0f * unit), 0.5f, 56.0f * unit, IM_COL32_WHITE,
             "Frigga");
    ImGui::PopFont();

    const float barY     = min.y + artHeight;
    const float progress = std::clamp(status.progress, 0.0f, 1.0f);
    draw->AddRectFilled(ImVec2(min.x, barY), ImVec2(min.x + card.x, barY + 4.0f * unit),
                        Carbon::U32(Carbon::Color().layer02));
    draw->AddRectFilled(ImVec2(min.x, barY),
                        ImVec2(min.x + card.x * progress, barY + 4.0f * unit),
                        Carbon::U32(Carbon::Color().interactive));

    const float left  = min.x + 24.0f * unit;
    const float right = min.x + card.x - 24.0f * unit;
    const ImU32 muted = Carbon::U32(Carbon::Color().textHelper);
    DrawText(draw, ImVec2(right, barY + 36.0f * unit), 1.0f, 15.0f * unit, muted,
             status.detail.c_str());
    DrawText(draw, ImVec2(right, barY + 60.0f * unit), 1.0f, 17.0f * unit, Carbon::U32(Carbon::Color().textPrimary),
             status.projectName.c_str());
    DrawText(draw, ImVec2(left, min.y + card.y - 34.0f * unit), 0.0f, 14.0f * unit, muted,
             "Frigga Engine");
#ifdef FRIGGA_VERSION_STRING
    DrawText(draw, ImVec2(right, min.y + card.y - 36.0f * unit), 1.0f, 18.0f * unit,
             Carbon::U32(Carbon::Color().textPrimary), FRIGGA_VERSION_STRING);
#endif

    if(status.building)
    {
        ImGui::SetCursorScreenPos(ImVec2(left, barY + 46.0f * unit));
        if(Carbon::Button("Open editor now", Carbon::ButtonKind::Ghost))
        {
            mSession->SkipProjectBuildWait();
        }
    }
    else
    {
        // Close button: cancels the load.
        const float size = 30.0f * unit;
        const ImVec2 pos {min.x + card.x - size - 10.0f * unit, min.y + 10.0f * unit};
        ImGui::SetCursorScreenPos(pos);
        if(ImGui::InvisibleButton("##CancelLoad", ImVec2(size, size)))
        {
            mSession->CancelProjectLoad();
        }
        const ImU32 color = ImGui::IsItemHovered() ? IM_COL32_WHITE : muted;
        const float pad   = size * 0.3f;
        draw->AddLine(ImVec2(pos.x + pad, pos.y + pad), ImVec2(pos.x + size - pad, pos.y + size - pad),
                      color, 2.0f * unit);
        draw->AddLine(ImVec2(pos.x + size - pad, pos.y + pad), ImVec2(pos.x + pad, pos.y + size - pad),
                      color, 2.0f * unit);
    }

    ImGui::End();
}
