#include "TerrainPanel.hpp"
#include "Editor/Theme/Carbon.hpp"

#include "Editor/Theme/UiScale.hpp"
#include "Editor/Viewport/TerrainHit.hpp"
#include <Frigga/ECS/Components/TerrainComponent.hpp>
#include <array>
#include <fstream>

namespace
{
    constexpr fra::FileDialogFilter kRaw[] = {
        {"RAW 16-bit little endian", "raw"}
    };
    constexpr int kSide = fg::TerrainComponent::Side;
    using Pixels        = std::array<unsigned char, kSide * kSide * 2>;
} // namespace

void TerrainPanel::Reset()
{
    mUndo.clear();
    mRedo.clear();
    mDrawing = false;
    mSculpt  = true;
    mStatus  = "";
    mPath.clear();
    mDiscard = mDialog.Busy();
}

void TerrainPanel::checkpoint(const fg::TerrainData &data)
{
    if(mUndo.size() >= 64) mUndo.erase(mUndo.begin());
    mUndo.push_back(data);
    mRedo.clear();
    mStatus = "";
}

void TerrainPanel::transfer(fg::TerrainData &data)
{
    if(mPath.empty()) return;
    const auto path = std::exchange(mPath, {});
    Pixels pixels{};
    if(mImport)
    {
        std::ifstream input(path, std::ios::binary);
        if(!input.read(reinterpret_cast<char *>(pixels.data()), pixels.size()) ||
           input.peek() != std::char_traits<char>::eof())
        {
            mStatus = "Expected a 65 x 65 RAW16 file (8450 bytes).";
            return;
        }
        checkpoint(data);
        for(int i = 0; i < kSide * kSide; ++i)
        {
            const int value = pixels[2 * i] | (pixels[2 * i + 1] << 8);
            data.SetHeight(i % kSide, i / kSide, (value - 32768) / 2048.0f);
        }

        mStatus = "Imported RAW16.";
        return;
    }
    for(int i = 0; i < kSide * kSide; ++i)
    {
        const int value =
            std::clamp(int(std::round(data.Height(i % kSide, i / kSide) * 2048)) + 32768, 0, 65535);
        pixels[2 * i]     = value & 255;
        pixels[2 * i + 1] = value >> 8;
    }
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char *>(pixels.data()), pixels.size());
    output.close();
    mStatus = output ? "Exported RAW16." : "Could not write RAW16.";
}

void TerrainPanel::Draw(fg::TerrainData &data, fra::Window *window, std::uint64_t generation)
{
    mDialog.Poll(generation);
    transfer(data);
    ImGui::TextDisabled("64 x 64 m  /  65 x 65 samples");
    Carbon::Checkbox("Sculpt in viewport", &mSculpt);
    ImGui::TextWrapped("Drag to raise. Shift + drag to lower. Ctrl + click to select. Disable "
                       "sculpting to transform.");
    ImGui::BeginDisabled(mDialog.Busy());
    ImGui::SliderFloat("Radius", &mRadius, 1, 20, "%.1f m");
    ImGui::SliderFloat("Strength", &mStrength, 0.5f, 20, "%.1f m/s");
    ImGui::BeginDisabled(mUndo.empty());
    if(ImGui::Button("Undo"))
    {
        mRedo.push_back(data);
        data = std::move(mUndo.back());
        mUndo.pop_back();
        mStatus = "";
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(mRedo.empty());
    if(ImGui::Button("Redo"))
    {
        mUndo.push_back(data);
        data = std::move(mRedo.back());
        mRedo.pop_back();
        mStatus = "";
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if(ImGui::Button("Reset"))
    {
        checkpoint(data);
        data = fg::TerrainData(data.Settings());
    }
    ImGui::SameLine();

    const auto choose = [&](bool importing) {
        mImport  = importing;
        mDiscard = false;
        mDialog.Show(
            importing ? fra::FileDialogKind::OpenFile : fra::FileDialogKind::SaveFile, window, kRaw,
            importing ? "" : "terrain.raw", generation,
            [](void *context, const std::filesystem::path &path) {
                auto &panel = *static_cast<TerrainPanel *>(context);
                if(!panel.mDiscard) panel.mPath = path;
            },
            this);
    };
    if(ImGui::Button("Import RAW16")) choose(true);
    if(ImGui::Button("Export RAW16")) choose(false);
    ImGui::TextUnformatted(mStatus);
    ImGui::EndDisabled();
}

bool TerrainPanel::Viewport(fg::TerrainData &data, const fra::Mat4 &clip, ImVec2 start, ImVec2 size,
                            bool selected, bool canPaint)
{
    auto *draw       = ImGui::GetWindowDrawList();
    const auto &io   = ImGui::GetIO();
    const auto mouse = io.MousePos;
    const auto point = [&](int x, int z) {
        return fra::Vec3(float(x - 32), data.Height(x, z), float(z - 32));
    };
    const auto line = [&](fra::Vec3 a, fra::Vec3 b, ImU32 color, float width) {
        const auto p = clip * fra::Vec4(a, 1.0f);
        const auto q = clip * fra::Vec4(b, 1.0f);
        if(p.w <= 0 || q.w <= 0 || p.z < 0 || q.z < 0 || p.z > p.w || q.z > q.w) return;
        const auto screen = [&](fra::Vec4 v) {
            return ImVec2(start.x + size.x * (1 + v.x / v.w) * 0.5f,
                          start.y + size.y * (1 + v.y / v.w) * 0.5f);
        };
        draw->AddLine(screen(p), screen(q), color, width);
    };

    bool consumed = false;
    draw->PushClipRect(start, {start.x + size.x, start.y + size.y}, true);
    if(selected)
    {
        std::optional<EditorViewport::TerrainHit> hit;
        if(canPaint && mSculpt && !io.KeyAlt && !io.KeyCtrl && !mDialog.Busy() && size.x > 0 &&
           size.y > 0)
            hit = EditorViewport::PickTerrain(
                data, clip,
                {2 * (mouse.x - start.x) / size.x - 1, 2 * (mouse.y - start.y) / size.y - 1});
        if(!hit || !io.MouseDown[0]) mDrawing = false;
        if(hit)
        {
            const auto p = hit->sample;
            consumed     = true;
            if(ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            {
                checkpoint(data);
                mDrawing = true;
                mLast    = p;
            }
            if(mDrawing)
            {
                const int count =
                    std::max(1, int(std::ceil(fra::Distance(mLast, p) * 2 / mRadius)));
                const float amount =
                    (io.KeyShift ? -1 : 1) * mStrength * std::min(io.DeltaTime, 0.1f) / count;
                for(int i = 1; i <= count; ++i)
                    data.Sculpt(fra::Mix(mLast, p, float(i) / count), mRadius, amount);
                mLast = p;
            }
            fra::Vec3 previous{};
            bool valid = false;
            for(int i = 0; i <= 96; ++i)
            {
                const float angle = i * 6.2831853f / 96;
                const auto v      = p + mRadius * fra::Vec2(std::cos(angle), std::sin(angle));
                if(v.x < 0 || v.y < 0 || v.x > 64 || v.y > 64)
                {
                    valid = false;
                    continue;
                }
                const int x = std::min(int(v.x), 63), z = std::min(int(v.y), 63);
                const float u = v.x - x, w = v.y - z;
                const float h =
                    data.Height(x, z) * (1 - std::max(u, w)) +
                    data.Height(x + 1, z + 1) * std::min(u, w) +
                    (u > w ? data.Height(x + 1, z) * (u - w) : data.Height(x, z + 1) * (w - u));
                const fra::Vec3 current(v.x - 32.0f, h, v.y - 32.0f);
                if(valid) line(previous, current, IM_COL32(255, 201, 83, 255), EditorUiScale::S(2));
                previous = current;
                valid    = true;
            }
        }
    }
    const auto ink   = selected ? IM_COL32(95, 215, 166, 165) : IM_COL32(130, 172, 154, 100);
    const int stride = selected ? 1 : 4;
    for(int z = 0; z <= 64; z += stride)
        for(int x = 0; x <= 64; x += stride)
        {
            const auto a = point(x, z);
            if(x) line(a, point(x - stride, z), ink, 1);
            if(z) line(a, point(x, z - stride), ink, 1);
        }
    draw->PopClipRect();
    return consumed;
}
