#include <Frigga/ECS/Components/NavigationComponents.hpp>
#include <Frigga/Navigation/NavigationWorld.hpp>

#include <bit>
#include <fstream>
#include <system_error>
#include <thread>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        [[nodiscard]] std::uint64_t Mix(std::uint64_t hash, float value)
        {
            return (hash ^ std::bit_cast<std::uint32_t>(value)) * 0x100000001b3ull;
        }

        /// Sum of per triangle hashes, so the order bodies are collected in does not matter.
        [[nodiscard]] std::uint64_t GeometryHash(std::span<const fra::Vec3> vertices,
                                                 std::span<const std::uint32_t> indices)
        {
            std::uint64_t sum = indices.size();
            for(std::size_t t = 0; t + 2 < indices.size(); t += 3)
            {
                std::uint64_t hash = 0xcbf29ce484222325ull;
                for(std::size_t k = 0; k < 3; ++k)
                {
                    if(indices[t + k] >= vertices.size())
                    {
                        return 0;
                    }
                    const auto &v = vertices[indices[t + k]];
                    hash          = Mix(Mix(Mix(hash, v.x), v.y), v.z);
                }
                sum += hash ^ (hash >> 29);
            }
            return sum;
        }

        bool LoadOrBuild(NavMesh &mesh, const std::filesystem::path &cacheFile,
                         std::span<const fra::Vec3> vertices,
                         std::span<const std::uint32_t> indices, const NavMeshSettings &settings,
                         NavMeshBuildProgress *progress)
        {
            if(cacheFile.empty())
            {
                return mesh.Build(vertices, indices, settings, progress);
            }

            const std::uint64_t hash = GeometryHash(vertices, indices);
            std::error_code error;
            const auto size = std::filesystem::file_size(cacheFile, error);
            if(!error && size > sizeof(hash))
            {
                std::ifstream input(cacheFile, std::ios::binary);
                std::uint64_t stored = 0;
                std::vector<std::uint8_t> bytes(size - sizeof(stored));
                if(input.read(reinterpret_cast<char *>(&stored), sizeof(stored)) && stored == hash &&
                   input.read(reinterpret_cast<char *>(bytes.data()),
                              static_cast<std::streamsize>(bytes.size())) &&
                   mesh.Deserialize(bytes) && mesh.Settings() == settings)
                {
                    return true;
                }
            }

            if(!mesh.Build(vertices, indices, settings, progress))
            {
                return false;
            }
            // A read only install simply bakes again next time.
            const auto bytes = mesh.Serialize();
            std::ofstream output(cacheFile, std::ios::binary | std::ios::trunc);
            output.write(reinterpret_cast<const char *>(&hash), sizeof(hash));
            output.write(reinterpret_cast<const char *>(bytes.data()),
                         static_cast<std::streamsize>(bytes.size()));
            return true;
        }
    } // namespace

    struct NavigationWorld::BakeJob
    {
        NavMesh mesh;
        NavMeshBuildProgress progress;
        std::atomic<bool> done {false};
        bool built = false;
        std::jthread thread; ///< Last: joined before what it writes goes away
    };

    NavigationWorld::NavigationWorld() = default;

    NavigationWorld::~NavigationWorld()
    {
        if(mJob)
        {
            mJob->progress.cancel = true;
        }
    }

    bool NavigationWorld::BuildOrLoad(std::span<const fra::Vec3> vertices,
                                      std::span<const std::uint32_t> indices,
                                      const NavMeshSettings &settings)
    {
        return LoadOrBuild(mMesh, mCacheFile, vertices, indices, settings, nullptr);
    }

    void NavigationWorld::Bake(std::vector<fra::Vec3> vertices,
                               std::vector<std::uint32_t> indices, const NavMeshSettings &settings)
    {
        mJob      = std::make_unique<BakeJob>();
        auto *job = mJob.get();
        auto work = [job, file = mCacheFile, vertices = std::move(vertices),
                     indices = std::move(indices), settings] {
            job->built =
                LoadOrBuild(job->mesh, file, vertices, indices, settings, &job->progress);
            job->done = true;
        };
        if(mAsyncBake)
        {
            job->thread = std::jthread(std::move(work));
        }
        else
        {
            work();
        }
    }

    std::optional<bool> NavigationWorld::TakeBake()
    {
        if(!mJob || !mJob->done)
        {
            return std::nullopt;
        }
        mCrowd.Clear();
        mAgents.clear();
        mMesh            = std::move(mJob->mesh);
        const bool built = mJob->built;
        mJob.reset();
        return built;
    }

    std::optional<float> NavigationWorld::BakeProgress() const
    {
        if(!mJob || mJob->done)
        {
            return std::nullopt;
        }
        return mJob->progress.fraction.load();
    }

    void NavigationWorld::Reset()
    {
        if(mJob)
        {
            mJob->progress.cancel = true;
            mJob.reset();
        }
        mCrowd.Clear();
        mMesh.Clear();
        mAgents.clear();
        mBaked            = false;
        mRebuildRequested = false;
    }

    void NavigationWorld::SetBaked(fr::EntityHandle surface)
    {
        mSurface          = surface;
        mBaked            = true;
        mRebuildRequested = false;
    }

    bool NavigationWorld::HasBakeFor(fr::Registry &registry) const
    {
        return mBaked && registry.IsAlive(mSurface) &&
               registry.HasComponent<NavMeshSurfaceComponent>(mSurface.entity);
    }

} // namespace FRIGGA_NAMESPACE
