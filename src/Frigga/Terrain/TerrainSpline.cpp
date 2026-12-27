#include <Frigga/Terrain/Terrain.hpp>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <map>
#include <random>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        constexpr int kCurveSteps        = 24;
        constexpr std::size_t kMaxPieces = 20000; ///< Per spline
        constexpr float kMinLength       = 0.05f;
        constexpr float kDegrees         = 0.01745329252f;

        /// A polyline addressed by distance from its start.
        struct Path
        {
            std::vector<fra::Vec2> points;
            std::vector<float> distance;

            explicit Path(std::vector<fra::Vec2> line): points(std::move(line))
            {
                float total = 0.0f;
                for(std::size_t i = 0; i < points.size(); ++i)
                {
                    if(i > 0) total += fra::Distance(points[i - 1], points[i]);
                    distance.push_back(total);
                }
            }

            [[nodiscard]] float Length() const
            {
                return distance.empty() ? 0.0f : distance.back();
            }

            [[nodiscard]] std::size_t Segment(float s) const
            {
                const auto it = std::upper_bound(distance.begin(), distance.end(), s);
                const auto i  = static_cast<std::size_t>(it - distance.begin());
                return std::clamp<std::size_t>(i, 1, points.size() - 1) - 1;
            }

            [[nodiscard]] fra::Vec2 At(float s) const
            {
                const auto i      = Segment(s);
                const float range = distance[i + 1] - distance[i];
                const float t =
                    range > 1e-6f ? std::clamp((s - distance[i]) / range, 0.0f, 1.0f) : 0.0f;
                return fra::Mix(points[i], points[i + 1], t);
            }

            [[nodiscard]] fra::Vec2 Direction(float s) const
            {
                const auto i       = Segment(s);
                const auto d       = points[i + 1] - points[i];
                const float length = fra::Distance(points[i], points[i + 1]);
                return length > 1e-6f ? d / length : fra::Vec2(1.0f, 0.0f);
            }
        };

        /// Control points with coincident neighbours removed.
        std::vector<fra::Vec2> Controls(const TerrainSpline &spline)
        {
            std::vector<fra::Vec2> out;
            for(const auto &p: spline.points)
            {
                if(out.empty() || fra::Distance(out.back(), p) > 1e-3f) out.push_back(p);
            }
            if(spline.closed && out.size() > 2 && fra::Distance(out.front(), out.back()) <= 1e-3f)
            {
                out.pop_back();
            }
            return out;
        }

        /// One polyline per run that is filled on its own: the whole curve when smooth, each
        /// straight segment otherwise.
        std::vector<std::vector<fra::Vec2>> Runs(const TerrainSpline &spline)
        {
            const auto controls = Controls(spline);
            const auto count    = static_cast<int>(controls.size());
            if(count < 2) return {};
            const bool closed  = spline.closed && count > 2;
            const int segments = closed ? count : count - 1;
            const auto point   = [&](int i) {
                return controls[closed ? (i % count + count) % count : std::clamp(i, 0, count - 1)];
            };
            std::vector<std::vector<fra::Vec2>> runs;
            if(!spline.smooth)
            {
                for(int i = 0; i < segments; ++i) runs.push_back({point(i), point(i + 1)});
                return runs;
            }
            std::vector<fra::Vec2> curve{point(0)};
            for(int i = 0; i < segments; ++i)
            {
                const auto p0 = point(i - 1), p1 = point(i), p2 = point(i + 1), p3 = point(i + 2);
                for(int step = 1; step <= kCurveSteps; ++step)
                {
                    const float t  = float(step) / kCurveSteps;
                    const float t2 = t * t, t3 = t2 * t;
                    curve.push_back((p1 * 2.0f + (p2 - p0) * t +
                                     (p0 * 2.0f - p1 * 5.0f + p2 * 4.0f - p3) * t2 +
                                     (p1 * 3.0f - p0 - p2 * 3.0f + p3) * t3) *
                                    0.5f);
                }
            }
            runs.push_back(std::move(curve));
            return runs;
        }

        fra::Vec2 Right(fra::Vec2 direction)
        {
            return {-direction.y, direction.x};
        }

        /// Shifts every run sideways, mitring the corners so the runs stay joined.
        void Offset(std::vector<std::vector<fra::Vec2>> &runs, float offset, bool closed)
        {
            if(offset == 0.0f || runs.empty()) return;
            std::vector<fra::Vec2> line = runs.front();
            for(std::size_t i = 1; i < runs.size(); ++i)
            {
                line.insert(line.end(), runs[i].begin() + 1, runs[i].end());
            }
            const auto direction = [&](std::size_t a, std::size_t b) {
                return fra::Normalize(line[b] - line[a]);
            };
            std::vector<fra::Vec2> moved(line.size());
            const auto last = line.size() - 1;
            for(std::size_t i = 0; i <= last; ++i)
            {
                const auto in  = i > 0    ? direction(i - 1, i)
                                 : closed ? direction(last - 1, last)
                                          : direction(0, 1);
                const auto out = i < last ? direction(i, i + 1)
                                 : closed ? direction(0, 1)
                                          : direction(last - 1, last);
                const auto a   = Right(in);
                const auto b   = Right(out);
                const float d  = std::max(1.0f + a.x * b.x + a.y * b.y, 0.25f);
                moved[i]       = line[i] + (a + b) * (offset / d);
            }
            std::size_t k = 0;
            for(auto &run: runs)
            {
                for(auto &p: run) p = moved[k++];
                --k;
            }
        }

        /// Extent of a piece along the curve once turned by the spline's yaw.
        struct Extent
        {
            float length = 1.0f;
            float centre = 0.0f; ///< Offset of the middle from the pivot
        };

        Extent RunExtent(const TerrainPieceBounds &bounds, float yaw)
        {
            const float c = std::cos(yaw);
            const float s = std::sin(yaw);
            float low = FLT_MAX, high = -FLT_MAX;
            for(const float x: {bounds.min.x, bounds.max.x})
            {
                for(const float z: {bounds.min.z, bounds.max.z})
                {
                    const float along = c * x + s * z;
                    low               = std::min(low, along);
                    high              = std::max(high, along);
                }
            }
            return {std::max(high - low, kMinLength), (low + high) * 0.5f};
        }

        /// Height of a suspended deck, hung between the ground under the ends of the curve.
        class Deck
        {
          public:
            Deck(const TerrainComponent &terrain, const TerrainSpline &spline): mSag(spline.sag)
            {
                const auto controls = Controls(spline);
                if(controls.empty()) return;
                const bool closed = spline.closed && controls.size() > 2;
                mStart            = terrain.data.SampleHeight(controls.front());
                mEnd = terrain.data.SampleHeight(closed ? controls.front() : controls.back());
            }

            /// `t` is the fraction of the curve's length.
            [[nodiscard]] float At(float t) const
            {
                t = std::clamp(t, 0.0f, 1.0f);
                return mStart + (mEnd - mStart) * t - mSag * 4.0f * t * (1.0f - t);
            }

          private:
            float mStart = 0.0f;
            float mEnd   = 0.0f;
            float mSag   = 0.0f;
        };

        float RunsLength(const std::vector<std::vector<fra::Vec2>> &runs)
        {
            float total = 0.0f;
            for(const auto &run: runs) total += Path(run).Length();
            return total;
        }

        class Layout
        {
          public:
            Layout(const TerrainComponent &terrain, const TerrainSpline &spline,
                   const TerrainPieceMeasure &measure)
                : mTerrain(terrain), mSpline(spline), mMeasure(measure), mDeck(terrain, spline),
                  mRandom(spline.seed * 7919u + 1u)
            {
                for(const auto &piece: spline.pieces)
                {
                    if(piece.prefab.empty()) continue;
                    for(std::uint32_t i = 0; i < std::clamp(piece.repeat, 1u, 1000u); ++i)
                    {
                        mSequence.push_back(&piece.prefab);
                    }
                }
            }

            std::vector<TerrainSplinePlacement> Run()
            {
                const auto rows = std::clamp(mSpline.rows, 1u, 16u);
                for(std::uint32_t row = 0; row < rows; ++row)
                {
                    auto runs         = Runs(mSpline);
                    const bool closed = mSpline.closed && Controls(mSpline).size() > 2;
                    const float offset =
                        mSpline.offset + (float(row) - float(rows - 1) * 0.5f) * mSpline.rowSpacing;
                    Offset(runs, offset, closed);
                    mCursor = 0;
                    mLength = std::max(RunsLength(runs), kMinLength);
                    if(mSpline.mode == TerrainSplineMode::Chain)
                    {
                        chain(runs, closed);
                    }
                    else
                    {
                        spaced(runs, closed);
                    }
                }
                return std::move(mOut);
            }

          private:
            /// Height at `position`, `travelled` metres along the row.
            [[nodiscard]] float height(fra::Vec2 position, float travelled) const
            {
                return mSpline.suspended ? mDeck.At(travelled / mLength)
                                         : mTerrain.data.SampleHeight(position);
            }

            float unit()
            {
                return std::uniform_real_distribution<float>(0.0f, 1.0f)(mRandom);
            }

            float scale()
            {
                return mSpline.minScale + (mSpline.maxScale - mSpline.minScale) * unit();
            }

            const std::string &next()
            {
                const auto size = mSequence.size();
                const auto index =
                    mSpline.shuffle
                        ? std::min(static_cast<std::size_t>(unit() * float(size)), size - 1)
                        : mCursor++ % size;
                return *mSequence[index];
            }

            Extent extent(const std::string &prefab)
            {
                auto it = mExtents.find(prefab);
                if(it == mExtents.end())
                {
                    it = mExtents
                             .emplace(prefab,
                                      RunExtent(mMeasure ? mMeasure(prefab) : TerrainPieceBounds{},
                                                mSpline.yaw * kDegrees))
                             .first;
                }
                return it->second;
            }

            /// `along` scales the piece along the curve; `recentre` puts the middle of its
            /// bounds, not its pivot, on `position`.
            void place(const std::string &prefab, fra::Vec2 position, float height,
                       fra::Vec2 direction, float pitch, float uniform, float along, float recentre,
                       float extraYaw = 0.0f)
            {
                const bool unsupported = !mSpline.suspended && (!mTerrain.data.Contains(position) ||
                                                                mTerrain.data.IsHole(position));
                if(prefab.empty() || mOut.size() >= kMaxPieces || unsupported)
                {
                    return;
                }
                const fra::Vec3 y(0.0f, 1.0f, 0.0f);
                const fra::Quat heading =
                    fra::AngleAxis(std::atan2(-direction.y, direction.x) + extraYaw, y) *
                    fra::AngleAxis(pitch, fra::Vec3(0.0f, 0.0f, 1.0f));
                fra::Mat4 matrix =
                    fra::Translate(fra::Mat4(1.0f),
                                   {position.x, height - mSpline.sink * uniform, position.y}) *
                    fra::ToMat4(heading) *
                    fra::Scale(fra::Mat4(1.0f), fra::Vec3(uniform * along, uniform, uniform)) *
                    fra::Translate(fra::Mat4(1.0f), {-recentre, 0.0f, 0.0f}) *
                    fra::ToMat4(fra::AngleAxis(mSpline.yaw * kDegrees, y));
                mOut.push_back({.prefab = prefab, .matrix = matrix});
            }

            void post(const std::string &prefab, fra::Vec2 position, float travelled,
                      fra::Vec2 direction)
            {
                place(prefab, position, height(position, travelled), direction, 0.0f, 1.0f, 1.0f,
                      0.0f);
            }

            struct Slot
            {
                const std::string *prefab;
                float uniform;
                Extent extent;
            };

            void chain(const std::vector<std::vector<fra::Vec2>> &runs, bool closed)
            {
                float passed = 0.0f; ///< Length of the runs before this one
                for(std::size_t r = 0; r < runs.size(); ++r)
                {
                    const Path path(runs[r]);
                    const float runStart = passed;
                    passed += path.Length();
                    const float begin = !closed && r == 0 ? mSpline.startMargin : 0.0f;
                    const float end  = path.Length() -
                                       (!closed && r + 1 == runs.size() ? mSpline.endMargin : 0.0f);
                    const float room = end - begin;
                    if(room < kMinLength) continue;

                    std::vector<Slot> slots;
                    float total     = 0.0f; ///< Pieces without gaps
                    const float gap = std::max(mSpline.gap, 0.0f);
                    while(!mSequence.empty() && slots.size() < kMaxPieces)
                    {
                        const auto cursor  = mCursor;
                        const auto &prefab = next();
                        const float size   = std::max(scale(), 0.01f);
                        const Extent e     = extent(prefab);
                        const float length = e.length * size;
                        const float used   = total + gap * float(slots.size());
                        // Stretching keeps the last piece when more than half of it fits.
                        const bool fits = mSpline.stretch
                                              ? slots.empty() || used + length * 0.5f <= room
                                              : used + length <= room + 1e-3f;
                        if(!fits)
                        {
                            mCursor = cursor;
                            break;
                        }
                        slots.push_back({&prefab, size, e});
                        total += length;
                    }

                    const float gaps   = slots.empty() ? 0.0f : gap * float(slots.size() - 1);
                    const float factor = mSpline.stretch && total > 0.0f
                                             ? std::max((room - gaps) / total, 0.01f)
                                             : 1.0f;
                    float s            = begin;
                    for(std::size_t i = 0; i < slots.size(); ++i)
                    {
                        const auto &slot    = slots[i];
                        const float nominal = slot.extent.length * slot.uniform;
                        const auto a        = path.At(s);
                        const auto b        = path.At(s + nominal * factor);
                        const bool first    = r == 0 && i == 0 && !closed;
                        post(first && !mSpline.startCap.empty() ? mSpline.startCap : mSpline.post,
                             a, runStart + s, path.Direction(s + 1e-3f));
                        const float from = runStart + s;
                        const float to   = from + nominal * factor;
                        s += nominal * factor + gap;

                        const float ha   = height(a, from);
                        const float hb   = height(b, to);
                        const float flat = fra::Distance(a, b);
                        if(flat < 1e-4f) continue;
                        const float rise  = mSpline.followSlope ? hb - ha : 0.0f;
                        const float chord = std::sqrt(flat * flat + rise * rise);
                        const auto middle = (a + b) * 0.5f;
                        place(*slot.prefab, middle,
                              mSpline.followSlope ? (ha + hb) * 0.5f
                                                  : height(middle, (from + to) * 0.5f),
                              (b - a) / flat, std::atan2(rise, flat), slot.uniform,
                              mSpline.stretch ? chord / nominal : 1.0f, slot.extent.centre);
                    }

                    // Closing post of an open curve; every other joint is the start of a piece.
                    if(!closed && r + 1 == runs.size())
                    {
                        const float last = slots.empty() || mSpline.stretch ? end : s - gap;
                        post(!mSpline.endCap.empty() ? mSpline.endCap : mSpline.post, path.At(last),
                             runStart + last, path.Direction(last - 1e-3f));
                    }
                    // A run that stops short of its corner still needs its last post.
                    else if(!mSpline.stretch && !slots.empty() && path.Length() - (s - gap) > 0.01f)
                    {
                        post(mSpline.post, path.At(s - gap), runStart + s - gap,
                             path.Direction(s - gap - 1e-3f));
                    }
                }
            }

            void spaced(const std::vector<std::vector<fra::Vec2>> &runs, bool closed)
            {
                if(mSequence.empty() || runs.empty()) return;
                // Spacing runs over the corners, so the runs are one path.
                std::vector<fra::Vec2> line = runs.front();
                for(std::size_t i = 1; i < runs.size(); ++i)
                {
                    line.insert(line.end(), runs[i].begin() + 1, runs[i].end());
                }
                const Path path(std::move(line));
                const float begin = closed ? 0.0f : mSpline.startMargin;
                const float room  = path.Length() - begin - (closed ? 0.0f : mSpline.endMargin);
                if(room < 0.0f) return;
                float step = std::max(mSpline.spacing, kMinLength);
                auto count = static_cast<std::size_t>(room / step + 1e-3f);
                if(mSpline.stretch)
                {
                    count = static_cast<std::size_t>(std::max(1.0f, std::round(room / step)));
                    step  = room / float(count);
                }
                // An open curve has a piece on both ends.
                count = std::min(closed ? std::max<std::size_t>(count, 1) : count + 1, kMaxPieces);
                for(std::size_t i = 0; i < count; ++i)
                {
                    const float s        = begin + step * float(i);
                    const auto direction = path.Direction(s);
                    const float along    = (unit() * 2.0f - 1.0f) * mSpline.jitter;
                    const float side     = (unit() * 2.0f - 1.0f) * mSpline.jitter;
                    const float turn     = (unit() * 2.0f - 1.0f) * mSpline.yawJitter * kDegrees;
                    const float size     = scale();
                    const auto p         = path.At(s) + direction * along + Right(direction) * side;
                    place(next(), p, height(p, s + along), direction, 0.0f, size, 1.0f, 0.0f,
                          turn);
                }
            }

            const TerrainComponent &mTerrain;
            const TerrainSpline &mSpline;
            const TerrainPieceMeasure &mMeasure;
            Deck mDeck;
            float mLength = 1.0f; ///< Of the current row
            std::minstd_rand mRandom;
            std::vector<const std::string *> mSequence;
            std::map<std::string, Extent> mExtents;
            std::vector<TerrainSplinePlacement> mOut;
            std::size_t mCursor = 0;
        };
    } // namespace

    std::vector<fra::Vec2> SampleTerrainSpline(const TerrainSpline &spline)
    {
        std::vector<fra::Vec2> line;
        for(const auto &run: Runs(spline))
        {
            line.insert(line.end(), run.begin() + (line.empty() ? 0 : 1), run.end());
        }
        return line;
    }

    std::vector<fra::Vec3> SampleTerrainSplinePath(const TerrainComponent &terrain,
                                                   const TerrainSpline &spline)
    {
        const auto line = SampleTerrainSpline(spline);
        if(line.empty()) return {};
        const Deck deck(terrain, spline);
        const Path path(line);
        const float length = std::max(path.Length(), kMinLength);
        std::vector<fra::Vec3> out;
        const auto add = [&](fra::Vec2 p, float travelled) {
            const float y = spline.suspended ? deck.At(travelled / length) - spline.sink
                                             : terrain.data.SampleHeight(p);
            out.emplace_back(p.x, y, p.y);
        };
        add(line.front(), 0.0f);
        for(std::size_t i = 0; i + 1 < line.size(); ++i)
        {
            const float span = path.distance[i + 1] - path.distance[i];
            const int steps  = std::clamp(static_cast<int>(std::ceil(span)), 1, 64);
            for(int step = 1; step <= steps; ++step)
            {
                const float t = float(step) / float(steps);
                add(fra::Mix(line[i], line[i + 1], t), path.distance[i] + span * t);
            }
        }
        return out;
    }

    std::vector<TerrainSplinePlacement> LayoutTerrainSpline(const TerrainComponent &terrain,
                                                            const TerrainSpline &spline,
                                                            const TerrainPieceMeasure &measure)
    {
        return Layout(terrain, spline, measure).Run();
    }
} // namespace FRIGGA_NAMESPACE
