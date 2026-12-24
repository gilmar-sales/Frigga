#pragma once

#include "Editor/App/EditorFileDialog.hpp"
#include "Editor/Selection/SelectionContext.hpp"
#include <Frigga/Terrain/TerrainData.hpp>
#include <imgui.h>

class TerrainPanel
{
  public:
    void Select(fr::Entity entity)
    {
        if(mEntity != entity) Reset();
        mEntity = entity;
    }
    void Reset();
    void Draw(fg::TerrainData &data, fra::Window *window, std::uint64_t generation);
    bool Sculpting() const
    {
        return mSculpt;
    }
    bool Viewport(fg::TerrainData &data, const fra::Mat4 &clip, ImVec2 start, ImVec2 size,
                  bool selected, bool canPaint);

  private:
    void checkpoint(const fg::TerrainData &data);
    void transfer(fg::TerrainData &data);
    std::vector<fg::TerrainData> mUndo, mRedo;
    fr::Entity mEntity = SelectionContext::Invalid;
    EditorFileDialog mDialog;
    std::filesystem::path mPath;
    bool mImport        = false;
    bool mDiscard       = false;
    float mRadius       = 6;
    float mStrength     = 6;
    const char *mStatus = "";
    bool mSculpt        = true;
    bool mDrawing       = false;
    fra::Vec2 mLast{};
};
