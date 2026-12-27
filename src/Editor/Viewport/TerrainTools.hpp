#pragma once

// Terrain editing without ImGui: tools, brush strokes, undo history and picking.

#include <Frigga/Terrain/Terrain.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

namespace EditorViewport
{
    enum class TerrainTool : std::uint8_t
    {
        None, ///< Transform gizmo; the brush is off.
        Raise,
        Smooth,
        Flatten,
        SetHeight,
        Ramp,
        Stamp,
        Noise,
        Terrace,
        Erosion,
        Thermal,
        Paint,
        Holes,
        Foliage,
        Spline, ///< Edits the points of a curve; no brush stroke
    };

    struct TerrainStampImage
    {
        std::vector<float> values; ///< 0..1, row major, side x side
        std::uint32_t side = 0;
    };

    struct TerrainToolSettings
    {
        TerrainTool tool            = TerrainTool::Raise;
        float radius                = 12.0f;
        float strength              = 0.5f; ///< 0..1
        float hardness              = 0.0f;
        fra::TerrainFalloff falloff = fra::TerrainFalloff::Smooth;
        float height                = 10.0f; ///< SetHeight target
        float terraceStep           = 4.0f;
        float talus                 = 35.0f;
        float noiseFrequency        = 0.08f;
        bool noiseRidged            = false;
        std::uint32_t layer         = 1;
        std::uint32_t foliageType   = 0;
        std::uint32_t spline        = 0;
        float stampHeight           = 12.0f;
        float stampRotation         = 0.0f; ///< Degrees
    };

    /// Ray under NDC (Vulkan, top is -1) in terrain local space. `clip` is
    /// projection * view * terrain world.
    inline std::optional<fra::Ray> PickRay(const fra::Mat4 &clip, fra::Vec2 ndc)
    {
        // Freya has no determinant; a singular clip matrix inverts to non-finite values.
        const fra::Mat4 inverse = fra::Inverse(clip);
        for(int column = 0; column < 4; ++column)
        {
            const auto &v = inverse[column];
            if(!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z) ||
               !std::isfinite(v.w))
            {
                return std::nullopt;
            }
        }
        const auto a = inverse * fra::Vec4(ndc.x, ndc.y, 0.0f, 1.0f);
        const auto b = inverse * fra::Vec4(ndc.x, ndc.y, 1.0f, 1.0f);
        // Reciprocal clip W is greater on the near plane, including reverse Z.
        const auto nearPoint = a.w > b.w ? a : b;
        if(nearPoint.w <= 0 || a.w + b.w <= 0)
        {
            return std::nullopt;
        }
        const auto origin    = fra::Vec3(nearPoint) / nearPoint.w;
        const auto direction = fra::Normalize(fra::Vec3(a + b) / (a.w + b.w) - origin);
        return fra::Ray{origin, direction};
    }

    /// Point of the terrain under NDC, in terrain local space.
    inline std::optional<fra::Vec3> PickTerrain(const fra::TerrainData &data, const fra::Mat4 &clip,
                                                fra::Vec2 ndc)
    {
        const auto ray = PickRay(clip, ndc);
        if(!ray)
        {
            return std::nullopt;
        }
        const auto distance = data.Raycast(*ray);
        return distance ? std::optional(ray->At(*distance)) : std::nullopt;
    }

    /// Point under NDC on the horizontal plane at `height`, for what hangs above the terrain.
    inline std::optional<fra::Vec3> PickHeight(const fra::Mat4 &clip, fra::Vec2 ndc, float height)
    {
        const auto ray = PickRay(clip, ndc);
        if(!ray)
        {
            return std::nullopt;
        }
        const auto origin    = ray->At(0.0f);
        const auto direction = ray->At(1.0f) - origin;
        const float distance = (height - origin.y) / direction.y;
        if(!std::isfinite(distance) || distance < 0.0f)
        {
            return std::nullopt;
        }
        return ray->At(distance);
    }

    class TerrainHistory
    {
      public:
        struct Entry
        {
            fra::TerrainPatch before, after;
            /// Set when the size or sampling changed.
            std::optional<fra::TerrainData> dataBefore, dataAfter;
            std::optional<std::vector<fg::TerrainFoliageInstance>> foliageBefore, foliageAfter;
            /// Points of one curve; its parameters are not part of the history.
            std::optional<std::uint32_t> spline;
            std::vector<fra::Vec2> pointsBefore, pointsAfter;

            [[nodiscard]] std::size_t Bytes() const
            {
                std::size_t bytes = before.Bytes() + after.Bytes();
                for(const auto *data: {&dataBefore, &dataAfter})
                {
                    if(*data)
                    {
                        bytes += (*data)->Heights().size() * 13;
                    }
                }
                for(const auto *foliage: {&foliageBefore, &foliageAfter})
                {
                    if(*foliage)
                    {
                        bytes += (*foliage)->size() * sizeof(fg::TerrainFoliageInstance);
                    }
                }
                return bytes;
            }
        };

        void Clear()
        {
            mUndo.clear();
            mRedo.clear();
        }

        void Push(Entry entry)
        {
            mRedo.clear();
            mUndo.push_back(std::move(entry));
            std::size_t bytes = 0;
            for(const auto &e: mUndo)
            {
                bytes += e.Bytes();
            }
            while(mUndo.size() > 1 && (bytes > kBudget || mUndo.size() > 128))
            {
                bytes -= mUndo.front().Bytes();
                mUndo.erase(mUndo.begin());
            }
        }

        [[nodiscard]] bool CanUndo() const
        {
            return !mUndo.empty();
        }
        [[nodiscard]] bool CanRedo() const
        {
            return !mRedo.empty();
        }

        bool Undo(fg::TerrainComponent &terrain)
        {
            if(mUndo.empty())
            {
                return false;
            }
            auto entry = std::move(mUndo.back());
            mUndo.pop_back();
            Restore(terrain, entry.before, entry.dataBefore, entry.foliageBefore);
            RestorePoints(terrain, entry.spline, entry.pointsBefore);
            mRedo.push_back(std::move(entry));
            return true;
        }

        bool Redo(fg::TerrainComponent &terrain)
        {
            if(mRedo.empty())
            {
                return false;
            }
            auto entry = std::move(mRedo.back());
            mRedo.pop_back();
            Restore(terrain, entry.after, entry.dataAfter, entry.foliageAfter);
            RestorePoints(terrain, entry.spline, entry.pointsAfter);
            mUndo.push_back(std::move(entry));
            return true;
        }

      private:
        static constexpr std::size_t kBudget = 256u << 20;

        static void RestorePoints(fg::TerrainComponent &terrain,
                                  std::optional<std::uint32_t> spline,
                                  const std::vector<fra::Vec2> &points)
        {
            if(spline && *spline < terrain.splines.size())
            {
                terrain.splines[*spline].points = points;
                ++terrain.foliageRevision;
            }
        }

        static void Restore(fg::TerrainComponent &terrain, const fra::TerrainPatch &patch,
                            const std::optional<fra::TerrainData> &data,
                            const std::optional<std::vector<fg::TerrainFoliageInstance>> &foliage)
        {
            if(data)
            {
                terrain.data = *data;
            }
            else if(!patch.rect.Empty())
            {
                terrain.data.Apply(patch);
            }
            if(foliage)
            {
                terrain.foliage = *foliage;
                ++terrain.foliageRevision;
            }
        }

        std::vector<Entry> mUndo, mRedo;
    };

    /// One drag of the brush, recorded as a single history entry.
    class TerrainStroke
    {
      public:
        [[nodiscard]] bool Active() const
        {
            return mBefore.has_value();
        }

        void Begin(fg::TerrainComponent &terrain, const TerrainToolSettings &settings,
                   fra::Vec2 point, bool invert, const TerrainStampImage &stamp)
        {
            mBefore   = terrain.data;
            mFoliage  = terrain.foliage;
            mRect     = {};
            mSettings = settings;
            mInvert   = invert;
            mStart = mLast = point;
            mTarget        = terrain.data.SampleHeight(point);
            if(settings.tool == TerrainTool::Stamp && stamp.side >= 2)
            {
                mRect.Add(terrain.data.Stamp(brush(point), stamp.values, stamp.side, stamp.side,
                                             invert ? -settings.stampHeight : settings.stampHeight,
                                             settings.stampRotation * 0.01745329252f));
            }
        }

        /// Call every frame the button is held.
        void Drag(fg::TerrainComponent &terrain, fra::Vec2 point, float deltaTime)
        {
            if(!Active())
            {
                return;
            }
            const float dt = std::clamp(deltaTime, 0.0f, 0.1f);
            if(mSettings.tool == TerrainTool::Ramp || mSettings.tool == TerrainTool::Stamp)
            {
                mLast = point;
                return;
            }
            const int steps =
                std::clamp(static_cast<int>(std::ceil(fra::Distance(mLast, point) * 2.0f /
                                                      std::max(mSettings.radius, 0.1f))),
                           1, 64);
            for(int i = 1; i <= steps; ++i)
            {
                apply(terrain, fra::Mix(mLast, point, float(i) / float(steps)), dt / float(steps));
            }
            mLast = point;
        }

        void End(fg::TerrainComponent &terrain, TerrainHistory &history)
        {
            if(!Active())
            {
                return;
            }
            if(mSettings.tool == TerrainTool::Ramp && fra::Distance(mStart, mLast) > 0.5f)
            {
                mRect.Add(terrain.data.Ramp({mStart.x, mBefore->SampleHeight(mStart), mStart.y},
                                            {mLast.x, mBefore->SampleHeight(mLast), mLast.y},
                                            mSettings.radius, mSettings.hardness));
            }
            TerrainHistory::Entry entry;
            if(!mRect.Empty())
            {
                entry.before = mBefore->Capture(mRect);
                entry.after  = terrain.data.Capture(mRect);
            }
            if(mFoliage != terrain.foliage)
            {
                entry.foliageBefore = std::move(mFoliage);
                entry.foliageAfter  = terrain.foliage;
            }
            if(!mRect.Empty() || entry.foliageAfter)
            {
                history.Push(std::move(entry));
            }
            mBefore.reset();
        }

        void Cancel(fg::TerrainComponent &terrain)
        {
            if(!Active())
            {
                return;
            }
            if(!mRect.Empty())
            {
                terrain.data.Apply(mBefore->Capture(mRect));
            }
            if(mFoliage != terrain.foliage)
            {
                terrain.foliage = std::move(mFoliage);
                ++terrain.foliageRevision;
            }
            mBefore.reset();
        }

        void Drop()
        {
            mBefore.reset();
        }

        [[nodiscard]] fra::Vec2 Start() const
        {
            return mStart;
        }

      private:
        [[nodiscard]] fra::TerrainBrush brush(fra::Vec2 center) const
        {
            return {.center   = center,
                    .radius   = mSettings.radius,
                    .hardness = mSettings.hardness,
                    .falloff  = mSettings.falloff};
        }

        void apply(fg::TerrainComponent &terrain, fra::Vec2 point, float dt)
        {
            auto &data         = terrain.data;
            const auto area    = brush(point);
            const float amount = mSettings.strength;
            const float sign   = mInvert ? -1.0f : 1.0f;
            switch(mSettings.tool)
            {
            case TerrainTool::Raise:
                mRect.Add(data.Raise(area, sign * amount * 24.0f * dt));
                break;
            case TerrainTool::Smooth:
                mRect.Add(data.Smooth(area, amount * 16.0f * dt));
                break;
            case TerrainTool::Flatten:
                mRect.Add(data.Flatten(area, mTarget, amount * 10.0f * dt));
                break;
            case TerrainTool::SetHeight:
                mRect.Add(data.Flatten(area, mSettings.height, amount * 10.0f * dt));
                break;
            case TerrainTool::Noise:
                mRect.Add(data.Noise(
                    area, {.frequency = mSettings.noiseFrequency, .ridged = mSettings.noiseRidged},
                    sign * amount * 12.0f * dt));
                break;
            case TerrainTool::Terrace:
                mRect.Add(data.Terrace(area, mSettings.terraceStep, amount * 8.0f * dt));
                break;
            case TerrainTool::Erosion:
                mRect.Add(
                    data.HydraulicErosion(area, {.seed     = ++mSeed,
                                                 .droplets = static_cast<std::uint32_t>(
                                                     std::max(1.0f, amount * 12000.0f * dt))}));
                break;
            case TerrainTool::Thermal:
                mRect.Add(data.ThermalErosion(area, mSettings.talus, 1));
                break;
            case TerrainTool::Paint:
                mRect.Add(data.Paint(area, mInvert ? 0u : mSettings.layer, amount * 12.0f * dt));
                break;
            case TerrainTool::Holes:
                mRect.Add(data.SetHoles(area, !mInvert));
                break;
            case TerrainTool::Foliage:
                if(mInvert)
                {
                    fg::EraseTerrainFoliage(terrain, point, mSettings.radius);
                }
                else
                {
                    fg::ScatterTerrainFoliage(terrain, mSettings.foliageType, point,
                                              mSettings.radius, amount, ++mSeed);
                }
                break;
            default:
                break;
            }
        }

        std::optional<fra::TerrainData> mBefore;
        std::vector<fg::TerrainFoliageInstance> mFoliage;
        TerrainToolSettings mSettings;
        fra::TerrainRect mRect;
        fra::Vec2 mStart{}, mLast{};
        float mTarget       = 0.0f;
        bool mInvert        = false;
        std::uint32_t mSeed = 0;
    };

    /// Records a whole terrain operation (generate, auto paint, resize, import).
    template<typename Operation>
    void RunTerrainOperation(fg::TerrainComponent &terrain, TerrainHistory &history,
                             Operation &&operation)
    {
        const auto before  = terrain.data;
        const auto foliage = terrain.foliage;
        operation(terrain);
        TerrainHistory::Entry entry;
        if(before.Desc() != terrain.data.Desc())
        {
            entry.dataBefore = before;
            entry.dataAfter  = terrain.data;
        }
        else if(before.Revision() != terrain.data.Revision())
        {
            const auto last = before.Desc().resolution - 1;
            const fra::TerrainRect all{0, 0, last, last};
            entry.before = before.Capture(all);
            entry.after  = terrain.data.Capture(all);
        }
        if(foliage != terrain.foliage)
        {
            entry.foliageBefore = foliage;
            entry.foliageAfter  = terrain.foliage;
        }
        if(entry.dataBefore || !entry.before.rect.Empty() || entry.foliageBefore)
        {
            history.Push(std::move(entry));
        }
    }

    /// Built-in stamp shapes.
    inline TerrainStampImage MakeTerrainStamp(int shape)
    {
        constexpr std::uint32_t side = 65;
        TerrainStampImage image{.values = std::vector<float>(side * side), .side = side};
        for(std::uint32_t z = 0; z < side; ++z)
        {
            for(std::uint32_t x = 0; x < side; ++x)
            {
                const float u = 2.0f * float(x) / float(side - 1) - 1.0f;
                const float v = 2.0f * float(z) / float(side - 1) - 1.0f;
                const float d = std::sqrt(u * u + v * v);
                float value   = 0.0f;
                switch(shape)
                {
                case 0:
                    value = std::max(0.0f, 1.0f - d);
                    break; // Cone
                case 1:
                    value = std::sqrt(std::max(0.0f, 1.0f - d * d));
                    break; // Dome
                case 2:    // Crater
                    value = std::exp(-25.0f * (d - 0.65f) * (d - 0.65f)) -
                            0.45f * std::max(0.0f, 1.0f - d * d * 3.0f);
                    break;
                case 3: // Ridge
                    value =
                        std::max(0.0f, 1.0f - std::abs(v) * 2.5f) * std::max(0.0f, 1.0f - u * u);
                    break;
                default:
                    value = std::clamp((0.9f - d) / 0.3f, 0.0f, 1.0f);
                    break; // Mesa
                }
                image.values[z * side + x] = value;
            }
        }
        return image;
    }
} // namespace EditorViewport
