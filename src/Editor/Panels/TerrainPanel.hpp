#pragma once

#include "Editor/App/EditorFileDialog.hpp"
#include "Editor/Selection/SelectionContext.hpp"
#include "Editor/Viewport/TerrainTools.hpp"
#include <Frigga/Asset/AssetRegistry.hpp>
#include <imgui.h>

/// Terrain tools of the selected entity: the inspector section and the viewport brush.
class AssetLibrary;

class TerrainPanel
{
  public:
    void Select(fr::Entity entity)
    {
        if(mEntity != entity) Reset();
        mEntity = entity;
    }
    void Reset();
    /// Inspector section.
    void Draw(fg::TerrainComponent &terrain, fra::Window *window, std::uint64_t generation,
              AssetLibrary &library);
    [[nodiscard]] bool Sculpting() const
    {
        return mEnabled && mSettings.tool != EditorViewport::TerrainTool::None;
    }
    /// The curve tool owns Delete, which would otherwise delete the terrain entity.
    [[nodiscard]] bool EditingCurve() const
    {
        return mEnabled && mSettings.tool == EditorViewport::TerrainTool::Spline;
    }
    /// Brush input over the viewport image. Returns true when the pointer is on the terrain and
    /// the click belongs to the brush. `canPaint` is false while another control owns the mouse.
    bool Viewport(fg::TerrainComponent &terrain, const fra::Mat4 &world,
                  const fra::Mat4 &viewProjection, ImVec2 start, ImVec2 size, bool canPaint);

  private:
    enum class Transfer : std::uint8_t
    {
        None,
        ImportHeights,
        ExportHeights,
        LoadStamp,
    };

    /// Drops the history when the terrain was changed by something else (scene reload).
    void validate(const fg::TerrainComponent &terrain);
    void remember(const fg::TerrainComponent &terrain)
    {
        mRevision = terrain.data.Revision();
    }
    template<typename Operation>
    void run(fg::TerrainComponent &terrain, Operation &&operation)
    {
        EditorViewport::RunTerrainOperation(terrain, mHistory, std::forward<Operation>(operation));
        remember(terrain);
    }
    void history(fg::TerrainComponent &terrain);
    void brushSettings();
    void sculptTab(fra::Window *window, std::uint64_t generation);
    void paintTab(fg::TerrainComponent &terrain, AssetLibrary &library);
    void foliageTab(fg::TerrainComponent &terrain, AssetLibrary &library);
    void curvesTab(fg::TerrainComponent &terrain, AssetLibrary &library);
    /// Point editing of the selected curve in the viewport.
    bool splineViewport(fg::TerrainComponent &terrain, const fra::Mat4 &clip, ImVec2 start,
                        ImVec2 size, bool canPaint);
    void commitPoints(const fg::TerrainComponent &terrain, std::vector<fra::Vec2> before);
    void generateTab(fg::TerrainComponent &terrain);
    void settingsTab(fg::TerrainComponent &terrain, fra::Window *window, std::uint64_t generation);
    void showDialog(Transfer transfer, fra::Window *window, std::uint64_t generation);
    void transfer(fg::TerrainComponent &terrain);

    fr::Entity mEntity = SelectionContext::Invalid;
    EditorViewport::TerrainToolSettings mSettings;
    EditorViewport::TerrainHistory mHistory;
    EditorViewport::TerrainStroke mStroke;
    EditorViewport::TerrainStampImage mStamp = EditorViewport::MakeTerrainStamp(0);
    int mStampShape                          = 0;
    bool mEnabled                            = false; ///< Brush owns viewport clicks
    std::uint64_t mRevision                  = 0;

    std::optional<std::size_t> mPoint; ///< Selected point of the curve
    float mDragHeight = 0.0f;         ///< Of the grabbed point, for suspended curves
    std::vector<fra::Vec2> mDragBefore;
    bool mDragging = false;

    EditorFileDialog mDialog;
    std::filesystem::path mPath;
    Transfer mTransfer  = Transfer::None;
    bool mDiscard       = false;
    const char *mStatus = "";

    fra::TerrainGenerator mGenerator{
        .noise = {.frequency = 0.012f, .warp = 12.0f},
          .baseHeight = 4.0f, .amplitude = 28.0f
    };
    fra::TerrainDesc mDesc{};
    bool mDescLoaded = false;
};
