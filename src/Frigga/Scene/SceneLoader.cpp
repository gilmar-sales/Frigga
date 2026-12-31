#include <Frigga/Scene/SceneLoader.hpp>

#include <Frigga/Asset/AssetImport.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Scene/SceneSerializer.hpp>

#include "../Physics/ColliderCooking.hpp"
#include "Serialization/SceneBlueprint.hpp"

#include "Frigga/ECS/TransformUtil.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <format>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        /// Main-thread time spent adding loaded assets per frame. At least one is added.
        constexpr std::chrono::milliseconds kCommitBudget {4};

        [[nodiscard]] float SecondsSince(Clock::time_point start)
        {
            return std::chrono::duration<float>(Clock::now() - start).count();
        }

        /// State shared with the worker threads of one request.
        struct Work
        {
            std::atomic<bool> cancelled = false;
            std::atomic<int> running    = 0;

            /// Written by the parsing thread; read once `parsed` is set.
            SceneSerializationDetail::SceneDocument document;
            std::string error;
            std::atomic<bool> parsed = false;

            /// Taken by index. Each worker only touches the imports it took.
            std::vector<AssetImport> imports;
            std::atomic<std::size_t> next = 0;

            std::mutex mutex;
            /// Imports that have run, by index, waiting for the main thread.
            std::vector<std::size_t> ready;

            /// Written by the cooking thread; read once `cooked` is set.
            std::vector<CookedCollider> colliders;
            std::atomic<bool> cooked = false;
        };

        /// The meshes of every Mesh collider of the scene, as MeshColliderHull will find them.
        [[nodiscard]] std::vector<std::vector<ColliderPart>> CollectColliders(
            const SceneBlueprint &blueprint)
        {
            const auto &entities = blueprint.entities;
            std::vector<std::vector<std::size_t>> children(entities.size());
            for(std::size_t i = 0; i < entities.size(); ++i)
            {
                if(entities[i].parent)
                {
                    children[*entities[i].parent].push_back(i);
                }
            }
            std::vector<std::vector<ColliderPart>> colliders;
            const auto collect = [&](auto &&self, std::size_t index, const fra::Mat4 &transform,
                                     std::vector<ColliderPart> &parts) -> void {
                if(entities[index].mesh)
                {
                    parts.push_back({entities[index].mesh->meshId, transform});
                }
                for(const auto child: children[index])
                {
                    if(entities[child].rigidBody)
                    {
                        continue;
                    }
                    const auto &local = entities[child].transform;
                    self(self, child,
                         transform * (local ? TransformUtil::LocalMatrix(*local) : fra::Mat4(1.0f)),
                         parts);
                }
            };
            for(std::size_t i = 0; i < entities.size(); ++i)
            {
                const auto &body = entities[i].rigidBody;
                if(body && body->shape == ColliderShape::Mesh)
                {
                    collect(collect, i, fra::Mat4(1.0f), colliders.emplace_back());
                }
            }
            return colliders;
        }

        void CookColliders(Work &work, std::vector<std::vector<ColliderPart>> colliders,
                           const skr::Arc<skr::Logger<SceneLoader>> &logger)
        {
            try
            {
                for(auto &parts: colliders)
                {
                    if(work.cancelled)
                    {
                        return;
                    }
                    auto cooked = CookCollider(std::move(parts));
                    work.colliders.push_back(std::move(cooked));
                }
            }
            catch(const std::exception &e)
            {
                // Building the body cooks what is missing.
                logger->LogError("Collider cooking failed: {}", e.what());
            }
        }

        void ParseFile(Work &work, const std::filesystem::path &file)
        {
            try
            {
                std::ifstream input(file, std::ios::binary);
                const std::string json {std::istreambuf_iterator<char>(input), {}};
                if(!input)
                {
                    work.error = std::format("Cannot read '{}'", file.string());
                }
                else
                {
                    (void)SceneSerializationDetail::ParseScene(json, work.document, work.error,
                                                              file.parent_path());
                }
            }
            catch(const std::exception &e)
            {
                work.error = std::format("Cannot load '{}': {}", file.string(), e.what());
            }
        }

        void RunImports(Work &work, const skr::Arc<skr::Logger<SceneLoader>> &logger)
        {
            while(!work.cancelled)
            {
                const auto index = work.next++;
                if(index >= work.imports.size())
                {
                    return;
                }
                try
                {
                    work.imports[index].Run();
                }
                catch(const std::exception &e)
                {
                    // The commit reports the missing asset; the scene still loads.
                    logger->LogError("Asset import failed: {}", e.what());
                }
                std::lock_guard lock(work.mutex);
                work.ready.push_back(index);
            }
        }
    } // namespace

    struct SceneLoader::Impl
    {
        struct Request
        {
            std::filesystem::path scene;
            SceneLoadOptions options;
            std::uint64_t session = 0;
            /// From Open(): outside Play, so there is no session and no physics to build.
            bool edit = false;
        };
        struct Job
        {
            Request request;
            Clock::time_point start = Clock::now();
            std::filesystem::path file;
            std::filesystem::path resources;
            skr::Arc<Work> work = skr::MakeArc<Work>();
            std::size_t total     = 0;
            std::size_t committed = 0;
            /// Terrain chunks the renderer will build after the swap.
            std::size_t chunks = 0;
            /// All of them were built ahead of the swap.
            bool prepared = false;
            /// Set once every asset is in; its colliders are cooked before the swap.
            std::optional<SceneBlueprint> blueprint;
            /// After `work`, so the threads are joined while it is still alive.
            std::vector<std::jthread> threads;
        };

        skr::Arc<Scene> scene;
        skr::Arc<SceneSimulationState> simulation;
        skr::Arc<AssetRegistry> assets;
        skr::Arc<skr::Logger<SceneLoader>> logger;

        SceneLoadStatus status;
        std::optional<Job> job;
        TerrainBuildStatus terrain;
        TerrainPreparer preparer;
        /// The renderer adopts the prepared terrains in the frame of the swap; what is left is
        /// dropped on the next update.
        bool releasePrepared = false;
        /// Share of the progress done before Building.
        float loadedShare = 0.0f;
        /// Cancelled jobs whose threads are still finishing their current file. What they loaded
        /// is kept for the next request.
        std::vector<Job> retired;
        std::atomic<bool> activate = false;

        std::mutex requestMutex;
        std::optional<Request> pending;

        template<typename F>
        void spawn(F &&run)
        {
            ++job->work->running;
            job->threads.emplace_back([work = job->work, run = std::forward<F>(run)]() mutable {
                run(*work);
                --work->running;
            });
        }

        void dropPrepared()
        {
            releasePrepared = false;
            if(preparer)
            {
                (void)preparer({});
            }
        }

        void cancel()
        {
            dropPrepared();
            job->work->cancelled = true;
            retired.push_back(std::move(*job));
            job.reset();
        }

        void reapRetired()
        {
            std::erase_if(retired, [&](Job &job) {
                if(job.work->running != 0)
                {
                    return false;
                }
                // Another project may have been opened meanwhile.
                if(job.resources == assets->ResourcesRoot())
                {
                    for(const auto index: job.work->ready)
                    {
                        (void)assets->CommitImport(std::move(job.work->imports[index]));
                    }
                }
                return true;
            });
        }

        void fail(std::string error)
        {
            logger->LogError("Scene '{}' was not loaded: {}", status.scene.string(), error);
            status.phase = SceneLoadPhase::Failed;
            status.error = std::move(error);
            job.reset();
        }

        void begin(Request request)
        {
            status = {.phase = SceneLoadPhase::Preparing, .scene = request.scene};
            job.emplace();
            // The project root holds Resources/.
            job->resources = assets->ResourcesRoot();
            job->file      = job->resources.parent_path() / request.scene;
            job->request   = std::move(request);
            spawn([file = job->file](Work &work) {
                ParseFile(work, file);
                work.parsed = true;
            });
        }

        void startImports()
        {
            auto &work      = *job->work;
            auto list       = SceneSerializationDetail::CollectAssets(work.document);
            for(const auto &prefab: list.prefabs)
            {
                if(const auto json = assets->LoadPrefabJson(prefab))
                {
                    SceneSerializationDetail::CollectPrefabAssets(*json, list);
                }
            }
            const auto add  = [&](AssetImport import) {
                if(import.IsValid())
                {
                    work.imports.push_back(std::move(import));
                }
            };
            for(const auto &model: list.models)
            {
                add(assets->BeginModelImport(model.path, model.collider));
            }
            for(const auto &texture: list.textures)
            {
                add(assets->BeginTextureImport(texture));
            }
            job->total = work.imports.size();
            // Fixed before loading, so the progress never goes back: the chunk count is only
            // known once the terrain is decoded.
            loadedShare =
                std::ranges::any_of(work.document.entities,
                                    [](const auto &entity) { return entity.terrain.has_value(); })
                    ? 0.5f
                    : 1.0f;
            status.phase = SceneLoadPhase::Loading;
            status.total = job->total;

            // Leaves cores for the game, which keeps running.
            const auto cores   = std::max(std::thread::hardware_concurrency(), 2u);
            const auto workers = std::min<std::size_t>(job->total, std::clamp(cores / 2, 1u, 4u));
            for(std::size_t i = 0; i < workers; ++i)
            {
                spawn([logger = logger](Work &w) { RunImports(w, logger); });
            }
        }

        void commitReady()
        {
            auto &work       = *job->work;
            const auto start = Clock::now();
            while(true)
            {
                std::size_t index = 0;
                {
                    std::lock_guard lock(work.mutex);
                    if(work.ready.empty())
                    {
                        return;
                    }
                    index = work.ready.back();
                    work.ready.pop_back();
                }
                (void)assets->CommitImport(std::move(work.imports[index]));
                status.done = ++job->committed;
                if(Clock::now() - start >= kCommitBudget)
                {
                    return;
                }
            }
        }

        /// Follows the renderer, with or without a request behind it.
        void followTerrain()
        {
            if(status.phase == SceneLoadPhase::Idle && terrain.IsPending())
            {
                status      = {.phase = SceneLoadPhase::Building, .scene = scene->GetPath()};
                loadedShare = 0.0f;
            }
            if(status.phase != SceneLoadPhase::Building)
            {
                return;
            }
            if(!terrain.IsPending())
            {
                status.phase    = SceneLoadPhase::Idle;
                status.progress = 1.0f;
                status.done     = status.total;
                return;
            }
            status.done  = terrain.built;
            status.total = terrain.total;
            const float built =
                static_cast<float>(terrain.built) / static_cast<float>(terrain.total);
            status.progress = std::max(status.progress, loadedShare + (1.0f - loadedShare) * built);
        }

        /// False when the request failed.
        bool build()
        {
            SceneBlueprint blueprint;
            std::string error;
            if(!SceneSerializer::Build(*scene, job->work->document, blueprint, error))
            {
                fail(std::move(error));
                return false;
            }
            // Edit mode has no physics bodies, so there is nothing to cook.
            if(job->request.edit)
            {
                job->work->cooked = true;
            }
            else
            {
                spawn(
                    [colliders = CollectColliders(blueprint), logger = logger](Work &work) mutable {
                        CookColliders(work, std::move(colliders), logger);
                        work.cooked = true;
                    });
            }
            for(const auto &entity: blueprint.entities)
            {
                if(entity.terrain)
                {
                    const std::size_t side = entity.terrain->data.ChunksPerSide();
                    job->chunks += side * side;
                }
            }
            job->blueprint = std::move(blueprint);
            return true;
        }

        void prepareTerrains()
        {
            std::vector<const fra::TerrainData *> terrains;
            for(const auto &entity: job->blueprint->entities)
            {
                if(entity.terrain)
                {
                    terrains.push_back(&entity.terrain->data);
                }
            }
            const auto build = preparer(terrains);
            if(build.IsPending())
            {
                status.done  = build.built;
                status.total = build.total;
                const float built =
                    static_cast<float>(build.built) / static_cast<float>(build.total);
                status.progress =
                    std::max(status.progress, loadedShare + (1.0f - loadedShare) * built);
                return;
            }
            // One that could not be stored yet is built after the swap, once the outgoing
            // terrains are gone.
            job->prepared   = build.total == job->chunks;
            activate        = false;
            status.phase    = SceneLoadPhase::Activating;
            status.progress = 1.0f;
            status.done     = 0;
            status.total    = 0;
        }

        void swap()
        {
            auto blueprint     = std::move(*job->blueprint);
            SetCookedColliders(std::move(job->work->colliders));
            const auto file    = job->file;
            const auto started = job->start;
            const bool edit    = job->request.edit;
            const auto chunks  = job->prepared ? 0 : job->chunks;
            releasePrepared    = preparer && job->chunks > 0;
            job.reset();
            // Before the swap: SceneLoaded listeners may look at it.
            status.phase    = chunks > 0 ? SceneLoadPhase::Building : SceneLoadPhase::Idle;
            status.progress = chunks > 0 ? loadedShare : 1.0f;
            status.done     = 0;
            status.total    = chunks;
            if(edit)
            {
                SceneSerializer::Replace(*scene, std::move(blueprint), file);
                scene->PreferEditorCamera();
                scene->notifyLoaded();
            }
            else
            {
                simulation->ReplaceScene([&] {
                    // The outgoing entities are the only users of their runtime materials.
                    assets->DestroyDynamicMaterials();
                    SceneSerializer::Replace(*scene, std::move(blueprint), file);
                });
            }
            SetCookedColliders({});
            logger->LogInformation("Switched to scene '{}' in {:.2f} s", file.string(),
                                   SecondsSince(started));
        }
    };

    SceneLoader::SceneLoader(const skr::Arc<Scene> &scene,
                             const skr::Arc<SceneSimulationState> &simulation,
                             const skr::Arc<AssetRegistry> &assets,
                             const skr::Arc<skr::Logger<SceneLoader>> &logger)
        : mImpl(std::make_unique<Impl>())
    {
        mImpl->scene      = scene;
        mImpl->simulation = simulation;
        mImpl->assets     = assets;
        mImpl->logger     = logger;
    }

    SceneLoader::~SceneLoader()
    {
        // The renderer may be gone already.
        mImpl->preparer = nullptr;
        if(mImpl->job)
        {
            mImpl->cancel();
        }
    }

    bool SceneLoader::Request(std::filesystem::path scene, SceneLoadOptions options)
    {
        std::lock_guard lock(mImpl->requestMutex);
        if(mImpl->pending || mImpl->job || !mImpl->simulation->IsPlaying())
        {
            return false;
        }
        mImpl->pending = Impl::Request {.scene   = std::move(scene),
                                        .options = options,
                                        .session = mImpl->simulation->PlaySession()};
        return true;
    }

    bool SceneLoader::Open(std::filesystem::path file)
    {
        std::lock_guard lock(mImpl->requestMutex);
        if(mImpl->pending || mImpl->job || mImpl->simulation->IsPlaying())
        {
            return false;
        }
        // Begun right away, so Status() reports it to the frame that asked.
        mImpl->begin({.scene = std::move(file), .edit = true});
        return true;
    }

    void SceneLoader::Cancel()
    {
        std::lock_guard lock(mImpl->requestMutex);
        mImpl->pending.reset();
        if(mImpl->job)
        {
            mImpl->cancel();
        }
        mImpl->status = {};
    }

    void SceneLoader::Activate()
    {
        if(mImpl->status.phase == SceneLoadPhase::Activating)
        {
            mImpl->activate = true;
        }
    }

    const SceneLoadStatus &SceneLoader::Status() const
    {
        return mImpl->status;
    }

    void SceneLoader::SetTerrainPreparer(TerrainPreparer preparer)
    {
        mImpl->preparer = std::move(preparer);
    }

    void SceneLoader::ReportTerrainBuild(const TerrainBuildStatus &terrain)
    {
        mImpl->terrain = terrain;
    }

    void SceneLoader::Update()
    {
        auto &self = *mImpl;
        self.reapRetired();
        if(self.releasePrepared)
        {
            self.dropPrepared();
        }

        std::optional<Impl::Request> request;
        {
            std::lock_guard lock(self.requestMutex);
            request = std::exchange(self.pending, std::nullopt);
        }
        const auto current = [&](const Impl::Request &r) {
            if(r.edit)
            {
                return !self.simulation->IsPlaying();
            }
            return self.simulation->IsPlaying() && self.simulation->PlaySession() == r.session;
        };
        if(self.job && !current(self.job->request))
        {
            // Stopped, or stopped and played again: the request belongs to a finished session.
            self.cancel();
            self.status = {};
        }
        if(request && current(*request))
        {
            self.begin(std::move(*request));
            return;
        }
        if(!self.job)
        {
            self.followTerrain();
            return;
        }

        auto &job  = *self.job;
        auto &work = *job.work;
        switch(self.status.phase)
        {
        case SceneLoadPhase::Preparing:
            // A cancelled request may still be loading an asset this one needs too.
            if(!work.parsed || !self.retired.empty())
            {
                return;
            }
            if(!work.error.empty())
            {
                self.fail(std::move(work.error));
                return;
            }
            self.startImports();
            return;

        case SceneLoadPhase::Loading: {
            if(job.committed < job.total)
            {
                self.commitReady();
            }
            else if(!job.blueprint && !self.build())
            {
                return;
            }
            // The colliders count as one more asset.
            const bool ready   = job.blueprint && work.cooked;
            const float loaded  = static_cast<float>(job.committed + (ready ? 1 : 0)) /
                                  static_cast<float>(job.total + 1);
            const float minimum = job.request.options.minimumSeconds;
            const float waited = minimum > 0.0f ? SecondsSince(job.start) / minimum : 1.0f;
            self.status.progress =
                std::max(self.status.progress, std::min({loaded, waited, 1.0f}) * self.loadedShare);
            if(ready && waited >= 1.0f)
            {
                self.status.done  = 0;
                self.status.total = 0;
                if(job.chunks > 0 && self.preparer)
                {
                    self.status.phase = SceneLoadPhase::Building;
                    self.status.total = job.chunks;
                    return;
                }
                // Swapped on the next update, so the full bar is shown for a frame.
                self.activate     = false;
                self.status.phase = SceneLoadPhase::Activating;
            }
            return;
        }

        case SceneLoadPhase::Activating:
            if(!job.request.options.waitForActivation || self.activate)
            {
                self.swap();
            }
            return;

        case SceneLoadPhase::Building:
            self.prepareTerrains();
            return;

        case SceneLoadPhase::Idle:
        case SceneLoadPhase::Failed:
            return;
        }
    }
} // namespace FRIGGA_NAMESPACE
