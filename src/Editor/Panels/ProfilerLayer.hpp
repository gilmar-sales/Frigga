#pragma once

#include "Editor/App/EditorFileDialog.hpp"
#include "Editor/Diagnostics/TraceSlot.hpp"

#include <Freya/Core/Window.hpp>
#include <Frigga/Core/Layer.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

#include <imgui.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

/// Records Freyr Perfetto traces and views them.
class ProfilerLayer: public fg::Layer
{
  public:
    ProfilerLayer(skr::Arc<fg::SceneSimulationState> simulation, skr::Arc<fra::Window> window,
                  skr::Arc<diagnostics::TraceSlot> slot);
    ~ProfilerLayer() override = default;

    void onUpdate() override;
    void onGui() override;

  private:
    /// Colored scope names; the others are drawn in a neutral color.
    static constexpr std::size_t kColorSlots = 8;

    struct NameStyle
    {
        std::string label; ///< Name without parameter lists.
        int color    = -1;
        bool matches = true; ///< Accepted by the filter.
    };

    void onTraceChanged();
    void drawToolbar();
    void drawCaptureControls();
    void drawEmptyState();
    void drawFrameStrip();
    void drawRuler(float gutter, float width);
    void drawTimeline(float gutter, float width);
    void drawTracks(ImDrawList &draw, float left, float width, float labelLeft);
    void drawTrackRow(ImDrawList &draw, std::size_t track, std::size_t row, float left, float width,
                      float y);
    void drawSidebar();
    void drawSelection();
    void drawStatsTable();
    void handleNavigation(float left, float width);

    void setView(double startNs, double endNs);
    void zoom(double factor, double anchorNs);
    void setRange(std::optional<std::pair<std::int64_t, std::int64_t>> range);
    void focusSlice(const diagnostics::TraceSliceRef &slice);
    void applyFilter();
    void sortStats(const ImGuiTableSortSpecs *specs);

    [[nodiscard]] float toX(double timeNs, float left, float width) const;
    [[nodiscard]] double toTime(float x, float left, float width) const;
    [[nodiscard]] ImU32 sliceColor(std::uint32_t name) const;

    static void onOpenDialog(void *self, const std::filesystem::path &path);

    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<fra::Window> mWindow;
    skr::Arc<diagnostics::TraceSlot> mSlot;
    EditorFileDialog mFileDialog;

    std::shared_ptr<const diagnostics::PerfettoTrace> mTrace;
    std::vector<NameStyle> mStyles;
    std::vector<std::filesystem::path> mRecorded;
    std::vector<diagnostics::TraceSliceStats> mStats;
    std::vector<bool> mCollapsed;
    std::optional<diagnostics::TraceSliceRef> mSelected;
    std::optional<diagnostics::TraceSliceRef> mHovered;
    /// Range the scope table covers; the whole trace when empty.
    std::optional<std::pair<std::int64_t, std::int64_t>> mRange;
    std::optional<double> mRangeAnchor;
    std::array<char, 128> mFilter{};

    std::uint64_t mGeneration = 0;

    /// How the Record button ends a capture.
    enum class CaptureMode : int
    {
        Manual,
        Seconds,
        Frames,
    };
    CaptureMode mCaptureMode      = CaptureMode::Manual;
    float mCaptureSeconds         = 5.0f;
    int mCaptureFrames            = 120;
    std::uint64_t mRecordedTraces = 0;

    double mViewStart   = 0.0;
    double mViewEnd     = 1.0;
    bool mFocusWindow   = false;
    bool mStatsUnsorted = true;
    bool mRevealSlice   = false;
};
