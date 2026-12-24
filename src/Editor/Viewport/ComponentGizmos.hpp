#pragma once

#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/Theme/UiScale.hpp"
#include <Frigga/ECS/Components/TransformComponent.hpp>
#include <Frigga/ECS/TransformUtil.hpp>
#include <Frigga/ECS/UserComponentRegistry.hpp>
#include <Frigga/Editor/EditorIconBillboard.hpp>
#include <Frigga/Scene/SceneLayers.hpp>
#include <imgui.h>
#include <optional>

class ComponentGizmos final: public fg::FriGizmos
{
  public:
    ComponentGizmos(fra::Mat4 viewProjection, ImVec2 origin, ImVec2 size)
        : mViewProjection(viewProjection), mOrigin(origin), mSize(size)
    {
    }

    void Draw(fr::Registry &registry, const fg::UserComponentRegistry &catalog,
              fr::Entity selection)
    {
        if(mSize.x <= 0 || mSize.y <= 0) return;

        auto *list = ImGui::GetWindowDrawList();
        list->PushClipRect(mOrigin, {mOrigin.x + mSize.x, mOrigin.y + mSize.y}, true);
        for(const auto &ops: catalog.GetTypesRef())
        {
            if(!ops.drawGizmos || !ops.forEachEntity) continue;

            ops.forEachEntity(registry, [&](fr::Entity id) {
                if(!registry.HasComponent<fg::TransformComponent>(id)) return;
                if(fg::SceneLayers::IsHidden(registry, id)) return;

                entity   = id;
                selected = id == selection;
                position = fg::TransformUtil::GetWorldPose(registry, id).position;
                ops.drawGizmos(registry, *this);
            });
        }
        list->PopClipRect();
    }

    [[nodiscard]] std::optional<fr::Entity> HoveredMarker() const
    {
        return mHovered;
    }

    void Marker(fra::Vec4 color) const override
    {
        const auto p = mViewProjection * fra::Vec4(position, 1);
        if(p.w <= 0 || p.z < 0 || p.z > p.w) return;

        const ImVec2 point = screen(p);
        const auto rgba    = ImGui::ColorConvertFloat4ToU32({color.x, color.y, color.z, color.w});
        fg::EditorIconBillboard::Draw(ImGui::GetWindowDrawList(), point, ICON_FG_LOCATION, rgba,
                                      selected);

        const auto mouse            = ImGui::GetMousePos();
        const float dx              = mouse.x - point.x;
        const float dy              = mouse.y - point.y;
        const float distanceSquared = dx * dx + dy * dy;
        const float radius          = EditorUiScale::S(16);
        if(distanceSquared <= radius * radius && (!mHovered || distanceSquared <= mClosest))
        {
            mClosest = distanceSquared;
            mHovered = entity;
        }
    }

    void Line(fra::Vec3 start, fra::Vec3 end, fra::Vec4 color) const override
    {
        auto a = mViewProjection * fra::Vec4(start, 1);
        auto b = mViewProjection * fra::Vec4(end, 1);

        // Clip before perspective division. Vulkan depth runs from zero to w.
        const auto clip = [&](float da, float db) {
            if(da < 0 && db < 0) return false;
            if(da < 0)
                a = fra::Mix(a, b, da / (da - db));
            else if(db < 0)
                b = fra::Mix(b, a, db / (db - da));
            return true;
        };
        if(!clip(a.z, b.z) || !clip(a.w - a.z, b.w - b.z) || a.w <= 0 || b.w <= 0) return;

        const auto rgba = ImGui::ColorConvertFloat4ToU32({color.x, color.y, color.z, color.w});
        ImGui::GetWindowDrawList()->AddLine(screen(a), screen(b), rgba, EditorUiScale::S(1.5f));
    }

  private:
    ImVec2 screen(fra::Vec4 p) const
    {
        return ImVec2(mOrigin.x + (p.x / p.w + 1) * mSize.x * 0.5f,
                      mOrigin.y + (p.y / p.w + 1) * mSize.y * 0.5f);
    }

    mutable std::optional<fr::Entity> mHovered;
    mutable float mClosest = 0;
    fra::Mat4 mViewProjection;
    ImVec2 mOrigin;
    ImVec2 mSize;
};
