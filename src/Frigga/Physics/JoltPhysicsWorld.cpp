#include <Frigga/Physics/JoltPhysicsWorld.hpp>

#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/ConeConstraint.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <atomic>
#include <string_view>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <iterator>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <Freya/Math/Math.hpp>

JPH_SUPPRESS_WARNINGS

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        constexpr unsigned kMaxBodies             = 65536;
        constexpr unsigned kMaxBodyPairs          = 65536;
        constexpr unsigned kMaxContactConstraints = 20480;
        constexpr unsigned kLayerCount            = 16;
        constexpr float    kFixedDeltaTime        = 1.0f / 60.0f;

        void TraceImpl(const char *fmt, ...)
        {
            char buffer[1024];
            va_list args;
            va_start(args, fmt);
            std::vsnprintf(buffer, sizeof(buffer), fmt, args);
            va_end(args);
            std::cerr << "[Jolt] " << buffer << '\n';
        }

#ifdef JPH_ENABLE_ASSERTS
        bool AssertFailedImpl(const char *expression, const char *message, const char *file,
                              unsigned line)
        {
            // Not a broken invariant: busy worker threads left finished jobs queued and the
            // pool ran out. JobSystemThreadPool sleeps and retries, which lets them drain, so
            // only report it (once; it repeats while the pool stays full).
            if(message != nullptr && std::string_view(message) == "No jobs available!")
            {
                static std::atomic_flag reported;
                if(!reported.test_and_set())
                {
                    std::cerr << "[Jolt] Job pool exhausted: the physics worker threads are "
                                 "starved and the step is waiting for them\n";
                }
                return false;
            }
            std::cerr << "[Jolt Assert] " << file << ':' << line << " (" << expression << ") "
                      << (message != nullptr ? message : "") << '\n';
            return true;
        }
#endif

        namespace BroadPhaseLayers
        {
            constexpr JPH::BroadPhaseLayer NonMoving {0};
            constexpr JPH::BroadPhaseLayer Moving {1};
            constexpr unsigned             NumLayers = 2;
        } // namespace BroadPhaseLayers

        class BPLayerInterfaceImpl final: public JPH::BroadPhaseLayerInterface
        {
          public:
            explicit BPLayerInterfaceImpl(const std::array<bool, kLayerCount> &layerIsMoving)
                : mLayerIsMoving(layerIsMoving)
            {
            }

            [[nodiscard]] unsigned GetNumBroadPhaseLayers() const override
            {
                return BroadPhaseLayers::NumLayers;
            }

            [[nodiscard]] JPH::BroadPhaseLayer GetBroadPhaseLayer(
                JPH::ObjectLayer layer) const override
            {
                const bool moving = layer < kLayerCount && mLayerIsMoving[layer];
                return moving ? BroadPhaseLayers::Moving : BroadPhaseLayers::NonMoving;
            }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
            [[nodiscard]] const char *GetBroadPhaseLayerName(
                JPH::BroadPhaseLayer layer) const override
            {
                switch((JPH::BroadPhaseLayer::Type)layer)
                {
                case(JPH::BroadPhaseLayer::Type)BroadPhaseLayers::NonMoving:
                    return "NON_MOVING";
                case(JPH::BroadPhaseLayer::Type)BroadPhaseLayers::Moving:
                    return "MOVING";
                default:
                    return "INVALID";
                }
            }
#endif

          private:
            const std::array<bool, kLayerCount> &mLayerIsMoving;
        };

        class ObjectVsBroadPhaseLayerFilterImpl final: public JPH::ObjectVsBroadPhaseLayerFilter
        {
          public:
            explicit ObjectVsBroadPhaseLayerFilterImpl(
                const std::array<bool, kLayerCount> &layerIsMoving)
                : mLayerIsMoving(layerIsMoving)
            {
            }

            [[nodiscard]] bool ShouldCollide(JPH::ObjectLayer layer,
                                             JPH::BroadPhaseLayer broadPhase) const override
            {
                const bool moving = layer < kLayerCount ? mLayerIsMoving[layer] : true;
                if(moving)
                {
                    return true;
                }
                return broadPhase == BroadPhaseLayers::Moving;
            }

          private:
            const std::array<bool, kLayerCount> &mLayerIsMoving;
        };

        class ObjectLayerPairFilterImpl final: public JPH::ObjectLayerPairFilter
        {
          public:
            explicit ObjectLayerPairFilterImpl(const std::array<std::uint16_t, kLayerCount> &masks)
                : mMasks(masks)
            {
            }

            [[nodiscard]] bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override
            {
                if(a >= kLayerCount || b >= kLayerCount)
                {
                    return false;
                }
                return (mMasks[a] & (1u << b)) != 0 && (mMasks[b] & (1u << a)) != 0;
            }

          private:
            const std::array<std::uint16_t, kLayerCount> &mMasks;
        };

        class MaskObjectLayerFilter final: public JPH::ObjectLayerFilter
        {
          public:
            explicit MaskObjectLayerFilter(std::uint16_t mask): mMask(mask)
            {
            }

            [[nodiscard]] bool ShouldCollide(JPH::ObjectLayer layer) const override
            {
                if(layer >= kLayerCount)
                {
                    return false;
                }
                return (mMask & (1u << layer)) != 0;
            }

          private:
            std::uint16_t mMask;
        };

        class AcceptAllBroadPhaseLayerFilter final: public JPH::BroadPhaseLayerFilter
        {
          public:
            [[nodiscard]] bool ShouldCollide(JPH::BroadPhaseLayer) const override
            {
                return true;
            }
        };

        class IgnoreEntityBodyFilter final: public JPH::BodyFilter
        {
          public:
            explicit IgnoreEntityBodyFilter(std::uint64_t ignoreEntity)
                : mIgnoreEntity(ignoreEntity)
            {
            }

            [[nodiscard]] bool ShouldCollideLocked(const JPH::Body &body) const override
            {
                if(mIgnoreEntity == 0)
                {
                    return true;
                }
                return body.GetUserData() != mIgnoreEntity;
            }

          private:
            std::uint64_t mIgnoreEntity;
        };

        JPH::EMotionType ToJoltMotion(BodyMotionType motion)
        {
            switch(motion)
            {
            case BodyMotionType::Static:
                return JPH::EMotionType::Static;
            case BodyMotionType::Kinematic:
                return JPH::EMotionType::Kinematic;
            case BodyMotionType::Dynamic:
                return JPH::EMotionType::Dynamic;
            }
            return JPH::EMotionType::Dynamic;
        }

        [[nodiscard]] std::pair<std::uint64_t, std::uint64_t> SortedEntityPair(std::uint64_t a,
                                                                               std::uint64_t b)
        {
            return a <= b ? std::pair {a, b} : std::pair {b, a};
        }

        struct EntityPairHash
        {
            std::size_t operator()(const std::pair<std::uint64_t, std::uint64_t> &p) const noexcept
            {
                const auto h1 = std::hash<std::uint64_t> {}(p.first);
                const auto h2 = std::hash<std::uint64_t> {}(p.second);
                return h1 ^ (h2 + 0x9e3779b97f4a7c15ull + (h1 << 6) + (h1 >> 2));
            }
        };

        [[nodiscard]] std::uint64_t PackBodyPair(JPH::BodyID a, JPH::BodyID b)
        {
            std::uint64_t lo = a.GetIndexAndSequenceNumber();
            std::uint64_t hi = b.GetIndexAndSequenceNumber();
            if(lo > hi)
            {
                std::swap(lo, hi);
            }
            return (hi << 32) | lo;
        }

        std::once_flag gJoltInitOnce;

        void EnsureJoltInitialized()
        {
            std::call_once(gJoltInitOnce, [] {
                JPH::RegisterDefaultAllocator();
                JPH::Trace = TraceImpl;
                JPH_IF_ENABLE_ASSERTS(JPH::AssertFailed = AssertFailedImpl;)
                JPH::Factory::sInstance = new JPH::Factory();
                JPH::RegisterTypes();
            });
        }

        struct BodyPoseSample
        {
            fra::Vec3 prevPosition {0.0f};
            fra::Vec3 currPosition {0.0f};
            fra::Quat prevRotation {0.0f, 0.0f, 0.0f, 1.0f};
            fra::Quat currRotation {0.0f, 0.0f, 0.0f, 1.0f};
        };

        struct ActiveTriggerContact
        {
            std::uint64_t sensorEntity = 0;
            std::uint64_t otherEntity  = 0;
        };

        template <typename VecT>
        [[nodiscard]] fra::Vec3 ToFraVec(const VecT &v)
        {
            return {static_cast<float>(v.GetX()), static_cast<float>(v.GetY()),
                    static_cast<float>(v.GetZ())};
        }

        [[nodiscard]] fra::Quat ToFraQuat(JPH::QuatArg q)
        {
            return {q.GetX(), q.GetY(), q.GetZ(), q.GetW()};
        }

        void HashFloatBits(std::uint64_t &hash, float value)
        {
            const auto bits = std::bit_cast<std::uint32_t>(value);
            const auto *bytes = reinterpret_cast<const unsigned char *>(&bits);
            for(std::size_t i = 0; i < sizeof(bits); ++i)
            {
                hash ^= bytes[i];
                hash *= 1099511628211ull;
            }
        }

        /// Content key for the convex-hull cache: point count + scaled-relevant
        /// inputs (raw points and body scale; the hull is cooked from scaled points).
        [[nodiscard]] std::uint64_t HashHullPoints(const std::vector<fra::Vec3> &points,
                                                  const fra::Vec3 &scale)
        {
            std::uint64_t hash = 14695981039346656037ull;
            const auto count   = static_cast<std::uint64_t>(points.size());
            const auto *countBytes = reinterpret_cast<const unsigned char *>(&count);
            for(std::size_t i = 0; i < sizeof(count); ++i)
            {
                hash ^= countBytes[i];
                hash *= 1099511628211ull;
            }
            for(const auto &p : points)
            {
                HashFloatBits(hash, p.x);
                HashFloatBits(hash, p.y);
                HashFloatBits(hash, p.z);
            }
            HashFloatBits(hash, scale.x);
            HashFloatBits(hash, scale.y);
            HashFloatBits(hash, scale.z);
            return hash;
        }

        /// Exact-match query-shape cache (per thread): character ground probes and
        /// repeated casts reuse the same radii, so skip the `new Shape` per query.
        /// Ref-counted return; no behavior change (parameters must match exactly).
        [[nodiscard]] JPH::RefConst<JPH::Shape> SharedSphereShape(float radius)
        {
            thread_local JPH::RefConst<JPH::Shape> tShape;
            thread_local float tRadius = -1.0f;
            const float r              = std::max(radius, 0.001f);
            if(tShape.GetPtr() == nullptr || tRadius != r)
            {
                tShape  = new JPH::SphereShape(r);
                tRadius = r;
            }
            return tShape;
        }

        [[nodiscard]] JPH::RefConst<JPH::Shape> SharedCapsuleShape(float radius, float height)
        {
            thread_local JPH::RefConst<JPH::Shape> tShape;
            thread_local float tRadius     = -1.0f;
            thread_local float tHalfHeight = -1.0f;
            const float r                  = std::max(radius, 0.001f);
            const float halfHeight         = std::max(0.5f * height, 0.001f);
            if(tShape.GetPtr() == nullptr || tRadius != r || tHalfHeight != halfHeight)
            {
                tShape      = new JPH::CapsuleShape(halfHeight, r);
                tRadius     = r;
                tHalfHeight = halfHeight;
            }
            return tShape;
        }

        [[nodiscard]] JPH::RefConst<JPH::Shape> SharedBoxShape(const fra::Vec3 &halfExtents)
        {
            thread_local JPH::RefConst<JPH::Shape> tShape;
            thread_local fra::Vec3 tHalf {-1.0f, -1.0f, -1.0f};
            const JPH::Vec3 half {std::max(halfExtents.x, 0.001f),
                                  std::max(halfExtents.y, 0.001f),
                                  std::max(halfExtents.z, 0.001f)};
            if(tShape.GetPtr() == nullptr || tHalf.x != half.GetX() || tHalf.y != half.GetY() ||
               tHalf.z != half.GetZ())
            {
                tShape = new JPH::BoxShape(half);
                tHalf  = {half.GetX(), half.GetY(), half.GetZ()};
            }
            return tShape;
        }
    } // namespace

    struct JoltPhysicsWorld::Impl
    {
        struct WorldContactListener final: public JPH::ContactListener
        {
            Impl *owner = nullptr;

            void OnContactAdded(const JPH::Body &body1, const JPH::Body &body2,
                                const JPH::ContactManifold &manifold,
                                JPH::ContactSettings &) override
            {
                if(owner != nullptr)
                {
                    owner->HandleBodyContact(body1, body2, manifold, TriggerEventType::Enter, true);
                }
            }

            void OnContactPersisted(const JPH::Body &body1, const JPH::Body &body2,
                                    const JPH::ContactManifold &manifold,
                                    JPH::ContactSettings &) override
            {
                if(owner != nullptr)
                {
                    owner->HandleBodyContact(body1, body2, manifold, TriggerEventType::Stay, false);
                }
            }

            void OnContactRemoved(const JPH::SubShapeIDPair &pair) override
            {
                if(owner != nullptr)
                {
                    owner->HandleBodyContactRemoved(pair);
                }
            }
        };

        Impl()
            : tempAllocator(64 * 1024 * 1024),
              jobSystem(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers,
                        static_cast<int>(std::max(1u, std::thread::hardware_concurrency()) - 1)),
              broadPhase(layerIsMoving), objectVsBroadphase(layerIsMoving),
              objectVsObject(layerMasks)
        {
            layerMasks.fill(0);
            layerIsMoving.fill(false);
            layerBodyCount.fill(0);

            physicsSystem.Init(kMaxBodies, 0, kMaxBodyPairs, kMaxContactConstraints, broadPhase,
                               objectVsBroadphase, objectVsObject);
            physicsSystem.SetGravity(JPH::Vec3(0.0f, -9.81f, 0.0f));

            contactListener.owner = this;
            physicsSystem.SetContactListener(&contactListener);

            WarmUpSharedMutexes();
        }

        /// MinGW's std::shared_mutex wraps a statically initialized winpthreads rwlock that is
        /// created lazily on first use, and that lazy init is not thread-safe: when several
        /// threads hit a fresh rwlock at once, some get EINVAL (abort under _GLIBCXX_ASSERTIONS,
        /// a silently unheld lock otherwise). Touch every Jolt SharedMutex once from this
        /// thread so parallel ECS systems (EachAsync) never race on the first lock.
        void WarmUpSharedMutexes()
        {
            // Body mutex array (BodyInterface / BodyLock*).
            const JPH::BodyLockInterface &bodyLocks = physicsSystem.GetBodyLockInterface();
            const auto allBodies                    = bodyLocks.GetAllBodiesMutexMask();
            bodyLocks.LockWrite(allBodies);
            bodyLocks.UnlockWrite(allBodies);

            // Broad phase: Optimize takes mUpdateMutex and mQueryLocks[idx ^ 1] (FrameSync);
            // a query takes mQueryLocks[idx]. An empty tree does not flip idx.
            physicsSystem.OptimizeBroadPhase();
            JPH::RayCastResult hit;
            (void)physicsSystem.GetNarrowPhaseQuery().CastRay(
                JPH::RRayCast{JPH::RVec3::sZero(), JPH::Vec3(0.0f, -1.0f, 0.0f)}, hit);
        }

        ~Impl()
        {
            physicsSystem.SetContactListener(nullptr);
        }

        void NoteLayer(std::uint8_t collisionLayer, std::uint16_t collideWithLayers, bool moving)
        {
            const auto layer = static_cast<JPH::ObjectLayer>(
                std::min<std::uint8_t>(collisionLayer, kLayerCount - 1));
            if(layerBodyCount[layer] == 0)
            {
                layerMasks[layer] = collideWithLayers;
            }
            else
            {
                layerMasks[layer] |= collideWithLayers;
            }
            ++layerBodyCount[layer];
            layerIsMoving[layer] = layerIsMoving[layer] || moving;
        }

        void HandleBodyContact(const JPH::Body &body1, const JPH::Body &body2,
                               const JPH::ContactManifold &manifold, TriggerEventType triggerType,
                               bool isAdded)
        {
            const auto entity1 = static_cast<std::uint64_t>(body1.GetUserData());
            const auto entity2 = static_cast<std::uint64_t>(body2.GetUserData());
            if(entity1 == 0 || entity2 == 0)
            {
                return;
            }

            const fra::Vec3 point =
                manifold.mRelativeContactPointsOn1.empty()
                    ? ToFraVec(manifold.mBaseOffset)
                    : ToFraVec(manifold.GetWorldSpaceContactPointOn1(0));
            const fra::Vec3 normal = ToFraVec(manifold.mWorldSpaceNormal);
            const float     pen    = manifold.mPenetrationDepth;

            std::lock_guard lock(eventMutex);

            if(body1.IsSensor() || body2.IsSensor())
            {
                const std::uint64_t sensorEntity = body1.IsSensor() ? entity1 : entity2;
                const std::uint64_t otherEntity  = body1.IsSensor() ? entity2 : entity1;
                const auto          key = PackBodyPair(body1.GetID(), body2.GetID());

                if(isAdded)
                {
                    activeTriggers[key] = ActiveTriggerContact {sensorEntity, otherEntity};
                }

                pendingTriggers.push_back(TriggerEvent {
                    .type         = triggerType,
                    .sensorEntity = sensorEntity,
                    .otherEntity  = otherEntity,
                });
                return;
            }

            const auto pairKey = SortedEntityPair(entity1, entity2);
            if(!contactDedupe.insert(pairKey).second)
            {
                return;
            }

            pendingContacts.push_back(PhysicsContactEvent {
                .kind        = PhysicsContactKind::BodyBody,
                .entityA     = pairKey.first,
                .entityB     = pairKey.second,
                .point       = point,
                .normal      = normal,
                .penetration = pen,
            });
        }

        void HandleBodyContactRemoved(const JPH::SubShapeIDPair &pair)
        {
            const auto key = PackBodyPair(pair.GetBody1ID(), pair.GetBody2ID());

            std::lock_guard lock(eventMutex);
            const auto      it = activeTriggers.find(key);
            if(it == activeTriggers.end())
            {
                return;
            }

            pendingTriggers.push_back(TriggerEvent {
                .type         = TriggerEventType::Exit,
                .sensorEntity = it->second.sensorEntity,
                .otherEntity  = it->second.otherEntity,
            });
            activeTriggers.erase(it);
        }

        JPH::TempAllocatorImpl tempAllocator;
        JPH::JobSystemThreadPool jobSystem;
        std::array<bool, kLayerCount> layerIsMoving {};
        std::array<std::uint16_t, kLayerCount> layerMasks {};
        std::array<std::uint16_t, kLayerCount> layerBodyCount {};
        BPLayerInterfaceImpl broadPhase;
        ObjectVsBroadPhaseLayerFilterImpl objectVsBroadphase;
        ObjectLayerPairFilterImpl objectVsObject;
        JPH::PhysicsSystem physicsSystem;
        WorldContactListener contactListener;

        float accumulator         = 0.0f;
        float interpolationAlpha  = 0.0f;

        std::unordered_map<std::uint32_t, BodyPoseSample> bodyPoses;
        struct Joint
        {
            JPH::Ref<JPH::Constraint> constraint;
            /// Handle ids of the connected bodies (bodyB is invalid for world attachments).
            std::uint32_t bodyA = PhysicsBodyHandle::InvalidId;
            std::uint32_t bodyB = PhysicsBodyHandle::InvalidId;
            PhysicsJointType type = PhysicsJointType::Fixed;
        };
        std::unordered_map<std::uint32_t, Joint> joints;

        std::mutex eventMutex;
        std::unordered_set<std::pair<std::uint64_t, std::uint64_t>, EntityPairHash> contactDedupe;
        std::unordered_map<std::uint64_t, ActiveTriggerContact> activeTriggers;
        std::vector<TriggerEvent> pendingTriggers;
        std::vector<TriggerEvent> readyTriggers;
        std::vector<PhysicsContactEvent> pendingContacts;
        std::vector<PhysicsContactEvent> readyContacts;

        /// Cooked convex hulls keyed by HashHullPoints (points + scale). Hulls from
        /// the same primitive type share entries instead of re-cooking per body.
        /// Guarded separately from eventMutex (different threads/timing).
        std::mutex convexMutex;
        std::unordered_map<std::uint64_t, JPH::RefConst<JPH::Shape>> convexCache;

        std::uint32_t nextJointId = 1;
    };

    JoltPhysicsWorld::JoltPhysicsWorld()
    {
        EnsureJoltInitialized();
        mImpl = std::make_unique<Impl>();
    }

    namespace
    {
        /// Jolt rejects a hull whose 256-vertex limit leaves points further out than the
        /// tolerance, which dense meshes hit: relax it until the hull fits.
        JPH::RefConst<JPH::ConvexHullShape> CookUnitHull(const JPH::Array<JPH::Vec3> &points)
        {
            for(float tolerance = 1.0e-4f; tolerance < 0.1f; tolerance *= 2.0f)
            {
                JPH::ConvexHullShapeSettings settings(points);
                settings.SetEmbedded();
                settings.mHullTolerance = tolerance;
                const JPH::ShapeSettings::ShapeResult result = settings.Create();
                if(!result.HasError())
                {
                    return static_cast<const JPH::ConvexHullShape *>(result.Get().GetPtr());
                }
            }
            return {};
        }
    } // namespace

    ConvexHull JoltPhysicsWorld::BuildConvexHull(std::span<const fra::Vec3> points)
    {
        using namespace JPH;

        if(points.size() < 3)
        {
            return {};
        }
        EnsureJoltInitialized();

        fra::Vec3 minP = points[0];
        fra::Vec3 maxP = points[0];
        for(const auto &p: points)
        {
            minP = fra::Min(minP, p);
            maxP = fra::Max(maxP, p);
        }
        const fra::Vec3 center = 0.5f * (minP + maxP);
        const fra::Vec3 size   = maxP - minP;
        const float extent     = std::max({size.x, size.y, size.z});
        if(!(extent > 0.0f) || !std::isfinite(extent))
        {
            return {};
        }

        // Jolt's tolerances are absolute: cook at unit size so model units do not matter.
        Array<Vec3> unit;
        unit.reserve(points.size());
        for(const auto &p: points)
        {
            const fra::Vec3 u = (p - center) / extent;
            unit.push_back(Vec3(u.x, u.y, u.z));
        }

        // Plane of the two directions that span the most area, to detect flat clouds.
        const auto farthest = [&](auto &&distance) {
            return *std::max_element(unit.begin(), unit.end(), [&](const Vec3 &a, const Vec3 &b) {
                return distance(a) < distance(b);
            });
        };
        const Vec3 a = farthest([&](const Vec3 &p) { return (p - unit[0]).LengthSq(); });
        const Vec3 b = farthest(
            [&](const Vec3 &p) { return (a - unit[0]).Cross(p - unit[0]).LengthSq(); });
        Vec3 normal = (a - unit[0]).Cross(b - unit[0]);
        if(normal.Length() < 1.0e-4f)
        {
            return {};
        }
        normal            = normal.Normalized();
        const Vec3 offset = farthest(
            [&](const Vec3 &p) { return std::abs(normal.Dot(p - unit[0])); });
        // Relative to the largest side. Thin slabs (the Plane primitive is 0.002) keep their size.
        constexpr float kFlatThreshold = 1.0e-3f;
        constexpr float kFlatThickness = 0.01f;
        if(std::abs(normal.Dot(offset - unit[0])) < kFlatThreshold)
        {
            const std::size_t count = unit.size();
            for(std::size_t i = 0; i < count; ++i)
            {
                // Flatten first, so both sides of the slab are exactly planar.
                const Vec3 p = unit[i] - normal.Dot(unit[i] - unit[0]) * normal;
                unit[i]      = p - 0.5f * kFlatThickness * normal;
                unit.push_back(p + 0.5f * kFlatThickness * normal);
            }
        }

        const auto shape = CookUnitHull(unit);
        if(shape == nullptr)
        {
            return {};
        }

        ConvexHull hull;
        // Jolt stores hull points relative to the center of mass.
        const Vec3 centerOfMass = shape->GetCenterOfMass();
        hull.points.reserve(shape->GetNumPoints());
        for(uint i = 0; i < shape->GetNumPoints(); ++i)
        {
            const Vec3 p = shape->GetPoint(i) + centerOfMass;
            hull.points.push_back(center + extent * fra::Vec3 {p.GetX(), p.GetY(), p.GetZ()});
        }

        std::vector<uint> face;
        for(uint f = 0; f < shape->GetNumFaces(); ++f)
        {
            face.resize(shape->GetNumVerticesInFace(f));
            shape->GetFaceVertices(f, static_cast<uint>(face.size()), face.data());
            for(std::size_t i = 0; i < face.size(); ++i)
            {
                const uint from = face[i];
                const uint to   = face[(i + 1) % face.size()];
                // The two faces sharing an edge wind it in opposite directions: keep one.
                if(from < to)
                {
                    hull.edges.emplace_back(hull.points[from], hull.points[to]);
                }
            }
        }
        return hull;
    }

    JoltPhysicsWorld::~JoltPhysicsWorld()
    {
        Clear();
        mImpl.reset();
    }

    void JoltPhysicsWorld::Clear()
    {
        for(auto &[id, joint]: mImpl->joints)
        {
            if(joint.constraint != nullptr)
            {
                mImpl->physicsSystem.RemoveConstraint(joint.constraint);
            }
        }
        mImpl->joints.clear();

        {
            std::lock_guard lock(mImpl->eventMutex);
            mImpl->pendingTriggers.clear();
            mImpl->readyTriggers.clear();
            mImpl->pendingContacts.clear();
            mImpl->readyContacts.clear();
            mImpl->contactDedupe.clear();
            mImpl->activeTriggers.clear();
        }

        mImpl->bodyPoses.clear();

        {
            std::lock_guard lock(mImpl->convexMutex);
            mImpl->convexCache.clear();
        }

        auto &bodyInterface = mImpl->physicsSystem.GetBodyInterface();
        thread_local JPH::BodyIDVector tBodies;
        tBodies.clear();
        mImpl->physicsSystem.GetBodies(tBodies);
        for(const JPH::BodyID id : tBodies)
        {
            bodyInterface.RemoveBody(id);
            bodyInterface.DestroyBody(id);
        }

        mImpl->layerMasks.fill(0);
        mImpl->layerIsMoving.fill(false);
        mImpl->layerBodyCount.fill(0);
        mImpl->accumulator        = 0.0f;
        mImpl->interpolationAlpha = 0.0f;
        mImpl->nextJointId        = 1;
    }

    void JoltPhysicsWorld::OptimizeBroadPhase()
    {
        mImpl->physicsSystem.OptimizeBroadPhase();
    }

    float JoltPhysicsWorld::GetFixedDeltaTime() const
    {
        return kFixedDeltaTime;
    }

    float JoltPhysicsWorld::GetInterpolationAlpha() const
    {
        return mImpl->interpolationAlpha;
    }

    void JoltPhysicsWorld::updateBodyInterpolationSamples()
    {
        auto &bodyInterface = mImpl->physicsSystem.GetBodyInterface();
        thread_local JPH::BodyIDVector tBodies;
        tBodies.clear();
        mImpl->physicsSystem.GetBodies(tBodies);

        for(const JPH::BodyID id : tBodies)
        {
            if(!bodyInterface.IsAdded(id))
            {
                continue;
            }

            JPH::RVec3 pos;
            JPH::Quat  rot;
            bodyInterface.GetPositionAndRotation(id, pos, rot);

            const auto key = id.GetIndexAndSequenceNumber();
            auto       it  = mImpl->bodyPoses.find(key);
            if(it == mImpl->bodyPoses.end())
            {
                BodyPoseSample sample;
                sample.prevPosition = ToFraVec(pos);
                sample.currPosition = sample.prevPosition;
                sample.prevRotation = ToFraQuat(rot);
                sample.currRotation = sample.prevRotation;
                mImpl->bodyPoses.emplace(key, sample);
                continue;
            }

            it->second.prevPosition = it->second.currPosition;
            it->second.prevRotation = it->second.currRotation;
            it->second.currPosition = ToFraVec(pos);
            it->second.currRotation = ToFraQuat(rot);
        }
    }

    void JoltPhysicsWorld::flushPendingEvents()
    {
        std::lock_guard lock(mImpl->eventMutex);
        // Reserve once under the lock, then move (trivially movable payloads):
        // fewer allocations and minimal time holding eventMutex for the step thread.
        mImpl->readyTriggers.reserve(mImpl->readyTriggers.size() + mImpl->pendingTriggers.size());
        mImpl->readyTriggers.insert(mImpl->readyTriggers.end(),
                                    std::make_move_iterator(mImpl->pendingTriggers.begin()),
                                    std::make_move_iterator(mImpl->pendingTriggers.end()));
        mImpl->pendingTriggers.clear();
        mImpl->readyContacts.reserve(mImpl->readyContacts.size() + mImpl->pendingContacts.size());
        mImpl->readyContacts.insert(mImpl->readyContacts.end(),
                                    std::make_move_iterator(mImpl->pendingContacts.begin()),
                                    std::make_move_iterator(mImpl->pendingContacts.end()));
        mImpl->pendingContacts.clear();
    }

    void JoltPhysicsWorld::stepFixedInternal(int steps)
    {
        const int count = std::max(steps, 0);
        for(int i = 0; i < count; ++i)
        {
            {
                std::lock_guard lock(mImpl->eventMutex);
                mImpl->contactDedupe.clear();
            }

            mImpl->physicsSystem.Update(kFixedDeltaTime, 1, &mImpl->tempAllocator,
                                        &mImpl->jobSystem);
            updateBodyInterpolationSamples();
            flushPendingEvents();
        }
    }

    void JoltPhysicsWorld::Step(float deltaTime)
    {
        mImpl->accumulator += deltaTime;
        mImpl->accumulator = std::min(mImpl->accumulator, kFixedDeltaTime * 5.0f);

        while(mImpl->accumulator >= kFixedDeltaTime)
        {
            stepFixedInternal(1);
            mImpl->accumulator -= kFixedDeltaTime;
        }

        mImpl->interpolationAlpha = mImpl->accumulator / kFixedDeltaTime;
    }

    void JoltPhysicsWorld::StepFixed(int steps)
    {
        mImpl->accumulator        = 0.0f;
        mImpl->interpolationAlpha = 0.0f;
        stepFixedInternal(steps);
    }

    PhysicsBodyHandle JoltPhysicsWorld::CreateBody(const PhysicsBodyDesc &desc)
    {
        return createBody(desc, {}, 0);
    }

    PhysicsBodyHandle JoltPhysicsWorld::CreateHeightField(const PhysicsBodyDesc &desc,
                                                         std::span<const float> heights,
                                                         std::uint32_t samplesPerSide)
    {
        if(desc.motion != BodyMotionType::Static || samplesPerSide < 4 ||
           samplesPerSide > 8193 || heights.size() != size_t(samplesPerSide) * samplesPerSide ||
           !(desc.scale.x > 0.0f && desc.scale.y > 0.0f && desc.scale.z > 0.0f) ||
           !std::isfinite(desc.scale.x) || !std::isfinite(desc.scale.y) ||
           !std::isfinite(desc.scale.z) ||
           !std::all_of(heights.begin(), heights.end(), [](float h) { return std::isfinite(h); }))
        {
            return {};
        }
        return createBody(desc, heights, samplesPerSide);
    }

    PhysicsBodyHandle JoltPhysicsWorld::createBody(const PhysicsBodyDesc &desc,
                                                  std::span<const float> heights,
                                                  std::uint32_t samplesPerSide)
    {
        using namespace JPH;

        const auto layer =
            static_cast<ObjectLayer>(std::min<std::uint8_t>(desc.collisionLayer, kLayerCount - 1));
        mImpl->NoteLayer(desc.collisionLayer, desc.collideWithLayers,
                         desc.motion == BodyMotionType::Dynamic ||
                             desc.motion == BodyMotionType::Kinematic);

        RefConst<Shape> shape;
        if(!heights.empty())
        {
            HeightFieldShapeSettings settings(heights.data(), Vec3::sZero(),
                                              Vec3(desc.scale.x, desc.scale.y, desc.scale.z),
                                              samplesPerSide);
            settings.SetEmbedded();
            settings.mBitsPerSample = 8;
            const auto result = settings.Create();
            if(result.HasError())
            {
                return {};
            }
            shape = result.Get();
        }
        else switch(desc.shape)
        {
        case ColliderShape::Box: {
            const Vec3 half {std::max(desc.halfExtents.x * desc.scale.x, 0.001f),
                             std::max(desc.halfExtents.y * desc.scale.y, 0.001f),
                             std::max(desc.halfExtents.z * desc.scale.z, 0.001f)};
            shape = new BoxShape(half);
            break;
        }
        case ColliderShape::Sphere: {
            const float radius = std::max(
                desc.radius * std::max({desc.scale.x, desc.scale.y, desc.scale.z}), 0.001f);
            shape = new SphereShape(radius);
            break;
        }
        case ColliderShape::Capsule: {
            const float radius =
                std::max(desc.radius * std::max(desc.scale.x, desc.scale.z), 0.001f);
            const float halfHeight = std::max(0.5f * desc.height * desc.scale.y, 0.001f);
            shape                  = new CapsuleShape(halfHeight, radius);
            break;
        }
        case ColliderShape::Mesh: {
            // Reuse cooked hulls across bodies sharing points+scale (e.g. every box
            // rock from the same primitive). The center-offset wrapper below stays
            // per-body; only the raw hull is cached.
            const std::uint64_t hullKey = HashHullPoints(desc.meshPoints, desc.scale);
            {
                std::lock_guard lock(mImpl->convexMutex);
                if(const auto found = mImpl->convexCache.find(hullKey);
                   found != mImpl->convexCache.end() && found->second.GetPtr() != nullptr)
                {
                    shape = found->second;
                    break;
                }
            }
            Array<Vec3> points;
            points.reserve(desc.meshPoints.size());
            for(const auto &p: desc.meshPoints)
            {
                points.push_back(Vec3(p.x * desc.scale.x, p.y * desc.scale.y, p.z * desc.scale.z));
            }
            if(points.size() < 3)
            {
                shape = new BoxShape(Vec3(0.5f, 0.5f, 0.5f));
            }
            else
            {
                ConvexHullShapeSettings settings(points);
                settings.SetEmbedded();
                const ShapeSettings::ShapeResult result = settings.Create();
                if(result.HasError())
                {
                    shape = new BoxShape(Vec3(0.5f, 0.5f, 0.5f));
                }
                else
                {
                    shape = result.Get();
                }
            }
            {
                std::lock_guard lock(mImpl->convexMutex);
                mImpl->convexCache.emplace(hullKey, shape);
            }
            break;
        }
        }

        const fra::Vec3 scaledOffset {desc.centerOffset.x * desc.scale.x,
                                      desc.centerOffset.y * desc.scale.y,
                                      desc.centerOffset.z * desc.scale.z};
        if(scaledOffset.x != 0.0f || scaledOffset.y != 0.0f || scaledOffset.z != 0.0f)
        {
            shape = new RotatedTranslatedShape(
                Vec3(scaledOffset.x, scaledOffset.y, scaledOffset.z), Quat::sIdentity(), shape);
        }

        const RVec3 position(desc.position.x, desc.position.y, desc.position.z);
        const Quat rotation(desc.rotation.x, desc.rotation.y, desc.rotation.z, desc.rotation.w);

        BodyCreationSettings settings(shape, position, rotation, ToJoltMotion(desc.motion), layer);
        settings.mFriction    = desc.friction;
        settings.mRestitution = desc.restitution;
        settings.mIsSensor    = desc.isSensor;
        settings.mUserData    = desc.entityId;
        if(desc.motion == BodyMotionType::Dynamic)
        {
            settings.mOverrideMassProperties       = EOverrideMassProperties::CalculateInertia;
            settings.mMassPropertiesOverride.mMass = std::max(desc.mass, 0.001f);

            EAllowedDOFs dofs = EAllowedDOFs::All;
            if(desc.lockRotationX)
            {
                dofs &= ~EAllowedDOFs::RotationX;
            }
            if(desc.lockRotationY)
            {
                dofs &= ~EAllowedDOFs::RotationY;
            }
            if(desc.lockRotationZ)
            {
                dofs &= ~EAllowedDOFs::RotationZ;
            }
            settings.mAllowedDOFs = dofs;
        }

        BodyInterface &bodyInterface = mImpl->physicsSystem.GetBodyInterface();
        const BodyID id              = bodyInterface.CreateAndAddBody(
            settings, desc.motion == BodyMotionType::Static ? EActivation::DontActivate
                                                            : EActivation::Activate);
        if(id.IsInvalid())
        {
            return {};
        }

        const auto handleId = id.GetIndexAndSequenceNumber();
        BodyPoseSample sample;
        sample.prevPosition = desc.position;
        sample.currPosition = desc.position;
        sample.prevRotation = desc.rotation;
        sample.currRotation = desc.rotation;
        mImpl->bodyPoses[handleId] = sample;

        return PhysicsBodyHandle {.id = handleId};
    }

    void JoltPhysicsWorld::DestroyBody(PhysicsBodyHandle handle)
    {
        if(!handle.IsValid())
        {
            return;
        }

        mImpl->bodyPoses.erase(handle.id);

        // Constraints keep raw body pointers: drop every joint touching this body first.
        for(auto it = mImpl->joints.begin(); it != mImpl->joints.end();)
        {
            if(it->second.bodyA == handle.id || it->second.bodyB == handle.id)
            {
                mImpl->physicsSystem.RemoveConstraint(it->second.constraint);
                it = mImpl->joints.erase(it);
            }
            else
            {
                ++it;
            }
        }

        const JPH::BodyID id(handle.id);
        auto &bodyInterface = mImpl->physicsSystem.GetBodyInterface();
        if(bodyInterface.IsAdded(id))
        {
            bodyInterface.RemoveBody(id);
        }
        bodyInterface.DestroyBody(id);
    }

    void JoltPhysicsWorld::SetTransform(PhysicsBodyHandle handle, const fra::Vec3 &position,
                                        const fra::Quat &rotation)
    {
        if(!handle.IsValid())
        {
            return;
        }

        const JPH::BodyID id(handle.id);
        auto &bodyInterface = mImpl->physicsSystem.GetBodyInterface();
        const JPH::Quat joltRotation(rotation.x, rotation.y, rotation.z, rotation.w);

        // A turn in place (same position, e.g. character facing) must not reset the position
        // samples: that would step the body at the simulation rate while it moves.
        constexpr float kSameSpotEpsilon = 1e-3f;
        const bool      sameSpot =
            fra::Distance(ToFraVec(bodyInterface.GetPosition(id)), position) < kSameSpotEpsilon;
        if(sameSpot)
        {
            bodyInterface.SetRotation(id, joltRotation, JPH::EActivation::Activate);
        }
        else
        {
            bodyInterface.SetPositionAndRotation(id, JPH::RVec3(position.x, position.y, position.z),
                                                 joltRotation, JPH::EActivation::Activate);
        }

        // A teleport is not motion: both samples must match, or presentation would blend the
        // body from its old place across the jump. A turn only snaps its rotation.
        if(auto sample = mImpl->bodyPoses.find(handle.id); sample != mImpl->bodyPoses.end())
        {
            if(!sameSpot)
            {
                sample->second.prevPosition = position;
                sample->second.currPosition = position;
            }
            sample->second.prevRotation = rotation;
            sample->second.currRotation = rotation;
        }
    }

    void JoltPhysicsWorld::GetTransform(PhysicsBodyHandle handle, fra::Vec3 &position,
                                        fra::Quat &rotation) const
    {
        if(!handle.IsValid())
        {
            return;
        }

        const JPH::BodyID id(handle.id);
        auto &bodyInterface = mImpl->physicsSystem.GetBodyInterface();
        JPH::RVec3 pos;
        JPH::Quat rot;
        bodyInterface.GetPositionAndRotation(id, pos, rot);
        position = ToFraVec(pos);
        rotation = ToFraQuat(rot);
    }

    bool JoltPhysicsWorld::GetInterpolatedBodyPose(PhysicsBodyHandle handle, float alpha,
                                                   fra::Vec3 &position, fra::Quat &rotation) const
    {
        if(!handle.IsValid())
        {
            return false;
        }

        const auto it = mImpl->bodyPoses.find(handle.id);
        if(it == mImpl->bodyPoses.end())
        {
            return false;
        }

        const float t = std::clamp(alpha, 0.0f, 1.0f);
        position      = fra::Mix(it->second.prevPosition, it->second.currPosition, t);
        rotation      = fra::Slerp(it->second.prevRotation, it->second.currRotation, t);
        return true;
    }

    void JoltPhysicsWorld::SetLinearVelocity(PhysicsBodyHandle handle, const fra::Vec3 &velocity)
    {
        if(!handle.IsValid())
        {
            return;
        }

        const JPH::BodyID id(handle.id);
        auto &bodyInterface = mImpl->physicsSystem.GetBodyInterface();
        bodyInterface.SetLinearVelocity(id, JPH::Vec3(velocity.x, velocity.y, velocity.z));
    }

    fra::Vec3 JoltPhysicsWorld::GetLinearVelocity(PhysicsBodyHandle handle) const
    {
        if(!handle.IsValid())
        {
            return {};
        }

        const JPH::BodyID id(handle.id);
        auto &bodyInterface = mImpl->physicsSystem.GetBodyInterface();
        return ToFraVec(bodyInterface.GetLinearVelocity(id));
    }

    void JoltPhysicsWorld::SetAngularVelocity(PhysicsBodyHandle handle, const fra::Vec3 &velocity)
    {
        if(!handle.IsValid())
        {
            return;
        }

        const JPH::BodyID id(handle.id);
        auto &bodyInterface = mImpl->physicsSystem.GetBodyInterface();
        bodyInterface.SetAngularVelocity(id, JPH::Vec3(velocity.x, velocity.y, velocity.z));
    }

    fra::Vec3 JoltPhysicsWorld::GetAngularVelocity(PhysicsBodyHandle handle) const
    {
        if(!handle.IsValid())
        {
            return {};
        }

        const JPH::BodyID id(handle.id);
        auto &bodyInterface = mImpl->physicsSystem.GetBodyInterface();
        return ToFraVec(bodyInterface.GetAngularVelocity(id));
    }

    void JoltPhysicsWorld::AddImpulse(PhysicsBodyHandle handle, const fra::Vec3 &impulse)
    {
        if(!handle.IsValid())
        {
            return;
        }

        const JPH::BodyID id(handle.id);
        auto &bodyInterface = mImpl->physicsSystem.GetBodyInterface();
        bodyInterface.AddImpulse(id, JPH::Vec3(impulse.x, impulse.y, impulse.z));
    }

    void JoltPhysicsWorld::AddForce(PhysicsBodyHandle handle, const fra::Vec3 &force)
    {
        if(!handle.IsValid())
        {
            return;
        }

        const JPH::BodyID id(handle.id);
        auto &bodyInterface = mImpl->physicsSystem.GetBodyInterface();
        bodyInterface.AddForce(id, JPH::Vec3(force.x, force.y, force.z));
    }

    void JoltPhysicsWorld::AddTorque(PhysicsBodyHandle handle, const fra::Vec3 &torque)
    {
        if(!handle.IsValid())
        {
            return;
        }

        const JPH::BodyID id(handle.id);
        auto &bodyInterface = mImpl->physicsSystem.GetBodyInterface();
        bodyInterface.AddTorque(id, JPH::Vec3(torque.x, torque.y, torque.z));
    }

    void JoltPhysicsWorld::AddAngularImpulse(PhysicsBodyHandle handle, const fra::Vec3 &impulse)
    {
        if(!handle.IsValid())
        {
            return;
        }

        const JPH::BodyID id(handle.id);
        auto &bodyInterface = mImpl->physicsSystem.GetBodyInterface();
        bodyInterface.AddAngularImpulse(id, JPH::Vec3(impulse.x, impulse.y, impulse.z));
    }

    namespace
    {
        [[nodiscard]] JPH::Vec3 ToJoltAxis(const fra::Vec3 &axis)
        {
            const JPH::Vec3 v(axis.x, axis.y, axis.z);
            return v.LengthSq() < 1.0e-8f ? JPH::Vec3::sAxisY() : v.Normalized();
        }

        void ApplyMotor(JPH::TwoBodyConstraint &constraint, PhysicsJointType type,
                        PhysicsJointMotorMode mode, float target)
        {
            const auto state = mode == PhysicsJointMotorMode::Velocity
                                   ? JPH::EMotorState::Velocity
                               : mode == PhysicsJointMotorMode::Position ? JPH::EMotorState::Position
                                                                         : JPH::EMotorState::Off;
            if(type == PhysicsJointType::Hinge)
            {
                auto &hinge = static_cast<JPH::HingeConstraint &>(constraint);
                hinge.SetMotorState(state);
                if(mode == PhysicsJointMotorMode::Velocity)
                {
                    hinge.SetTargetAngularVelocity(target);
                }
                else if(mode == PhysicsJointMotorMode::Position)
                {
                    hinge.SetTargetAngle(target);
                }
            }
            else if(type == PhysicsJointType::Slider)
            {
                auto &slider = static_cast<JPH::SliderConstraint &>(constraint);
                slider.SetMotorState(state);
                if(mode == PhysicsJointMotorMode::Velocity)
                {
                    slider.SetTargetVelocity(target);
                }
                else if(mode == PhysicsJointMotorMode::Position)
                {
                    slider.SetTargetPosition(target);
                }
            }
        }
    } // namespace

    PhysicsJointHandle JoltPhysicsWorld::CreateJoint(const PhysicsJointDesc &desc)
    {
        using namespace JPH;

        if(!desc.bodyA.IsValid() || (!desc.attachToWorld && !desc.bodyB.IsValid()))
        {
            return {};
        }

        const BodyID idA(desc.bodyA.id);
        const BodyID idB = desc.attachToWorld ? BodyID() : BodyID(desc.bodyB.id);
        BodyInterface &bodyInterface = mImpl->physicsSystem.GetBodyInterface();
        if(!bodyInterface.IsAdded(idA) || (!desc.attachToWorld && !bodyInterface.IsAdded(idB)))
        {
            return {};
        }

        if(idA == idB || (bodyInterface.GetMotionType(idA) != EMotionType::Dynamic &&
                         (desc.attachToWorld || bodyInterface.GetMotionType(idB) != EMotionType::Dynamic)))
        {
            return {};
        }

        // Everything below is expressed in each body's center-of-mass space; the world body has
        // its origin at zero, so for it that space is world space.
        const RMat44 comA = bodyInterface.GetCenterOfMassTransform(idA);
        const RMat44 comB =
            desc.attachToWorld ? RMat44::sIdentity() : bodyInterface.GetCenterOfMassTransform(idB);
        const Vec3 anchorA(desc.localAnchorA.x, desc.localAnchorA.y, desc.localAnchorA.z);
        const RVec3 worldAnchorA = comA * anchorA;
        const Vec3 localB =
            (desc.autoAnchorB || desc.attachToWorld)
                ? Vec3(comB.InversedRotationTranslation() * worldAnchorA)
                : Vec3(desc.localAnchorB.x, desc.localAnchorB.y, desc.localAnchorB.z);

        const Vec3 axisA   = ToJoltAxis(desc.hingeAxisLocalA);
        const Vec3 worldAxis = comA.Multiply3x3(axisA);
        const Vec3 axisB   = comB.Multiply3x3Transposed(worldAxis).Normalized();
        const Vec3 normalA = axisA.GetNormalizedPerpendicular();
        const Vec3 normalB = comB.Multiply3x3Transposed(comA.Multiply3x3(normalA)).Normalized();

        Ref<TwoBodyConstraintSettings> settings;
        switch(desc.type)
        {
        case PhysicsJointType::Fixed: {
            auto *s             = new FixedConstraintSettings;
            s->mSpace           = EConstraintSpace::LocalToBodyCOM;
            s->mAutoDetectPoint = false;
            s->mPoint1          = RVec3(anchorA);
            s->mPoint2          = RVec3(localB);
            // Lock the bodies at their current relative orientation.
            s->mAxisX1 = normalA;
            s->mAxisY1 = axisA;
            s->mAxisX2 = normalB;
            s->mAxisY2 = axisB;
            settings   = s;
            break;
        }
        case PhysicsJointType::Hinge: {
            auto *s         = new HingeConstraintSettings;
            s->mSpace       = EConstraintSpace::LocalToBodyCOM;
            s->mPoint1      = RVec3(anchorA);
            s->mPoint2      = RVec3(localB);
            s->mHingeAxis1  = axisA;
            s->mHingeAxis2  = axisB;
            s->mNormalAxis1 = normalA;
            s->mNormalAxis2 = normalB;
            if(desc.useLimits)
            {
                // Jolt requires min <= 0 <= max, both within [-pi, pi].
                s->mLimitsMin = std::clamp(desc.limitMin, -JPH_PI, 0.0f);
                s->mLimitsMax = std::clamp(desc.limitMax, 0.0f, JPH_PI);
            }
            s->mMotorSettings.SetTorqueLimit(std::max(desc.motorMaxForce, 0.0f));
            settings = s;
            break;
        }
        case PhysicsJointType::Point: {
            auto *s    = new PointConstraintSettings;
            s->mSpace  = EConstraintSpace::LocalToBodyCOM;
            s->mPoint1 = RVec3(anchorA);
            s->mPoint2 = RVec3(localB);
            settings   = s;
            break;
        }
        case PhysicsJointType::Distance: {
            auto *s    = new DistanceConstraintSettings;
            s->mSpace  = EConstraintSpace::LocalToBodyCOM;
            s->mPoint1 = RVec3(anchorA);
            // A rope/rod between two anchors: localAnchorB is used as given unless auto.
            s->mPoint2 = desc.attachToWorld && !desc.autoAnchorB
                             ? RVec3(worldAnchorA + Vec3(desc.localAnchorB.x, desc.localAnchorB.y,
                                                         desc.localAnchorB.z))
                             : RVec3(localB);
            if(desc.useLimits)
            {
                s->mMinDistance = std::max(desc.limitMin, 0.0f);
                s->mMaxDistance = std::max(desc.limitMax, s->mMinDistance);
            }
            settings = s;
            break;
        }
        case PhysicsJointType::Slider: {
            auto *s             = new SliderConstraintSettings;
            s->mSpace           = EConstraintSpace::LocalToBodyCOM;
            s->mAutoDetectPoint = false;
            s->mPoint1          = RVec3(anchorA);
            s->mPoint2          = RVec3(localB);
            s->mSliderAxis1     = axisA;
            s->mSliderAxis2     = axisB;
            s->mNormalAxis1     = normalA;
            s->mNormalAxis2     = normalB;
            if(desc.useLimits)
            {
                s->mLimitsMin = std::min(desc.limitMin, 0.0f);
                s->mLimitsMax = std::max(desc.limitMax, 0.0f);
            }
            s->mMotorSettings.SetForceLimit(std::max(desc.motorMaxForce, 0.0f));
            settings = s;
            break;
        }
        case PhysicsJointType::Cone: {
            auto *s           = new ConeConstraintSettings;
            s->mSpace         = EConstraintSpace::LocalToBodyCOM;
            s->mPoint1        = RVec3(anchorA);
            s->mPoint2        = RVec3(localB);
            s->mTwistAxis1    = axisA;
            s->mTwistAxis2    = axisB;
            s->mHalfConeAngle = std::clamp(desc.coneHalfAngle, 0.0f, JPH_PI);
            settings          = s;
            break;
        }
        case PhysicsJointType::SwingTwist: {
            auto *s         = new SwingTwistConstraintSettings;
            s->mSpace       = EConstraintSpace::LocalToBodyCOM;
            s->mPosition1   = RVec3(anchorA);
            s->mPosition2   = RVec3(localB);
            s->mTwistAxis1  = axisA;
            s->mTwistAxis2  = axisB;
            s->mPlaneAxis1  = normalA;
            s->mPlaneAxis2  = normalB;
            const float swing        = std::clamp(desc.coneHalfAngle, 0.0f, JPH_PI);
            s->mNormalHalfConeAngle  = swing;
            s->mPlaneHalfConeAngle   = swing;
            s->mTwistMinAngle =
                desc.useLimits ? std::clamp(desc.limitMin, -JPH_PI, 0.0f) : -JPH_PI;
            s->mTwistMaxAngle = desc.useLimits ? std::clamp(desc.limitMax, 0.0f, JPH_PI) : JPH_PI;
            settings          = s;
            break;
        }
        }

        if(settings == nullptr)
        {
            return {};
        }

        TwoBodyConstraint *constraint =
            bodyInterface.CreateConstraint(settings.GetPtr(), idA, idB);
        if(constraint == nullptr)
        {
            return {};
        }

        mImpl->physicsSystem.AddConstraint(constraint);
        ApplyMotor(*constraint, desc.type, desc.motorMode, desc.motorTarget);
        bodyInterface.ActivateConstraint(constraint);

        const std::uint32_t id = mImpl->nextJointId++;
        mImpl->joints.emplace(id, Impl::Joint {
                                      .constraint = constraint,
                                      .bodyA      = desc.bodyA.id,
                                      .bodyB      = desc.attachToWorld ? PhysicsBodyHandle::InvalidId
                                                                       : desc.bodyB.id,
                                      .type       = desc.type,
                                  });
        return PhysicsJointHandle {.id = id};
    }

    void JoltPhysicsWorld::DestroyJoint(PhysicsJointHandle handle)
    {
        if(!handle.IsValid())
        {
            return;
        }

        const auto it = mImpl->joints.find(handle.id);
        if(it == mImpl->joints.end())
        {
            return;
        }

        if(it->second.constraint != nullptr)
        {
            mImpl->physicsSystem.RemoveConstraint(it->second.constraint);
        }
        mImpl->joints.erase(it);
    }

    bool JoltPhysicsWorld::IsJointValid(PhysicsJointHandle handle) const
    {
        return handle.IsValid() && mImpl->joints.contains(handle.id);
    }

    void JoltPhysicsWorld::SetJointMotor(PhysicsJointHandle handle, PhysicsJointMotorMode mode,
                                         float target)
    {
        const auto it = mImpl->joints.find(handle.id);
        if(!handle.IsValid() || it == mImpl->joints.end())
        {
            return;
        }
        auto &constraint = static_cast<JPH::TwoBodyConstraint &>(*it->second.constraint);
        ApplyMotor(constraint, it->second.type, mode, target);
        mImpl->physicsSystem.GetBodyInterface().ActivateConstraint(&constraint);
    }

    void JoltPhysicsWorld::CollectStaticGeometry(std::uint16_t layerMask,
                                                 std::vector<fra::Vec3> &vertices,
                                                 std::vector<std::uint32_t> &indices) const
    {
        using namespace JPH;

        BodyIDVector bodies;
        mImpl->physicsSystem.GetBodies(bodies);
        const BodyLockInterface &locks = mImpl->physicsSystem.GetBodyLockInterface();

        constexpr int kBatch = 256;
        static_assert(kBatch >= Shape::cGetTrianglesMinTrianglesRequested);
        std::array<Float3, kBatch * 3> batch {};

        for(const BodyID id: bodies)
        {
            BodyLockRead lock(locks, id);
            if(!lock.Succeeded())
            {
                continue;
            }
            const Body &body = lock.GetBody();
            if(!body.IsStatic() || body.IsSensor() ||
               (layerMask & (1u << body.GetObjectLayer())) == 0)
            {
                continue;
            }

            // Triangles can only be read from leaf shapes: an offset or compound collider is
            // split into its parts first.
            AllHitCollisionCollector<TransformedShapeCollector> leaves;
            body.GetTransformedShape().CollectTransformedShapes(AABox::sBiggest(), leaves);
            for(const TransformedShape &leaf: leaves.mHits)
            {
                // Terrain colliders: navigation samples the terrain itself, much coarser.
                if(leaf.mShape->GetSubType() == EShapeSubType::HeightField)
                {
                    continue;
                }
                Shape::GetTrianglesContext context;
                leaf.GetTrianglesStart(context, AABox::sBiggest(), RVec3::sZero());
                for(;;)
                {
                    const int count = leaf.GetTrianglesNext(context, kBatch, batch.data());
                    if(count <= 0)
                    {
                        break;
                    }
                    const auto base = static_cast<std::uint32_t>(vertices.size());
                    for(int i = 0; i < count * 3; ++i)
                    {
                        vertices.emplace_back(batch[i].x, batch[i].y, batch[i].z);
                        indices.push_back(base + static_cast<std::uint32_t>(i));
                    }
                }
            }
        }
    }

    namespace
    {
        struct QueryFilters
        {
            MaskObjectLayerFilter         objectFilter;
            AcceptAllBroadPhaseLayerFilter broadPhaseFilter;
            IgnoreEntityBodyFilter         bodyFilter;

            explicit QueryFilters(const QueryFilter &filter)
                : objectFilter(filter.collideWithLayers), bodyFilter(filter.ignoreEntity)
            {
            }
        };

        [[nodiscard]] RaycastHit MakeMiss()
        {
            return {};
        }

        [[nodiscard]] RaycastHit FillHitFromBody(JPH::PhysicsSystem &system, JPH::BodyID bodyId,
                                                 const fra::Vec3 &point, const fra::Vec3 &normal,
                                                 float fraction, float distance)
        {
            RaycastHit hit;
            hit.hit      = true;
            hit.point    = point;
            hit.normal   = normal;
            hit.fraction = fraction;
            hit.distance = distance;
            hit.body     = PhysicsBodyHandle {.id = bodyId.GetIndexAndSequenceNumber()};
            hit.entityId = static_cast<std::uint64_t>(system.GetBodyInterface().GetUserData(bodyId));
            return hit;
        }
    } // namespace

    RaycastHit JoltPhysicsWorld::Raycast(const fra::Vec3 &origin, const fra::Vec3 &direction,
                                         float maxDistance, const QueryFilter &filter) const
    {
        using namespace JPH;

        if(maxDistance <= 0.0f)
        {
            return MakeMiss();
        }

        fra::Vec3 dir = direction;
        const float dirLenSq = fra::Dot(dir, dir);
        if(dirLenSq < 1.0e-12f)
        {
            return MakeMiss();
        }
        dir /= std::sqrt(dirLenSq);

        QueryFilters filters(filter);
        const RRayCast ray(RVec3(origin.x, origin.y, origin.z),
                           Vec3(dir.x, dir.y, dir.z) * maxDistance);

        RayCastResult castHit;
        const bool hit = mImpl->physicsSystem.GetNarrowPhaseQuery().CastRay(
            ray, castHit, filters.broadPhaseFilter, filters.objectFilter, filters.bodyFilter);
        if(!hit)
        {
            return MakeMiss();
        }

        const RVec3 hitPoint = ray.GetPointOnRay(castHit.mFraction);
        Vec3        normal   = Vec3::sAxisY();

        const BodyLockInterface &lockInterface = mImpl->physicsSystem.GetBodyLockInterface();
        {
            BodyLockRead lock(lockInterface, castHit.mBodyID);
            if(lock.Succeeded())
            {
                normal = lock.GetBody().GetWorldSpaceSurfaceNormal(castHit.mSubShapeID2, hitPoint);
            }
        }

        return FillHitFromBody(mImpl->physicsSystem, castHit.mBodyID, ToFraVec(hitPoint), ToFraVec(normal),
                               castHit.mFraction, castHit.mFraction * maxDistance);
    }

    RaycastHit JoltPhysicsWorld::SphereCast(const fra::Vec3 &origin, const fra::Vec3 &direction,
                                            float radius, float maxDistance,
                                            const QueryFilter &filter) const
    {
        using namespace JPH;

        if(maxDistance <= 0.0f)
        {
            return MakeMiss();
        }

        fra::Vec3 dir = direction;
        const float dirLenSq = fra::Dot(dir, dir);
        if(dirLenSq < 1.0e-12f)
        {
            return MakeMiss();
        }
        dir /= std::sqrt(dirLenSq);

        const RefConst<Shape> shape = SharedSphereShape(radius);
        const RMat44 start          = RMat44::sTranslation(RVec3(origin.x, origin.y, origin.z));
        const RShapeCast shapeCast  = RShapeCast::sFromWorldTransform(
            shape, Vec3::sOne(), start, Vec3(dir.x, dir.y, dir.z) * maxDistance);

        QueryFilters filters(filter);
        ShapeCastSettings settings;
        ClosestHitCollisionCollector<CastShapeCollector> collector;
        mImpl->physicsSystem.GetNarrowPhaseQuery().CastShape(
            shapeCast, settings, RVec3::sZero(), collector, filters.broadPhaseFilter,
            filters.objectFilter, filters.bodyFilter);

        if(!collector.HadHit())
        {
            return MakeMiss();
        }

        const ShapeCastResult &result = collector.mHit;
        Vec3 normal                   = result.mPenetrationAxis;
        if(normal.LengthSq() > 1.0e-12f)
        {
            normal = -normal.Normalized();
        }
        else
        {
            normal = Vec3::sAxisY();
        }

        return FillHitFromBody(mImpl->physicsSystem, result.mBodyID2, ToFraVec(result.mContactPointOn2),
                               ToFraVec(normal), result.mFraction, result.mFraction * maxDistance);
    }

    RaycastHit JoltPhysicsWorld::CapsuleCast(const fra::Vec3 &origin, const fra::Vec3 &direction,
                                             float radius, float height, float maxDistance,
                                             const QueryFilter &filter) const
    {
        using namespace JPH;

        if(maxDistance <= 0.0f)
        {
            return MakeMiss();
        }

        fra::Vec3 dir = direction;
        const float dirLenSq = fra::Dot(dir, dir);
        if(dirLenSq < 1.0e-12f)
        {
            return MakeMiss();
        }
        dir /= std::sqrt(dirLenSq);

        const RefConst<Shape> shape = SharedCapsuleShape(radius, height);
        const RMat44 start          = RMat44::sTranslation(RVec3(origin.x, origin.y, origin.z));
        const RShapeCast shapeCast  = RShapeCast::sFromWorldTransform(
            shape, Vec3::sOne(), start, Vec3(dir.x, dir.y, dir.z) * maxDistance);

        QueryFilters filters(filter);
        ShapeCastSettings settings;
        ClosestHitCollisionCollector<CastShapeCollector> collector;
        mImpl->physicsSystem.GetNarrowPhaseQuery().CastShape(
            shapeCast, settings, RVec3::sZero(), collector, filters.broadPhaseFilter,
            filters.objectFilter, filters.bodyFilter);

        if(!collector.HadHit())
        {
            return MakeMiss();
        }

        const ShapeCastResult &result = collector.mHit;
        Vec3 normal = result.mPenetrationAxis;
        if(normal.LengthSq() > 1.0e-12f)
        {
            normal = -normal.Normalized();
        }
        else
        {
            normal = Vec3::sAxisY();
        }

        return FillHitFromBody(mImpl->physicsSystem, result.mBodyID2, ToFraVec(result.mContactPointOn2),
                               ToFraVec(normal), result.mFraction, result.mFraction * maxDistance);
    }

    std::vector<OverlapHit> JoltPhysicsWorld::OverlapSphere(const fra::Vec3 &center, float radius,
                                                            const QueryFilter &filter) const
    {
        using namespace JPH;

        std::vector<OverlapHit> hits;
        const RefConst<Shape> shape = SharedSphereShape(radius);
        const RMat44 com =
            RMat44::sTranslation(RVec3(center.x, center.y, center.z)).PreTranslated(shape->GetCenterOfMass());

        QueryFilters filters(filter);
        CollideShapeSettings settings;
        AllHitCollisionCollector<CollideShapeCollector> collector;
        mImpl->physicsSystem.GetNarrowPhaseQuery().CollideShape(
            shape, Vec3::sOne(), com, settings, RVec3::sZero(), collector, filters.broadPhaseFilter,
            filters.objectFilter, filters.bodyFilter);

        hits.reserve(collector.mHits.size());
        auto &bodyInterface = mImpl->physicsSystem.GetBodyInterface();
        for(const CollideShapeResult &result: collector.mHits)
        {
            OverlapHit hit;
            hit.body     = PhysicsBodyHandle {.id = result.mBodyID2.GetIndexAndSequenceNumber()};
            hit.entityId = static_cast<std::uint64_t>(bodyInterface.GetUserData(result.mBodyID2));
            hits.push_back(hit);
        }
        return hits;
    }

    std::vector<OverlapHit> JoltPhysicsWorld::OverlapBox(const fra::Vec3 &center,
                                                         const fra::Vec3 &halfExtents,
                                                         const fra::Quat &rotation,
                                                         const QueryFilter &filter) const
    {
        using namespace JPH;

        std::vector<OverlapHit> hits;
        const RefConst<Shape> shape = SharedBoxShape(halfExtents);
        const RMat44 world =
            RMat44::sRotationTranslation(Quat(rotation.x, rotation.y, rotation.z, rotation.w),
                                         RVec3(center.x, center.y, center.z));
        const RMat44 com = world.PreTranslated(shape->GetCenterOfMass());

        QueryFilters filters(filter);
        CollideShapeSettings settings;
        AllHitCollisionCollector<CollideShapeCollector> collector;
        mImpl->physicsSystem.GetNarrowPhaseQuery().CollideShape(
            shape, Vec3::sOne(), com, settings, RVec3::sZero(), collector, filters.broadPhaseFilter,
            filters.objectFilter, filters.bodyFilter);

        hits.reserve(collector.mHits.size());
        auto &bodyInterface = mImpl->physicsSystem.GetBodyInterface();
        for(const CollideShapeResult &result: collector.mHits)
        {
            OverlapHit hit;
            hit.body     = PhysicsBodyHandle {.id = result.mBodyID2.GetIndexAndSequenceNumber()};
            hit.entityId = static_cast<std::uint64_t>(bodyInterface.GetUserData(result.mBodyID2));
            hits.push_back(hit);
        }
        return hits;
    }

    std::vector<TriggerEvent> JoltPhysicsWorld::DrainTriggerEvents()
    {
        std::lock_guard lock(mImpl->eventMutex);
        std::vector<TriggerEvent> events;
        events.swap(mImpl->readyTriggers);
        return events;
    }

    std::vector<PhysicsContactEvent> JoltPhysicsWorld::DrainContactEvents()
    {
        std::lock_guard lock(mImpl->eventMutex);
        std::vector<PhysicsContactEvent> events;
        events.swap(mImpl->readyContacts);
        return events;
    }

    void JoltPhysicsWorld::SetGravity(const fra::Vec3 &gravity)
    {
        mImpl->physicsSystem.SetGravity(JPH::Vec3(gravity.x, gravity.y, gravity.z));
    }

    fra::Vec3 JoltPhysicsWorld::GetGravity() const
    {
        return ToFraVec(mImpl->physicsSystem.GetGravity());
    }

    bool JoltPhysicsWorld::IsBodyActive(PhysicsBodyHandle handle) const
    {
        if(!handle.IsValid())
        {
            return false;
        }

        const JPH::BodyID id(handle.id);
        auto &bodyInterface = mImpl->physicsSystem.GetBodyInterface();
        if(!bodyInterface.IsAdded(id))
        {
            return false;
        }
        return bodyInterface.IsActive(id);
    }

} // namespace FRIGGA_NAMESPACE
