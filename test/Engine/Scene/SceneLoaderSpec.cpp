#include "EmptyApp.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/ECS/Components/AnimatorComponent.hpp>
#include <Frigga/ECS/Components/BillboardComponent.hpp>
#include <Frigga/ECS/Components/BillboardTextComponent.hpp>
#include <Frigga/ECS/Components/CameraComponent.hpp>
#include <Frigga/ECS/Components/HealthBarComponent.hpp>
#include <Frigga/ECS/Components/LayerComponent.hpp>
#include <Frigga/ECS/Components/LightComponent.hpp>
#include <Frigga/ECS/Components/MaterialComponent.hpp>
#include <Frigga/ECS/Components/MeshComponent.hpp>
#include <Frigga/ECS/Components/NameComponent.hpp>
#include <Frigga/ECS/Components/ParticleEmitterComponent.hpp>
#include <Frigga/ECS/Components/PostProcessComponent.hpp>
#include <Frigga/ECS/Components/PrefabComponent.hpp>
#include <Frigga/ECS/Components/RigidBodyComponent.hpp>
#include <Frigga/ECS/Components/TerrainComponent.hpp>
#include <Frigga/ECS/Components/TransformComponent.hpp>
#include <Frigga/ECS/TransformPolicy.hpp>
#include <Frigga/ECS/UserComponentRegistry.hpp>
#include <Frigga/Physics/JoltPhysicsWorld.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneEvents.hpp>
#include <Frigga/Scene/SceneLoader.hpp>
#include <Frigga/Scene/SceneSerializer.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

#include <Freya/Core/Renderer.hpp>
#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace
{
    namespace fs = std::filesystem;
    using Phase  = fg::SceneLoadPhase;

    /// A scene with one body at x = @p x and a mesh for each of @p models.
    std::string SceneJson(std::string_view name, float x, int models = 0)
    {
        std::string json = std::format(
            R"({{"version":1,"editorCamera":{{"transform":{{"position":[5,4,6],"scale":[1,1,1],)"
            R"("rotation":[1,0,0,0]}},"fovDegrees":55,"nearPlane":0.05,"farPlane":2000}},)"
            R"("entities":[{{"name":"{}","transform":{{"position":[{},0,0],)"
            R"("scale":[1,1,1],"rotation":[1,0,0,0]}},"mesh":{{"primitive":"Cube","castShadows":true}},)"
            R"("rigidBody":{{"motion":"Static","shape":"Box","halfExtents":[0.5,0.5,0.5],)"
            R"("radius":0.5,"height":1,"mass":1,"friction":0.8,"restitution":0,)"
            R"("collisionLayer":0,"collideWithLayers":65535}}}})",
            name, x);
        for(int i = 0; i < models; ++i)
        {
            json += std::format(
                R"(,{{"name":"M{0}","transform":{{"position":[0,0,0],"scale":[1,1,1],)"
                R"("rotation":[1,0,0,0]}},"mesh":{{"source":"Models/m{0}.glb","index":0,"castShadows":true}}}})",
                i);
        }
        return json + "]}";
    }
} // namespace

class SceneLoaderSpec: public ::testing::Test
{
  protected:
    void SetUp() override
    {
        mApp = skr::ApplicationBuilder()
                   .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                       freyr.WithComponent<fg::NameComponent>()
                           .WithHierarchyPropagation<fg::TransformPolicy>()
                           .WithComponent<fg::MeshComponent>()
                           .WithComponent<fg::MaterialComponent>()
                           .WithComponent<fg::CameraComponent>()
                           .WithComponent<fg::LightComponent>()
                           .WithComponent<fg::RigidBodyComponent>()
                           .WithComponent<fg::AnimatorComponent>()
                           .WithComponent<fg::BillboardComponent>()
                           .WithComponent<fg::TerrainComponent>()
                           .WithComponent<fg::BillboardTextComponent>()
                           .WithComponent<fg::HealthBarComponent>()
                           .WithComponent<fg::ParticleEmitterComponent>()
                           .WithComponent<fg::PostProcessComponent>()
                           .WithComponent<fg::PrefabComponent>()
                           .WithComponent<fg::LayerComponent>();
                   })
                   .Build<EmptyApp>();
        const auto options = skr::MakeArc<skr::LoggerOptions>();
        const auto *test   = ::testing::UnitTest::GetInstance()->current_test_info();
        mRoot = fs::temp_directory_path() / (std::string("frigga-scene-loader-") + test->name());
        fs::remove_all(mRoot);
        fs::create_directories(mRoot / "Scenes");
        fs::create_directories(mRoot / "Resources/Models");

        mRegistry   = mApp->GetRootServiceProvider()->GetService<fr::Registry>();
        mPrimitives = skr::MakeArc<fg::PrimitiveMeshFactory>(fg::PrimitiveMeshFactory::Catalog);
        mAssets     = skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);
        mAssets->SetResourcesRoot(mRoot / "Resources");
        const auto userComponents = skr::MakeArc<fg::UserComponentRegistry>();
        mScene = skr::MakeArc<fg::Scene>(skr::Arc<fra::Renderer> {}, skr::Arc<fra::Window> {},
                                         skr::MakeArc<skr::Logger<fg::Scene>>(options), mRegistry,
                                         mPrimitives, mAssets, userComponents);
        mWorld = skr::MakeArc<fg::JoltPhysicsWorld>();
        mSimulation = skr::MakeArc<fg::SceneSimulationState>(
            mRegistry, mWorld, mScene, mPrimitives, userComponents,
            skr::MakeArc<skr::Logger<fg::SceneSimulationState>>(options),
            skr::Arc<fg::AudioController> {});
        mLoader = skr::MakeArc<fg::SceneLoader>(
            mScene, mSimulation, mAssets, skr::MakeArc<skr::Logger<fg::SceneLoader>>(options));

        write("a.json", SceneJson("A", 0.0f));
        write("b.json", SceneJson("B", 50.0f));
        ASSERT_TRUE(mScene->LoadScene(mRoot / "Scenes/a.json"));
    }

    void TearDown() override
    {
        mLoader.reset();
        mSimulation.reset();
        mScene.reset();
        fs::remove_all(mRoot);
    }

    void write(std::string_view name, std::string_view json) const
    {
        std::ofstream(mRoot / "Scenes" / name, std::ios::binary) << json;
    }

    [[nodiscard]] std::vector<std::string> names() const
    {
        std::vector<std::string> result;
        mRegistry->ExecuteTasks();
        mRegistry->CreateMutation()->Each(
            [&](fr::Entity, fg::NameComponent &name) { result.push_back(name.name); });
        std::ranges::sort(result);
        return result;
    }

    [[nodiscard]] bool bodyAt(float x) const
    {
        return mWorld->Raycast({x, 5.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 10.0f).hit;
    }

    /// Runs frames until the request ends or waits for Activate, checking the progress.
    int runFrames(const std::function<void()> &frame = {})
    {
        using namespace std::chrono_literals;
        const auto deadline = std::chrono::steady_clock::now() + 10s;
        float progress      = 0.0f;
        int frames          = 0;
        while(std::chrono::steady_clock::now() < deadline)
        {
            mLoader->Update();
            ++frames;
            const auto &status = mLoader->Status();
            EXPECT_GE(status.progress, progress);
            EXPECT_LE(status.progress, 1.0f);
            progress = status.progress;
            if(frame)
            {
                frame();
            }
            if(status.phase == Phase::Idle || status.phase == Phase::Failed || mStopAt == status.phase)
            {
                return frames;
            }
            std::this_thread::sleep_for(1ms);
        }
        ADD_FAILURE() << "The request did not end";
        return frames;
    }

    fs::path mRoot;
    std::optional<Phase> mStopAt;
    skr::Arc<EmptyApp> mApp;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<fg::PrimitiveMeshFactory> mPrimitives;
    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<fg::Scene> mScene;
    skr::Arc<fg::JoltPhysicsWorld> mWorld;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<fg::SceneLoader> mLoader;
};

TEST_F(SceneLoaderSpec, SwitchBuildsTheNewBodiesAndStopRestoresTheFirstScene)
{
    mSimulation->Play();
    ASSERT_TRUE(bodyAt(0.0f));

    ASSERT_TRUE(mLoader->Request("Scenes/b.json"));
    EXPECT_FALSE(mLoader->Request("Scenes/b.json"));
    runFrames();

    EXPECT_EQ(mLoader->Status().phase, Phase::Idle);
    EXPECT_FLOAT_EQ(mLoader->Status().progress, 1.0f);
    EXPECT_TRUE(mSimulation->IsPlaying());
    EXPECT_EQ(names(), std::vector<std::string> {"B"});
    EXPECT_EQ(mScene->GetPath().filename(), "b.json");
    EXPECT_TRUE(bodyAt(50.0f));
    EXPECT_FALSE(bodyAt(0.0f));

    mSimulation->Stop();
    EXPECT_EQ(names(), std::vector<std::string> {"A"});
    EXPECT_EQ(mScene->GetPath().filename(), "a.json");
}

TEST_F(SceneLoaderSpec, MeshCollidersAreReadyAfterTheSwitch)
{
    auto json = SceneJson("Hull", 50.0f);
    json.replace(json.find("\"Box\""), 5, "\"Mesh\"");
    write("hull.json", json);
    mSimulation->Play();
    ASSERT_TRUE(mLoader->Request("Scenes/hull.json"));
    runFrames();
    EXPECT_EQ(names(), std::vector<std::string> {"Hull"});
    EXPECT_TRUE(bodyAt(50.0f));
    EXPECT_FALSE(bodyAt(52.0f));
}

TEST_F(SceneLoaderSpec, InvalidFilesKeepTheCurrentScene)
{
    write("broken.json", "{\"version\":1,\"entities\":[");
    auto badEntity = SceneJson("X", 0.0f);
    badEntity.replace(badEntity.find("\"Static\""), 8, "\"Nonsense\"");
    write("bad-entity.json", badEntity);
    mSimulation->Play();
    for(const char *file: {"missing.json", "broken.json", "bad-entity.json"})
    {
        ASSERT_TRUE(mLoader->Request(fs::path("Scenes") / file)) << file;
        runFrames();
        EXPECT_EQ(mLoader->Status().phase, Phase::Failed) << file;
        EXPECT_FALSE(mLoader->Status().error.empty()) << file;
        EXPECT_EQ(names(), std::vector<std::string> {"A"}) << file;
        EXPECT_EQ(mScene->GetPath().filename(), "a.json") << file;
        EXPECT_TRUE(bodyAt(0.0f)) << file;
    }
    ASSERT_TRUE(mLoader->Request("Scenes/b.json"));
    runFrames();
    EXPECT_EQ(names(), std::vector<std::string> {"B"});
}

TEST_F(SceneLoaderSpec, RequestNeedsPlayAndStopCancelsIt)
{
    EXPECT_FALSE(mLoader->Request("Scenes/b.json"));

    mSimulation->Play();
    ASSERT_TRUE(mLoader->Request("Scenes/b.json"));
    mLoader->Update();
    EXPECT_EQ(mLoader->Status().phase, Phase::Preparing);
    // A new session must not inherit the request of the previous one.
    mSimulation->Stop();
    mSimulation->Play();
    runFrames();
    EXPECT_EQ(mLoader->Status().phase, Phase::Idle);
    EXPECT_EQ(names(), std::vector<std::string> {"A"});

    ASSERT_TRUE(mLoader->Request("Scenes/b.json"));
    runFrames();
    EXPECT_EQ(names(), std::vector<std::string> {"B"});
}

TEST_F(SceneLoaderSpec, WaitsForActivationAndForTheMinimumTime)
{
    mSimulation->Play();
    const auto start = std::chrono::steady_clock::now();
    ASSERT_TRUE(mLoader->Request("Scenes/b.json",
                                 {.minimumSeconds = 0.1f, .waitForActivation = true}));
    mLoader->Activate(); // Too early: ignored.
    mStopAt = Phase::Activating;
    runFrames();
    EXPECT_GE(std::chrono::steady_clock::now() - start, std::chrono::milliseconds(100));
    for(int i = 0; i < 3; ++i)
    {
        mLoader->Update();
    }
    EXPECT_EQ(mLoader->Status().phase, Phase::Activating);
    EXPECT_EQ(names(), std::vector<std::string> {"A"});

    mLoader->Activate();
    mLoader->Update();
    EXPECT_EQ(names(), std::vector<std::string> {"B"});
}

TEST_F(SceneLoaderSpec, OldSceneKeepsRunningWhileAssetsLoad)
{
    constexpr int kModels = 24;
    for(int i = 0; i < kModels; ++i)
    {
        std::ofstream(mRoot / std::format("Resources/Models/m{}.glb", i)) << "x";
    }
    write("big.json", SceneJson("Big", 50.0f, kModels));
    mSimulation->Play();
    ASSERT_TRUE(mLoader->Request("Scenes/big.json", {.minimumSeconds = 0.05f}));

    int framesInOldScene = 0;
    bool partial         = false;
    runFrames([&] {
        const auto &status = mLoader->Status();
        if(status.phase != Phase::Idle)
        {
            ++framesInOldScene;
            EXPECT_TRUE(mSimulation->IsPlaying());
            EXPECT_EQ(names(), std::vector<std::string> {"A"});
            EXPECT_TRUE(bodyAt(0.0f));
            partial |= status.progress > 0.0f && status.progress < 1.0f;
        }
    });
    EXPECT_GT(framesInOldScene, 3);
    EXPECT_TRUE(partial);
    EXPECT_EQ(mAssets->GetModels().size(), static_cast<std::size_t>(kModels));
    EXPECT_EQ(names().size(), static_cast<std::size_t>(kModels) + 1);
}

TEST_F(SceneLoaderSpec, EventsLetSystemsDropTheIdsOfTheOldScene)
{
    // Like a gameplay system: remembers entities, forgets them on SceneUnloading.
    std::vector<fr::Entity> remembered;
    std::vector<std::string> log;
    const auto unloading = mRegistry->AddEventListener<fg::SceneUnloading>(
        [&](const fg::SceneUnloading &event) {
            // The entities are still there, so the system can read them one last time.
            for(const auto entity: remembered)
            {
                EXPECT_TRUE(mRegistry->IsAlive(entity));
            }
            remembered.clear();
            log.push_back("-" + event.scene.filename().string());
        });
    const auto loaded =
        mRegistry->AddEventListener<fg::SceneLoaded>([&](const fg::SceneLoaded &event) {
            mRegistry->CreateMutation()->Each(
                [&](fr::Entity entity, fg::NameComponent &) { remembered.push_back(entity); });
            log.push_back("+" + event.scene.filename().string());
        });
    mRegistry->Update(0.0f); // Listeners start with the next frame.

    mSimulation->Play();
    for(const char *file: {"Scenes/b.json", "Scenes/a.json"})
    {
        ASSERT_TRUE(mLoader->Request(file));
        runFrames();
        ASSERT_EQ(remembered.size(), 1u);
        EXPECT_TRUE(mRegistry->IsAlive(remembered.front()));
    }
    EXPECT_EQ(log, (std::vector<std::string> {"-a.json", "+b.json", "-b.json", "+a.json"}));
}

TEST_F(SceneLoaderSpec, SceneWithTerrainSidecarLoadsInTheBackground)
{
    // A terrain scene saved with its sidecar, written from the live scene so the file is real.
    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
    fg::TerrainComponent terrain;
    terrain.data.SetHeight(9, 9, 20.0f);
    terrain.data.SetCellHole(4, 4, true);
    mRegistry->CreateEntity(fg::NameComponent {.name = "Hill"}, fg::TransformComponent {}, terrain);
    mRegistry->ExecuteTasks();
    const auto expected = terrain.data.Serialize();
    ASSERT_TRUE(fg::SceneSerializer::Save(*mScene, mRoot / "Scenes" / "hill.json"));
    bool hasSidecar = false;
    for(const auto &entry: fs::directory_iterator(mRoot / "Scenes"))
    {
        hasSidecar |= entry.path().extension() == ".fgterrain";
    }
    ASSERT_TRUE(hasSidecar);

    mSimulation->Play();
    ASSERT_TRUE(mLoader->Request("Scenes/hill.json"));
    runFrames();
    ASSERT_EQ(mLoader->Status().phase, Phase::Idle) << mLoader->Status().error;
    EXPECT_EQ(names(), std::vector<std::string> {"Hill"});

    int found = 0;
    mRegistry->CreateMutation()->Each([&](fr::Entity, fg::TerrainComponent &loaded) {
        ++found;
        EXPECT_EQ(loaded.data.Serialize(), expected);
    });
    EXPECT_EQ(found, 1);
}

TEST_F(SceneLoaderSpec, OpenSwitchesTheSceneOutsidePlay)
{
    const auto file = mRoot / "Scenes/b.json";

    ASSERT_TRUE(mLoader->Open(file));
    EXPECT_EQ(mLoader->Status().phase, Phase::Preparing);
    EXPECT_EQ(names(), std::vector<std::string>{"A"});
    runFrames();

    EXPECT_EQ(mLoader->Status().phase, Phase::Idle);
    EXPECT_EQ(mLoader->Status().progress, 1.0f);
    EXPECT_EQ(names(), std::vector<std::string>{"B"});
    EXPECT_EQ(mScene->GetPath(), file);
}

TEST_F(SceneLoaderSpec, OpenKeepsTheCurrentSceneWhenTheFileIsBroken)
{
    write("broken.json", "{not json");

    ASSERT_TRUE(mLoader->Open(mRoot / "Scenes/broken.json"));
    runFrames();

    EXPECT_EQ(mLoader->Status().phase, Phase::Failed);
    EXPECT_FALSE(mLoader->Status().error.empty());
    EXPECT_EQ(names(), std::vector<std::string>{"A"});
    EXPECT_EQ(mScene->GetPath(), mRoot / "Scenes/a.json");
}

TEST_F(SceneLoaderSpec, CancelledOpenKeepsTheCurrentScene)
{
    ASSERT_TRUE(mLoader->Open(mRoot / "Scenes/b.json"));
    EXPECT_FALSE(mLoader->Open(mRoot / "Scenes/b.json"));
    mLoader->Cancel();
    runFrames();

    EXPECT_EQ(mLoader->Status().phase, Phase::Idle);
    EXPECT_EQ(mLoader->Status().progress, 0.0f);
    EXPECT_EQ(names(), std::vector<std::string>{"A"});
}

TEST_F(SceneLoaderSpec, PlayCancelsAnOpenAndOpenIsRefusedDuringPlay)
{
    ASSERT_TRUE(mLoader->Open(mRoot / "Scenes/b.json"));
    mSimulation->Play();
    runFrames();

    EXPECT_EQ(names(), std::vector<std::string>{"A"});
    EXPECT_FALSE(mLoader->Open(mRoot / "Scenes/b.json"));
}

TEST_F(SceneLoaderSpec, TerrainTheRendererIsBuildingIsReported)
{
    mLoader->ReportTerrainBuild({.built = 1, .total = 4});
    mLoader->Update();
    EXPECT_EQ(mLoader->Status().phase, Phase::Building);
    EXPECT_EQ(mLoader->Status().done, 1u);
    EXPECT_EQ(mLoader->Status().total, 4u);
    EXPECT_FLOAT_EQ(mLoader->Status().progress, 0.25f);

    mLoader->ReportTerrainBuild({.built = 4, .total = 4});
    mLoader->Update();
    EXPECT_EQ(mLoader->Status().phase, Phase::Idle);
    EXPECT_EQ(mLoader->Status().progress, 1.0f);
}

TEST_F(SceneLoaderSpec, TerrainAssetsLoadBeforeTheSwapAndBuildingFollowsIt)
{
    fs::create_directories(mRoot / "Resources/Textures");
    std::ofstream(mRoot / "Resources/Textures/ground.png") << "png";
    fg::TerrainComponent terrain;
    terrain.layers = {
        {.name = "ground", .albedo = "Textures/ground.png"}
    };
    mRegistry->CreateEntity(fg::NameComponent{.name = "Land"}, fg::TransformComponent{},
                            std::move(terrain));
    mRegistry->ExecuteTasks();
    ASSERT_TRUE(mScene->SaveScene(mRoot / "Scenes/land.json"));
    ASSERT_TRUE(mScene->LoadScene(mRoot / "Scenes/a.json"));
    ASSERT_TRUE(mAssets->BeginTextureImport("Textures/ground.png").IsValid());

    ASSERT_TRUE(mLoader->Open(mRoot / "Scenes/land.json"));
    mStopAt = Phase::Building;
    runFrames();

    ASSERT_EQ(mLoader->Status().phase, Phase::Building);
    EXPECT_GT(mLoader->Status().total, 0u);
    EXPECT_LT(mLoader->Status().progress, 1.0f);
    // Already in the catalog: nothing left for the renderer to read.
    EXPECT_FALSE(mAssets->BeginTextureImport("Textures/ground.png").IsValid());

    // No renderer here, so nothing is pending.
    mLoader->Update();
    EXPECT_EQ(mLoader->Status().phase, Phase::Idle);
    EXPECT_EQ(mLoader->Status().progress, 1.0f);
}

TEST_F(SceneLoaderSpec, TheSwapWaitsForTheTerrainsToBePrepared)
{
    fg::TerrainComponent terrain;
    const std::size_t side   = terrain.data.ChunksPerSide();
    const std::size_t chunks = side * side;
    mRegistry->CreateEntity(fg::NameComponent{.name = "Land"}, fg::TransformComponent{},
                            std::move(terrain));
    mRegistry->ExecuteTasks();
    ASSERT_TRUE(mScene->SaveScene(mRoot / "Scenes/land.json"));
    ASSERT_TRUE(mScene->LoadScene(mRoot / "Scenes/a.json"));

    std::size_t built = 0;
    bool dropped      = false;
    mLoader->SetTerrainPreparer(
        [&](std::span<const fra::TerrainData *const> terrains) -> fg::TerrainBuildStatus {
            if(terrains.empty())
            {
                dropped = true;
                return {};
            }
            built = std::min(built + 1, chunks);
            return {.built = built, .total = chunks};
        });

    mSimulation->Play();
    ASSERT_TRUE(mLoader->Request("Scenes/land.json"));
    std::size_t framesBuilding = 0;
    runFrames([&] {
        if(mLoader->Status().phase == Phase::Building)
        {
            ++framesBuilding;
            // The current scene stays until the terrain is ready.
            EXPECT_EQ(names(), std::vector<std::string>{"A"});
        }
    });

    EXPECT_GE(framesBuilding, chunks - 1);
    EXPECT_EQ(mLoader->Status().phase, Phase::Idle);
    EXPECT_EQ(mLoader->Status().progress, 1.0f);
    EXPECT_FALSE(dropped);
    mLoader->Update();
    EXPECT_TRUE(dropped);
}
