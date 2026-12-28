#include "ProfilerLayer.hpp"
#include "Editor/Theme/Carbon.hpp"

#include "Editor/App/DockLayout.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/Theme/UiScale.hpp"


#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <format>
#include <iterator>

namespace
{
    using diagnostics::TraceSlice;
    using diagnostics::TraceSliceRef;
    using diagnostics::TraceSliceStats;

    constexpr double kMinViewNs = 200.0;

    const fra::FileDialogFilter kTraceFilters[] = {
        {"Perfetto trace", "pftrace;perfetto-trace"},
        {"All files",      "*"                     },
    };

    // Categorical palette in a fixed, colorblind-safe order (dark and light surfaces).
    constexpr ImU32 kDarkPalette[] = {
        IM_COL32(0x33, 0x8c, 0xed, 255), IM_COL32(0xe7, 0x66, 0x24, 255),
        IM_COL32(0x00, 0xa8, 0x88, 255), IM_COL32(0xd2, 0x8e, 0x05, 255),
        IM_COL32(0xe2, 0x4d, 0x8b, 255), IM_COL32(0x0a, 0xac, 0x23, 255),
        IM_COL32(0x98, 0x87, 0xef, 255), IM_COL32(0xeb, 0x62, 0x63, 255),
    };
    constexpr ImU32 kLightPalette[] = {
        IM_COL32(0x25, 0x7d, 0xe0, 255), IM_COL32(0xf4, 0x72, 0x30, 255),
        IM_COL32(0x00, 0xb8, 0x94, 255), IM_COL32(0xf2, 0xa6, 0x00, 255),
        IM_COL32(0xee, 0x7f, 0xac, 255), IM_COL32(0x00, 0x8a, 0x17, 255),
        IM_COL32(0x6a, 0x4c, 0xe2, 255), IM_COL32(0xec, 0x46, 0x47, 255),
    };

    float Luminance(const ImVec4 &color)
    {
        return 0.2126f * color.x + 0.7152f * color.y + 0.0722f * color.z;
    }

    bool DarkTheme()
    {
        return Luminance(ImGui::GetStyleColorVec4(ImGuiCol_WindowBg)) < 0.5f;
    }

    ImU32 InkOn(ImU32 fill)
    {
        return Luminance(ImGui::ColorConvertU32ToFloat4(fill)) > 0.42f
                   ? IM_COL32(0x12, 0x12, 0x12, 255)
                   : IM_COL32(255, 255, 255, 255);
    }

    ImU32 WithAlpha(ImU32 color, float alpha)
    {
        auto value = ImGui::ColorConvertU32ToFloat4(color);
        value.w *= alpha;
        return ImGui::ColorConvertFloat4ToU32(value);
    }

    std::string Duration(double ns)
    {
        const double size = std::abs(ns);
        if(size < 1e3)
        {
            return std::format("{:.0f} ns", ns);
        }
        if(size < 1e6)
        {
            return std::format("{:.2f} us", ns / 1e3);
        }
        return size < 1e9 ? std::format("{:.2f} ms", ns / 1e6) : std::format("{:.3f} s", ns / 1e9);
    }

    /// Freyr labels queries with their full signature. Drops the parameter lists so the part that
    /// identifies the scope fits: "PhysicsSystem::Update::<lambda>".
    std::string ShortName(std::string_view name)
    {
        if(name.empty())
        {
            return "(unnamed)";
        }
        std::string label;
        int depth = 0;
        for(std::size_t i = 0; i < name.size(); ++i)
        {
            // Names such as "Load (async)" keep their parentheses.
            if(name[i] == '(' && (depth > 0 || (i > 0 && name[i - 1] != ' ')))
            {
                ++depth;
            }
            else if(name[i] == ')' && depth > 0)
            {
                --depth;
            }
            else if(depth == 0)
            {
                label += name[i];
            }
        }
        return label.empty() ? std::string(name) : label;
    }

    std::string Lower(std::string_view text)
    {
        std::string result(text);
        std::ranges::transform(result, result.begin(), [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
        return result;
    }

    float RowHeight()
    {
        return ImGui::GetTextLineHeight() + EditorUiScale::S(4.0f);
    }

    /// 1, 2 or 5 times a power of ten, at least `minimum`.
    double NiceStep(double minimum)
    {
        const double base = std::pow(10.0, std::floor(std::log10(std::max(minimum, 1.0))));
        for(const double factor: {1.0, 2.0, 5.0})
        {
            if(base * factor >= minimum)
            {
                return base * factor;
            }
        }
        return base * 10.0;
    }
} // namespace

ProfilerLayer::ProfilerLayer(skr::Arc<fg::SceneSimulationState> simulation,
                             skr::Arc<fra::Window> window, skr::Arc<diagnostics::TraceSlot> slot)
    : fg::Layer("Profiler"), mSimulation(std::move(simulation)), mWindow(std::move(window)),
      mSlot(std::move(slot))
{
    mRecorded       = diagnostics::FindRecordedTraces(std::filesystem::current_path());
    mRecordedTraces = mSimulation->RecordedTraceCount();
}

void ProfilerLayer::onUpdate()
{
    mFileDialog.Poll(0);

    // Freyr writes the trace into the working directory when a capture ends.
    if(std::exchange(mRecordedTraces, mSimulation->RecordedTraceCount()) != mRecordedTraces)
    {
        mRecorded = diagnostics::FindRecordedTraces(std::filesystem::current_path());
        if(!mRecorded.empty())
        {
            mSlot->Load(mRecorded.front());
            mFocusWindow = true;
        }
    }

    mSlot->Poll();
    if(std::exchange(mGeneration, mSlot->Generation()) != mSlot->Generation())
    {
        onTraceChanged();
    }
}

void ProfilerLayer::onTraceChanged()
{
    mTrace = mSlot->Trace();
    mSelected.reset();
    mHovered.reset();
    mRangeAnchor.reset();
    mStyles.clear();
    mStats.clear();
    mCollapsed.clear();
    mRange.reset();
    if(!mTrace)
    {
        return;
    }

    mCollapsed.resize(mTrace->Tracks().size());
    for(const auto &name: mTrace->Names())
    {
        mStyles.push_back({.label = ShortName(name)});
    }
    // The scopes with the most self time get the colors, and keep them for the whole trace.
    setRange(std::nullopt);
    for(std::size_t i = 0; i < std::min(kColorSlots, mStats.size()); ++i)
    {
        mStyles[mStats[i].name].color = static_cast<int>(i);
    }
    applyFilter();
    setView(0.0, static_cast<double>(mTrace->DurationNs()));
}

void ProfilerLayer::onOpenDialog(void *self, const std::filesystem::path &path)
{
    if(!path.empty())
    {
        static_cast<ProfilerLayer *>(self)->mSlot->Load(path);
    }
}

// --- View state ------------------------------------------------------------------------------

float ProfilerLayer::toX(double timeNs, float left, float width) const
{
    return left + static_cast<float>((timeNs - mViewStart) / (mViewEnd - mViewStart) *
                                     static_cast<double>(width));
}

double ProfilerLayer::toTime(float x, float left, float width) const
{
    return mViewStart +
           static_cast<double>(x - left) / static_cast<double>(width) * (mViewEnd - mViewStart);
}

void ProfilerLayer::setView(double startNs, double endNs)
{
    const double duration = std::max(static_cast<double>(mTrace->DurationNs()), kMinViewNs);
    const double length   = std::clamp(endNs - startNs, kMinViewNs, duration);
    mViewStart            = std::clamp(startNs, 0.0, duration - length);
    mViewEnd              = mViewStart + length;
}

void ProfilerLayer::zoom(double factor, double anchorNs)
{
    const double duration = std::max(static_cast<double>(mTrace->DurationNs()), kMinViewNs);
    const double length   = mViewEnd - mViewStart;
    const double resized  = std::clamp(length * factor, kMinViewNs, duration);
    const double start    = anchorNs - (anchorNs - mViewStart) * resized / length;
    setView(start, start + resized);
}

void ProfilerLayer::setRange(std::optional<std::pair<std::int64_t, std::int64_t>> range)
{
    mRange = range;
    mStats =
        range ? mTrace->Stats(range->first, range->second) : mTrace->Stats(0, mTrace->DurationNs());
    mStatsUnsorted = true;
}

void ProfilerLayer::focusSlice(const TraceSliceRef &ref)
{
    const auto &slice     = mTrace->Slice(ref);
    const double start    = static_cast<double>(slice.startNs);
    const double length   = std::max(static_cast<double>(slice.durationNs), kMinViewNs);
    mSelected             = ref;
    mCollapsed[ref.track] = false;
    mRevealSlice          = true;
    setView(start - length * 0.5, start + length * 1.5);
}

void ProfilerLayer::applyFilter()
{
    const auto needle = Lower(mFilter.data());
    for(std::size_t i = 0; i < mStyles.size(); ++i)
    {
        mStyles[i].matches = needle.empty() || Lower(mTrace->Names()[i]).contains(needle) ||
                             Lower(mStyles[i].label).contains(needle);
    }
}

ImU32 ProfilerLayer::sliceColor(std::uint32_t name) const
{
    const auto &style = mStyles[name];
    const bool dark   = DarkTheme();
    ImU32 color       = dark ? IM_COL32(0x5c, 0x63, 0x6b, 255) : IM_COL32(0xb4, 0xb9, 0xbf, 255);
    if(style.color >= 0)
    {
        color = dark ? kDarkPalette[style.color] : kLightPalette[style.color];
    }
    return style.matches ? color : WithAlpha(color, 0.18f);
}

// --- Window ----------------------------------------------------------------------------------

void ProfilerLayer::onGui()
{
    // Layouts saved before this panel existed have no place for it: join the Logs tabs.
    if(const auto *logs = ImGui::FindWindowByName(EditorDock::WindowId("Logs").c_str());
       logs != nullptr && logs->DockId != 0)
    {
        ImGui::SetNextWindowDockID(logs->DockId, ImGuiCond_FirstUseEver);
    }
    ImGui::SetNextWindowSize(EditorUiScale::V(1100.0f, 480.0f), ImGuiCond_FirstUseEver);
    if(std::exchange(mFocusWindow, false))
    {
        ImGui::SetNextWindowFocus();
    }
    const auto windowId = EditorDock::WindowId("Profiler");
    if(!ImGui::Begin(windowId.c_str(), nullptr,
                     ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
    {
        ImGui::End();
        return;
    }

    drawCaptureControls();
    drawToolbar();
    if(!mTrace)
    {
        drawEmptyState();
        ImGui::End();
        return;
    }

    const float available = ImGui::GetContentRegionAvail().x;
    const float sidebar =
        std::clamp(available * 0.34f, ImGui::GetFontSize() * 16.0f, ImGui::GetFontSize() * 40.0f);
    if(ImGui::BeginChild("##ProfilerMain",
                         {std::max(available - sidebar, ImGui::GetFontSize() * 14.0f), 0.0f},
                         ImGuiChildFlags_ResizeX,
                         ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
    {
        const float gutter = ImGui::GetFontSize() * 6.5f;
        const float width =
            ImGui::GetContentRegionAvail().x - gutter - ImGui::GetStyle().ScrollbarSize;
        if(width > 1.0f)
        {
            drawFrameStrip();
            drawRuler(gutter, width);
            drawTimeline(gutter, width);
        }
    }
    ImGui::EndChild();
    ImGui::SameLine();
    if(ImGui::BeginChild("##ProfilerSidebar", {0.0f, 0.0f}, ImGuiChildFlags_None,
                         ImGuiWindowFlags_NoScrollbar))
    {
        drawSidebar();
    }
    ImGui::EndChild();
    ImGui::End();
}

void ProfilerLayer::drawCaptureControls()
{
    const bool profiling = mSimulation->IsProfiling();

    // The keyboard is off during Play, so the values are also changed by dragging.
    ImGui::BeginDisabled(profiling);
    constexpr const char *kModes[] = {"Until stopped", "For seconds", "For frames"};
    int mode = static_cast<int>(mCaptureMode);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.0f);
    if(ImGui::Combo("##CaptureMode", &mode, kModes, IM_ARRAYSIZE(kModes)))
    {
        mCaptureMode = static_cast<CaptureMode>(mode);
    }
    if(mCaptureMode == CaptureMode::Seconds)
    {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6.0f);
        ImGui::DragFloat("##CaptureSeconds", &mCaptureSeconds, 0.1f, 0.1f, 600.0f, "%.1f s",
                         ImGuiSliderFlags_AlwaysClamp);
        ImGui::SetItemTooltip("Drag to change; double-click to type outside Play");
    }
    else if(mCaptureMode == CaptureMode::Frames)
    {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.0f);
        ImGui::DragInt("##CaptureFrames", &mCaptureFrames, 1.0f, 1, 100000, "%d frames",
                       ImGuiSliderFlags_AlwaysClamp);
        ImGui::SetItemTooltip("Drag to change; double-click to type outside Play");
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    if(profiling)
    {
        if(ImGui::Button(ICON_FG_STOP " Stop capture"))
        {
            mSimulation->StopProfiling();
        }
        ImGui::SetItemTooltip("Write the trace now; the game keeps playing");

        const auto done  = mSimulation->ProfiledSoFar();
        const auto limit = mSimulation->GetProfilingLimit();
        std::string progress =
            limit.frames > 0    ? std::format("{} / {} frames", done.frames, limit.frames)
            : limit.seconds > 0 ? std::format("{:.1f} / {:.1f} s", done.seconds, limit.seconds)
                                : std::format("{:.1f} s, {} frames", done.seconds, done.frames);
        ImGui::SameLine();
        ImGui::TextDisabled("Recording... %s", progress.c_str());
        return;
    }

    ImGui::BeginDisabled(!mSimulation->IsPlaying());
    if(ImGui::Button(ICON_FG_PLAY " Start capture"))
    {
        mSimulation->StartProfiling({
            .seconds = mCaptureMode == CaptureMode::Seconds ? mCaptureSeconds : 0.0f,
            .frames  = mCaptureMode == CaptureMode::Frames
                           ? static_cast<std::uint32_t>(mCaptureFrames)
                           : 0u,
        });
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip(mSimulation->IsPlaying()
                              ? "Record from this moment; the trace opens here when it ends"
                              : "Press Play, get to the part of the game to measure, then start");
}

void ProfilerLayer::drawToolbar()
{
    const auto current = mSlot->Path().filename().string();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16.0f);
    if(ImGui::BeginCombo("##Trace", current.empty() ? "Select a trace" : current.c_str()))
    {
        if(ImGui::IsWindowAppearing())
        {
            mRecorded = diagnostics::FindRecordedTraces(std::filesystem::current_path());
        }
        for(const auto &path: mRecorded)
        {
            if(ImGui::Selectable(path.filename().string().c_str(), path == mSlot->Path()))
            {
                mSlot->Load(path);
            }
        }
        if(mRecorded.empty())
        {
            ImGui::TextDisabled("No recorded traces");
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("Traces recorded in %s",
                          std::filesystem::current_path().string().c_str());
    ImGui::SameLine();
    ImGui::BeginDisabled(mFileDialog.Busy());
    if(ImGui::Button(ICON_FG_FOLDER_OPEN " Open..."))
    {
        mFileDialog.Show(fra::FileDialogKind::OpenFile,
                         mWindow.get(), kTraceFilters,
                         std::filesystem::current_path().string(), 0, onOpenDialog, this);
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    bool profile = mSimulation->GetProfileOnPlay();
    ImGui::BeginDisabled(mSimulation->IsPlaying());
    if(Carbon::Checkbox("Profile on Play", &profile))
    {
        mSimulation->SetProfileOnPlay(profile);
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Record the next Play session; the trace opens here on Stop");

    if(mTrace)
    {
        ImGui::SameLine();
        if(ImGui::Button(ICON_FG_FIT " Fit"))
        {
            setView(0.0, static_cast<double>(mTrace->DurationNs()));
        }
        ImGui::SetItemTooltip("Show the whole trace");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 11.0f);
        if(ImGui::InputTextWithHint("##Filter", ICON_FG_SEARCH " Highlight scopes",
                                    mFilter.data(), mFilter.size()))
        {
            applyFilter();
        }
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        ImGui::SetItemTooltip("Ctrl+wheel or W/S: zoom\nDrag or A/D: pan\nWheel: scroll threads\n"
                              "Shift+drag: measure a range\nClick: select a scope\n"
                              "Double-click: zoom to a scope\nF: zoom to the selection\n"
                              "Escape: clear the selection");
        if(mTrace->Incomplete())
        {
            ImGui::SameLine();
            ImGui::TextUnformatted("[!] Incomplete trace");
            ImGui::SetItemTooltip("Data was lost while recording or the file is cut short, so "
                                  "some scopes may be missing or have wrong durations");
        }
    }
    if(mSlot->Loading())
    {
        ImGui::SameLine();
        ImGui::TextDisabled("Loading trace...");
    }
}

void ProfilerLayer::drawEmptyState()
{
    ImGui::Spacing();
    if(!mSlot->Error().empty())
    {
        ImGui::TextWrapped("Unable to load the trace: %s", mSlot->Error().c_str());
        return;
    }
    if(mSlot->Loading())
    {
        return;
    }
    ImGui::TextWrapped("Press Play, then \"Start capture\" when the game reaches what you want "
                       "to measure. \"Profile on Play\" records the whole session instead. "
                       "Earlier traces are in the list above.");
    if(!mRecorded.empty() && ImGui::Button("Open the latest trace"))
    {
        mSlot->Load(mRecorded.front());
    }
}

// --- Overview --------------------------------------------------------------------------------

void ProfilerLayer::drawFrameStrip()
{
    const auto &frames = mTrace->Frames();
    if(frames.empty())
    {
        return;
    }
    const float gutter = ImGui::GetFontSize() * 6.5f;
    const float width = ImGui::GetContentRegionAvail().x - gutter - ImGui::GetStyle().ScrollbarSize;
    const float height = ImGui::GetFontSize() * 2.4f;
    const auto origin  = ImGui::GetCursorScreenPos();
    const float left   = origin.x + gutter;
    const float bottom = origin.y + height;
    auto &draw         = *ImGui::GetWindowDrawList();

    ImGui::InvisibleButton("##Frames", {gutter + width, height});
    const bool hovered = ImGui::IsItemHovered() && ImGui::GetIO().MousePos.x >= left;
    const bool clicked = ImGui::IsItemClicked();

    // Frame positions follow time, so the strip doubles as an overview of the timeline. The scale
    // is capped: a single loading hitch would flatten every other frame.
    const double duration = std::max(static_cast<double>(mTrace->DurationNs()), 1.0);
    const double average  = static_cast<double>(frames.back().startNs + frames.back().intervalNs -
                                                frames.front().startNs) /
                            static_cast<double>(frames.size());
    std::int64_t longest  = 1;
    for(const auto &frame: frames)
    {
        longest = std::max(longest, frame.intervalNs);
    }
    const double scale = std::min(static_cast<double>(longest), average * 3.0);
    const auto x       = [&](double timeNs) {
        return left + static_cast<float>(timeNs / duration) * width;
    };

    draw.AddRectFilled({left, origin.y}, {left + width, bottom},
                       ImGui::GetColorU32(ImGuiCol_FrameBg));
    draw.AddText({origin.x, origin.y}, ImGui::GetColorU32(ImGuiCol_Text), "Frames");
    draw.AddText({origin.x, origin.y + ImGui::GetTextLineHeight()},
                 ImGui::GetColorU32(ImGuiCol_TextDisabled),
                 std::format("avg {}", Duration(average)).c_str());

    const double mouseNs =
        static_cast<double>((ImGui::GetIO().MousePos.x - left) / width) * duration;
    const double pixelNs = duration / static_cast<double>(width);
    std::optional<std::size_t> target;
    const ImU32 color = DarkTheme() ? kDarkPalette[0] : kLightPalette[0];
    for(std::size_t i = 0; i < frames.size();)
    {
        // Frames that share a pixel are drawn as the slowest of them.
        std::size_t slowest = i;
        std::size_t next    = i + 1;
        const float x0      = x(static_cast<double>(frames[i].startNs));
        while(next < frames.size() && x(static_cast<double>(frames[next].startNs)) < x0 + 1.0f)
        {
            slowest = frames[next].intervalNs > frames[slowest].intervalNs ? next : slowest;
            ++next;
        }
        const auto &last   = frames[next - 1];
        const double endNs = static_cast<double>(last.startNs + last.intervalNs);
        const float x1     = std::max(x(endNs), x0 + 1.0f);
        const float gap    = x1 - x0 > 4.0f ? 1.0f : 0.0f;
        const float fill   = static_cast<float>(
            std::min(static_cast<double>(frames[slowest].intervalNs) / scale, 1.0));
        const bool over =
            hovered && mouseNs >= static_cast<double>(frames[i].startNs) &&
            mouseNs < std::max(endNs, static_cast<double>(frames[i].startNs) + pixelNs);
        if(over)
        {
            target = slowest;
        }
        draw.AddRectFilled({x0, bottom - std::max(fill * height, 1.0f)}, {x1 - gap, bottom},
                           over ? ImGui::GetColorU32(ImGuiCol_Text) : color);
        i = next;
    }
    draw.AddRect({x(mViewStart), origin.y}, {std::max(x(mViewEnd), x(mViewStart) + 3.0f), bottom},
                 ImGui::GetColorU32(ImGuiCol_Text));

    if(target)
    {
        const auto &frame = frames[*target];
        ImGui::SetTooltip("Frame %zu: %s\nECS update: %s\nOutside ECS (render, UI, waits): %s\n"
                          "Click to inspect",
                          *target, Duration(static_cast<double>(frame.intervalNs)).c_str(),
                          Duration(static_cast<double>(frame.updateNs)).c_str(),
                          Duration(static_cast<double>(frame.intervalNs - frame.updateNs)).c_str());
        if(clicked)
        {
            const double start = static_cast<double>(frame.startNs);
            const double size  = static_cast<double>(frame.intervalNs);
            setView(start - size * 0.03, start + size * 1.03);
            setRange(std::pair(frame.startNs, frame.startNs + frame.intervalNs));
        }
    }
}

void ProfilerLayer::drawRuler(float gutter, float width)
{
    const float height = ImGui::GetTextLineHeight() + EditorUiScale::S(4.0f);
    const auto origin  = ImGui::GetCursorScreenPos();
    const float left   = origin.x + gutter;
    auto &draw         = *ImGui::GetWindowDrawList();
    ImGui::Dummy({gutter + width, height});

    const double step = NiceStep((mViewEnd - mViewStart) *
                                 static_cast<double>(ImGui::GetFontSize() * 6.0f / width));
    const auto ink    = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    // Enough digits to tell neighboring ticks apart.
    const int digits = std::clamp(static_cast<int>(std::ceil(6.0 - std::log10(step))), 0, 6);
    draw.PushClipRect({left, origin.y}, {left + width, origin.y + height}, true);
    for(double time = std::ceil(mViewStart / step) * step; time <= mViewEnd; time += step)
    {
        const float x = toX(time, left, width);
        draw.AddLine({x, origin.y + height * 0.5f}, {x, origin.y + height}, ink);
        draw.AddText({x + EditorUiScale::S(3.0f), origin.y}, ink,
                     std::format("{:.{}f} ms", time / 1e6, digits).c_str());
    }
    draw.PopClipRect();
}

// --- Timeline --------------------------------------------------------------------------------

void ProfilerLayer::drawTimeline(float gutter, float width)
{
    if(ImGui::BeginChild("##Timeline", {0.0f, 0.0f}, ImGuiChildFlags_None,
                         ImGuiWindowFlags_AlwaysVerticalScrollbar | ImGuiWindowFlags_NoMove))
    {
        const auto origin = ImGui::GetCursorScreenPos();
        const float left  = origin.x + gutter;

        const float rowHeight = RowHeight();
        const float spacing   = EditorUiScale::S(6.0f);
        float content         = 0.0f;
        float revealY         = 0.0f;
        for(std::size_t t = 0; t < mTrace->Tracks().size(); ++t)
        {
            const auto &track = mTrace->Tracks()[t];
            if(mSelected && mSelected->track == t)
            {
                revealY = content + static_cast<float>(mSelected->row) * rowHeight;
            }
            const auto rows = mCollapsed[t] ? 1 : std::max<std::size_t>(track.rows.size(), 1);
            content += static_cast<float>(rows) * rowHeight + spacing;
        }
        if(std::exchange(mRevealSlice, false))
        {
            const float view = ImGui::GetWindowHeight();
            if(revealY < ImGui::GetScrollY() || revealY + rowHeight > ImGui::GetScrollY() + view)
            {
                ImGui::SetScrollY(std::max(revealY - view * 0.5f, 0.0f));
            }
        }

        const float height = std::max(content, ImGui::GetContentRegionAvail().y);
        ImGui::InvisibleButton("##Canvas", {gutter + width, height});
        mHovered.reset();

        auto &draw = *ImGui::GetWindowDrawList();
        drawTracks(draw, left, width, origin.x);

        if(mRange)
        {
            const float top    = ImGui::GetWindowPos().y;
            const float bottom = top + ImGui::GetWindowHeight();
            const float x0 = std::clamp(toX(static_cast<double>(mRange->first), left, width), left,
                                        left + width);
            const float x1 = std::clamp(toX(static_cast<double>(mRange->second), left, width), left,
                                        left + width);
            const auto shade = WithAlpha(ImGui::GetColorU32(ImGuiCol_WindowBg), 0.55f);
            draw.AddRectFilled({left, top}, {x0, bottom}, shade);
            draw.AddRectFilled({x1, top}, {left + width, bottom}, shade);
        }
        handleNavigation(left, width);
    }
    ImGui::EndChild();
}

void ProfilerLayer::drawTracks(ImDrawList &draw, float left, float width, float labelLeft)
{
    const bool canvasHovered = ImGui::IsItemHovered();
    const bool canvasClicked = ImGui::IsItemClicked();
    const auto mouse         = ImGui::GetIO().MousePos;
    const float rowHeight    = RowHeight();
    const float clipTop      = ImGui::GetWindowPos().y;
    const float clipBottom   = clipTop + ImGui::GetWindowHeight();
    float y                  = ImGui::GetItemRectMin().y;

    for(std::size_t t = 0; t < mTrace->Tracks().size(); ++t)
    {
        const auto &track       = mTrace->Tracks()[t];
        const auto rows         = mCollapsed[t] ? 1 : std::max<std::size_t>(track.rows.size(), 1);
        const float trackBottom = y + static_cast<float>(rows) * rowHeight;

        if(trackBottom >= clipTop && y <= clipBottom)
        {
            const bool labelHovered =
                canvasHovered && mouse.x < left && mouse.y >= y && mouse.y < trackBottom;
            draw.PushClipRect({labelLeft, y}, {left - EditorUiScale::S(4.0f), trackBottom}, true);
            const float arrow = ImGui::GetFontSize();
            ImGui::RenderArrow(&draw, {labelLeft, y}, ImGui::GetColorU32(ImGuiCol_TextDisabled),
                               mCollapsed[t] ? ImGuiDir_Right : ImGuiDir_Down, 0.7f);
            draw.AddText({labelLeft + arrow, y + EditorUiScale::S(2.0f)},
                         ImGui::GetColorU32(ImGuiCol_Text), track.name.c_str());
            draw.PopClipRect();
            if(labelHovered)
            {
                ImGui::SetTooltip("%s\nClick to %s", track.name.c_str(),
                                  mCollapsed[t] ? "expand" : "collapse");
                if(canvasClicked)
                {
                    mCollapsed[t] = !mCollapsed[t];
                }
            }

            draw.PushClipRect({left, clipTop}, {left + width, clipBottom}, true);
            for(std::size_t r = 0; r < std::min(rows, track.rows.size()); ++r)
            {
                const float rowY = y + static_cast<float>(r) * rowHeight;
                if(rowY + rowHeight >= clipTop && rowY <= clipBottom)
                {
                    drawTrackRow(draw, t, r, left, width, rowY);
                }
            }
            draw.PopClipRect();
        }
        y = trackBottom + EditorUiScale::S(6.0f);
        draw.AddLine({labelLeft, y - EditorUiScale::S(3.0f)},
                     {left + width, y - EditorUiScale::S(3.0f)},
                     ImGui::GetColorU32(ImGuiCol_Border));
    }

    if(mHovered)
    {
        const auto &slice = mTrace->Slice(*mHovered);
        ImGui::SetNextWindowSizeConstraints({0.0f, 0.0f}, {ImGui::GetFontSize() * 40.0f, FLT_MAX});
        if(ImGui::BeginTooltip())
        {
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 38.0f);
            const auto &name = mTrace->Names()[slice.name];
            ImGui::TextUnformatted(name.empty() ? "(unnamed)" : name.c_str());
            ImGui::PopTextWrapPos();
            ImGui::TextDisabled("%s  (self %s)",
                                Duration(static_cast<double>(slice.durationNs)).c_str(),
                                Duration(static_cast<double>(slice.selfNs)).c_str());
            ImGui::EndTooltip();
        }
    }
}

void ProfilerLayer::drawTrackRow(ImDrawList &draw, std::size_t track, std::size_t row, float left,
                                 float width, float y)
{
    const auto &slices   = mTrace->Tracks()[track].rows[row];
    const float bottom   = y + RowHeight() - 1.0f;
    const double pixelNs = (mViewEnd - mViewStart) / static_cast<double>(width);
    const auto mouse     = ImGui::GetIO().MousePos;
    const bool rowHovered =
        ImGui::IsItemHovered() && mouse.x >= left && mouse.y >= y && mouse.y < bottom + 1.0f;
    const float padding = EditorUiScale::S(3.0f);

    auto index =
        diagnostics::FirstSliceEndingAfter(slices, static_cast<std::int64_t>(mViewStart) - 1);
    while(index < slices.size() && static_cast<double>(slices[index].startNs) < mViewEnd)
    {
        const auto &slice = slices[index];
        const float x0    = toX(static_cast<double>(slice.startNs), left, width);
        const float x1    = toX(static_cast<double>(slice.EndNs()), left, width);
        const TraceSliceRef ref{track, row, index};
        if(rowHovered && mouse.x >= x0 - 1.0f && mouse.x < std::max(x1, x0 + 2.0f))
        {
            mHovered = ref;
        }
        const bool selected = mSelected == ref;

        if(x1 - x0 < 1.5f && !selected)
        {
            // Everything that falls on this pixel becomes one mark: the cost of a row depends on
            // its width, not on the number of slices.
            draw.AddRectFilled({x0, y}, {x0 + 1.0f, bottom},
                               WithAlpha(sliceColor(slice.name), 0.75f));
            const auto resume =
                static_cast<std::int64_t>(static_cast<double>(slice.startNs) + pixelNs);
            index += 1 + diagnostics::FirstSliceEndingAfter(std::span(slices).subspan(index + 1),
                                                            resume);
            continue;
        }

        const float visible0 = std::max(x0, left);
        const float visible1 = std::min(std::max(x1, x0 + 1.0f), left + width);
        const float gap      = visible1 - visible0 > 4.0f ? 1.0f : 0.0f;
        const auto color     = sliceColor(slice.name);
        draw.AddRectFilled({visible0, y}, {visible1 - gap, bottom}, color);
        if(selected)
        {
            draw.AddRect({visible0, y}, {visible1 - gap, bottom}, ImGui::GetColorU32(ImGuiCol_Text),
                         0.0f, 0, EditorUiScale::S(2.0f));
        }
        const auto &style = mStyles[slice.name];
        if(visible1 - visible0 > ImGui::GetFontSize() * 2.0f)
        {
            const ImVec4 clip{visible0, y, visible1 - gap - padding, bottom};
            draw.AddText(nullptr, 0.0f, {visible0 + padding, y + EditorUiScale::S(1.0f)},
                         style.matches ? InkOn(color) : ImGui::GetColorU32(ImGuiCol_TextDisabled),
                         style.label.data(), style.label.data() + style.label.size(), 0.0f, &clip);
        }
        ++index;
    }

    // Instants belong to no nesting level: ticks along the top of the first row.
    if(row == 0)
    {
        const auto &instants = mTrace->Tracks()[track].instants;
        auto it = std::ranges::lower_bound(instants, static_cast<std::int64_t>(mViewStart), {},
                                           &diagnostics::TraceInstant::timeNs);
        while(it != instants.end() && static_cast<double>(it->timeNs) <= mViewEnd)
        {
            const float x = toX(static_cast<double>(it->timeNs), left, width);
            draw.AddLine({x, y}, {x, y + RowHeight() * 0.4f}, ImGui::GetColorU32(ImGuiCol_Text));
            it = std::ranges::lower_bound(
                it + 1, instants.end(),
                static_cast<std::int64_t>(static_cast<double>(it->timeNs) + pixelNs), {},
                &diagnostics::TraceInstant::timeNs);
        }
    }
}

void ProfilerLayer::handleNavigation(float left, float width)
{
    const auto &io        = ImGui::GetIO();
    const bool active     = ImGui::IsItemActive();
    const bool inside     = ImGui::IsItemHovered() && io.MousePos.x >= left;
    const double time     = std::clamp(toTime(io.MousePos.x, left, width), 0.0,
                                       static_cast<double>(mTrace->DurationNs()));
    const double perPixel = (mViewEnd - mViewStart) / static_cast<double>(width);

    if(inside && io.KeyCtrl && io.MouseWheel != 0.0f)
    {
        zoom(std::pow(0.8, static_cast<double>(io.MouseWheel)), time);
    }
    else if(inside && io.MouseWheelH != 0.0f)
    {
        const double offset = -static_cast<double>(io.MouseWheelH) * (mViewEnd - mViewStart) * 0.1;
        setView(mViewStart + offset, mViewEnd + offset);
    }

    if(ImGui::IsItemActivated() && inside && io.KeyShift)
    {
        mRangeAnchor = time;
    }
    if(active && mRangeAnchor)
    {
        // The table follows once the button is released: totals can cost more than a frame.
        mRange = std::pair(static_cast<std::int64_t>(std::min(*mRangeAnchor, time)),
                           static_cast<std::int64_t>(std::max(*mRangeAnchor, time)));
    }
    else if(active && ImGui::IsMouseDragging(ImGuiMouseButton_Left) &&
            io.MouseClickedPos[0].x >= left)
    {
        const double offset = -static_cast<double>(io.MouseDelta.x) * perPixel;
        setView(mViewStart + offset, mViewEnd + offset);
        ImGui::SetScrollY(ImGui::GetScrollY() - io.MouseDelta.y);
    }
    if(ImGui::IsItemDeactivated())
    {
        if(std::exchange(mRangeAnchor, std::nullopt))
        {
            setRange(mRange && mRange->second > mRange->first ? mRange : std::nullopt);
        }
        else if(inside &&
                io.MouseDragMaxDistanceSqr[0] < io.MouseDragThreshold * io.MouseDragThreshold)
        {
            mSelected = mHovered;
        }
    }
    if(inside && mHovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
    {
        focusSlice(*mHovered);
    }

    if(io.WantTextInput || io.KeyCtrl || !ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows))
    {
        return;
    }
    const double speed  = static_cast<double>(io.DeltaTime);
    const double anchor = inside ? time : (mViewStart + mViewEnd) * 0.5;
    if(ImGui::IsKeyDown(ImGuiKey_W))
    {
        zoom(std::exp(-2.5 * speed), anchor);
    }
    if(ImGui::IsKeyDown(ImGuiKey_S))
    {
        zoom(std::exp(2.5 * speed), anchor);
    }
    const double pan = (mViewEnd - mViewStart) * speed;
    if(ImGui::IsKeyDown(ImGuiKey_A))
    {
        setView(mViewStart - pan, mViewEnd - pan);
    }
    if(ImGui::IsKeyDown(ImGuiKey_D))
    {
        setView(mViewStart + pan, mViewEnd + pan);
    }
    if(ImGui::IsKeyPressed(ImGuiKey_F, false))
    {
        if(mSelected)
        {
            focusSlice(*mSelected);
        }
        else if(mRange)
        {
            setView(static_cast<double>(mRange->first), static_cast<double>(mRange->second));
        }
    }
    if(ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    {
        mSelected.reset();
        if(mRange)
        {
            setRange(std::nullopt);
        }
    }
}

// --- Sidebar ---------------------------------------------------------------------------------

void ProfilerLayer::drawSidebar()
{
    drawSelection();
    if(mRange)
    {
        ImGui::Text("Range: %s",
                    Duration(static_cast<double>(mRange->second - mRange->first)).c_str());
        ImGui::SameLine();
        if(ImGui::SmallButton("Whole trace"))
        {
            setRange(std::nullopt);
        }
    }
    else
    {
        ImGui::Text("Whole trace: %s, %zu scopes",
                    Duration(static_cast<double>(mTrace->DurationNs())).c_str(),
                    mTrace->SliceCount());
    }
    drawStatsTable();
}

void ProfilerLayer::drawSelection()
{
    if(!mSelected)
    {
        return;
    }
    const auto &slice = mTrace->Slice(*mSelected);
    const auto &name  = mTrace->Names()[slice.name];
    ImGui::TextWrapped("%s", name.empty() ? "(unnamed)" : name.c_str());
    ImGui::Text("%s  (self %s)%s", Duration(static_cast<double>(slice.durationNs)).c_str(),
                Duration(static_cast<double>(slice.selfNs)).c_str(),
                slice.unfinished ? ", still open at the end" : "");
    ImGui::TextDisabled("%s, at %.3f ms", mTrace->Tracks()[mSelected->track].name.c_str(),
                        static_cast<double>(slice.startNs) / 1e6);
    if(slice.parent != TraceSlice::kNoParent)
    {
        ImGui::SameLine();
        if(ImGui::SmallButton("Parent"))
        {
            focusSlice({mSelected->track, mSelected->row - 1, slice.parent});
        }
    }
    ImGui::Separator();
}

void ProfilerLayer::sortStats(const ImGuiTableSortSpecs *specs)
{
    if(specs == nullptr || specs->SpecsCount == 0)
    {
        return;
    }
    const auto &spec     = specs->Specs[0];
    const bool ascending = spec.SortDirection == ImGuiSortDirection_Ascending;
    const auto sort      = [&](auto key) {
        std::ranges::stable_sort(mStats, [&](const auto &a, const auto &b) {
            return ascending ? key(a) < key(b) : key(b) < key(a);
        });
    };
    switch(spec.ColumnIndex)
    {
    case 0:
        sort([&](const TraceSliceStats &entry) -> const std::string & {
            return mStyles[entry.name].label;
        });
        break;
    case 1:
        sort([](const TraceSliceStats &entry) { return entry.selfNs; });
        break;
    case 2:
        sort([](const TraceSliceStats &entry) { return entry.totalNs; });
        break;
    case 3:
        sort([](const TraceSliceStats &entry) { return entry.count; });
        break;
    default:
        sort([](const TraceSliceStats &entry) { return entry.maxNs; });
        break;
    }
}

void ProfilerLayer::drawStatsTable()
{
    constexpr auto kFlags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg |
                            ImGuiTableFlags_Sortable | ImGuiTableFlags_Hideable |
                            ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV |
                            ImGuiTableFlags_SizingFixedFit;
    if(!ImGui::BeginTable("##Scopes", 5, kFlags))
    {
        return;
    }
    constexpr auto kNumber = ImGuiTableColumnFlags_PreferSortDescending;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Scope", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Self", kNumber | ImGuiTableColumnFlags_DefaultSort);
    ImGui::TableSetupColumn("Total", kNumber);
    ImGui::TableSetupColumn("Count", kNumber);
    ImGui::TableSetupColumn("Max", kNumber);
    // The name matters most: a narrow sidebar gives up the other columns first.
    const float columns = ImGui::GetWindowWidth() / ImGui::GetFontSize();
    ImGui::TableSetColumnEnabled(4, columns > 19.0f);
    ImGui::TableSetColumnEnabled(2, columns > 24.0f);
    ImGui::TableSetColumnEnabled(3, columns > 28.0f);
    ImGui::TableHeadersRow();
    if(auto *specs = ImGui::TableGetSortSpecs();
       specs != nullptr && (specs->SpecsDirty || mStatsUnsorted))
    {
        sortStats(specs);
        specs->SpecsDirty = false;
        mStatsUnsorted    = false;
    }

    std::vector<std::size_t> visible;
    for(std::size_t i = 0; i < mStats.size(); ++i)
    {
        if(mStyles[mStats[i].name].matches)
        {
            visible.push_back(i);
        }
    }
    std::optional<TraceSliceRef> target;
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(visible.size()));
    while(clipper.Step())
    {
        for(int line = clipper.DisplayStart; line < clipper.DisplayEnd; ++line)
        {
            const auto &entry = mStats[visible[static_cast<std::size_t>(line)]];
            const auto &name  = mTrace->Names()[entry.name];
            ImGui::PushID(static_cast<int>(entry.name));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const float size   = ImGui::GetFontSize() * 0.65f;
            const auto corner  = ImGui::GetCursorScreenPos();
            const float offset = (ImGui::GetTextLineHeight() - size) * 0.5f;
            ImGui::GetWindowDrawList()->AddRectFilled({corner.x, corner.y + offset},
                                                      {corner.x + size, corner.y + offset + size},
                                                      sliceColor(entry.name));
            ImGui::Dummy({size, size});
            ImGui::SameLine();
            const bool selected = mSelected && mTrace->Slice(*mSelected).name == entry.name;
            if(ImGui::Selectable(mStyles[entry.name].label.c_str(), selected,
                                 ImGuiSelectableFlags_SpanAllColumns))
            {
                target = entry.longest;
            }
            if(ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
            {
                ImGui::SetTooltip("%s\nClick to show the longest one",
                                  name.empty() ? "(unnamed)" : name.c_str());
            }
            for(const auto &text:
                {Duration(static_cast<double>(entry.selfNs)),
                 Duration(static_cast<double>(entry.totalNs)), std::to_string(entry.count),
                 Duration(static_cast<double>(entry.maxNs))})
            {
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(text.c_str());
            }
            ImGui::PopID();
        }
    }
    ImGui::EndTable();
    if(target)
    {
        focusSlice(*target);
    }
}
