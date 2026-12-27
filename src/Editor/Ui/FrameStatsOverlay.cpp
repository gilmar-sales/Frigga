#include "FrameStatsOverlay.hpp"

#include "Editor/Theme/Carbon.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/Theme/UiScale.hpp"

#include <Freyr/Containers/Archetype.hpp>

#include <algorithm>
#include <format>
#include <string>

namespace
{
    /// Seconds between refreshes: per-frame digits cannot be read.
    constexpr float kRefreshInterval = 0.25f;
    /// Passes below this are switched off or trivial.
    constexpr float kMinPassMs = 0.005f;

    void Row(const char *label, const std::string &value, const char *tooltip = nullptr)
    {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(label);
        if(tooltip != nullptr && ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("%s", tooltip);
        }
        ImGui::TableNextColumn();
        const float slack =
            ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(value.c_str()).x;
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(slack, 0.0f));
        ImGui::TextUnformatted(value.c_str());
    }

    bool BeginRows(const char *id)
    {
        if(!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp))
        {
            return false;
        }
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 0.55f);
        ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.45f);
        return true;
    }

    std::string Ms(float value)
    {
        return std::format("{:.2f} ms", value);
    }
} // namespace

FrameStatsOverlay::FrameStatsOverlay(skr::Arc<diagnostics::FrameStatsHistory> history,
                                     skr::Arc<fra::Renderer> renderer,
                                     skr::Arc<fr::Registry> registry,
                                     skr::Arc<fra::TexturePool> textures,
                                     skr::Arc<fra::LightService> lights)
    : mHistory(std::move(history)), mRenderer(std::move(renderer)),
      mRegistry(std::move(registry)), mTextures(std::move(textures)), mLights(std::move(lights))
{
}

void FrameStatsOverlay::Reset()
{
    mRefreshTimer = 0.0f;
    mRectMin      = {};
    mRectMax      = {};
}

bool FrameStatsOverlay::Contains(const ImVec2 &screen) const
{
    return screen.x >= mRectMin.x && screen.x < mRectMax.x && screen.y >= mRectMin.y &&
           screen.y < mRectMax.y;
}

void FrameStatsOverlay::refresh()
{
    mRefreshTimer -= ImGui::GetIO().DeltaTime;
    if(mRefreshTimer > 0.0f)
    {
        return;
    }
    mRefreshTimer = kRefreshInterval;

    mSummary    = mHistory->Summarize();
    mFrameTimes = mHistory->FrameTimes();
    if(!mRenderer->PollFrameGpuTiming(mGpu))
    {
        mGpu = {};
    }
    mMemory   = mTextures->GetGpuMemoryBudget();
    mEntities = 0;
    mRegistry->ForEachArchetype([this](fr::Archetype *archetype) {
        if(archetype != nullptr)
        {
            mEntities += archetype->Count();
        }
    });
}

void FrameStatsOverlay::DrawToolbarButton()
{
    refresh();

    const auto &average = mSummary.average;
    const auto gpu      = average.gpuMs ? std::format("{:.1f}", *average.gpuMs) : "--";
    const char *chevron = mExpanded ? ICON_FG_CHEVRON_DOWN : ICON_FG_CHEVRON_RIGHT;
    auto label  = std::format("{}  " ICON_FG_METER " {:.1f} ms  CPU {:.1f}  GPU {}", chevron,
                              average.frameMs, average.CpuMs(), gpu);
    // Sized for three digits, so the button does not move as the numbers change.
    auto sample = std::format("{}  " ICON_FG_METER " 000.0 ms  CPU 000.0  GPU 000.0", chevron);

    const float padding = ImGui::GetStyle().FramePadding.x * 2.0f;
    const float right   = ImGui::GetWindowContentRegionMax().x - EditorUiScale::S(8.0f);
    ImGui::SameLine();
    const float left = ImGui::GetCursorPosX();
    if(ImGui::CalcTextSize(sample.c_str()).x + padding > right - left)
    {
        // Narrow panel: the frame time alone.
        label  = std::format("{}  " ICON_FG_METER " {:.1f} ms", chevron, average.frameMs);
        sample = std::format("{}  " ICON_FG_METER " 000.0 ms", chevron);
    }
    const float width = std::max(ImGui::CalcTextSize(sample.c_str()).x,
                                 ImGui::CalcTextSize(label.c_str()).x) +
                        padding;
    ImGui::SetCursorPosX(std::max(left, right - width));
    label += "###FrameStatsToggle";
    ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0f, 0.5f));
    if(ImGui::Button(label.c_str(), ImVec2(width, 0.0f)))
    {
        mExpanded = !mExpanded;
    }
    ImGui::PopStyleVar();
    if(ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(mExpanded ? "Hide performance details" : "Show performance details");
    }
}

void FrameStatsOverlay::Draw(const ImVec2 &imageMin, const ImVec2 &imageSize,
                             std::uint32_t renderWidth, std::uint32_t renderHeight)
{
    if(!mExpanded)
    {
        mRectMin = mRectMax = {};
        return;
    }

    const float margin = EditorUiScale::S(8.0f);
    const float width  = std::min(ImGui::GetFontSize() * 19.0f, imageSize.x - margin * 2.0f);
    const float height = imageSize.y - margin * 2.0f;
    if(width < ImGui::GetFontSize() * 8.0f || height < ImGui::GetFrameHeight() * 2.0f)
    {
        mRectMin = mRectMax = {};
        return;
    }

    ImGui::SetCursorScreenPos({imageMin.x + imageSize.x - margin - width, imageMin.y + margin});
    ImGui::SetNextWindowSizeConstraints({width, 0.0f}, {width, height});
    ImGui::SetNextWindowBgAlpha(0.85f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, EditorUiScale::V(8.0f, 6.0f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_PopupBg));
    // The auto-sized child can reserve a scrollbar it does not need: allow one only once the
    // content has filled the available height.
    const bool fits = mRectMax.y - mRectMin.y < height - 1.0f;
    if(ImGui::BeginChild("##FrameStats", {width, 0.0f},
                         ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
                         fits ? ImGuiWindowFlags_NoScrollbar : ImGuiWindowFlags_None))
    {
        drawTimings();
        drawGpuPasses();
        drawScene(renderWidth, renderHeight);
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    mRectMin = ImGui::GetItemRectMin();
    mRectMax = ImGui::GetItemRectMax();
}

void FrameStatsOverlay::drawTimings()
{
    const auto &average = mSummary.average;
    if(BeginRows("##Timings"))
    {
        Row("Frame", std::format("{} ({:.0f} FPS)", Ms(average.frameMs), mSummary.fps),
            "Average over the last half second, Editor included");
        Row("CPU", Ms(average.CpuMs()),
            "Main-thread time, without waiting for the GPU or the display");
        Row("   Systems", Ms(average.systemsMs),
            "ECS pipelines: gameplay, physics, animation");
        Row("   Editor + draw setup", Ms(std::max(average.CpuMs() - average.systemsMs, 0.0f)),
            "Editor UI, scene submission and command recording");
        Row("CPU wait", Ms(average.waitMs),
            "Main thread blocked on the GPU, VSync or the compositor");
        Row("GPU", average.gpuMs ? Ms(*average.gpuMs) : "n/a",
            "Scene render passes, without the Editor UI. The GPU runs in parallel with the CPU, "
            "so the two do not add up to the frame time");
        Row("Limited by", std::string(diagnostics::FrameLimiterName(mSummary.limiter)));
        Row("1% low", std::format("{:.0f} FPS", mSummary.onePctLow),
            "Average of the slowest 1% of the recorded frames");
        Row("Worst frame", Ms(mSummary.maxMs));
        ImGui::EndTable();
    }

    if(!mFrameTimes.empty())
    {
        ImGui::PlotLines("##FrameTimes", mFrameTimes.data(), static_cast<int>(mFrameTimes.size()),
                         0, nullptr, 0.0f, std::max(mSummary.maxMs, 1.0f),
                         {-1.0f, ImGui::GetFontSize() * 2.5f});
        if(ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Frame time of the last %zu frames (ms)", mFrameTimes.size());
        }
    }
}

void FrameStatsOverlay::drawGpuPasses()
{
    if(!mGpu.enabled || !ImGui::TreeNodeEx("GPU passes", ImGuiTreeNodeFlags_SpanAvailWidth))
    {
        return;
    }
    const auto count = std::min<std::size_t>(mGpu.stageCount, mGpu.stages.size());
    if(BeginRows("##GpuPasses"))
    {
        for(std::size_t i = 0; i < count; ++i)
        {
            if(mGpu.stages[i].gpuMs >= kMinPassMs)
            {
                Row(mGpu.stages[i].name, Ms(mGpu.stages[i].gpuMs));
            }
        }
        ImGui::EndTable();
    }
    ImGui::TreePop();
}

void FrameStatsOverlay::drawScene(std::uint32_t renderWidth, std::uint32_t renderHeight)
{
    if(!ImGui::TreeNodeEx("Scene", ImGuiTreeNodeFlags_SpanAvailWidth |
                                       ImGuiTreeNodeFlags_DefaultOpen))
    {
        return;
    }
    if(BeginRows("##Scene"))
    {
        constexpr double kMiB = 1024.0 * 1024.0;
        Row("Resolution", std::format("{} x {}", renderWidth, renderHeight));
        Row("VSync", mRenderer->GetVSync() ? "On" : "Off");
        Row("Entities", std::format("{}", mEntities));
        Row("Lights", std::format("{}", mLights->GetLightCount()));
        Row("GPU memory",
            std::format("{:.0f} / {:.0f} MiB", static_cast<double>(mMemory.usedBytes) / kMiB,
                        static_cast<double>(mMemory.budgetBytes) / kMiB),
            mMemory.estimated ? "Estimated: the driver does not report a memory budget"
                              : "Device-local memory used by this process / budget");
        ImGui::EndTable();
    }
    drawCpuCulling();
    ImGui::TreePop();
}

void FrameStatsOverlay::drawCpuCulling()
{
    bool enabled = mRenderer->IsCpuCullingEnabled();
    if(Carbon::Checkbox("CPU culling", &enabled))
    {
        mRenderer->SetCpuCulling(enabled);
    }
    if(ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Drops out-of-view blocks of static instances (terrain) before the GPU "
                          "cull. Not saved: off when the Editor starts");
    }
    if(!enabled || !BeginRows("##CpuCulling"))
    {
        return;
    }
    // Zero until the first frame that culls, and in scenes without static instances.
    const auto stats = mRenderer->GetCpuCullStats();
    Row("Static instances",
        std::format("{} / {}", stats.visibleInstances, stats.staticInstances),
        "Sent to the GPU cull / not hidden, for the last camera view");
    Row("Blocks", std::format("{} / {}", stats.visibleBlocks, stats.blocks));
    Row("Cull", Ms(stats.cullMs), "Block test and ID upload, on the main thread");
    Row("Last rebuild", Ms(stats.buildMs), "Paid again whenever a static batch changes");
    ImGui::EndTable();
}
