#include <Frigga/Scene/SceneLoader.hpp>

#include <Frigga/Asset/AssetImport.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Scene/SceneSerializer.hpp>

#include "Serialization/SceneBlueprint.hpp"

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
        };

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
                    (void)SceneSerializationDetail::ParseScene(json, work.document, work.error);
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
        };
        struct Job
        {
            Request request;
            Clock::time_point start = Clock::now();
            std::filesystem::path file;
            skr::Arc<Work> work = skr::MakeArc<Work>();
            std::size_t total     = 0;
            std::size_t committed = 0;
            /// After `work`, so the threads are joined while it is still alive.
            std::vector<std::jthread> threads;
        };

        skr::Arc<Scene> scene;
        skr::Arc<SceneSimulationState> simulation;
        skr::Arc<AssetRegistry> assets;
        skr::Arc<skr::Logger<SceneLoader>> logger;

        SceneLoadStatus status;
        std::optional<Job> job;
        /// Cancelled jobs whose threads are still finishing their current file.
        std::vector<Job> retired;
        std::atomic<bool> activate = false;

        std::mutex requestMutex;
        std::optional<Request> pending;

        template<typename F>
        void spawn(F &&run)
        {
            ++job->work->running;
            job->threads.emplace_back([work = job->work, run = std::forward<F>(run)] {
                run(*work);
                --work->running;
            });
        }

        void cancel()
        {
            job->work->cancelled = true;
            retired.push_back(std::move(*job));
            job.reset();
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
            job->file    = assets->ResourcesRoot().parent_path() / request.scene;
            job->request = std::move(request);
            spawn([file = job->file](Work &work) {
                ParseFile(work, file);
                work.parsed = true;
            });
        }

        void startImports()
        {
            auto &work      = *job->work;
            const auto list = SceneSerializationDetail::CollectAssets(work.document);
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
            job->total   = work.imports.size();
            status.phase = SceneLoadPhase::Loading;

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
                ++job->committed;
                if(Clock::now() - start >= kCommitBudget)
                {
                    return;
                }
            }
        }

        void swap()
        {
            SceneBlueprint blueprint;
            std::string error;
            if(!SceneSerializer::Build(*scene, job->work->document, blueprint, error))
            {
                fail(std::move(error));
                return;
            }
            const auto file    = job->file;
            const auto started = job->start;
            job.reset();
            // Before the swap: SceneLoaded listeners may look at it.
            status.phase    = SceneLoadPhase::Idle;
            status.progress = 1.0f;
            simulation->ReplaceScene(
                [&] { SceneSerializer::Replace(*scene, std::move(blueprint), file); });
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

    void SceneLoader::Update()
    {
        auto &self = *mImpl;
        std::erase_if(self.retired, [](const Impl::Job &job) { return job.work->running == 0; });

        std::optional<Impl::Request> request;
        {
            std::lock_guard lock(self.requestMutex);
            request = std::exchange(self.pending, std::nullopt);
        }
        const auto current = [&](const Impl::Request &r) {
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
            return;
        }

        auto &job  = *self.job;
        auto &work = *job.work;
        switch(self.status.phase)
        {
        case SceneLoadPhase::Preparing:
            if(!work.parsed)
            {
                return;
            }
            if(!work.error.empty())
            {
                self.fail(std::move(work.error));
                return;
            }
            self.startImports();
            [[fallthrough]];

        case SceneLoadPhase::Loading: {
            self.commitReady();
            const float loaded = job.total == 0 ? 1.0f
                                                : static_cast<float>(job.committed) /
                                                      static_cast<float>(job.total);
            const float minimum = job.request.options.minimumSeconds;
            const float waited = minimum > 0.0f ? SecondsSince(job.start) / minimum : 1.0f;
            self.status.progress = std::max(self.status.progress, std::min({loaded, waited, 1.0f}));
            if(job.committed == job.total && waited >= 1.0f)
            {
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

        case SceneLoadPhase::Idle:
        case SceneLoadPhase::Failed:
            return;
        }
    }
} // namespace FRIGGA_NAMESPACE
