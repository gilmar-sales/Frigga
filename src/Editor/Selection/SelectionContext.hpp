#pragma once

#include <Freyr/Freyr.hpp>

class SelectionContext
{
  public:
    static constexpr fr::Entity Invalid = static_cast<fr::Entity>(-1);

    [[nodiscard]] bool HasSelection() const
    {
        return mSelected != Invalid;
    }

    [[nodiscard]] fr::Entity Get() const
    {
        return mSelected;
    }

    void Select(fr::Entity entity)
    {
        mSelected = entity;
    }

    void Clear()
    {
        mSelected = Invalid;
    }

    /// Asks the Editor viewport to frame the selection. @p frame is ImGui::GetFrameCount().
    void RequestFocus(int frame)
    {
        mFocusFrame = frame;
    }

    /// True once per request. A request made while no viewport was updating (other workflows)
    /// expires instead of moving the camera later.
    [[nodiscard]] bool ConsumeFocusRequest(int frame)
    {
        const bool pending = mFocusFrame >= 0 && frame - mFocusFrame <= 2;
        mFocusFrame        = -1;
        return pending;
    }

  private:
    fr::Entity mSelected = Invalid;
    int mFocusFrame      = -1;
};
